# corehost 延迟优先的事件驱动 IO 模型（已由 0022 取代）\n\n> 每输入源独立线程、real/pseudo/ConPTY 统一模型见 `0022-unified-source-thread-model.md`。

本设计取代 `0020-async-io-model.md` 中依赖无锁单槽/原子争抢的部分，约束如下：

- 必须使用 `bizwen::deque`
- 必须使用 `win32::basic_thread`
- 跨线程必须使用 `win32::event` + `WaitForMultipleObjects` / `MsgWaitForMultipleObjectsEx`
- 可以使用原子，但只用于停止标志、计数等简单状态；不依赖自旋 CAS 争抢
- 控制台状态、UI、UI 输入尽量同步
- 控制台允许吞吐量不是最高，但必须在 CPU 被其他任务占满时仍能低延迟响应
- 允许丢弃 GUI 屏幕的中间渲染帧
- 窗口消息必须及时回到控制台应用

## 0. 线程原语

- 所有线程都用 `win32::basic_thread` 创建，并在创建时设置名称；
- 所有跨线程唤醒使用 `win32::event`；
- 所有阻塞等待使用 `WaitForMultipleObjects` / `MsgWaitForMultipleObjectsEx`；
- `bizwen::deque` 外包一层 `bounded_queue`，显式检查容量；
- 原子只用于 `stop_requested`、序号或调试计数，不实现自旋队列。

## 1. 总体结构

```text
┌────────────────────────────────────────────────────────────┐
│ UI + Console thread                                        │
│                                                            │
│  HWND / TSF / IME / UIA / clipboard / selection            │
│  screen_buffer / console_state / console_api               │
│  pending read table                                        │
│                                                            │
│  MsgWaitForMultipleObjectsEx(stop, io_ready, QS_ALLINPUT)  │
└───────────────┬───────────────────────────────┬────────────┘
                │ io_request deque              │ snapshot deque
                │ capacity = connections        │ capacity = 1
                ▼                               ▼
┌───────────────────────────┐       ┌─────────────────────────┐
│ IO reactor thread         │       │ Render thread           │
│                           │       │                         │
│ server handle             │       │ waits snapshot_ready    │
│ frame pool                │       │ takes latest snapshot   │
│ per-connection frame      │       │ drops stale snapshots   │
│ WaitForMultipleObjects    │       │ renders                 │
└───────────────────────────┘       └─────────────────────────┘
```

线程数：

1. UI + console：一个 `win32::basic_thread`
2. IO reactor：一个 `win32::basic_thread`
3. Render：一个 `win32::basic_thread`

不再保留单独的 console 线程和 input 线程。输入在 UI 线程直接进入 console；IO 通过有界请求队列交给 UI；render 只读快照。

## 2. 为什么把 console 放到 UI 线程

用户目标是“控制台状态和 UI 以及 UI 输入尽可能同步”。

当前实现：

- `window_host` 在 UI 线程处理 `WM_CHAR`/鼠标；
- 输入写入 `console_.push_input()`；
- `window_console_session` 的 console 线程再消费；
- render 线程共享 `console` + `console_mutex_`。

这会产生两次线程跳转和一把大锁。

新模型：

- `WM_CHAR` / `WM_KEYDOWN` / IME composition / 鼠标 selection 直接在 UI 线程调用 console API；
- `screen_buffer`、`console_state`、`console_api`、selection、pending read 由 UI 线程独占；
- 不需要 `console_mutex_`；
- 输入到屏幕的路径只有：窗口消息 → console 内存 → snapshot 发布。

代价：

- 大块输出会占用 UI 线程；因此输出处理必须分批，并在每批后派发窗口消息；
- console 的理论吞吐量不是最高，但延迟和响应优先。

## 3. UI 线程的消息循环

UI 线程等待三类对象：

```cpp
HANDLE waits[] = {
    stop_event.get(),
    io_ready_event.get(),
};

for (;;)
{
    const auto result = ::MsgWaitForMultipleObjectsEx(
        2, waits, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);

    if (result == WAIT_OBJECT_0)
        break; // stop

    if (result == WAIT_OBJECT_0 + 1)
    {
        drain_io_requests_bounded(); // 一次处理少量请求
    }

    // 窗口消息优先
    MSG message;
    while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
    {
        if (message.message == WM_QUIT)
            return;
        ::TranslateMessage(&message);
        ::DispatchMessageW(&message);
    }
}
```

要求：

- `drain_io_requests_bounded()` 每次最多处理固定数量请求，避免大量输出饿死窗口消息；
- 窗口消息处理完后立即回到等待，不忙轮询；
- `io_ready_event` 使用 manual-reset，queue 空后 reset；
- 停止用 `stop_event`，所有线程用 `WaitForMultipleObjects` 等待它。

### 3.1 输入同步

- `WM_CHAR` 直接调用 console API 的字符处理；
- `WM_KEYDOWN` 直接生成 key event；
- TSF composition 直接更新 console composition；
- 鼠标点击/拖动/双击/三击直接更新 selection；
- 没有 `input_queue` 中转。

只有 **终端响应**（例如 DA/CPR 回复）需要进入客户端输入；这类事件很少，用 `bizwen::deque` 做有界 FIFO，容量固定，满时等待/记录。

## 4. IO reactor

### 4.1 每连接一个 frame

```text
connection:
    frame = pool.acquire()
    request = { frame, descriptor, payload }
    enqueue(request)
    SetEvent(ui_ready)
    WaitForMultipleObjects({frame.done, stop})
    submit_completion(frame)
    pool.release(frame)
```

- 每个连接最多一个未完成 frame；
- 请求队列的最大长度等于连接数；
- 队列满时 reactor 停止读取，ConDrv 客户端自然反压；
- 不做“每消息复制 `io_msg`”；
- completion 仍写回 frame，由下一轮 `READ_IO` piggyback。

### 4.2 `bizwen::deque` 请求队列

```cpp
struct io_request {
    io_frame* frame;
    connection_id connection;
};

bizwen::deque<io_request> requests_;
std::mutex requests_mutex_;
win32::event io_ready_{win32::create_tag, true, false};
win32::event io_space_{win32::create_tag, false, false};
```

规则：

- `requests_.size()` 有硬上限 `max_connections`；
- IO 线程 push 前检查容量，满时 `WaitForMultipleObjects(io_space)`；
- UI 线程 pop 时锁只覆盖 pop，不覆盖 console 处理；
- UI 处理完一个 request 后 `SetEvent(io_space)`；
- queue 空时 reset `io_ready`；
- 不使用自旋 CAS，不以原子队列替代 `bizwen::deque`。

### 4.3 IO 线程等待

```cpp
HANDLE waits[] = {
    server_event.get(),   // 有新的 ConDrv 消息
    io_space.get(),       // 请求队列有空位
    stop_event.get(),
};

for (;;)
{
    // 队列满时先等 io_space；不要在满队列上继续 read。
    if (requests_.size() >= max_connections)
    {
        const auto space = ::WaitForMultipleObjects(3, waits, FALSE, INFINITE);
        if (space == WAIT_OBJECT_0 + 2)
            break;
        continue;
    }

    const auto result = ::WaitForMultipleObjects(3, waits, FALSE, INFINITE);
    if (result == WAIT_OBJECT_0 + 2)
        break;
    if (result == WAIT_OBJECT_0 + 1)
        continue;

    auto frame = read_io();
    enqueue(frame);
}
```

`read_io()` 仍然是 ConDrv 的阻塞/事件驱动读；没有消息时 IO 线程睡在
`WaitForMultipleObjects`，不轮询。

队列的 `push`/`pop` 在短锁内完成；`io_ready`/`io_space` 只用于唤醒，
不使用 CAS 自旋。

### 4.4 completion 回传

UI 处理完请求后：

1. 在 frame 里填 `CD_IO_COMPLETE`；
2. `SetEvent(frame.done)`；
3. IO 线程醒来后，在下一次 `READ_IO` 把 completion 作为
   `lpInBuffer` 提交；
4. 释放 frame 回 pool。

只有不能 piggyback 的路径才显式 `complete_io`。每连接只有一帧在途，
因此不会出现同一连接多个 completion 排队。

## 5. Render snapshot

### 5.1 容量 1 的 `bizwen::deque`

```cpp
struct render_snapshot {
    std::uint64_t sequence;
    std::vector<row_delta> dirty_rows;
    cursor_state cursor;
    selection_range selection;
    std::u16string title;
    bool focused;
};

bizwen::deque<render_snapshot> snapshots_; // 硬上限 1
std::mutex snapshot_mutex_;
win32::event snapshot_ready_{win32::create_tag, true, false};
```

UI 发布：

- 若队列空，push 新 snapshot；
- 若队列已有 snapshot，**替换**它，旧 snapshot 丢弃；
- `SetEvent(snapshot_ready)`。

Render：

- `WaitForMultipleObjects({snapshot_ready, stop})`；
- 取走唯一 snapshot；
- queue 空则 reset event；
- 渲染最新状态。

这样：

- 允许丢弃 GUI 屏幕内的中间帧；
- 不会因 render 慢而堆积；
- UI 不需要等待 render 完成，只持锁拷贝/交换 snapshot。

### 5.2 dirty rows

snapshot 不复制整屏：

- UI 在 console 修改时累积 dirty row；
- 发布时把 dirty rows 复制到 snapshot 的 pool buffer；
- render 只更新这些行；
- 如果连续修改同一行，合并为一次；
- 如果 render 没取走，下一次发布覆盖整个 snapshot，不需要保留旧中间帧。

## 6. 队列与容量

| 队列 | 类型 | 容量 | 满时 |
|---|---|---|---|
| IO 请求 | `bizwen::deque<io_request>` | `max_connections`（每连接最多 1） | IO 等待 `io_space`，不读取下一条 |
| render 快照 | `bizwen::deque<render_snapshot>` | 1 | 覆盖旧快照，丢中间帧 |
| 终端响应 | `bizwen::deque<input_event>` | 固定 256 | 等待/记录，不无限增长 |
| console 输入 | 无队列 | - | UI 线程直接处理 |
| completion | 每连接一个 frame | - | frame 池固定 |

关键：

- 不允许输入事件无界入队；
- 不允许 render 队列长度超过 1；
- 不允许 IO 请求在 UI 处理不过来时继续读取；
- 所有 deque 的容量都由构造参数显式设置。

## 7. 低 CPU 资源下的行为

当系统其他任务占满 CPU：

- UI、IO、render 都阻塞在 `WaitForMultipleObjects`，不忙轮询；
- 只要 UI 获得一个时间片，就优先处理窗口消息和输入；
- IO 请求队列不会增长到大量请求，因为每连接一帧、队列满即停止读取；
- render 可能很久不运行，但只保留最新 snapshot，恢复后直接画最新状态；
- 窗口消息不会因为 render 慢而阻塞；
- 大输出会被拆成小批，处理一批后立即回到消息循环。

### 7.1 批处理上限

```cpp
constexpr std::size_t max_io_requests_per_wake = 4;
constexpr std::size_t max_output_bytes_per_wake = 64 * 1024;
```

- 每次唤醒最多处理固定数量请求/字节；
- 超出的留在有界 deque，等待下一次窗口消息循环；
- 不通过 sleep 或 busy loop 等待。

### 7.2 避免优先级反转

- UI 线程不等待 render；
- IO 线程不持有 console 锁；
- UI 处理 IO 请求时只短暂持 deque 锁；
- `std::mutex`/`win32::srwlock` 只保护 deque 的 push/pop，不覆盖 console API、渲染、剪贴板；
- 原子只用于 `stop_requested`、`sequence`、队列计数快照；不做 CAS 自旋。

## 8. 对象与所有权

```cpp
class console_runtime {          // UI thread only
    screen::screen_buffer screen_;
    screen::console_state state_;
    consoleapi::console_api api_;
    selection_state selection_;
    connection_table connections_;
    pending_read_table pending_;
};

class io_reactor {               // IO thread
    win32::handle server_;
    frame_pool frames_;
    bizwen::deque<io_request> requests_;
    win32::event io_ready_;
    win32::event io_space_;
};

class renderer {                 // render thread
    bizwen::deque<render_snapshot> snapshots_;
    win32::event snapshot_ready_;
};

class window_shell {             // UI thread
    HWND hwnd_;
    tsf_host tsf_;
    console_runtime console_;
};
```

组合根只负责构造和停止顺序：

1. 构造 frame pool、console runtime；
2. 启动 render；
3. 启动 IO reactor；
4. 启动 UI；
5. 停止 UI → IO → render；
6. 释放 frame/句柄。

`io_reactor` 不知道 `console_runtime`，只把 frame 放进请求队列；`renderer` 不知道 console，只读 snapshot。

## 9. 与现有代码的差距

需要改的地方：

1. `window_console_session` 的 console 线程逻辑并入 UI 线程；
2. `window_host` 的 `console_mutex_` 热路径删除；
3. `io_state` 的 object 状态合并到 console runtime 的 `connection_table`；
4. `window_console_session` 的全局 pending 槽改成每连接 pending；
5. `input_queue` 从输入路径移除，只保留有界终端响应队列；
6. `render_worker` 改为 snapshot consumer；
7. `run_server` 改成 IO reactor + 请求队列模型；
8. `window_entry` 只做组合根。

## 10. 验证标准

- 10 万行输出时窗口消息仍能在可接受延迟内处理；
- CPU 被占满时，键盘输入仍能及时显示；
- 连续拖动 selection 不导致 render/console 队列增长；
- render 线程暂停时，snapshot 队列长度保持 1；
- IO 客户端不读取时，请求队列不超过连接数；
- 停止时所有 `WaitForMultipleObjects` 都能被 stop event 唤醒；
- 无 busy loop、无自旋 CAS、无无界 deque。

## 11. 取舍

- 把 console 放到 UI 线程后，大输出会占用 UI 时间片；通过 `max_io_requests_per_wake` / `max_output_bytes_per_wake` 分批解决；
- IO 每连接一帧会降低多客户端并发吞吐，但保证不积压，符合“吞吐量可让位于响应性”；
- render 只保留 latest snapshot，会丢失中间帧，但用户看到的是最新内容；
- `bizwen::deque` + 短锁 + event 比无锁队列更适合本项目：事件驱动、可预测、不会在 CPU 饥饿时自旋。
