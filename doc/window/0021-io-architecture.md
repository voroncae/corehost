# corehost IO 架构

本设计只使用实际存在的类型/机制；新模块不列私有成员，避免臆测。实现时成员由
各模块按职责封装。

## 1. 需求

- 每个输入来源（窗口或输入句柄）独占一个线程；
- real window、pseudo window、ConPTY、defterm 使用同一套 source/core/sink 模型；
- 三种模式不能互相污染；
- 非 ConPTY 模式不存在 `vt_in` / `vt_out`，连占位字段都不允许；
- 使用 `bizwen::deque`、`win32::basic_thread`、`win32::event`、
  `WaitForMultipleObjects` / `MsgWaitForMultipleObjectsEx`；
- 使用 `win32::srwlock`，禁止 `std::mutex`；
- 禁止虚函数、`std::function`、运行期类型擦除；
- 原子只用于 stop/计数，不依赖无锁 CAS 争抢；
- 无输入时所有线程静止；
- 只有光标闪烁和有限动画允许有限等待，且可关闭；
- 允许丢 GUI 中间帧，不丢键盘输入；
- CPU 被其他任务占满时窗口消息仍要及时。

## 2. 当前代码的事实

现有实现的主要问题：

- `corehost/window/window_entry.cpp` 同时创建 server、console、mutex、
  session、client process、UI，对象通过引用互相持有。
- `corehost/window/window_console_session.hpp` 的 session 直接持有
  `coreio::io_state`、`console_api`、pending 消息和 console 引用。
- `corehost/window/window_console_session.cpp` 的 handler 在 console 大锁内
  执行 VT/API/complete。
- `libcorewindow/window_host.hpp` 直接 push 输入到 `console`，并与 render
  共享 `console_mutex`。
- `libcoreui/render_worker.hpp` 持有 `console&`，每帧采样 console。
- `libconsole/input.hpp` 的 `input_queue` 使用 `bizwen::deque`，没有容量上限。
- `libcorepty/server_session.hpp` 同时包含 console API、VT parser、
  `terminal_writer`、`render_state`，把 ConPTY 序列化和 console 状态绑在一起。
- `libcorepty/vt_input_thread.hpp`、`libcorepty/signal_thread.hpp` 已经是独立
  线程模型，可以保留线程，只替换 consumer。
- `libpseudowindow/pseudo_window.hpp` 已经有独立线程，并发布 close/visibility。
- `corehost/defterm/console_session.hpp` 已经明确没有 vt_in/vt_out/signal，
  这是模式隔离的正确参照。

## 3. 模块与职责

新对象只写职责，不列私有成员。

### 3.1 console_kernel

职责：

- 独占 screen/state/console API/selection/pending read；
- 消费各 source 传来的一批输入/控制/API 请求；
- 解析 VT；
- 维护对象表和 process registry；
- 产生中性输出 delta；
- 不包含 HWND、TSF、D3D、terminal_writer、vt handle。

线程：1 个 `win32::basic_thread`。

### 3.1.1 kernel ingress

console_kernel 还必须提供 conpty_app 所需的入口，而不是让 app 直接碰 screen/state：

- 接收 pty_input_source 的已解码输入；
- 接收 raw write 并驱动 VT parser/applier；
- 接收 pty signal 的 resize/clear；
- 接收 server source 的 API 请求、完成 pending read；
- 产生 console_output。

这些入口属于 kernel，不属于 source/sink，也不依赖 HWND、terminal_writer、D3D。

### 3.2 source

每个 source 独占线程，拥有自己的 OS 句柄/HWND，只负责把该来源的事件转成
source 事件并投递给 kernel。

| source | 线程职责 |
|---|---|
| real_window_source | HWND 消息循环、键盘/鼠标/IME/TSF/UIA/剪贴板输入 |
| pseudo_window_source | 消息窗口、resize/visibility/close |
| pty_input_source | 读 `vt_in`、解码输入 |
| pty_signal_source | 读 PtySignal pipe、解析 resize/clear/show/hide/set_parent |
| condrv_server_source | ConDrv frame 读取、API 请求、completion |

source 不直接改 console 状态。

### 3.3 sink

| sink | 职责 |
|---|---|
| window_snapshot_sink | 把 kernel 的中性 delta 转成 render snapshot |
| terminal_sink | 把中性 delta 序列化为 VT 并写 `vt_out` |
| null_sink | defterm 无终端输出 |

real/pseudo/conpty/defterm 的差异只在 source 集合、sink、control。

### 3.4 window_control_port

职责：

- 接收 show/hide/set_parent/close；
- 转发给对应的 window source；
- 不经过 console kernel；
- real/app 关闭时负责通知 server source 停止。

### 3.5 session_driver

职责：

- 编译期组合 source、console_kernel、sink、control；
- 管理启动/停止顺序；
- 不拥有模式句柄，不写 `if (mode == ...)`；
- 通过模板参数选择具体类型，不使用虚函数。

## 4. source 线程

### 4.1 real_window_source

- 一个可见 HWND 一个线程；
- 拥有 TSF/IME/UIA/剪贴板；
- `MsgWaitForMultipleObjectsEx` 等待 stop、mailbox space、窗口消息；
- 不调用 kernel，不持 console 锁；
- 输入 mailbox 满时停止取新的输入消息，但仍处理
  `WM_CLOSE`/`WM_PAINT`/`WM_SIZE`；
- 满时不能使用 `QS_ALLINPUT` 等待，否则未取走的输入会让 wait 立即返回；
  改为等待 `space` + `QS_PAINT | QS_POSTMESSAGE | QS_SENDMESSAGE`，
  用带过滤的 `PeekMessage` 只取控制消息；
- 未取走的键盘消息留在 Windows 消息队列，不丢键。

### 4.2 pseudo_window_source

- 与 real_window_source 共用窗口消息循环/事件语义；
- 只有不可见窗口样式；
- 只产生 resize/visibility/close；
- 不接 TSF/UIA/render；
- 低频控制事件单槽。

### 4.3 pty_input_source

- 一个 `vt_in` 一个线程；
- 读取现有 `vt_input_thread` 的 pipe 输入；
- 解码为输入事件；
- 放入单槽；
- 槽满时停止读 pipe，pipe 侧反压；
- 不持有 console。

### 4.4 pty_signal_source

协议来自 `libcorepty/signal.hpp`：

- `show_hide_window` payload = 2 bytes；
- `clear_buffer` payload = 2 bytes；
- `set_parent` payload = 8 bytes；
- `resize_window` payload = 4 bytes；
- 加 id 2 bytes，最大 10 bytes。

因此使用**精确的单消息槽**：

- 读一个完整 signal；
- 槽满时不读下一条；
- 不构造 64 项队列；
- resize/clear 交给 kernel；
- show/hide/set_parent 交给 window_control_port。

### 4.5 condrv_server_source

- 一个 server 一个线程；
- 读取 ConDrv frame；
- 每连接最多一个未完成 frame；
- 请求队列长度等于连接数；
- 队列满时停止读 ConDrv；
- kernel 处理后写 completion，source 再读；
- 不复制 pending 消息到全局槽。

## 5. kernel 事件与 mailbox

### 5.1 mailbox

每个 source 的跨线程投递使用 `bizwen::deque` 的单槽，容量由事件类型决定：

| mailbox | 容量 | 满时 |
|---|---:|---|
| real window input | 1 | 停止取输入消息，OS 队列保留 |
| real window control | 1 | resize/visibility/clear latest |
| close | 1 | 单独，不被 resize 覆盖 |
| pseudo window control | 1 | resize/visibility/close |
| pty input batch | 1 | 停止读 pipe |
| pty signal | 1（精确 10B） | 停止读 signal pipe |
| server requests | 连接数，每连接 1 | 停止读 ConDrv |

所有 mailbox 的 `push/pop` 只用 `win32::srwlock` 保护，锁内不做 console 处理。
`win32::event` 用于通知，不使用 CAS 自旋。

### 5.2 kernel 等待

kernel 等待少量聚合事件：

- stop；
- input ready；
- control ready；
- API ready。

`WaitForMultipleObjects` 使用 `INFINITE`。每个 source 的 ready event 在队列空后
reset；source push 与 reset 在同一 `win32::srwlock` 下协调，避免丢唤醒。

### 5.3 处理优先级

kernel 每轮：

1. 输入；
2. resize/visibility/close；
3. Console API；
4. 输出。

每类每轮有处理上限，保证 window/输入不会被大量 API 请求饿死。

## 6. 输出

### 6.1 中性 delta

kernel 只产生中性输出：

- dirty rows；
- cursor/selection；
- title/focus；
- alternate 状态；
- raw write 字节。

raw write 只作为数据，不决定 sink 类型。

### 6.2 sink 模板

`console_kernel` 以 sink 为模板参数，不使用虚函数。

- window_snapshot_sink：delta 转 snapshot，容量 1，旧帧覆盖；
- terminal_sink：delta 序列化为 VT，交给现有 `terminal_writer` 的线程；
- null_sink：defterm 无输出。

terminal 序列化、`render_state`、`terminal_writer` 只在 ConPTY 模块出现。
kernel 不 include 它们。

### 6.3 输出队列

- window snapshot：容量 1，render 慢就丢中间帧；
- terminal output：一个正在写、一个待写，满时 kernel 等待；
- defterm：无输出队列。

## 7. 模式组合

### real window

- sources：real_window_source、condrv_server_source；
- kernel、window_snapshot_sink、real window control；
- 无 pty 类型、无 vt 句柄、无 terminal writer。

### ConPTY

- sources：pty_input_source、pty_signal_source、pseudo_window_source、
  condrv_server_source；
- kernel、terminal_sink、pseudo window control；
- 只有此模式持有 vt_in/vt_out/signal pipe。

### defterm

- sources：pseudo_window_source、condrv_server_source；
- kernel、null_sink、pseudo window control；
- 无 vt 类型、无 terminal writer、无占位句柄。

## 8. 模式隔离

编译边界：

- console_kernel 不 include window/D3D/pty；
- real window app 不 include corepty；
- defterm 不 include terminal_writer/vt；
- conpty app 是唯一持有 vt 句柄的类型；
- 没有 `if (mode == ...)` 进入 kernel；
- 没有空的 `vt_in`/`vt_out` 成员。

运行边界：

- real/defterm 的 source 列表没有 pty source；
- defterm 的 sink 是 null；
- 关闭时不等待不存在的 pipe。

## 9. 静止契约

没有输入/输出/动画时：

- source：`WaitForMultipleObjects` / `MsgWaitForMultipleObjectsEx` 使用
  `INFINITE`；
- kernel：聚合事件 `INFINITE`；
- render：snapshot/stop `INFINITE`；
- terminal writer：output/stop `INFINITE`。

有限等待只允许：

1. 光标闪烁：`cursor.blink && blink_rate != 0 && !reduce_motion`；
2. 文字 blink：`text.blink_enable`；
3. 有限动画：scrollbar 展开、smooth scroll，到达目标后立即取消；
4. selection 自动滚动：只在拖拽期间 `SetTimer`，`WM_LBUTTONUP`/停止时
   `KillTimer`。

关闭 `cursor.blink` / `blink_rate=0` / `text.blink_enable=false` /
`reduce_motion=true` 后，必须没有周期唤醒。

`render_worker::wait_timeout()` 在没有 blink/动画时返回 `INFINITE`；实现必须
保持这一点。动画结束后清除 animation 状态，不留下周期性 timeout。

## 10. 窗口消息与输入

- real window source 与 kernel 分离，kernel 大输出不阻塞窗口消息；
- input mailbox 满时只暂停输入读取，控制消息继续；
- 输入消息留在 OS 队列，不进入应用无界队列；
- kernel 拿到时间片先处理输入；
- TSF/UIA/剪贴板都在 window source 线程；
- kernel 通过 ui snapshot 提供 cursor/caret/selection；
- copy selection 由 source 发请求，kernel 返回文本，source 在 UI 线程写剪贴板。

## 11. 不使用虚函数

- source 是具体类型，由 `session_driver` 模板组合；
- sink/control 是模板参数或具体类型；
- console_kernel 以 sink 为模板参数；
- 不使用基类指针、`std::function`、类型擦除；
- 不使用 `std::mutex`，统一 `win32::srwlock`；
- atomics 只用于 stop/计数。

## 12. 迁移顺序

1. 从 `corepty/server_session` 和 `window_console_session` 提取 console_kernel；
2. 把 `vt_input_thread`/`pty_signal_thread` 的 consumer 改为单槽 source；
3. 从 `window_host` 提取 real/pseudo window source；
4. 把 pseudo window 的 show/hide/set_parent 改为 control port；
5. render_worker 改 snapshot consumer；
6. defterm 用 pseudo window source + null sink；
7. 删除 `input_queue` 无界路径和全局 pending；
8. 编译检查模式依赖和 vt 句柄隔离。

## 13. 验收

- 每个 source 有独立线程和 stop event；
- 无输入时所有线程 `INFINITE`；
- 输入槽满时窗口控制消息仍可处理，不自旋；
- render 暂停时 snapshot 队列不超过 1；
- server 队列不超过连接数；
- pty signal 不出现任意 64 项容量；
- real/defterm 不含 vt 类型；
- 关闭时所有等待被 stop event 唤醒；
- 不出现 `std::mutex`、虚函数、CAS 队列、周期 polling；
- 光标 blink 关闭后无周期唤醒。
## 6.1 UIA document port

`window_snapshot` 是渲染用的 dirty-row 数据，不是 UIA 文档：它没有完整可见文本、
row offsets、history/viewport 指标。

UIA 使用独立的 `uia_document` 请求/响应：

- provider 发请求事件；
- kernel 构造完整可见文本、selection、cursor、scroll/viewport/history；
- response event 唤醒 provider；
- provider 不持有 console，不读 render snapshot；
- UIA 是低频路径，不做周期快照。
## 6.2 renderer_view contract

`window_snapshot` 只适合窗口刷新，不足以支撑 render_worker。renderer 使用完整的
`renderer_view`：

- 全屏 cells + cluster 文本；
- image fragments / pixels / generation；
- cursor、selection、title；
- composition、focus；
- scroll pixels、history size、cell metrics；
- snapshot 容量 1，旧帧覆盖；
- 新增具体类 renderer_view_worker，直接消费 renderer_view，不使用模板；
- 旧 render_worker 保留到 real_window_app 切换；
- 不调用 clear_damage；
- 空闲等待 INFINITE；只有 blink/有限动画允许 timeout。
### renderer_view 实施前置

renderer_view consumer 不是简单替换类型。render_worker 仍包含：

- resize 时调用 console.resize；
- scroll 时调用 console.scroll_by_pixels；
- 调用 copy_updates/copy_scrolled_rows；
- 读取 state/cursor/selection/composition/focus。

这些 scroll/resize 副作用必须先移到独立的 UI scroll model；否则
renderer_view 只能复制 console API，等于把旧语义重新引入。
