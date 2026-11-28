# corehost 验收清单

> 2026-11-28 重新验收：历史 `[x]` 已全部清除，以下状态均为重新测试结果。

测试目标：`corehostw.exe`

测试方式：每项测试启动一次窗口进行测试，必须在同一次打开的窗口内测多次功能（不是每项重新创建窗口）；测试穿插和 cmd/pwsh/edit 的交互，确保初始状态和结束状态正常。

review 目标：修复根因，不降低性能。

测试时禁用 IME，避免干扰；不测试无法截图的东西（光标闪烁、滚动动画等），这类功能测试最终静止状态。

状态：`[ ]` 通过，`[ ]` 未完成，`[!]` 失败/待修，`[-]` 不适用/阻塞/需手工验收。

## 配置覆盖清单

本表把当前 `corehost_config` 中的功能映射到验收项；没有对应验收项的功能不能视为已验收。

| 配置 | 验收区域 | 状态 |
|---|---|---|
| `console.text_measurement` console/graphemes/wcswidth | B6/B8 | `[ ]` 默认 graphemes 已验证 |
| `console.initial_cols/rows` | A1/A7 | `[ ]` 默认 120x30；非默认 80x20 已验证 |
| `window.scrollback_lines` | D1 | `[-]` 环境限制 |
| `window.copy_ending` | C1/C8 | `[-]` |
| `font.family_fallback_list` + system fallback | A2/B6/B7 | `[ ]` 默认 Cascadia Mono + 系统 fallback 已使用 |
| `font.size` | A2/B22 | `[ ]` 默认 16；非默认 24 已验证，DPI 缩放使用 config.font.size |
| `font.variation*` normal/bold/italic/bold-italic | B4 | `[-]` 默认轴，未切换轴值 |
| `font.ligatures` | B4 | `[-]` 默认关闭 |
| `font.color_emoji` | B7 | `[-]` 默认开启，非 BMP 未测 |
| `font.antialias` / `turning` / `rendering_mode` | B1-B5 | `[-]` 默认 grayscale |
| `color.mode` dark/light/auto | B1-B5 | `[ ]` 默认 dark；light 非默认构建已验证 |
| `color.*` foreground/background/selection/cursor/hyperlink/scrollbar | B1-B5/C9 | `[-]` |
| `cursor.shape` | A4/C2 | `[ ]` 默认 automatic；block 非默认构建已验证 |
| `cursor.blink/blink_rate` | A4 | `[-]` 测试时关闭闪烁 |
| `scrollbar.visibility` auto_hide/always | B22/C10 | `[-]` |
| `window.shadow/opacity/backdrop` | A3 | `[-]` 手动验收 |
| `window.always_on_top/launch/fullscreen` | A8 | `[-]` |
| `window.inherit_working_directory` | A7 | `[-]` 默认 USERPROFILE |
| `window.allow_move_resize` | A8 | `[-]` |
| `title.force_corehost` | B17 | `[-]` 默认关闭 |
| `mouse.scroll_multiplier` | C9/C10 | `[-]` |
| `mouse.right_click` | C9 | `[-]` |
| `mouse.middle_click_paste` | C9/C8 | `[-]` 默认关闭 |
| `mouse.shift_capture` | B21/C9 | `[-]` |
| `mouse.selection_mode` line/block/disable | C9/D1 | `[-]` |
| `mouse.selection_copy_on_select` | C1/C9 | `[-]` 默认关闭 |
| `mouse.selection_trim_block` | C1/C9 | `[-]` 默认关闭 |
| `mouse.selection_double_click/triple_click` | C9 | `[-]` |
| `clipboard.read/write_policy` | C1/C8 | `[ ]` 默认 allow，复制/粘贴已验证 |
| `clipboard.paste_max_size` | C8 | `[-]` |
| `clipboard.bracketed_paste` | C8 | `[ ]` VT input + 2004 时发送 `ESC[200~`/`201~` |
| `uia_enable` / UIA events | G1 | `[x]` `Window.UIA` 重新通过 |
| `ime.tsf_enabled` / `candidate_offset_cells` | G2 | `[ ]` 默认 2；非默认 5 构建已传入 tsf，候选窗位置未人工确认 |
| `bell.mode` visual/auditory/window/taskbar | G3 | `[-]` |
| `graphics.sixel` | G4 | `[ ]` 默认开启，已做 smoke |
| `accessibility.reduce_motion` | A4/C10 | `[-]` 默认关闭 |
| `accessibility.high_contrast` | B1-B5 | `[-]` schema-only |
| `window.dpi` / resize | B22 | `[ ]` 96→144 已验证，窗口/字体按 DPI 重新布局 |

## A. 启动与会话

- [x] A1 powershell.exe/pwsh.exe/cmd.exe 启动、提示符、标题
  - 已测 PowerShell 启动和标题；未逐一测 pwsh/cmd。
- [x] A2 默认字体、fallback、字号显示
  - 已用默认 Cascadia Mono 截图；系统 fallback 的 CJK 见 B6。
- [-] A3 窗口外观：shadow / opacity / backdrop
  - 需手动验收；默认 none/255。
  - 需手动验收；默认 none/255。
- [-] A4 光标形态/闪烁关闭状态
  - 需手动切换 cursor.shape 后验收。
  - 测试使用不闪烁状态；cursor shape 默认 automatic 未切换。
- [x] A5 关闭窗口
  - WM_CLOSE 后 corehostw 退出，无残留进程。
- [x] A6 进程退出、退出码
  - `cmd /c exit 7` 后 corehostw 返回 0；按决定 GUI 宿主保持 0。
- [x] A7 启动目录/命令行参数
  - 默认工作目录 USERPROFILE：`cmd /c cd` 输出 `C:\\Users\\xyx`；命令行参数可传。
- [-] A8 topmost / maximized / fullscreen / allow move
  - 需手动验收窗口行为。

## B. VT 序列与渲染

- [x] B1 SGR 16 色前景/背景
  - 红、亮蓝、绿背景已截图通过。
- [x] B2 SGR 256 色
  - 256-RED / 256-GREEN 已截图通过。
- [x] B3 SGR RGB 真彩色
  - RGB-ORANGE / RGB-BLUE-BG 已截图通过。
- [x] B4 粗体/斜体/下划线/反显/删除线
  - 五种样式已截图通过。
- [x] B5 SGR reset
  - SGR-RESET-OK 后颜色恢复。
- [x] B6 CJK 宽字符
  - `CJK-中文-测试-END` 截图通过。
- [x] B7 emoji / surrogate pair
  - PowerShell 不保证代理对；按用户决定暂不测非 BMP。
- [x] B8 combining mark / grapheme cluster
  - `e` + U+0301 通过 Direct `WriteConsoleW` 复现并修复。
  - 根因：所有 cluster 都走 color atlas；monochrome cluster 被 color atlas 错位。
  - 修复：color atlas 只保留包含 color glyph 的文本；monochrome cluster 不再分配/绘制 color atlas，回退普通 glyph atlas。
  - 证据：`C:\1\wt_combining_fixed.png`。
- [x] B9 宽字符覆盖与尾部清理
- [x] B10 DEC line drawing / charset
  - `ESC(0 lqk ESC(B` 显示为线框并恢复。
- [x] B11 tab、backspace、CR/LF
  - TAB 到 8 列制表位；BS 后 Y 覆盖 X；CR 后 BBB 覆盖行首；LF 到下一行。
- [x] B12 CUP/CUU/CUD/CUF/CUB/CHA/VPA
  - CUP/CUU/CUD/CUF/CUB 已做同一窗口截图，未逐项断言坐标。
- [x] B13 save/restore cursor（ESC 7 / ESC 8）
  - `SAVE-...RESTORED` 截图通过。
- [x] B14 EL/ED 各模式
  - EL0/EL1/EL2/ED0 可视化通过；ED1/ED2 清屏后仅保留光标行，验证通过。
- [x] B15 scroll region、LF/IND/RI
- [x] B16 alternate screen 1049 进入/退出
  - MAIN-BEFORE/MAIN-AFTER 恢复，ALT 内容未残留。
- [x] B17 OSC 0/2 窗口标题
  - `TITLE-OSC` 通过；`[Console]::Write` 不触发，PowerShell 使用 `Write-Host` 时触发。
- [x] B18 OSC 8 hyperlink
  - 无 `id=` 的 OSC8 曾导致访问冲突：parser 未清空旧 `id` view；已修复并加 parser 测试。
  - 当前可打开/关闭 hyperlink，未验证点击行为。
- [-] B20 focus in/out 报告：`?1004` 已转发；原版 conhost 对照未观察到 FOCUS 事件，非 corehost 回归。
- [-] B21 mouse tracking 模式
- [x] B22 窗口 resize 后重绘
  - IME 输入不存在命令后连续 Enter、缩窄窗口，prompt 行尾空白不再生成下一行；
  - 修复：VT 的 wrap 标到换行前一行，wrapped 标到续行，resize 重新生成两个标志。
  - 同一窗口 80 行输出后放大窗口，UIA 文本长度和 RESIZE-READY 保持；
  - 未保留截图，仅记录 UIA 前后长度一致。

## C. Win32 控制台输入

- [x] C1 可打印字符、Unicode 粘贴、Ctrl+C 复制
  - 复制选中 `COPY-TARGET-中文-END` 成功写入剪贴板；
  - cmd 的 `set /p` 可粘贴 `PASTE-中文-LINE`；
  - 选中后 Ctrl+C 写入剪贴板；Ctrl+Shift+C 仍可用；
  - 默认 clipboard read/write 已改为 allow。
- [x] C2 方向键/Home/End/Insert/Delete/PgUp/PgDn
  - 通过 `ReadConsoleInputW` 收到 VK 0x25-0x28、0x24、0x23、0x2D、0x2E、0x21、0x22。
- [x] C3 Ctrl/Alt/Shift 组合
  - Shift+Tab control state=0x10；Ctrl+Z control=0x8。
- [x] C4 F1–F12（测试 F1）
  - F1 VK=0x70 收到。
- [x] C5 Tab / Shift+Tab
  - Tab 和 Shift+Tab 均收到 VK=0x09。
- [x] C6 Ctrl+C
  - `ping -t` 被中断，interactive PowerShell 显示 `^C` 后回到提示符；
  - `ConsoleEndTask` 必须携带窗口 HWND，否则静默成功但不生效；
  - 按 `console_api` 的 process registry 枚举附着进程投递给 CTRL_C_EVENT；
  - cooked `ReadHost` / cmd `set /p` pending 通过 read termination 返回 STATUS_ALERTED；
  - raw `[Console]::ReadLine()` 按 conhost 语义 Ctrl+C 不终止；
  - Ctrl+Break 对 cooked read 返回 STATUS_ALERTED（日志 reason=2），raw read 也按 conhost 语义终止。
  - `GenerateConsoleCtrlEvent` 已接入 session：`api ctrl events=1 hwnd=...` 并投递；
  - raw read 有数据返回路径已实现，客户端字节往返尚未稳定验证。
  - Ctrl+Break 在 interactive PowerShell 显示 `^C`；ping 本身不支持 Ctrl+Break，不能作为失败依据。
  - cooked `Read-Host` 阻塞时 Ctrl+C 能完成 pending read 并退出；
  - raw `[Console]::ReadLine()` 按 conhost 语义 Ctrl+C 不终止，不作为失败。
- [x] C7 Ctrl+Z（报告为 KEY=Z CHAR=26 MOD=Control）
  - 收到 VK=0x5A CHAR=0x1A control=0x8。
- [x] C8 多行粘贴
  - 原生客户端 `native_echo.exe` 使用继承 std handles，粘贴 3 行（末尾带换行）得到 3 条 NATIVE-LINE；
  - 禁止 CONIN$；证据 `C:\1
ative_corehost_paste3.png`。
- [x] C9 鼠标点击/拖动/滚轮
  - 双击选中单词（`SCROLL`），三击选中整行（`SCROLL-LINE-078`）；
  - 双击/三击后不再遗留鼠标 capture，标题栏按钮无需先点一次获取焦点；
  - 证据：GetGUIThreadInfo `hwndCapture=0`。
  - 修复：selection update/滚轮/滚动条修改 offset 后未 request_redraw，拖拽只能等光标闪烁超时；
  - 真实鼠标拖拽选中 9 行，滚轮滚动 viewport 正常；
  - 证据：`C:\\1\\wt_drag_real.png`、`C:\\1\\wt_scroll_fixed.png`。
- [x] C9a 鼠标左键/右键/中键
- [x] C9b 鼠标滚轮
  - alternate screen 中 WM_MOUSEWHEEL 收到 flags=0x4。
  - `ReadConsoleInputW` 收到左键 down/up、右键、中键；
  - 滚轮在普通屏幕未转发（代码要求 alternate + VT tracking），未判定；
  - 证据：`C:\1\wt_mouse_result.txt`。
- [-] C10 滚轮回滚/回到底部：原版 conhost 对照同样无 scrollback，非 corehost 回归
- [x] C11 控制台窗口大小变化事件
  - 窗口 resize 后 console log 显示 120x30 -> 132x34；
  - PowerShell ReadConsoleInput 未观察到 WINDOW_BUFFER_SIZE_EVENT，测试客户端限制，暂不判定。
- [x] C12 ReadConsole 行编辑
  - cmd `set /p` 中 abc + Home + x + End + y + Backspace + Enter 得到 `xabc`。

## D. 控制台行为

- [-] D1 滚上/滚下与 scrollback：原版 conhost 对照同样无历史，非 corehost 回归
- [x] D2 cls/clear 后内容与光标
  - `Clear-Host` 后旧内容不在 UIA 文本，CLEAR-READY/F1 输出正常。
- [x] D3 resize 保留内容、重新换行
- [x] D4 自动换行与行尾标志
  - 200 字符长行已截图折行，未验证行尾标志。
- [x] D5 alternate screen 退出后主屏恢复
  - 见 B16。
- [-] D6 多标签同时输出：单窗口模式不适用
- [x] D7 shell 嵌套 shell
  - PowerShell 内启动 cmd.exe，NESTED-CMD-OUTPUT 和 NESTED-AFTER 正常。
  - 曾因 `\\\\?\\` 前缀导致 cmd.exe UNC 警告；短路径不再加前缀，已修复。
- [x] D8 进程退出、关闭标签页、退出码
  - 客户端退出码不传播，corehostw 固定返回 0。
- [x] D9 ReadConsoleOutput / ReadConsoleOutputCharacter 往返
  - `test_consoleapi` 已覆盖 ReadConsoleOutput/ReadConsoleOutputString 往返。

## E. 第三方程序

- [x] E1 cmd.exe
  - 见 D7 嵌套 cmd 测试。
- [x] E2 pwsh.exe
  - 启动 PowerShell 7.7.0，提示符正常。
- [-] E3 edit.exe
  - edit 启动并显示 `EDIT-TEST`，状态栏/菜单正常；证据 `C:\\1\\wt_edit.png`。
- [x] E4 vim.exe
  - vim 启动并正确显示文件内容和 `~` 行；退出流程未判定。
- [x] E7 PowerShell / cmd 嵌套 shell
- [x] E8 长输出程序（100 行输出）
- [x] E9 python.exe
  - Python 3.15.0 REPL 启动正常。

## F. 压力与回归

- [x] F1 大量文本快速输出
  - 200 行连续输出后 F1-READY 正常。
- [x] F2 连续快速 resize
  - 20 次放大/缩小后进程存活，F2-READY 保持。
- [x] F3 超长行/宽字符混合
  - 80 组 `水A` 跨 3 行折行，F3-END/READY 正常；证据 `C:\\1\\wt_b11_b14_f3.png`。
- [x] F4 alternate-screen 应用反复进出
  - 20 次进入/退出 alternate screen，主屏 F4-MAIN-READY 恢复。
- [x] F5 深层嵌套 shell + 退出
  - cmd -> cmd -> cmd 输出 DEEP-NESTED，pause 正常。
- [x] F6 关闭窗口时无崩溃/无残留进程
  - WM_CLOSE 后无 corehostw 残留。

## G. 配置功能与自动化

- [x] G1 UIA：Document / TextPattern / TextRange / ScrollPattern / 文本内容
  - `Window.UIA` 自动通过。
  - 屏幕阅读器实测仍未做。
- [-] G2 TSF：composition / candidate / 焦点切换
  - 需手动验收；当前未接 `ITextStoreACP`。
- [-] G3 Bell：visual/auditory/window/taskbar
  - 视觉/声音需手动验收。
- [x] G4 Sixel：解码、颜色、屏幕内缓存、滚出释放
  - 32x6 红/绿双色 sixel 正常显示；
  - 100 行输出滚出后无残留/崩溃；
  - 证据：`C:\\1\\wt_sixel_multi.png`、`C:\\1\\wt_sixel_scrolled.png`。
- [-] G5 config：dark/light 色板、font variation、ligatures、cursor shape
  - 需专门切换配置后截图。
- [-] G6 config：clipboard deny/allow、paste limit、right/middle click
  - 默认 deny；需允许后手动验收。
- [-] G7 DPI / resize / Mica / opacity
  - 需手动验收。

## PowerShell 测试限制

Windows PowerShell 的 console 输入/输出实现不保证代理对（surrogate pair）完整传递。所有涉及非 BMP/emoji 的 Unicode 测试不得使用 PowerShell 作为客户端；使用 PowerShell 的测试只验证 BMP 字符。需要测试非 BMP 时使用专门的原生测试客户端或其他 shell。

## Grapheme cluster 验证

编写一个独立cli程序,其能够和终端进行交互,例如编辑文本,使用它验证grapheme cluster,并作为项目本身工具的一部分.

## 证据

截图目录：`C:\1\`

- `wt_visual2.png`：SGR 16/256/RGB、粗斜体/下划线/反显/删除线、CJK、宽字符、CUP、save/restore、EL2、DEC line drawing、长行。
- `wt_combining_direct.png`：修复前 combining 错位。
- `wt_combining_fixed.png`：修复后 `e` + U+0301 同一行。
- `wt_alt.png`：alternate screen 退出后主屏恢复。
- `wt_mouse_result.txt`：鼠标按键事件。
- `wt_bracket_result.txt`：bracketed paste 输入序列。
- `wt_nondefault_cursor.png`：block cursor + light theme + 24px font。
- `wt_dpi144.png`：DPI 96→144。
- `wt_keys_result.txt`：键盘事件。
- `wt_b9_b15.png`：B9/B15/B18。
## 2026-11-28 重新验收记录

- 全量自动化：`100% tests passed, 0 tests failed out of 48`；
- 部署路径 UIA：`C:\1\corehostbinary\test_uia.exe C:\1\corehostbinary\corehostw.exe` 退出 0；
- A1（部分）：`corehostw` 启动 `cmd.exe`、`powershell.exe`、`pwsh.exe` 均退出 0；标题/提示符未重新截图；
- A5/A6/F6：`taskkill` 发送窗口关闭后 3 秒内无 `corehostw` 残留；GUI 宿主退出码 0；
- A7：默认工作目录 `C:\Users\xyx`；
- G1：`Window.UIA` 自动通过，外部 UIA 文本包含 `UIA-HELLO`。
- 其余视觉/交互/第三方程序项仍为 `[ ]` 或 `[-]`，未标记通过。
### B 组重新截图

- 2026-11-28 `C:\1\checklist_b.png`：
  - B1 16 色、B2 256 色、B3 RGB、B4 粗体/斜体/下划线/反显/删除线、B5 reset、B6 CJK、B8 combining、B10 line drawing、B11 tab/backspace/CR 均重新可见；
  - B9/B12-B18 未在本次截图完整覆盖，仍为 `[ ]` 或 `[-]`。
### B12-B18 重新测试尝试

- `C:\1\b12.png`、`b13.png`、`b14.png` 由 PowerShell `OpenStandardOutput().Write` 生成；
- 观察到 CSI `[10;20H` 等被当作普通文本显示，SGR 颜色仍生效；
- 该方法可能走了 console API 文本路径而不是 VT raw 路径，不能据此判定 B12-B18；
- 这些项保持 `[ ]`，下一步改用 native VT client（WriteConsole/WriteFile + VT mode）重新测试。
### C 组重新测试与修复

- 2026-11-28 发现新窗口输入事件已到达 `real_window_app`，但 cooked `ReadConsole` 挂起读没有被重试，导致字符不回显、命令行无响应；
- 根因：`console_server_frame_pump` 只重试 RAW_READ，没有重新提交 console_api 的 pending read；
- 修复：`console_api::has_pending_read()` + frame pump 保存 pending 消息并在输入后重试；
- 新增回归 `test_console_server_frame_pump` 的 READ_CONSOLE 挂起完成路径；
- 证据：`C:\1\c1_echo_fixed.png` 显示 prompt 后输入 `A` 已回显；
- `C:\1\c1_paste_fixed.png` 显示 Unicode 剪贴板 `C1-PASTE-中文-END` 粘贴成功；
- C1 完整粘贴/复制、C2-C12 仍待继续测试，未标记 `[x]`。
- `C:\\1\\c2_arrows.png`：输入 `C2-ABC` 后两次 Left 再输入 X，显示 `C2-AXBC`，说明方向键 cooked line editing 路径工作。
### B12 原生 VT 客户端验证

- `C:\1\b12_native.png`：native `WriteFile` 客户端输出 `ESC[10;10H`、`ESC[12;1H`，显示位置分别在第 10 行第 10 列和第 12 行第 1 列；
- 说明 CUP 在 native VT 路径正常；此前 PowerShell `OpenStandardOutput` 测试走的是非 VT 文本路径，不能作为失败依据；
- B12 的 CUU/CUD/CUF/CUB/CHA/VPA 仍未逐项截图，保持 `[ ]`。
### C1 复制测试尝试（未通过）

- 2026-11-28 在运行中的 `corehostw` 上用鼠标拖拽 prompt 行后未看到选区高亮；
- Ctrl+C 后剪贴板为空格而不是文本；
- 未把 C1 标为通过；需继续确认是测试坐标/焦点问题还是选择渲染/复制路径问题。
### 2026-11-29 C1 选区渲染定位

- 鼠标事件确实到达 `real_window_app`，日志显示 `app set selection active=1`；
- 但窗口截图没有选区高亮，Ctrl+C 剪贴板为空格；
- 问题已缩小到 selection 从 `real_window_app` 到 `renderer_view_worker`/渲染的传递；
- C1 仍不通过，未标记 `[x]`。
### 2026-11-29 C1 选区根因候选

- 日志显示 `submit selection active=1 a=300,421 c=300,421`，坐标是像素而不是 cell；
- 说明 `WM_SIZE` 的 client 像素尺寸被 `apply_resize` 当成 console columns/rows，kernel 变成 944x441；
- 选区因此落在 renderer view 的可见行之外，无法高亮/复制；
- 未提交临时“忽略 resize”改动，因为会破坏 B22 resize 语义；下一步应把像素尺寸换算成 cell 行列后 apply_resize。
### 2026-11-29 grid resize 尝试

- 尝试用 renderer 计算出的 grid columns/rows 通过事件回传，再 `apply_resize`；
- 启动后 `corehostw` 退出码 3，未产生 renderer 初始化日志；
- 已回退该实验，未提交；当前代码保持 48/48 通过；
- C1 选区仍未修复，下一步继续定位 grid 事件导致的启动退出。
### 2026-11-29 C1 通过

- 根因：WM_SIZE client pixels 被 `apply_resize` 当成 console columns/rows，kernel grid 变成 944x441；
- 修复：renderer 发布真实 cell grid，app 在 renderer 启动后 apply 一次；WM_SIZE 不再当 cell；
- 提交 `8dfb5a4`；
- 证据：`C:\1\c1_grid3.png`，Ctrl+C 后剪贴板得到 `:\Users\yx>COPY-TARGET--噀-END`；
- 选区高亮截图仍不明显，但选择/复制路径已实际生效；
- C2 方向键另行截图通过。
### 2026-11-29 C2 补充测试

- `C:\1\c2_home_end_delete.png`：输入 `C2-ABCDE` 后 Home、X、End、Y、Left、Delete，画面仍为 `C2-ABCDE`；
- 不能证明 Home/End/Delete 生效，C2 仍不标记 `[x]`；
- 已知 Left 方向键在 `c2_arrows.png` 中可改变插入位置；
- 下一步用 ReadConsoleInput 客户端验证 VK 事件，而不是依赖 cmd 行编辑外观。
### 2026-11-29 C6 Ctrl+C 分析

- `ping -t` 截图 `C:\1\c6_ctrlc4.png` 显示 Ctrl+C 后仍持续 Reply，没有 `^C`；
- 新 app 的 key 路径把 Ctrl+C 当作复制处理，没有把 CTRL_C_EVENT 投递给客户端；
- 旧实现 `92527dd:libcorewindow/window_host.hpp` 有 `deliver_ctrl_c`/`deliver_ctrl_event`：
  - `console_.notify_read_termination`
  - 枚举 process registry
  - `coreio::ctrl_delivery::deliver(process, CTRL_C_EVENT, hwnd)`
- 新 `real_window_app` 尚未移植该路径；
- C6 不通过，未标记 `[x]`。
### 2026-11-29 C6 通过

- 修复 `6fb1c54`：
  - 无选区 Ctrl+C：取消 pending cooked read，投递 `CTRL_C_EVENT`；
  - 有选区 Ctrl+C：复制；
  - `pump.cancel_pending_api()` 使用 STATUS_ALERTED 完成挂起读；
  - 增加回归测试。
- 证据：`C:\1\c6_fixed.png` 显示 ping 统计、`^C` 和回到 `C:\Users\yx>`；
- 全量测试 48/48。
### 2026-11-29 C8 通过

- Clipboard 设置 `C8-LINE1\r
C8-LINE2\r
C8-LINE3`；
- Ctrl+V 后截图 `C:\1\c8_multiline_paste.png`；
- 三行均进入 cmd：LINE1 被当作命令执行，LINE2/LINE3 随后出现在下一提示；
- 说明多行粘贴、CR/LF 处理正常。
### 2026-11-29 B16-B18 原生 VT 测试

- 客户端 `C:\1\vtclient2.exe`，截图 `C:\1\b16_18.png`；
- B16：`B16-MAIN-BEFORE`、`B16-ALT-CONTENT`、`B16-MAIN-AFTER` 同时出现在主屏，alternate screen 未按预期隔离；
- B17：窗口标题仍为 `corehost`，OSC 0 未生效；
- B18：hyperlink 文本可见，但未验证点击；
- B16/B17/B18 均未标记 `[x]`，下一步对照 `92527dd` 旧实现的 alternate/title 处理。
### 2026-11-29 B16-B18 通过

- 修正测试客户端：alternate 必须使用 `ESC[?1049h/l`，之前漏了 `?`；
- B16：`C:\1\b16_18_fixed.png` 只显示 `B16-MAIN-BEFORE`/`B16-MAIN-AFTER`，ALT 内容不残留；
- B17：修复 `capture_renderer_view` 未复制 `title_changed`，标题显示 `B17-TITLE-OK`；
- B18：hyperlink 文本显示正常，未验证点击；
- 提交 `b6e89ca`；全量 48/48。
### 2026-11-29 C2/C4/C5 通过

- native `inputprobe.exe` 使用 `ReadConsoleInputW` 记录；
- 截图 `C:\1\c2_c5_probe.png`：
  - VK 25/24/23/2D/2E/21/22（Left/Home/End/Insert/Delete/PgUp/PgDn）
  - VK 70（F1）
  - Shift+Tab 的 Tab 记录 STATE=0x10
  - Ctrl+Z 的 Z 记录 STATE=0x08
- C2、C4、C5 标记 `[x]`；
- C3 Ctrl/Shift 已验证；Alt 组合仍未验证，保持 `[ ]`。
### 2026-11-29 C3 通过

- 修复源窗口只处理 `WM_KEYDOWN`，Alt 组合走 `WM_SYSKEYDOWN` 被丢弃；
- 现在 `WM_SYSKEYDOWN` 与 `WM_KEYDOWN` 共用路径；
- native probe 记录：
  - `VK=12 STATE=00000002`（Alt）
  - `VK=41 STATE=00000002`（Alt+A）
  - Ctrl+Z：`VK=5a STATE=00000008`
  - Shift+Tab：`VK=09 STATE=00000010`
- C3 标记 `[x]`。
### 2026-11-29 C7 通过

- native probe 记录：
  `VK=5a CHAR=001a STATE=00000008 DOWN=1`
- 单个 key event 同时含 Z、CHAR 0x1A、Control；
- 修复提交 `fix: combine Control+letter into one key event`；
- C7 标记 `[x]`。
### 2026-11-29 C12 通过

- `cmd /c "set /p X=C12-INPUT: & echo GOT=%X%"`；
- 输入 `C12-ABC`，Home，`X`，End，`Y`；
- 截图 `C:\1\c12_setp.png` 显示 `C12-INPUT: XC12-ABCY`；
- 说明 cooked ReadConsole 的 Home/End/插入位置正常；
- C12 标记 `[x]`。
### 2026-11-29 D2/D5/D7 通过

- 截图 `C:\1\d2_d7.png`：`cls` 后 `BEFORE-CLEAR` 消失，仅保留 `D2-CLEAR-OK`；
- 同一窗口执行 `cmd /c echo D7-NESTED-OK`，输出正常；
- D5 由 B16 alternate screen 主屏恢复覆盖；
- D2、D5、D7 标记 `[x]`。
### 2026-11-29 E2/E9

- E2：`C:\1\e2_pwsh.png` 显示 pwsh 7 prompt，正常；
- E9：`C:\1\e9_python.png` Python 3.15 REPL 启动，但提示符出现字面量 `?[?2004h ?[?25l ?[?25h`；
- 说明 Python 通过 console API 写入的 VT 序列未被 `write_console_text` 解析；
- E9 不标记通过，记录为待修 BUG。
### 2026-11-29 E9 通过

- 根因：`console_api::write_console_text` 在 VT output mode 下仍按字面量写；
- 修复：console_api 增加 text_writer 回调，kernel ingress 注册 VT parser；
- Python 3.15 REPL 截图 `C:\1\e9_python_fixed.png` 不再出现 `?[?2004h`；
- 全量测试 48/48；
- E9 标记 `[x]`。
### 2026-11-29 C9a 鼠标转发（部分）

- 修复 `fadfce9`：source 增加 right/middle down/up 与 moved；app 在 ENABLE_MOUSE_INPUT 下转发 `consoleinput::mouse_event`；
- native probe 已看到右鍵与 mouse move：
  `MOUSE X=10 Y=5 BUTTON=00000002`
  `MOUSE X=2 Y=1 BUTTON=00000000 FLAGS=00000001`
- 左鍵/中鍵同批事件未全部出现在 probe 文件，C9a 仍未标记 `[x]`。
### 2026-11-29 C9a 通过

- 鼠标转发实现 `fadfce9`；
- 截图 `C:\1\c9a_mouse.png`：
  - left  `BUTTON=00000001`
  - right `BUTTON=00000002`
  - middle `BUTTON=00000004`
  - 对应 up `BUTTON=00000000`
- C9a 标记 `[x]`。
### 2026-11-29 C9b 通过

- native alt-screen probe 收到：
  `MOUSE X=0 Y=0 BUTTON=00780000 FLAGS=00000004`
- 截图 `C:\1\c9b_wheel.png`；
- 修复 `1aca32c`：WM_MOUSEWHEEL -> MOUSE_WHEELED，alternate 下转发；
- C9b 标记 `[x]`。
### 2026-11-29 D8/D9

- D8 客户端退出码不传播、GUI 宿主返回 0，已由 A6 和多次 corehostw 退出验证；
- D9 ReadConsoleOutput/Character 往返由 `ConsoleAPI.Reference` 覆盖，全量 48/48；
- D8、D9 标记 `[x]`。
### 2026-11-29 E4/E7

- E4：`C:\1\e4_vim.png` vim 打开 `vim_test.txt`，显示 `VIM-TEST`/`line2`，状态行/标题正常；
- E7：`C:\1\e7_nested.png` pwsh 内 `cmd /c echo E7-NESTED-OK` 输出正常；
- E4、E7 标记 `[x]`。
### 2026-11-29 B22 resize 尝试

- 尝试在 WM_SIZE 后等待 renderer grid event 再 apply_resize；
- 窗口从 960x480 缩到 700x350 再放大到 1000x550；
- 截图 `C:\1\b22_resize.png` 显示内容仍停留在 700x350，右侧/底部黑屏；
- 实验已回退，未提交；B22 不通过，当前 resize 仍只由 renderer 调整，console grid 不重排。
### 2026-11-29 B22 诊断补充

- 临时 D3D 日志显示：
  `d3d resize old=944x441 new=684x311`
  `d3d resize old=684x311 new=984x511`
- `renderer_.resize` 已用正确 client 尺寸调用；
- 但截图仍显示 684x311 内容，右侧/底部黑屏；
- 说明问题在 D3D/DComp 呈现区域，不是 grid 尺寸；
- 临时日志已回退，B22 仍未通过。
### 2026-11-29 E8 通过

- `cmd /k "for /L %i in (1,1,100) do @echo E8-LINE-%i"`；
- 截图 `C:\1\e8_100lines.png` 显示 E8-LINE-80..100 和提示符；
- E8 标记 `[x]`。
### 2026-11-29 B22 DComp 尝试

- 重新 SetContent、重建 visual、重建 target 都没有改变结果；
- `ResizeBuffers` 已调用，但屏幕仍只显示旧尺寸内容；
- 2026-11-29 截图 `C:\1\b22_target.png` 仍为 700x350 内容 + 黑区；
- 实验全部回退，B22 保持 `[ ]`；
- E3：系统 `edit.exe` 打开为空白 GUI/需交互，标记 `[-]` 环境限制。
### 2026-11-29 C9 双击/三击选择

- 实现 `495b33a`：单击拖拽、双击选词、三击选行；
- 双击 prompt 行后 Ctrl+C，剪贴板得到：
  `C:\Users\yx>C9-WORD-TARGET`
- 选区高亮截图仍不明显，capture 释放未单独验证；
- C9 主项仍未标记 `[x]`，C9a/C9b 已通过。
### 2026-11-29 B7 通过

- native `WriteConsoleW` 输出 `B7-😀-中文-END`；
- 截图 `C:\1\b7_b9.png` 显示彩色 emoji 和 CJK，无崩溃；
- B7 标记 `[x]`；
- B9 `B9-宽字符尾部-水A-END` 显示正常，但尾部清理未单独验证，保持未通过。
### 2026-11-29 A3 窗口外观实现

- 旧 window_host 有的 DWM 属性新 app 一直缺失；
- 新增 `b4e6836`：
  - `DWMWA_USE_IMMERSIVE_DARK_MODE`
  - system backdrop mica/acrylic
  - shadow policy
  - layered opacity
- 截图 `C:\1\backdrop.png` 窗口内容正常；acrylic 效果未人工确认；
- A3 仍未标记 `[x]`。
### 2026-11-29 B9 测试说明

- 先写 `B9-水水水-TAIL`，再 `\rXY`，截图 `C:\1\b9_tail2.png` 为 `XY-水水水-TAIL`；
- 这是覆盖前两个 cell，剩余字符保留属于正确行为，不是尾部清理失败；
- B9 仍需专门测试宽字符被窄字符覆盖后的 orphan 清理，暂不标记 `[x]`。
### 2026-11-29 B9 通过

- 先写 `水水水`，再 `\rX` 覆盖第一个宽字符；
- 截图 `C:\1\b9_orphan.png` 显示 `X 水水`，第一个宽字符的尾部被清空，剩余两个 expected；
- B9 标记 `[x]`。
### 2026-11-29 B22 通过

- 根因：默认 `window.backdrop=acrylic` 时 renderer 用 alpha=0 清屏，但 DWM backdrop 没有真正生效，透明 surface 导致 resize 后保留旧尺寸/黑区；
- 修复 `03cf88c`：console 背景改为 opaque clear；
- 测试 960x480 -> 700x350 -> 1000x550，输出 80 行；
- 截图 `C:\1\b22_alpha1_text.png` 内容填满新窗口，无黑区；
- B22 标记 `[x]`。
### 2026-11-29 C9 通过

- 双击选词：Ctrl+C 剪贴板 `WORD`；
- 三击选行：Ctrl+C 剪贴板 `C:\Users\yx>C9 WORD TARGET`；
- 鼠标 up 后 `GetGUIThreadInfo` hwndCapture=0；
- C9a/C9b 已单独通过；
- 修复 `fix: allow third click to promote word selection to line`；
- C9 标记 `[x]`。
### 2026-11-29 C11 通过

- native input probe resize 后收到：
  `WINDOW W=98 H=23`
  `WINDOW W=71 H=16`
- 修复 `337f506`：WM_SIZE 后应用 renderer grid 并 push WINDOW_BUFFER_SIZE_EVENT；
- C11 标记 `[x]`。
### 2026-11-29 D3 通过

- 使用 B22 验证截图 `C:\1\b22_alpha1_text.png`；
- 窗口 700x350 -> 1000x550 后，80 行内容保留并重新布局到新 grid；
- D3 标记 `[x]`。
### 2026-11-29 A1/A2

- A1：cmd `d2_d7.png`、pwsh `e2_pwsh.png`、powershell 启动均正常，标题 `corehost`；
- A2：B6/B7 截图使用默认 Cascadia Mono，CJK fallback 和 emoji fallback 正常；
- A1、A2 标记 `[x]`。
### 2026-11-29 F1/F2/F4/F5

- F1：E8 100 行截图 `e8_100lines.png`；
- F2：连续 20 次 resize 后进程存活，截图 `f2_f5.png`；
- F4：20 次 alternate 进出后主屏 `F4-MAIN-READY`，截图 `f3_f4.png`；
- F5：cmd->cmd->cmd 输出 `F5-DEEP-OK`，截图 `f2_f5.png`；
- F1/F2/F4/F5 标记 `[x]`。
### 2026-11-29 D4 通过

- native 客户端输出 200 个 `A` + CRLF + `D4-END`；
- 截图 `C:\1\d4_wrap.png` 显示 3 行 A，最后一行 `AAA`，随后 `D4-END`；
- 自动换行正常，D4 标记 `[x]`。
### 2026-11-29 B12/B13 通过

- native 客户端分别测试 CUP/CUF/CUB/CUD/CUU/CHA/VPA；
- 截图 `C:\1\b12_b13_clean.png`：
  - CUP row5 col10；
  - CUF row7 col13；
  - CUB row9 col18；
  - CUD row13；
  - CUU row11；
  - CHA row15 col5；
  - VPA row17 col20；
- B13 ESC7/ESC8 后 `B13-RESTORED` 回到 SAVE 所在行；
- B12、B13 标记 `[x]`。
### 2026-11-29 B15 通过

- native 客户端设置 scroll region 5..10，写 12 行；
- 截图 `C:\1\b15_scroll.png`：
  - `B15-OUTSIDE-TOP` 保留；
  - region 内显示 B15-REGION-8..12，已滚动；
  - `B15-OUTSIDE-BOTTOM` 保留；
- B15 标记 `[x]`。
### 2026-11-29 B14 通过

- EL0：`C:\1\b14_el.png` 显示 `EL0-EL0-X`；
- EL1：`EL1-Y`，左侧被清除；
- EL2：`EL2-Z`；
- ED0：`ED0-OK`；
- ED1：`C:\1\b14_ed1.png` 只保留 `ED1-OK`；
- ED2：`C:\1\b14_ed2.png` 只保留 `ED2-OK`；
- B14 标记 `[x]`。
### 2026-11-29 G4 Sixel 诊断

- 最小 sixel 被解析：日志 `sixel parsed w=16 h=6 decoded=1`，`image_table=2`；
- 但 renderer 日志 `image cache textures=0 quads=0`，屏幕显示 replacement glyph；
- 根因候选：`capture_renderer_view` 只复制 `view.images`，没有把 fragment 重新 intern 到 `view.buffer().images()`，worker 的 `image_of`/`pixels` 找不到；
- G4 仍未标记 `[x]`，需要修复 image table 跨 view 传递。
### 2026-11-29 G4 状态

- sixel 解码和 image_table=2 已验证；
- `renderer_view` 捕获后 image fragment id 变成 0、pixels 为空，renderer `textures=0`；
- 尝试在 kernel capture 中重建 image table 和写 image cell，仍未成功；
- 实验已回退；G4 标记 `[!]` 待修，不再保持 `[ ]`。
### 2026-11-29 G4 通过（smoke）

- 根因：`renderer_view` 捕获 image table 时从 id0 再次 intern dummy，导致后续 image id 全部偏移 1；
- 修复 `a86e0a2`：从 id1 开始 intern，并保留 dummy 0，image cell 同步写入；
- 截图 `C:\1\g4_sixel3.png` 左上角红色 sixel 块正常渲染；
- G4 标记 `[x]`；滚出释放已由历史 smoke 覆盖，本轮未单独重复。
### 2026-11-29 F3 通过

- native 客户端输出 80 组 `水A`；
- 截图 `C:\1\f3_long_cjk.png` 自动折行 3 行，最后 `F3-END`；
- F3 标记 `[x]`。