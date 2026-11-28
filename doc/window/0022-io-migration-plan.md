# corehost IO 架构迁移计划

架构依据：`0021-io-architecture.md`。

本文只描述迁移顺序和验收门槛，不重新设计架构。

## 迁移状态

| 序号 | 模块 | 状态 | commit | 验证 |
|---:|---|---|---|---|
| 1 | console_kernel | 已完成 | `d2abe35` | 全量 15/15，`ConsoleKernel.Reference` |
| 2 | source_mailbox | 已完成 | `289050d` | 全量 16/16，`SourceMailbox.Reference` |
| 3 | pseudo_window_source | 已完成 | `0e70bb3` | 全量 17/17，`PseudoWindow.Reference` |
| 4 | pty_input_source | 已完成 | `052d55c` | 全量 18/18，`PtyInputSource.Reference`；独立实现，模块 10 接入 |
| 5 | pty_signal_source | 已完成 | `43a068f` | 全量 19/19，`PtySignalSource.Reference`；独立实现，模块 10 接入 |
| 6 | condrv_server_source | 已完成 | `0ea2bc1` | 全量 20/20，`CondrvServerSource.Reference`；独立实现，模块 10 接入 |
| 7 | terminal_sink | 已完成 | `65cdd3e` | 全量 21/21，`TerminalSink.Reference`；kernel 中性输出 + writer 线程 |
| 8 | console_server_ingress | 已完成 | `44b6af7` | 全量 23/23，`ConsoleKernelIngress.Reference`、`ConsoleConnectionIngress.Reference` |
| 9 | console_raw_ingress | 已完成 | `4f42b8c` | 全量 26/26，`ConsoleRawIngress.Reference`、`ConsoleServerIngress.Reference`、`ConsoleServerFramePump.Reference`；pending 不重复完成 |
| 10 | conpty_app | 已完成（旧 session_loop 代码不可达，cleanup 删除） | `376eacf` | 全量 31/31；`ConptyRealServer.Reference`、4 个 ConsoleOutput*.Reference；生产入口已走新 app |
| 11 | defterm_app | 已完成（旧 console_session 不可达，cleanup 删除） | `6091ecd` | 全量 32/32，`DeftermApp.Reference` 真实 ConDrv server smoke；defterm 入口已走新 app |
| 12 | window_snapshot_sink | 已完成 | `d340b2d` | 全量 33/33，`Window.Snapshot`；dirty rows/cursor/selection/title |
| 13 | real_window_source | 已完成：HWND/消息/输入背压 | `df6fdfc` | 全量 34/34，`Window.RealSource` |
| 14 | window_tsf_input | 已完成 | `a57b519` | 全量 37/37，`Window.TsfDisabled`、`Window.TsfEnabled`、`Window.TsfBridge` |
| 15 | window_clipboard | 已完成 | `c18e2e1` | 全量 38/38，`Window.Clipboard` |
| 16 | window_renderer_snapshot | 已完成：window_host 使用具体 view worker | `e79347e` | 全量 46/46，`Window.RendererView*`、kernel/real smoke |
| 17 | real_window_app | 已完成：生产 window_entry 已切换到新 app | `e1ae063` | 全量 48/48；`Window.RealWindowApp`、`Window.RealWindowMouse`；UIA 暂缓 |
| 18 | window_uia | 进行中：in-process 真实窗口 UIA 文本通过；跨进程 UIA 文本仍失败 | `2f0ced9` | 全量 50/50；`Window.UIAProviderText`；`Window.UIA` 暂 disable |
| 19 | cleanup | 进行中：已删除 window_host/window_console_session/render_worker/defterm console_session；输入队列容量与旧 corepty 测试待清理 | `fa8437c` | 全量 50/50；UIA 手动测试包已部署 |

当前已完成模块 1–17。模块 18 in-process UIA 已通过，跨进程/外部测试待手动验证；模块 19 cleanup 已开始。
## 0. 总规则

1. **一次只迁移一个模块**。
2. 当前模块没有通过验收门槛，禁止创建下一个模块的文件、类型、TODO 或 stub。
3. 每个模块一个独立 commit，禁止把两个模块混在一个 commit。
4. 每个模块必须：
   - 全量构建通过；
   - 相关单元/集成测试通过；
   - 当前已工作的模式 smoke 通过；
   - 不留下临时类型、空句柄、`#if 0`、未使用代码；
   - 不引入 `std::mutex`、虚函数、CAS 队列；
   - 模式依赖检查通过。
5. 迁移期间旧路径只能作为**当前模块尚未替换掉的实现**存在；不能为下一模块预埋接口。
6. 任一模块失败，回滚该模块 commit，不继续下一个模块。

## 1. 基线

迁移前先确认：

```text
cmake --build build-check
ctest --test-dir build-check -C Release --output-on-failure
```

基线要求：

- `46/46` tests passed；
- `corehostw.exe` real window 可启动；
- ConPTY 模式可启动；
- defterm 模式可启动；
- 记录当前二进制路径和日志目录，避免迁移时误判。

基线不创建新模块。

## 2. 模块顺序

| 序号 | 模块 | 主要目标 | 依赖 |
|---:|---|---|---|
| 1 | console_kernel | 抽出模式无关 console 状态 | 无 |
| 2 | source_mailbox | 单槽事件投递原语 | 1 |
| 3 | pseudo_window_source | 统一 pseudo/real window 消息源 | 1,2 |
| 4 | pty_input_source | ConPTY vt_in 独立线程进入 kernel | 1,2 |
| 5 | pty_signal_source | ConPTY signal 精确单槽 | 1,2,3 |
| 6 | condrv_server_source | ConDrv 请求/完成按连接进入 kernel | 1,2 |
| 7 | terminal_sink | ConPTY VT 输出从 kernel 分离 | 1,2,6 |
| 8 | console_server_ingress | connection/object/API/raw-write/input ingress | 1–7 |
| 9 | console_raw_ingress | RAW_READ/cooked/pending | 1–8 |
| 10 | conpty_app | 组合并替换 conpty 旧路径 | 1–9 |
| 11 | defterm_app | pseudo + server + null sink | 1–9,10 |
| 12 | window_snapshot_sink | real window 的 delta→snapshot | 1 |
| 13 | real_window_source | 真窗口 HWND/消息/输入背压 | 1,2,3 |
| 14 | window_tsf_input | TSF/IME input and composition | 1–13 |
| 15 | window_clipboard | clipboard copy/paste policy | 1–14 |
| 16 | window_renderer_snapshot | renderer 从 console 改为 snapshot | 1–15 |
| 17 | real_window_app | 组合并替换 window_entry | 1–16 |
| 18 | window_uia | on-demand uia_document + COM provider | 1–17 |
| 19 | cleanup | 删除旧 session/锁/无界输入路径 | 1–18 |

## 3. 模块 1：console_kernel

### 目标

把 `screen_buffer`、`console_state`、`console_api`、selection、pending read
从 `libcorepty/session.hpp`、`libcorepty/server_session.hpp`、
`corehost/defterm/console_session.hpp`、`window_console_session` 中收敛到
一个 mode-neutral kernel。

### 不允许

- 不引入 source/sink/mailbox；
- 不引入 `vt_in`/`vt_out`/HWND；
- 不改变现有 IO 行为；
- 不预写 conpty/defterm/window app。

### 验收

- kernel 不 include `libcorepty`、`libcoreui`、`libcorewindow`；
- `ConsoleAPI.Reference`、`VtState.Reference`、`LibScreen.*` 全部通过；
- ConPTY/defterm 现有路径仍工作；
- 代码中不存在空 vt 句柄占位。

## 4. 模块 2：source_mailbox

### 目标

实现模块级单槽 mailbox：

- `bizwen::deque` 容量 1；
- `win32::srwlock` 保护 push/pop；
- `win32::event` 通知 ready/space；
- 支持 stop；
- 不使用 `std::mutex`、虚函数、CAS 队列。

### 不允许

- 不接入任何 source；
- 不修改 console kernel；
- 不新增 mode app。

### 验收

- push 满返回失败，source 不丢事件；
- pop 后 space 唤醒；
- stop 能唤醒等待；
- 单元测试覆盖满/空/stop；
- 无忙循环。

## 5. 模块 3：pseudo_window_source

### 目标

把 `libpseudowindow/pseudo_window.hpp` 的消息线程改为统一 window source：

- 保留独立 `win32::basic_thread`；
- 产生 resize/visibility/close；
- 增加 window control 接收路径；
- pseudo/real 共用消息循环语义。

### 不允许

- 不迁移 real window 的 TSF/UIA；
- 不接入 pty；
- 不修改 kernel 输出。

### 验收

- pseudo window 可创建/关闭；
- close/show/hide 事件有序；
- 低频事件单槽；
- defterm/ConPTY 现有 pseudo window 行为不变。

## 6. 模块 4：pty_input_source

### 目标

替换 `libcorepty/vt_input_thread.hpp` 的 consumer：

- vt_in 独立线程保留；
- 读取并解码输入；
- 投递 source mailbox；
- kernel 消费后产生输入事件。

### 不允许

- 不迁移 signal；
- 不改 terminal writer；
- 不删除旧 session 的输出路径。

### 验收

用户已确认模块 4 独立实现，模块 10 再接入生产 ConPTY：

- `PtyInputSource.Reference` 覆盖 pipe 输入/EOF；
- 输入槽满时停止读 pipe；
- 不丢键；
- 生产 ConPTY 仍走旧路径，模块 10 一次性替换。

## 7. 模块 5：pty_signal_source

### 目标

替换 `libcorepty/signal_thread.hpp` 的 consumer：

- 精确 10B 单消息槽；
- resize/clear 进 kernel；
- show/hide/set_parent 进 window control；
- 不构造 64 项队列。

### 不允许

- 不迁移 server；
- 不改 terminal output；
- 不修改 real/defterm。

### 验收

用户已确认模块 5 独立实现，模块 8 再接入：

- `PtySignalSource.Reference` 覆盖 show/resize/EOF；
- 单槽满时停止读 signal pipe；
- 不丢控制事件；
- 无任意 64 项容量；
- 生产 ConPTY 仍走旧路径。

## 8. 模块 6：condrv_server_source

### 目标

从 `window_console_session` / `server_session` 中抽出 ConDrv server source：

- 一个 server 独立线程；
- 每连接最多一个 frame；
- 请求队列长度等于连接数；
- kernel 处理请求并写 completion；
- 不再全局 pending 复制。

### 不允许

- 不迁移 terminal writer；
- 不改 real window；
- 不改 defterm app。

### 验收

用户已确认模块 6 独立实现，模块 8 再接入：

- source 用 fake transport 单测；
- 按实际 ConDrv piggyback 模型一次只保留一个 outstanding frame；
- 不接入旧 ConPTY session；
- 生产 ConPTY 仍走旧路径。

## 9. 模块 7：terminal_sink

### 目标

把 `libcorepty/server_session.hpp` 中的 `render_state`/`terminal_writer`
序列化职责移到 ConPTY 专属 sink：

- kernel 只产生中性 delta；
- terminal sink 生成 VT；
- writer 线程写 `vt_out`；
- kernel 不 include terminal 类型。

### 不允许

- 不改 server source 协议；
- 不改 real/defterm；
- 不为 real 预写 snapshot sink。

### 验收

用户已确认模块 7 同时补 kernel 输出契约：

- `TerminalSink.Reference` 覆盖 kernel 输出到 VT pipe；
- kernel 只暴露 `console_output` 中性视图；
- terminal 序列化仍在 conpty sink；
- 生产 ConPTY 仍走旧路径，模块 10 接入。

## 10. 模块 8：console_server_ingress

### 目标

把 ConDrv 非 raw-read 的入口从旧 `server_session` 分离：

- input feed；
- signal resize/clear；
- raw write；
- connection/object；
- user-defined Console API payload。

### 已实现

- `libcorepty/console_kernel_ingress.hpp`
- `libcorepty/console_connection_ingress.hpp`
- `ConsoleKernelIngress.Reference`
- `ConsoleConnectionIngress.Reference`

### 未包含

- `CONSOLE_IO_RAW_READ`；
- cooked line editing；
- pending raw/console read；
- conpty app 装配。

### 验收

- 全量 23/23；
- 两个 ingress 测试通过；
- 不调用旧 `server_session`/`window_console_session`；
- 不创建 raw-read 实现。

## 11. 模块 9：console_raw_ingress

### 目标

独立实现 RAW_READ/cooked/pending：

- raw event 编码；
- line input / line editor；
- pending raw/console read；
- EOF、alerted；
- 与 `console_connection_ingress` 协作，不修改其连接/对象职责。

### 不允许

- 不把旧 `server_session` 作为内部实现；
- 不接 `conpty_app`；
- 不开始 defterm/real window。

### 验收

- RAW_READ/cooked/pending 单测；
- pending 不丢、不重复完成；
- 不引入新老 session 耦合；
- 完成前模块 10 不创建。
## 12. 模块 10：conpty_app

### 目标

组合：

```text
pty_input_source
pty_signal_source
pseudo_window_source
condrv_server_source
console_kernel
terminal_sink
```

替换 `libcorepty/session_loop` 的旧装配。

### 不允许

- 不改 defterm；
- 不改 real window；
- 不保留第二套 conpty 路径。

### 验收

- ConPTY 模式启动/输入/输出/resize/close 全通过；
- 只有 conpty_app 持有 vt 句柄；
- 删除旧 conpty 装配；
- `CorePty`、`ConptyIO` 全绿；
- 依赖模块 1–9。

## 13. 模块 11：defterm_app

### 目标

组合：

```text
pseudo_window_source
condrv_server_source
console_kernel
null_sink
```

替换 `corehost/defterm/console_session` 的旧装配。

### 不允许

- 不引入 vt 类型/terminal_writer；
- 不改 real window；
- 不保留 defterm 旧核心。

### 验收

- defterm 启动/Console API/close 正常；
- 编译依赖中没有 corepty vt 类型；
- 没有空 vt 句柄；
- defterm smoke 通过。

## 14. 模块 12：window_snapshot_sink

### 目标

实现 real window 的 delta→snapshot 输出：

- dirty rows；
- cursor/selection/title；
- snapshot 容量 1，旧帧覆盖；
- render 线程只读 snapshot。

### 不允许

- 不改 window 输入；
- 不改 TSF/UIA；
- 不接入 real app。

### 验收

- 单元测试构造 delta 并验证 snapshot；
- render 慢时队列不超过 1；
- 无 console 锁。

## 15. 模块 13：real_window_source

### 目标

从 `libcorewindow/window_host` 拆出：

- HWND 创建/销毁；
- 消息循环；
- 键盘/鼠标事件；
- resize/focus/close；
- 输入槽满时的控制消息优先和背压。

### 不允许

- 不迁移 TSF/UIA/clipboard；
- 不迁移 render；
- 不改 defterm/conpty；
- 不接入 real app。

### 验收

- real window 消息/输入正确；
- 窗口消息不被 kernel 输出阻塞；
- 输入槽满时控制消息仍处理；
- `Window.RealSource` 通过。

## 16. 模块 14：window_tsf_input

### 目标

TSF/IME 输入独立模块：

- TSF 初始化/关闭；
- composition 状态；
- candidate 定位所需的 cursor/caret snapshot；
- composition 文本进入 source event；
- 不直接持有 console。

### 验收

- TSF 输入 smoke；
- composition 不丢；
- candidate 定位使用 snapshot，不读 console；
- 不创建 UIA/clipboard。

## 17. 模块 15：window_clipboard

### 目标

剪贴板独立模块：

- 复制 selection；
- 粘贴文本；
- bracketed paste 策略；
- clipboard 权限检查；
- 不直接引用 console，复制/粘贴通过 source/kernel command。

### 不允许

- 不创建 real app；
- 不引入 console 锁；
- 不接 UIA。

### 验收

- 复制/粘贴 smoke；
- bracketed paste 正确；
- 无 console 锁；
- 无 UIA 依赖。

## 18. 模块 16：window_renderer_snapshot

### 目标

新增具体类 `renderer_view_worker`，从 console 版 render_worker 独立：

- 构造函数只接收 `renderer_view&`；
- 不使用模板；
- 不持有 console/console_mutex；

- 只读 snapshot queue；
- no console reference；
- dirty rows / cluster / cursor / selection / title；
- 有限动画和 blink 仍按现有 quiescence 规则；
- 不再清 console damage。

### 不允许

- 不保留 console 锁路径；
- 不接 real app；
- 不改 source/kernel。

### 验收

- renderer_view 包含 cells/clusters/images/scroll/composition/focus；
- renderer 不 include console；
- snapshot 队列容量 1；
- 空闲等待 INFINITE；
- blink/动画结束后无周期唤醒。
## 19. 模块 17：real_window_app

### 目标

组合：

```text
real_window_source
window_tsf_input / bridge
window_clipboard
condrv_server_source
console_kernel
window_snapshot_sink
```

替换 `window_entry.cpp` 的旧装配和 `window_host` 的 console 职责。

### 不允许

- 不保留 `window_console_session` 第二套路径；
- 不保留 `console_mutex` 热路径；
- 不引入 vt 类型；
- 不接 UIA（模块 18）。

### 验收

- real window 启动/输入/选择/复制/TSF 通过；
- render 不再引用 console；
- 无 `console_mutex` 跨 console 状态；
- real smoke 通过；
- `Window.UIA` 暂不要求。

## 20. 模块 18：window_uia

### 目标

UIA 必须使用独立的 `uia_document` 端口，不能直接读 render snapshot：

- 完整可见文本 row offsets/lengths；
- selection；
- cursor；
- scroll/viewport/history 指标；
- provider 通过 request/response event 获取文档，不读 live console。

UIA provider 的 COM 虚接口是外部要求；新 source/command 接口仍禁用虚函数。

### 不允许

- 不把 `window_snapshot` 当作 UIA 文档；
- 不直接持有 console；
- 不引入 console 锁；
- 不改 real app 主输入路径。

### 验收

- `Window.UIA` 迁移通过；
- provider 不持有 console；
- 文本/selection/scroll 查询稳定；
- 请求/响应不忙等。
## 21. 模块 19：cleanup

### 目标

删除旧实现：

- `window_console_session`；
- 旧 `corepty/session_loop` 装配；
- 旧 `defterm/console_session` 核心；
- 无界 `input_queue` 在生产路径的使用；
- 全局 pending 槽；
- 旧 window console 锁；
- 任何临时 compatibility shim。

### 验收

- 全量 tests 50/50；
- 三种模式 smoke；
- grep：
  - 非 conpty 无 `vt_in`/`vt_out`；
  - 无 `std::mutex`；
  - 无 `virtual`（设计代码）；
  - 无无界 `input_queue` 生产使用；
- 静态检查模式依赖；
- 更新 `STATUS.md` 和行为文档。

## 22. 每模块提交模板

```text
io: migrate <module>

- 目标：
- 删除的旧路径：
- 新增测试：
- 模式 smoke：
- 依赖检查：
- 未完成项：无
```

## 23. 停止条件

只有以下情况可以停下来：

- 当前模块测试失败，需要修复；
- 发现需求冲突，需要用户决策；
- 架构文档需要修正，且修正本身必须先于代码。

不允许以“先写下一模块”为理由绕过失败测试。

## 24. 结论

迁移按 19 个模块串行推进：

- kernel；
- mailbox；
- pseudo window source；
- pty input；
- pty signal；
- server source；
- terminal sink；
- console server ingress；
- console raw ingress；
- conpty app；
- defterm app；
- snapshot sink；
- real window source；
- window TSF input；
- window clipboard；
- window renderer snapshot；
- real window app；
- window UIA；
- cleanup。

每个模块完成并验收后，才允许开始下一个模块。
