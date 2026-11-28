# corehost IO 模型 review 与修正

本 review 针对 `0023-mode-isolated-composition.md`，结论是：

- 模式隔离方向正确；
- 但“每源固定大小队列”仍然有凭经验拍数字的问题；
- `console_kernel` 的输出抽象不够中立，会把 ConPTY 序列化逻辑带进 kernel；
- pseudo window 的 show/hide/set_parent 不应由 kernel 直接执行；
- 每个输入源一个线程后，队列不应该再承担“缓冲大量输入”的职责，而应只做
  **单槽 handoff**，真正的缓冲交给 OS 消息队列/pipe/ConDrv。

修正后的模型见本文。

## 1. review 结论

### 1.1 模式隔离

保留：

- `console_kernel` 无 HWND、无 `vt_in`/`vt_out`、无 D3D、无 `terminal_writer`；
- real/conpty/defterm 三个独立 composition；
- 只有 `conpty_app` 持有 vt 句柄；
- defterm 仍然没有 vt 句柄，也没有占位 pipe。

### 1.2 队列容量

问题：

- `pty_signal` 64 没有依据，协议最大帧只有 10 字节；
- real window 4096、pty input 4096 同样是拍脑袋；
- 每个 source 已经有独立线程和 OS 缓冲，应用层再放 4096 只会增加内存和延迟。

修正：

- 低频率控制事件：**单槽 rendezvous**；
- 键盘/文本：**单槽 handoff**；未取走时 source 停止从 OS 消息队列取输入，
  但继续处理控制消息；
- pty 输入：**单槽 batch**；未取走时停止读 pipe，由 pipe 缓冲反压；
- server：每连接一帧，队列长度等于连接数；
- render：容量 1，覆盖旧帧；
- ConPTY 输出：双缓冲 2（一个在写，一个待写），满则 kernel 等 `output_space`。

## 2. 修正后的总体结构

```text
real window source thread ─┐
pseudo window source thread ├─ 单槽 mailbox + event ─┐
ConPTY vt_in source thread ─┤                        │
ConPTY signal source thread ┤                        ▼
ConDrv server source thread ┘                ┌──────────────────┐
                                             │ console kernel   │
                                             │ 单线程独占状态   │
                                             └───────┬──────────┘
                                                     │
                         ┌───────────────────────────┴───────────────────────┐
                         ▼                                                   ▼
               real window sink                                     ConPTY terminal sink
               snapshot deque(1)                                    output deque(2)
               render thread                                       writer thread
```

### 2.1 线程

| 线程 | 数量 | 拥有 |
|---|---:|---|
| real window source | 每 HWND 1 | HWND、TSF、IME、UIA、剪贴板 |
| pseudo window source | 每 HWND 1 | 消息窗口、visibility/close |
| ConPTY vt_in source | 每句柄 1 | vt_in、UTF-8 解码 |
| ConPTY signal source | 每句柄 1 | signal pipe、PtySignal 解码 |
| ConDrv server source | 每 server 1 | server、frame |
| console kernel | 1 | screen/state/api/selection |
| render | 1 | swapchain、atlas、snapshot |
| ConPTY writer | 1 | vt_out、terminal buffer |

全部 `win32::basic_thread`；全部用 `win32::event` 唤醒；全部用
`WaitForMultipleObjects` / `MsgWaitForMultipleObjectsEx` 等待。

## 3. Source mailbox

### 3.1 单槽，不复制整队

```cpp
template <typename T>
class source_mailbox {
public:
    bool try_push(T&& value) noexcept; // size 0 -> 1，否则 false
    bool try_pop(T& out) noexcept;     // size 1 -> 0
    bool empty() const noexcept;
    HANDLE ready() const noexcept;
    HANDLE space() const noexcept;
private:
    bizwen::deque<T> slot_;            // capacity = 1
    win32::srwlock lock_;              // 只保护 push/pop
    win32::event ready_;               // manual reset
    win32::event space_;               // auto reset
};
```

规则：

- `try_push` 失败时，source **不丢弃新事件**，也不继续读取下一个输入；
- `try_pop` 成功后 `SetEvent(space_)`；
- source 等 `space_` 后再继续；
- 不使用 `std::atomic` CAS 队列；不使用 `std::mutex`；
- 不使用虚函数、`std::function` 或运行期类型擦除；source/sink/control 都是模板或具体类型。
- 锁只覆盖 `bizwen::deque` 的 push/pop，不覆盖 console 处理。

### 3.2 每类事件一个槽

不要把所有事件塞进一个单槽，否则 close/resize 会被键盘阻塞：

| mailbox | 内容 | 容量 |
|---|---|---:|
| `input_slot` | key/text batch | 1 |
| `control_slot` | resize/focus/visibility/clear | 1 |
| `close_slot` | close（不能被 resize 覆盖） | 1 |
| `mouse_move_slot` | 最新 mouse move（可覆盖） | 1 |
| `api_queue` | 每连接一个 api frame | 连接数 |
| `signal_slot` | pty signal（最大 10B） | 1 |

- close 单独走 `close_slot`，不会被 resize/输入覆盖；
- resize/visibility 可以覆盖，保留 latest；
- 鼠标 move 只保留 latest；
- 鼠标按键不覆盖，走 input slot。

## 4. 各 source 行为

### 4.1 real window source

- 一个 HWND 一个 `win32::basic_thread`；
- `MsgWaitForMultipleObjectsEx` 等待 stop、input_space、control_space、
  `QS_ALLINPUT`；
- 正常：`PeekMessage` 取输入，推进 mailbox；
- `input_slot` 满：停止取 `WM_CHAR`/`WM_KEYDOWN`，仍处理
  `WM_CLOSE`/`WM_PAINT`/`WM_SIZE`；
- 满时不能用 `QS_ALLINPUT` 等待，否则输入消息会让 wait 立即返回；
  改为等待 `space_` + `QS_PAINT | QS_POSTMESSAGE | QS_SENDMESSAGE`，
  并用带过滤的 `PeekMessage` 只取控制消息；
- 未取走的输入消息留在 Windows 消息队列，不丢键；
- 不调用 kernel，不持有 console 锁。

### 4.2 pseudo window source

- 与 real window 共用 `window_message_loop`；
- 只有 `WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP`；
- 只产生 resize/visibility/close；
- 低频控制事件单槽；
- 不接 TSF/UIA/render。

### 4.3 ConPTY vt_in source

- 一个 `vt_in` 一个线程；
- 一次读取固定 `std::array<std::byte, N>`；
- 解码成 key/text batch；
- 放入 `input_slot`；
- 槽满时不读 pipe，pipe 缓冲反压；
- 不持有 console、不持有 mutex。

`N` 是实际读缓冲大小，不是事件队列容量；建议 4KB，按 pipe read 的
实际 chunk 设置。

### 4.4 ConPTY signal source

协议：

```text
id:      2 bytes
payload: 8 bytes max
max:     10 bytes
```

```cpp
struct pty_signal_message {
    std::uint16_t id;
    std::array<std::byte, sizeof(std::uint64_t)> payload;
};
source_mailbox<pty_signal_message> signal_slot_; // capacity 1
```

- 读一个完整 signal；
- 放入唯一槽位；
- 槽满时不读下一条，pipe 反压；
- 不用 64 项队列；
- resize/clear 进 kernel，show/hide/set_parent 进 window control。

### 4.5 ConDrv server source

- `run_server` 读 frame；
- 每连接最多一个 frame；
- `api_queue` 长度等于连接数；
- queue 满时停止读 ConDrv；
- kernel 处理后写 completion，source 再读。

## 5. console kernel 的中立输出

`console_kernel` 不能直接调用 `terminal_writer`，否则 real/defterm 会被
ConPTY 污染。

### 5.1 中立输出对象

```cpp
struct console_delta {
    std::span<const screen::row_delta> rows;
    screen::cursor_state cursor;
    screen::selection_range selection;
    bool alternate_active;
    std::u16string title;

    // 原始 VT 输入只作为数据，不解释成 terminal writer 调用
    std::span<const std::byte> raw_write;
};
```

### 5.2 sink：模板，不是虚接口

```cpp
template <typename Sink>
concept output_sink = requires(Sink& sink, console_delta delta) {
    sink.publish(std::move(delta));
    sink.wait_for_space();
};

template <output_sink Sink>
class console_kernel {
public:
    explicit console_kernel(Sink& sink) noexcept : sink_{sink} {}
    // ...
private:
    Sink& sink_;
};
```

- real：`window_snapshot_sink`，把 delta 转 snapshot，容量 1；
- conpty：`terminal_sink`，把 delta 序列化为 VT 并写 `vt_out`；
- defterm：`null_sink`，Console API 客户端直接读 kernel 状态。

`console_kernel` 只依赖模板参数，不 include `libcorepty` /
`terminal_writer` / `render_state`，也没有虚函数/`std::function`/类型擦除。

### 5.3 raw write

ConPTY 的 alternate screen 需要把原始 VT 字节转发给 `vt_out`，而 real/defterm
只需要 screen 变化。

解决：

- kernel 解析 raw write，产生 `console_delta.raw_write`；
- conpty sink 可以选择转发 raw 字节；
- real/defterm sink 忽略 raw；
- raw write 不进入 kernel 的 mode 判断。

## 6. window control 不在 kernel

`show/hide/set_parent` 和 `close` 属于 window source，不属于 console kernel。

```cpp
struct window_control {
    enum class kind { show, hide, set_parent, close };
    kind type;
    bool visible;
    HWND parent;
};

template <typename Control>
concept window_control_sink = requires(Control& control, window_control value) {
    control.post(value);
};

// 具体类型：real_window_control / pseudo_window_control
// app 在编译期选择，不通过基类指针。
```

- pty signal source 解析 show/hide/set_parent；
- app 层把 control 事件投递给 `pseudo_window_source`；
- kernel 只处理 resize/clear 等 screen 状态；
- real window 的 close 由 source 直接通知 app 停止 server；
- kernel 不持有 HWND。

## 7. 模式隔离

Composition：

```text
real_window_app
  sources: real_window_source, condrv_server_source
  kernel: console_kernel
  sink: window_snapshot_sink
  control: real_window_control

conpty_app
  sources: pty_input_source, pty_signal_source,
           pseudo_window_source, condrv_server_source
  kernel: console_kernel
  sink: terminal_sink
  control: pseudo_window_control

defterm_app
  sources: pseudo_window_source, condrv_server_source
  kernel: console_kernel
  sink: null_sink
  control: pseudo_window_control
```

编译边界：

- `libcorewindow` 不 include `libcorepty`；
- `libcorepty` 不 include D3D/render；
- `defterm` 不 include `terminal_writer`；
- `console_kernel` 不 include 三种 app 的头；
- only `conpty_app` 持有 `vt_in` / `vt_out` / signal pipe；
- 没有空 `vt_*` 成员。

## 8. 队列容量表

| mailbox | 容量 | 满时 |
|---|---:|---|
| window input | 1 | 停止取输入消息，保留 OS 队列 |
| window control | 1 | resize/visibility latest；close 单独不丢 |
| pty input batch | 1 | 停止读 pipe |
| pty signal | 1（10B） | 停止读 signal pipe |
| server api | 连接数 | 停止读 ConDrv |
| render snapshot | 1 | 覆盖旧帧 |
| conpty output | 2 | kernel 等 output_space |
| terminal response | 256（协议响应上限） | 等待/记录 |

`max_events_per_source` 只是每轮处理上限，不是队列容量。

## 9. 低 CPU 与窗口消息

- 所有 source/kernel/render/writer 阻塞在 event；
- window source 独立于 kernel，`WM_CLOSE`/`WM_PAINT` 不会被 console 输出阻塞；
- input mailbox 满时只暂停输入读取，不阻塞控制消息；
- kernel 拿到时间片时 input 优先；
- render 慢只丢帧；
- ConPTY output 慢时 kernel 等 output_space，不增长队列；
- server queue 满时停止 read，客户端反压。

## 10. 迁移

1. 从 `libcorepty/session` 提取 `console_kernel`（不自带 vt）；
2. 把 `vt_input_thread` / `pty_signal_thread` 改为 source mailbox；
3. 从 `window_host` 提取 real/pseudo `window_source`；
4. 把 `pseudo_window` 的 show/hide/set_parent 改为 control port；
5. 把 `render_worker` 改为 snapshot sink；
6. 把 `consession_session` 的 defterm 逻辑改为 null sink + kernel；
7. 删除无界 `input_queue` 和所有“拍数字”的 source 队列；
8. 检查编译依赖，确保 real/defterm 没有 vt 类型。

## 11. 结论

- 每个输入源独立线程，线程数增加是硬代价；
- 应用层不再承担大缓冲，OS 消息队列/pipe/ConDrv 提供自然缓冲；
- 低频控制事件用精确单槽，不再有 64 项队列；
- kernel 不知道 conpty/real/defterm，输出只走中立 delta/sink；
- pseudo/real/conpty/defterm 共享 source/core/sink 语言，但句柄和类型严格隔离。
## 12. Quiescence contract

没有输入/输出/动画时，所有线程必须静止：

- source 线程：`WaitForMultipleObjects` / `MsgWaitForMultipleObjectsEx` 使用 `INFINITE`；
- console kernel：聚合事件 `WaitForMultipleObjects(..., INFINITE)`；
- render：snapshot/stop 事件 `WaitForMultipleObjects(..., INFINITE)`；
- ConPTY writer：output/stop 事件 `INFINITE`；
- 不允许 heartbeat、watchdog、固定周期 polling、`Sleep` 轮询。

有限等待只允许用于功能需求，且必须可取消：

1. **光标闪烁**：`cursor.blink && blink_rate != 0 && !reduce_motion` 时，等待下一个
   blink phase；等待结束后重新计算，不是固定 polling。
2. **文字 blink**：`text.blink_enable` 开启时同上。
3. **有限动画**：scrollbar 展开、smooth scroll 等只在动画进行中等待 compositor
   tick 或下一个 deadline；到达目标后立即清除 `animation_active`，下一次等待
   `INFINITE`。
4. **selection 自动滚动**：只在拖动期间 `SetTimer`；`WM_LBUTTONUP`/停止/失去
   capture 时 `KillTimer`。

配置关闭后必须完全静止：

- `cursor.blink=false` 或 `blink_rate=0`：render 不再计算 blink timeout；
- `text.blink_enable=false`：无文字 blink timeout；
- `accessibility.reduce_motion=true`：无动画等待；
- 无 selection drag：无 selection timer；
- 无 ConPTY output：writer 阻塞在 event。

实现检查：

- `wait_timeout()` 在无 blink/无动画时返回 `INFINITE`；
- `scrollbar_animation_active_` 只在有限帧数内为 true；
- `SetTimer` 只在 drag 期间存在；
- 不允许用 `MsgWaitForMultipleObjectsEx(..., QS_ALLINPUT)` 在 input slot 满时
  自旋；改为等待 `space_` + control-only message flags；
- 退出时 `stop_event` 唤醒所有 `WaitForMultipleObjects`。

## 13. 结论

新模型只有在真实输入、输出、blink 或有限动画存在时才唤醒线程；其余时间
所有线程都睡在 event 上。光标闪烁是唯一可配置的周期功能，关闭后不保留
任何周期唤醒。
## 13. 需求对照

| 需求 | 模型保证 |
|---|---|
| 每个输入源独立线程 | real/pseudo window、pty input、pty signal、server 各自 `win32::basic_thread` |
| 不用无界队列 | 单槽 mailbox；OS 消息队列/pipe/ConDrv 作为真实缓冲 |
| 不使用不稳定原子争抢 | `bizwen::deque` + 短锁 + `win32::event`；原子只用于 stop/计数 |
| 控制台/UI 输入同步 | source 单槽 push + event，kernel 优先 drain input |
| 窗口消息及时 | window source 独立消息循环；slot 满只暂停输入，控制消息继续 |
| CPU 饥饿仍响应 | 所有线程 event 阻塞；kernel 输入优先；无 polling |
| 允许丢 GUI 中间帧 | snapshot 队列容量 1，覆盖旧帧 |
| 不丢键盘 | input slot 满时停止取输入，消息留在 OS 队列 |
| 无输入时静止 | 所有线程默认 `INFINITE` 等待 |
| 光标闪烁可关闭 | 仅 blink 开启时有限 timeout；关闭后 `INFINITE` |
| 动画结束后取消 | `animation_active` 清除后恢复 `INFINITE` |
| conpty 隔离 | 只有 `conpty_app` 持有 vt 句柄/pty source |
| defterm 隔离 | pseudo window + server + null sink，无 vt 类型 |
| real 隔离 | real window + server + snapshot sink，无 vt 类型 |
| 无占位句柄 | 三个 composition 的成员按模式裁剪，不存在空 vt 字段 |
| 输出不污染 kernel | kernel 只产生中立 console_delta；VT 序列化在 terminal sink |
| pseudo/real 一致 | 共用 window message loop/source_event/control |
| 服务端取消 | close 事件由 app 停止 server source，kernel 不持有 HANDLE |
| 无 64 项拍数字 | pty signal 精确 10B 单槽；输入单槽；server 每连接 1 帧 |

## 14. 结论

修正后的模型满足约束：

- 每个输入源独立 `win32::basic_thread`；
- 线程之间只用 `win32::event` + `WaitForMultipleObjects`；
- 队列全部是单槽或由连接数/协议长度决定；
- 输入槽满时用 OS 队列/pipe/ConDrv 反压，不在应用层堆积；
- kernel 模式无关，real/conpty/defterm 在 composition 层隔离；
- 空闲时所有线程 `INFINITE` 等待，只有 blink/有限动画允许功能性的有限 timeout；
- 输出 sink/control sink 让 ConPTY 序列化、pseudo window 控制不进入 kernel。

设计文档：`0024-io-model-review-refined.md`。