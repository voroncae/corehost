# corehost 模式隔离的统一输入源模型（已由 0024 review 修正）

> 历史文档：其中虚接口已由 0024 的模板/具体类型方案取代，禁止按本文实现。

> 队列容量、输出 sink、window control 的修正在 `0024-io-model-review-refined.md`。

本设计取代 `0022-unified-source-thread-model.md`。

核心要求：

- conpty、defterm、real window 三种模式不能互相污染；
- 非 conpty 模式不存在 `vt_in` / `vt_out`，连占位字段都不允许；
- 不在旧 session 类上缝补；
- 每个输入来源独占一个线程；
- 继续用 `bizwen::deque`、`win32::basic_thread`、`win32::event`、
  `WaitForMultipleObjects` / `MsgWaitForMultipleObjectsEx`；
- 状态串行，窗口消息及时，GUI 中间帧可丢。

## 1. 先拆“内核”和“模式”

当前源码把“console 状态”和“传输/窗口/PTY”混在一起：

- `corehost/defterm/console_session.hpp` 已经明确写着
  “no vt_in, vt_out, or signal handles”，这是正确的方向；
- `libcorepty/session_loop.hpp` 的 `session` 同时拥有 screen/state/parser
  和 vt input/output；
- `libcorewindow/window_host` 同时拥有 HWND、console、render、TSF。

新设计先拆出 **mode-neutral console kernel**：

```text
console_kernel
  ├─ screen_buffer
  ├─ console_state
  ├─ console_api
  ├─ selection / pending read
  ├─ input event ingestion
  └─ output_sink&
```

`console_kernel` 不包含：

- HWND
- `vt_in` / `vt_out`
- D3D / renderer
- terminal_writer
- ConPTY 的 signal pipe
- 任何 `win32::handle_view{}` 占位

kernel 只接收 `source_event`，只通过 `output_sink` 发布结果。

## 2. 三种模式各自组合

不是用一个“全功能 session”加 `if (mode == conpty)`，而是三个独立的
composition root：

### real window

```text
real_window_app
  sources:
    real_window_source      // 每窗口一个线程，HWND/TSF/IME/UIA
    condrv_server_source    // server 线程
  kernel:
    console_kernel
  sink:
    window_snapshot_sink -> render thread
```

没有 `vt_in`、`vt_out`、`terminal_writer` 字段。

### conpty

```text
conpty_app
  sources:
    pty_input_source        // 每 vt_in 一个线程
    pty_signal_source       // 每 signal pipe 一个线程
    pseudo_window_source    // GetConsoleWindow 用；可选但仍是 window source
    condrv_server_source
  kernel:
    console_kernel
  sink:
    terminal_sink -> writer thread
```

只有 `conpty_app` 拥有 `vt_in` / `vt_out` / signal pipe。

### defterm

```text
defterm_app
  sources:
    pseudo_window_source
    condrv_server_source
  kernel:
    console_kernel
  sink:
    null_sink               // Console API 客户端直接读 kernel 状态
```

没有 vt 句柄，没有 terminal writer，没有占位 `vt_in`。

## 3. 编译期隔离

模式差异应在 **类型/编译单元** 层隔离，而不是运行期字段：

```cpp
// console/kernel.hpp
class console_kernel {
public:
    void submit(source_event&&);
    void run(std::stop_token);
private:
    screen::screen_buffer screen_;
    screen::console_state state_;
    consoleapi::console_api api_;
    output_sink& sink_;
};

// window/real_window_app.cpp
class real_window_source; // 只在这里 include window/TSF/D3D
using real_window_app = session_driver<real_window_sources, window_sink>;

// conpty/conpty_app.cpp
class pty_input_source;
class pty_signal_source;
using conpty_app = session_driver<conpty_sources, terminal_sink>;

// defterm/defterm_app.cpp
using defterm_app = session_driver<defterm_sources, null_sink>;
```

规则：

- `libcorewindow` 不 include `libcorepty`；
- `libcorepty` 不 include `libcorewindow` / D3D；
- `defterm` 只 include pseudo window + core，不 include `terminal_writer`；
- `console_kernel` 不 include 任何模式头文件；
- `main` 根据启动模式选择 `real_window_app` / `conpty_app` / `defterm_app`；
- 不使用 `std::variant<all_modes>` 持有所有句柄，也不用空 `win32::handle` 占位。

## 4. 输入源

### 4.1 统一 source 接口

```cpp
struct source_event {
    enum class kind {
        key, text, mouse, selection, resize, focus,
        visibility, close, pty_signal, api_request
    };
    kind type;
    // variant 只包含该 source 实际产生的事件
};

class input_source {
public:
    virtual ~input_source() = default;
    virtual void start() = 0;
    virtual void stop_and_join() = 0;
    virtual win32::handle_view ready_event() const noexcept = 0;
    virtual bounded_source_queue& queue() noexcept = 0;
};
```

每个 source 独占：

- `win32::basic_thread`
- `win32::event stop_`
- `win32::event ready_`
- `bizwen::deque<source_event>` + 短锁
- 自己的 HANDLE/HWND

### 4.2 real/pseudo window 共用 source 基类

```cpp
class window_source_base : public input_source {
    HWND hwnd_;
    win32::event stop_;
    bizwen::deque<source_event> queue_;
    bool visible_;
};
```

- real：可见窗口；
- pseudo：message-only/tool window；
- 两者共用 `WndProc` 到 `source_event` 的转换；
- real 额外接 TSF/IME/UIA；
- pseudo 只发 resize/visibility/close；
- 低频控制事件用单槽 rendezvous，不用 64 项队列；
- 关闭语义相同。

### 4.3 conpty 输入源

只有 `conpty_app` 编译：

- `pty_input_source`：`vt_in` 字节 → key/text event；
- `pty_signal_source`：signal pipe → resize/visibility event；
- 两者各自线程、各自 event；
- `pty_signal_source` 用精确的单消息缓冲区，不用任意 64 项队列；
- 不在 `session` 里直接改 console。

`pty_signal` 协议最大长度：

```text
id:      sizeof(std::uint16_t) = 2
payload: sizeof(std::uint64_t) = 8
max:     10 bytes
```

```cpp
struct pty_signal_message {
    std::uint16_t id;
    std::array<std::byte, sizeof(std::uint64_t)> payload;
};

bizwen::deque<pty_signal_message> queue_; // capacity = 1
win32::event ready_;
win32::event space_;
```

- source 读取一个完整 signal 后放入唯一槽位；
- 槽位满时不读下一条，等待 `space_`；
- core 消费后 `SetEvent(space_)`；
- resize/show/hide/clear 不丢；
- 低频信号用 rendezvous，容量由协议长度决定，不是凭经验拍 64。

### 4.4 ConDrv server source

- 每 server 一个线程；
- `run_server` 读 frame；
- 把 `api_request` 放入有界队列；
- kernel 处理完写 completion；
- frame 每连接最多一个；
- 请求队列满时停止读 ConDrv，客户端反压。

## 5. console kernel

### 5.1 单线程

kernel 一个 `win32::basic_thread`，等待聚合事件：

```cpp
HANDLE waits[] = {
    stop_event,
    input_ready,   // window/pty input
    signal_ready,  // resize/visibility/close
    api_ready,     // ConDrv requests
};
WaitForMultipleObjects(4, waits, FALSE, INFINITE);
```

每轮优先级：

1. 输入；
2. resize/visibility/close；
3. API 请求；
4. 输出。

### 5.2 队列

每个 source 的 `bizwen::deque` 容量固定：

| source | 容量 | 满时 |
|---|---:|---|
| real window input | 4096 | 暂停取输入消息，控制消息继续 |
| pseudo window events | 1（低频控制事件） | 不读下一条，等待 space |
| pty input | 4096 | 停止读 pipe |
| pty signal | 1（精确 10B 消息） | 不读下一条，等待 space |
| server requests | 连接数 | 停止读 ConDrv |

kernel 每次最多处理固定数量事件，保证窗口消息/输入公平：

```cpp
constexpr std::size_t max_events_per_source = 64;
```

### 5.3 输出接口

```cpp
class output_sink {
public:
    virtual ~output_sink() = default;
    virtual void publish(console_output&&) = 0;
    virtual void wait_for_space() = 0;
};
```

- real：`window_snapshot_sink`，容量 1，旧帧覆盖；
- conpty：`terminal_sink`，容量 2，满时 kernel 等待；
- defterm：`null_sink`，不产生 vt 输出。

`console_kernel` 不知道 sink 的实现类型，只依赖接口。

## 6. 模式隔离检查

构建时检查：

- `real_window_app` 的编译单元不包含 `libcorepty`；
- `defterm_app` 不包含 `terminal_writer`；
- `console_kernel` 不包含 `win32::handle_view` 的 vt 字段；
- `conpty_app` 是唯一持有 `vt_in`/`vt_out` 的类型；
- 没有 `if (mode == conpty)` 分支进入 kernel；
- 没有空 `vt_in{}` / `vt_out{}` 成员。

运行期检查：

- real/defterm 的 source 列表中没有任何 pty source；
- defterm 的 sink 是 `null_sink`；
- 关闭顺序不等待不存在的 pipe；
- 日志中 real/defterm 不会出现 `vt_in` / `vt_out` 句柄。

## 7. 窗口消息及时性

real window source：

```cpp
MsgWaitForMultipleObjectsEx(..., QS_ALLINPUT, MWMO_INPUTAVAILABLE);
```

它独立于 kernel：

- kernel 处理大输出时，窗口 source 仍能处理 `WM_CLOSE`/`WM_PAINT`/`WM_SIZE`；
- 输入队列满时，source 停止取输入消息，控制消息继续；
- 未取走的键盘消息留在 Windows 消息队列，不丢键，也不进入应用无界队列。

pseudo window source 使用同样的消息循环，只是窗口不可见，不接 TSF/UIA。

## 8. 低 CPU 场景

- 所有 source/kernel/render/writer 阻塞在 `win32::event` / `WaitForMultipleObjects`；
- 无轮询、无自旋 CAS；
- 窗口 source 与 kernel 解耦，CPU 被占满时窗口消息仍优先；
- kernel 拿到时间片先处理输入；
- render 慢只丢中间 snapshot，不反向阻塞 kernel；
- conpty output pipe 慢时 kernel 等待 `output_space`，不增长输出队列；
- server 请求队列满时停止 read，客户端阻塞。

## 9. 当前源码的迁移

不是给旧 `session` 加字段，而是拆文件：

| 当前 | 目标 |
|---|---|
| `libcorepty/session.hpp` | 拆出 `console_kernel` + `pty_input_source` |
| `libcorepty/session_loop.hpp` | 只保留 conpty composition |
| `libpseudowindow/pseudo_window.hpp` | 改成 `pseudo_window_source`，与 real 共用消息循环 |
| `libcorewindow/window_host` | 拆成 `real_window_source` + snapshot sink |
| `corehost/defterm/console_session` | 保留 defterm composition，去掉重复 core |
| `window_console_session` | 被 `condrv_server_source` 替代 |
| `console_api` | 保持共享，但只由 kernel 调用 |
| `render_worker` | 改 snapshot consumer |

模式入口：

```text
corehost/cli/main.cpp
  real_window_app
  conpty_app
  defterm_app
```

三者只在组合根选择，不共享模式句柄。

## 10. 结论

- console kernel 是模式无关的；
- real window、conpty、defterm 是三个独立 composition；
- 只有 conpty composition 持有 vt 句柄；
- 每个输入源独占 `win32::basic_thread`；
- 所有跨线程唤醒用 `win32::event` + `WaitForMultipleObjects`；
- `bizwen::deque` 全部有界；
- 无锁 CAS 不作为队列实现；
- GUI 中间帧可丢，键盘输入不丢；
- 窗口消息线程与 console kernel 解耦，CPU 饥饿时仍能及时响应。
