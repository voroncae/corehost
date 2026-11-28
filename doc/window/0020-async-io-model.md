# corehost 异步 IO 模型设计（已由 0021 取代）\n\n> 本文的无锁单槽/原子争抢方案已废弃；延迟优先、事件驱动版本见 `0021-latency-first-io-model.md`。

> 历史文档：其中虚接口已由 0024 的模板/具体类型方案取代，禁止按本文实现。

## 1. 结论

建议采用 **proactor + console actor + 端口化 UI/render** 的混合模型：

- ConDrv 传输层只负责“读一帧、提交一帧、再读下一帧”，每连接最多一个 outstanding read；
- console 核心线程独占 `screen_buffer`、`console_state`、`console_api`、selection 和 pending read；
- UI 线程只拥有 HWND/TSF/输入手势，通过端口提交命令，不再直接引用 `console`；
- render 线程只读快照，不参与 console 锁；
- 所有跨线程通道都有明确容量：请求用单槽邮箱，输入用有界环，渲染用 latest snapshot；
- 不使用 `std::deque` 作为无界消息队列，不把 `io_msg` 复制到多个 pending 槽。

这套模型保留 ConDrv 的“完成信息随下一次 READ_IO 提交”的一趟 IOCTL 优势，同时把“对象生命周期、线程、锁、队列”从 IO 协议里拆开。

## 2. 当前源码的问题

### 2.1 组合根直接手工接线

`corehost/window/window_entry.cpp:15` 在一个函数里创建：

- ConDrv server handle
- `console`
- `console_mutex`
- `process_registry`
- `window_console_session`
- `window_client_process`
- `window_ui`

这些对象通过引用互相持有。`window_ui` 同时引用 `console`、`console_mutex`、`process_registry`；`window_console_session` 又直接构造 `console_api`，把 `console.buffer()`、`console.state()`、`console.input()` 作为构造参数。组合根和运行期状态耦合，测试、替换传输、替换 UI 都很困难。

### 2.2 transport、API、console 状态三者互相知道

`libcoreio/io_state.hpp:15` 的 `io_state` 同时维护：

- ConDrv server 句柄
- 客户端 input/output 句柄
- object id
- process registry

`window_console_session` 在 `handle()` 里还要把 `io_state` 的 object id 同步到 `console_api`：

```cpp
api_.set_input_object(io_state_.input_id());
api_.set_input_handle(...);
api_.set_output_object(io_state_.output_id());
...
```

同一个逻辑对象有两套状态，CONNECT/CREATE_OBJECT/CLOSE_OBJECT 每个分支都要手工同步，容易出现“句柄已关闭但 API 仍保留旧 id”的问题。

### 2.3 IO 线程持有 console 大锁

`window_console_session::handle()` 在入口直接：

```cpp
std::unique_lock<win32::srwlock> lock{console_mutex_};
```

然后执行 VT 解析、`console_api` dispatch、`complete_io`、甚至 `ctrl_delivery`。UI 线程和 render 线程也拿同一把锁，IO 延迟被 UI/selection/render 放大。

### 2.4 pending read 是全局单槽且复制 4KB

`window_console_session.hpp` 里：

```cpp
coreio::io_msg pending_message_{};
coreio::io_msg pending_raw_message_{};
```

`io_msg` 包含 `CD_IO_COMPLETE`、`CD_IO_DESCRIPTOR` 和 4096 字节 body。pending 时整个结构被复制，而且所有客户端共用一个 cooked pending 槽和一个 raw pending 槽。多客户端时无法表达每个连接各自的 pending read。

### 2.5 输入队列无界

`libconsole/input.hpp:133` 的 `input_queue` 是 `bizwen::deque<input_event>`，`push()` 没有容量上限。UI 线程持续产生 keyboard/mouse/text，如果 console 线程被 IO/render 拖慢，队列会一直增长。

### 2.6 handler 与 transport 通过 `io_msg` 直接绑定

`libcoreio/server_loop.hpp` 的 `run_server` 要求 handler 接收 `io_msg&`，返回 bool 决定是否 piggyback completion。这个接口把“传输帧生命周期”和“console API 语义”绑在一起，不能把 console 核心单独放到别的线程或进程。

### 2.7 render 与 console 共享可变对象

`libcoreui/render_worker.hpp` 持有 `console&` 和 `console_mutex_`，在每一帧里采样 console、复制 updates、检查 selection。UI 的 selection/scroll 也改同一对象。锁竞争和 dirty 计算都混在 render 线程里。

## 3. 目标与非目标

### 目标

1. 每个可变状态只有一个写线程；
2. IO 层不知道 screen/selection/render；
3. UI/render 不直接引用 console 对象；
4. 每连接最多一个 outstanding IO，天然反压；
5. 任何队列都有固定容量和丢弃/合并策略；
6. 保持 ConDrv 的一次 IOCTL piggyback completion；
7. 热路径不做 `std::function`/`shared_ptr`/每消息堆分配；
8. 支持停止、取消、超时和错误传播。

### 非目标

- 不把 ConDrv 改成网络协议；
- 不要求所有平台都用 IOCP；
- 不为了“异步”引入每消息协程分配；
- 不改变 console API 语义；
- 不把 render 改成完整 immediate-mode UI 引擎。

## 4. 目标架构

```
                    ┌──────────────────────────────┐
                    │        App / Composition      │
                    │  owns lifetimes, no logic     │
                    └──────────────┬───────────────┘
                                   │
          ┌────────────────────────┼────────────────────────┐
          │                        │                        │
┌─────────▼─────────┐   ┌──────────▼──────────┐   ┌─────────▼─────────┐
│  ConDrv Reactor   │   │   Console Actor     │   │   Window Shell    │
│  (IO thread)      │   │   (core thread)     │   │   (UI thread)     │
│                   │   │                     │   │                   │
│ read one frame    │──▶│ request mailbox     │◀──│ input ring        │
│ parse descriptor  │   │ screen/state/api    │   │ selection command │
│ submit completion │◀──│ completion frame    │   │ TSF / clipboard   │
└─────────┬─────────┘   └──────────┬──────────┘   └─────────┬─────────┘
          │                        │                        │
          │                        │ snapshot (seqlock/    │
          │                        │ triple buffer)        │
          │                        ▼                        │
          │              ┌─────────────────────┐            │
          └─────────────▶│   Render Thread     │◀───────────┘
                         │  immutable snapshot │
                         └─────────────────────┘
```

### 4.1 组件职责

| 组件 | 拥有 | 线程 | 不知道 |
|---|---|---|---|
| `conduit` / `io_reactor` | server handle、frame pool、每连接 outstanding read | IO | screen、selection、HWND |
| `connection` | input/output/alternate object table、pending read | IO + core 交接 | render |
| `console_actor` | `screen_buffer`、`console_state`、`console_api`、selection、input policy | core | HWND、ConDrv 细节 |
| `window_shell` | HWND、TSF、鼠标手势、clipboard | UI | screen 内部布局 |
| `renderer` | swapchain、atlas、snapshot | render | console 锁 |
| `composition` | 构造/停止/等待 | 主线程 | 业务状态 |

### 4.2 端口

不用具体类互相引用，使用窄接口：

```cpp
class io_port {
public:
    virtual ~io_port() = default;
    virtual task<io_frame*> read() = 0;
    virtual task<void> complete(io_frame*) = 0;
};

class console_port {
public:
    virtual ~console_port() = default;
    virtual bool try_submit(request&&) = 0; // 单槽/有界
    virtual snapshot_ref latest_snapshot() const = 0;
};

class window_port {
public:
    virtual ~window_port() = default;
    virtual void post_input(input_event&&) = 0;
    virtual void post_selection(selection_command&&) = 0;
};
```

实现层依赖接口，不依赖具体 `window_host`/`window_console_session`。

## 5. IO 模型

### 5.1 每连接一个 outstanding read

```text
connection:
  state = reading
  frame = acquire()
  reactor.read(frame)       // 只有完成/提交后才会再 read
  on message:
    core.submit(request{frame})   // 单槽邮箱
  on completion:
    reactor.complete(frame)       // 仍走 piggyback
    frame.release()
    // 下一轮 read 才重新 acquire
```

关键点：

- **不允许**“收到消息先 push 到队列，再慢慢处理”。收到一条就必须能交给 core，否则不读下一条；
- core 的邮箱是每连接 **1 槽**。邮箱满时 reactor 不发起下一次 read，ConDrv 客户端自然阻塞，形成反压；
- completion 仍在同一 frame 里构造，下一次 `READ_IO` 的 `lpInBuffer` 携带，保持一趟 IOCTL；
- 只有连接关闭或无法 piggyback 时才显式 `complete_io`。

### 5.2 `io_frame` 替代可复制的 `io_msg`

```cpp
struct io_frame {
    CD_IO_COMPLETE complete;
    CD_IO_DESCRIPTOR descriptor;
    std::array<std::byte, 4096> body;
    connection_id owner;
    frame_state state;
    OVERLAPPED overlapped; // 若使用 overlapped/IOCP
};
```

- frame 由固定容量 pool 分配，启动后不增长；
- `io_frame` 是 move-only，禁止复制；
- `pending_message_` 变成 `connection.pending` 的一个 `unique_frame`；
- 请求 payload 是 `std::span<const std::byte>`，只在 frame 生命周期内有效；
- completion 的 `Write.Data` 指向 frame body 或 frame 内 reply arena，不能指向栈。

### 5.3 Windows 异步实现

优先：

- server handle 用 `NtCreateFile` 打开时检查是否支持 overlapped；
- 用 `CreateIoCompletionPort` + `GetQueuedCompletionStatusEx` 批量取完成；
- 每个连接最多一个 `OVERLAPPED` 读；
- `CancelIoEx` / `NtCancelIoFileEx` 用于停止。

如果 ConDrv 的 server handle/IOCTL 不支持 overlapped：

- 保留一个 **专用 blocking reactor 线程**，用 `IOCTL_READ_IO` 阻塞读取；
- 该线程只做“读帧、投递、提交”，不做 console 逻辑；
- 对外仍是同一个 `io_port`，上层不感知；
- 这种情况下“异步”是 reactor 抽象，而不是内核 proactor，必须在文档里标注。

### 5.4 协程边界

一条连接一个长生命周期协程，不为每条消息创建协程：

```cpp
task<void> serve(connection& c) {
    for (;;) {
        auto* frame = co_await c.read();
        auto result = co_await c.dispatch(frame);
        co_await c.complete(frame, result);
    }
}
```

`task` 使用对称转移和自定义 allocator；连接启动时分配一次，消息循环内不分配。异常只在启动/停止路径使用，热路径用 `std::expected`。

## 6. Console Actor

### 6.1 独占状态

```cpp
class console_actor {
    screen::screen_buffer screen_;
    screen::console_state state_;
    consoleapi::console_api api_;
    selection_state selection_;
    client_table clients_;
    pending_read_table pending_;
    bounded_input_ring input_;
};
```

只有 core 线程能触碰这些成员。IO 层不直接调用 `screen.at()`，UI 不直接调用 `selection()`。

### 6.2 请求类型

```cpp
using request = std::variant<
    connect_request,
    create_object_request,
    close_object_request,
    write_console_request,
    console_api_request,
    raw_read_request,
    raw_write_request,
    input_request,
    resize_request,
    selection_request,
    copy_request
>;
```

`request` 持有 `frame*` 或已解析的 payload；`console_api_request` 携带 `object_table` 快照，不再从 `io_state` 同步。

### 6.3 单槽邮箱

```cpp
class request_mailbox {
    std::atomic<request*> slot_{};
public:
    bool try_push(request* value) noexcept {
        request* expected = nullptr;
        return slot_.compare_exchange_strong(expected, value,
                                             std::memory_order_release,
                                             std::memory_order_relaxed);
    }
    request* try_pop() noexcept {
        return slot_.exchange(nullptr, std::memory_order_acquire);
    }
};
```

- 每连接一个 mailbox；
- reactor 的 `try_push` 失败时不读下一条；
- core 每轮 drain 所有连接 mailbox，再处理 input ring；
- 没有 per-message 堆分配和队列增长。

### 6.4 对象表

把 `io_state` 拆成：

- `connection_registry`：连接、进程、server 句柄、frame；
- `console_object_table`：input/output/alternate 的 object id 和 handle token，归 core；
- `console_api` 只接收 `request_context { object_table&, payload, reply_writer }`；
- CONNECT/CREATE/CLOSE 只改 `console_object_table` 一处，不再 `api_.set_*` 双写。

## 7. 输入模型

### 7.1 有界环

```cpp
template <std::size_t Capacity>
class input_ring {
    std::array<input_event, Capacity> slots_;
    std::atomic<std::uint32_t> head_{};
    std::atomic<std::uint32_t> tail_{};
public:
    bool try_push(input_event&&) noexcept;
    std::uint32_t read(std::span<input_event>) noexcept;
};
```

- 固定容量，启动时分配；
- SPSC：UI 生产、core 消费；
- `head/tail` cache line 分开；
- 不使用 `std::deque`。

### 7.2 溢出策略

输入不能像渲染帧一样随便丢，因此按事件类型区分：

| 类型 | 策略 |
|---|---|
| key down/up | 不丢；环满时 UI 用 `WaitOnAddress` 等待一个槽位，带 stop token |
| text/IME composition | latest-value 槽，只保留最新 composition |
| mouse move | 合并：覆盖未消费的最后一个 move |
| mouse button/wheel | 不丢；环满时等待 |
| resize/focus | latest-value 槽 |

键鼠输入速率远低于环容量；真正满说明系统异常，等待比丢键更安全。等待必须有超时/停止条件，避免 UI 死锁。

### 7.3 输入不再经过 console 锁

`window_shell` 只调用：

```cpp
if (!input_port.try_push(event)) {
    // backpressure: WaitOnAddress(input_port.space_event, ...)
}
```

core 在自己的循环里 drain ring；`console_api` 不再需要 `console_mutex_` 保护输入。

## 8. Render Snapshot

### 8.1 latest-only，不做帧队列

render 不需要历史帧；只需要最新状态：

```cpp
struct frame_snapshot {
    std::uint64_t sequence;
    std::span<const screen::row_delta> dirty_rows;
    cursor_state cursor;
    selection_range selection;
    std::u16string title;
    bool focused;
    ...
};
```

core 每次批量修改后发布一个新 snapshot；render 取最新，旧 snapshot 自动丢弃。这样 render 慢不会积压消息。

### 8.2 seqlock/double buffer

- core 是唯一 writer；
- snapshot 用一个 `std::atomic<uint32_t> sequence` 的 seqlock；
- render 读前后校验 sequence，失败重试一次；
- 只复制 dirty rows，不复制整屏；
- 如果 render 连续落后，core 覆盖同一 row，不增加队列长度。

伪代码：

```cpp
snapshot_view console_actor::publish() noexcept {
    const auto seq = seq_.load(std::memory_order_relaxed);
    seq_.store(seq + 1, std::memory_order_release);
    // write snapshot fields
    seq_.store(seq + 2, std::memory_order_release);
}
```

### 8.3 UI 命令

selection/scroll/copy 都变成 core 命令：

- `selection_command`：set/clear/click/double/triple；
- `copy_request`：core 返回 `std::u16string`，UI 在 UI 线程写剪贴板；
- `resize_request`：core 一次处理，render 从新 snapshot 读。

UI 不再直接调用 `console_.selected_text_into()`，避免跨线程读 selection。

## 9. 线程与生命周期

推荐线程：

1. **IO reactor**：1 个，处理 ConDrv frame；
2. **console core**：1 个，串行处理所有 console 状态；
3. **UI**：1 个，HWND/TSF；
4. **render**：1 个，消费 snapshot。

生命周期由 composition 持有：

```cpp
class app {
    frame_pool frames_;
    console_actor console_;
    io_reactor reactor_;
    window_shell window_;
    renderer render_;
public:
    void run();
    void stop();
};
```

停止顺序：

1. UI 停止产生输入；
2. reactor 停止读，取消 pending IO；
3. core drain 完 mailbox；
4. render 停止；
5. 释放 frame pool / client handles。

所有线程用 `std::jthread` + `std::stop_token`；启动用 `std::latch`，停止用 `std::stop_source` + `CancelIoEx`。

## 10. 性能预算

热路径禁止：

- `std::function`；
- `shared_ptr` 每消息；
- `std::deque` push/pop；
- 每消息 `new/delete`；
- 每消息复制 `io_msg`；
- 全局 mutex。

建议：

- frame pool 预分配 64–256 个 frame（4KB body）；
- request mailbox 每连接一个原子指针；
- input ring 4096 项，按 cache line 对齐；
- snapshot dirty rows 只复制变化行；
- completion 仍 piggyback，保持一消息一次 IOCTL；
- 批量处理同一轮多个连接，再统一提交。

指标：

- 空载 CPU 接近 0（只阻塞在事件）；
- 10k 行输出时消息延迟 p99 不随 UI/render 帧率恶化；
- 连续 resize/selection 时 input ring 高水位有界；
- 长时间运行 frame pool 使用量稳定，无增长；
- 停止/取消无悬挂线程。

## 11. 迁移步骤

### Phase 1：拆接口，不改行为

- 引入 `io_port`/`console_port`/`window_port`；
- `window_console_session` 改为实现 `console_port`；
- `window_host` 只依赖端口；
- 保持现有 `run_server` 和测试。

### Phase 2：frame pool + 单槽 mailbox

- 用 move-only `io_frame` 替代 `io_msg` 复制；
- 每连接 pending；
- 保留 blocking transport 作为 fallback。

### Phase 3：console actor 去锁

- `console_api` 改 `request_context`；
- `io_state` 拆成 connection/object table；
- core 线程独占状态；
- 删除 `console_mutex_` 热路径。

### Phase 4：输入环和 snapshot

- `input_queue` 改有界 SPSC；
- render 改 snapshot；
- UI selection/copy 改命令。

### Phase 5：IOCP/overlapped

- 探测 ConDrv 支持；
- 支持则接 IOCP，不支持保留 reactor；
- 增加取消/超时/批量完成。

### Phase 6：压测和清理

- 队列高水位断言；
- 每消息分配计数；
- 停止/重启循环；
- 与旧路径 A/B 对比。

## 12. 风险

1. **ConDrv 是否支持 overlapped** 未验证；设计必须保留 blocking reactor；
2. **core 单线程**可能成为高吞吐瓶颈；先保证正确性，再按 profile 决定是否拆分只读 API；
3. **snapshot seqlock** 需要严格内存序和 dirty row 生命周期；
4. **UI 输入反压**不能让 UI 永久阻塞；必须有超时和 stop token；
5. **剪贴板**必须在 UI 线程执行，core 只返回文本；
6. **TSF/IME** 仍属于 UI 线程，composition 只作为 latest-value 传给 core。

## 13. 最终建议

选择 **proactor + actor**，而不是“全局 io_context + 回调 + 队列”：

- IO 层只管理 frame 和完成；
- console 核心单线程串行；
- UI/render 通过端口和 latest snapshot；
- 请求单槽、输入有界环、渲染 latest-only；
- 保留 ConDrv piggyback completion 的一趟 IOCTL 特性。

这套设计能消除当前的对象互相引用、全局锁、无界输入队列和 4KB pending 复制，同时不牺牲 ConDrv 的关键性能路径。
