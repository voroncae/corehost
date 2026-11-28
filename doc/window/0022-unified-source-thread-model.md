# corehost 统一输入源线程模型（已由 0023 取代）

> 历史文档：其中虚接口已由 0024 的模板/具体类型方案取代，禁止按本文实现。

> 模式隔离、无 vt 占位设计见 `0023-mode-isolated-composition.md`。

本设计取代 `0021-latency-first-io-model.md`。

新增约束：

- 每个输入来源（不同窗口或不同输入句柄）必须独占一个线程；
- real window、pseudo window、ConPTY、defterm 必须使用同一套模型；
- 继续使用 `bizwen::deque`、`win32::basic_thread`、`win32::event`、
  `WaitForMultipleObjects` / `MsgWaitForMultipleObjectsEx`；
- 原子只用于 stop/计数，不依赖无锁 CAS 队列；
- 允许丢弃 GUI 中间渲染帧，不能丢键盘输入；
- CPU 被其他任务占满时，窗口消息和输入仍要低延迟。

## 1. 总体结构

```text
real window source thread ─┐
pseudo window source thread ├─ bounded deque + event ─┐
ConPTY vt_in source thread ─┤                         │
ConPTY signal source thread ┤                         ▼
ConDrv server source thread ┘                 ┌──────────────────┐
                                              │ console core     │
                                              │ (single thread)  │
                                              │ screen/state/api │
                                              └───────┬──────────┘
                                                      │
                              ┌───────────────────────┴──────────────────────┐
                              ▼                                              ▼
                    real window sink                               ConPTY output sink
                    snapshot deque(1)                              output deque(N)
                    render thread                                   writer thread
```

每个 source 的线程只拥有自己的 HANDLE/HWND/pipe，不直接访问 console。
console core 是唯一修改 console 状态的线程。
输出按宿主类型分流：real window 走 snapshot/render，ConPTY/defterm 走 VT output/writer。

## 2. 输入源

### 2.1 统一接口

```cpp
enum class source_kind {
    real_window,
    pseudo_window,
    pty_input,
    pty_signal,
    condrv_server,
};

struct source_event {
    source_kind source;
    std::variant<
        key_event,
        text_event,
        mouse_event,
        selection_event,
        resize_event,
        focus_event,
        visibility_event,
        close_event,
        pty_signal_event,
        api_request
    > value;
};

class input_source {
public:
    virtual ~input_source() = default;
    virtual source_kind kind() const noexcept = 0;
    virtual void start() = 0;
    virtual void stop_and_join() = 0;
    virtual win32::handle_view ready_event() const noexcept = 0;
    virtual bounded_source_queue& queue() noexcept = 0;
};
```

每个 source 自己拥有：

- `win32::basic_thread`
- `win32::event stop_`
- `win32::event ready_`
- `bizwen::deque<source_event>` + 短锁
- 自己的 HANDLE/HWND

source 线程的等待对象：

```cpp
HANDLE waits[] = { source_handle, stop_event };
WaitForMultipleObjects(2, waits, FALSE, INFINITE);
```

窗口 source 用：

```cpp
MsgWaitForMultipleObjectsEx(2, waits, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
```

### 2.2 real window source

- 一个可见 HWND 独占一个线程；
- 消息循环只做窗口消息 → `source_event`；
- `WM_CHAR`、`WM_KEYDOWN`、鼠标、TSF composition、resize、focus、close 全部转成事件；
- 不调用 console API，不持有 console 锁；
- 有界队列满时，停止从窗口队列取新的输入消息，但继续处理
  `WM_CLOSE` / `WM_PAINT` / `WM_SIZE` 等控制消息；未取走的输入仍留在
  Windows 消息队列，不丢键。

### 2.3 pseudo window source

- 与 real window 使用同一个 `window_message_loop` 和同一个 `source_event`；
- 区别只在 `CreateWindowEx` 样式：
  - real：可见窗口；
  - pseudo：`WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP`；
- pseudo 没有 render sink，只发 resize/visibility/close 等事件；
- `WM_CLOSE` 与 real window 一样进入 `close_event`。

这样 pseudo/real 的输入、关闭、resize 语义统一，不再有两套伪窗口逻辑。

### 2.4 ConPTY vt_in source

现有 `vt_input_thread` 已经有独立线程和 `WaitForMultipleObjects`，保留线程模型，只替换 consumer：

- 从 `vt_in` 读取字节；
- 解码 UTF-8/VT 输入；
- 生成 `key_event` / `text_event` / `mouse_event`；
- push 到自己的有界队列并 `SetEvent(ready)`；
- 队列满时停止读取 pipe，让 pipe 侧反压；不丢输入，不无限增长。

### 2.5 ConPTY signal source

现有 `pty_signal_thread` 已经是独立线程：

- 读取 PtySignal；
- 生成 resize/show/hide/clear 等 `source_event`；
- push 到有界队列；
- console core 应用 `apply_signal`；
- 不直接改 console。

### 2.6 ConDrv server source

- 现有 server thread 继续用 `run_server` / `WaitForMultipleObjects`；
- 每个连接最多一个未完成 frame；
- 把 `api_request` 放入有界队列；
- console core 处理后写 completion；
- server source 收到 frame.done 后提交 completion 并读下一条；
- 队列满时停止读 ConDrv，形成反压。

## 3. console core

### 3.1 独占状态

```cpp
class console_core {
    screen::screen_buffer screen_;
    screen::console_state state_;
    consoleapi::console_api api_;
    selection_state selection_;
    connection_table connections_;
    pending_read_table pending_;
    output_sink& sink_;
};
```

只有 console core 线程访问这些成员。没有 `console_mutex_`。

### 3.2 等待

source 队列的 ready event 汇总成少量聚合事件：

```cpp
HANDLE waits[] = {
    stop_event,
    input_ready,   // real/pseudo window + pty input
    signal_ready,  // pty signal + window resize/close
    api_ready,     // ConDrv server requests
};
WaitForMultipleObjects(4, waits, FALSE, INFINITE);
```

- 每个 source 的 ready event 是 manual-reset；
- source push 后 `SetEvent(aggregate_event)`；
- core 在锁内 drain 队列，队列空后 reset 对应 aggregate；
- reset 与 push 在同一队列锁内协调，避免丢唤醒。

聚合事件避免 `WaitForMultipleObjects` 的 64 handle 上限，也避免每个 source
一个 wait index 的复杂分派。

### 3.3 处理优先级

每轮 core：

1. 先 drain `input_ready`（键盘/鼠标/IME）；
2. 再 drain `signal_ready`（resize/visibility/close）；
3. 再处理 `api_ready`（每轮限制请求数）；
4. 发布输出。

这样键盘输入和窗口 resize 不会被大量 Console API 请求压在后面。

### 3.4 输入顺序

- 同一 source 的队列是 FIFO，按键顺序不变；
- 不同 source 之间由 core 串行化，顺序是“事件到达 core 的顺序”；
- 不合并 keyboard/text；
- mouse move 可以在 source 侧覆盖为 latest，减少队列量；
- resize/focus/visibility 可以在 source 侧覆盖为 latest。

## 3.5 UI 适配：TSF/UIA/clipboard

window source 线程拥有 HWND、TSF、UIA provider 和剪贴板访问，但这些组件不再
直接引用 `console`：

- TSF composition/caret 事件进入 core 的 `input_ready` 队列；
- core 每批处理后发布 `ui_state`（cursor/caret rect、selection、composition、
  title、focus）到 **ui snapshot 队列**（容量 1）；
- window source 在自己的消息循环里读取最新 `ui_state`，用于 TSF candidate
  定位、UIA 查询和剪贴板复制；
- 复制 selection 由 source 发 `copy_request`，core 返回
  `std::u16string`，source 在 UI 线程写剪贴板；
- UIA provider 的 `console` 访问改为 `ui_state` + core command port；
- 所有 UI 状态都允许落后一帧，但输入事件不丢。

这样 real/pseudo window 都有同一套 UI 适配层；pseudo 不创建 TSF/UIA 组件，
只消费 close/visibility。

## 4. 输出

### 4.1 real window sink

```cpp
bizwen::deque<render_snapshot> snapshots_; // 容量 1
win32::event snapshot_ready_;
```

- core 修改 console 后生成 dirty rows；
- 队列空则 push；已有则覆盖旧 snapshot；
- render 线程取最新 snapshot，旧中间帧直接丢弃；
- render 慢不会反向阻塞 core；
- snapshot 只复制 dirty rows，不复制整屏。

### 4.2 ConPTY/defterm output sink

```cpp
bizwen::deque<output_batch> output_; // 容量固定，例如 2
win32::event output_ready_;
```

- core 序列化 VT 输出到 batch；
- writer 线程从队列取 batch 写 pipe；
- 队列满时 core 等待 `output_space`，不继续产生输出；
- writer 写失败/pipe 关闭时发 close event；
- 不丢 VT 输出，避免破坏终端状态机。

real window 和 ConPTY 的 sink 都实现：

```cpp
class output_sink {
public:
    virtual void publish(snapshot_or_output&&) = 0;
    virtual void wait_for_space() = 0;
};
```

## 5. 统一 real/pseudo/ConPTY/defterm

### 5.1 window 模式

```text
sources:
  real_window_source
  condrv_server_source

core -> real_window_sink -> render thread
```

### 5.2 ConPTY

```text
sources:
  pty_input_source
  pty_signal_source
  condrv_server_source

core -> conpty_output_sink -> writer thread
```

### 5.3 defterm

```text
sources:
  pseudo_window_source
  condrv_server_source

core -> conpty_output_sink -> writer thread
```

三者的差异只在 source 集合和 sink 类型；console core、事件类型、队列规则、
停止顺序完全一致。

## 6. 队列和容量

| 队列 | 类型 | 容量 | 满时 |
|---|---|---|---|
| real window input | `bizwen::deque<source_event>` | 4096 | 停止取输入消息，控制消息继续处理 |
| pseudo window events | `bizwen::deque<source_event>` | 64 | source 等待/覆盖 latest |
| pty input events | `bizwen::deque<source_event>` | 4096 | 停止读 pipe，反压 |
| pty signal events | `bizwen::deque<source_event>` | 64 | 覆盖 latest，必要时等待 |
| server requests | `bizwen::deque<api_request>` | 连接数 | 停止读 ConDrv |
| render snapshot | `bizwen::deque<render_snapshot>` | 1 | 覆盖旧帧 |
| ConPTY output | `bizwen::deque<output_batch>` | 2 | core 等 output_space |
| terminal response | `bizwen::deque<input_event>` | 256 | 等待/记录 |

约束：

- 所有队列容量固定；
- 不允许无界 `input_queue`；
- source 不能因为 core 慢而无限 push；
- real window 的输入 messages 留在 Windows 消息队列，不把应用内存撑大；
- render 中间帧明确丢弃。

## 7. 低 CPU 行为

- real/pseudo window source：`MsgWaitForMultipleObjectsEx`，无消息时阻塞；
- pty source：`WaitForMultipleObjects` / overlapped event，无数据时阻塞；
- server source：ConDrv event，阻塞；
- console core：等待聚合事件，无事件时阻塞；
- render/writer：等待自己的 event；
- 没有 polling、sleep 轮询、自旋 CAS；
- CPU 被其他任务占满时，窗口线程仍可独立获得时间片处理
  `WM_CLOSE`/`WM_PAINT`/输入；
- console core 拿到时间片时按 input → signal → API 优先级处理；
- render 落后只丢帧，不阻塞 core；
- output pipe 慢时 core 在 output_space 上等待，不增长 output 队列。

## 8. 线程清单

| 线程 | 数量 | 创建方式 |
|---|---|---|
| real window source | 每窗口 1 | `win32::basic_thread` |
| pseudo window source | 每窗口 1 | `win32::basic_thread` |
| pty vt_in source | 每句柄 1 | `win32::basic_thread` |
| pty signal source | 每句柄 1 | `win32::basic_thread` |
| ConDrv server source | 每 server 1 | `win32::basic_thread` |
| console core | 1 | `win32::basic_thread` |
| real render | 1 | `win32::basic_thread` |
| ConPTY writer | 1 | `win32::basic_thread` |

线程数比当前多，但这是“每个输入来源独立线程”的直接代价。每个线程都阻塞
在事件上，不做忙等；console core 只有一个，状态没有数据竞争。

## 9. 与当前源码的映射

| 当前 | 新模型 |
|---|---|
| `window_host` 同时拥有 HWND + console | 拆成 `real_window_source` + `console_core` |
| `pseudo_window` 只发 visibility/close | 与 real window 共用 `window_source` 事件 |
| `vt_input_thread` consumer 直接改 state | 改为 pty input source，push 事件 |
| `pty_signal_thread` 直接 apply | 改为 pty signal source，push 事件 |
| `window_console_session` 持有 console 锁 | 由 `console_core` 独占 |
| `input_queue` 无界 | 改为有界 source queue |
| `render_worker` 共享 console | 改为 snapshot sink |
| `session_loop` 各自一套 | 统一 `corepty::session_runtime` |

## 10. 迁移顺序

1. 提取 `window_source` 基类，real/pseudo 共用 `window_message_loop`；
2. 把 `vt_input_thread`/`pty_signal_thread` 的 consumer 改成 source queue；
3. 新建 `console_core`，独占 screen/state/api；
4. `window_host` 的 console 逻辑移入 core，窗口只发事件；
5. real window sink + render snapshot；
6. ConPTY output sink + writer thread；
7. defterm 使用 pseudo window source + same core；
8. 删除 `console_mutex_`、无界 `input_queue` 和直接跨对象引用。

## 11. 代价

- 每个输入源一个线程，线程数增加；
- 输入到 console 多一次事件唤醒，但这是“每源独立线程”的必要代价；
- console 吞吐量低于多线程并行，但状态严格串行；
- 窗口输入队列满时只暂停取输入，不阻塞窗口控制消息；
- render/ConPTY 输出分别有明确的丢弃/反压策略。
