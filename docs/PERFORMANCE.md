# 性能与长跑基线（2026-12-28）

本文件记录 litty 首轮性能/长跑验收的方法、结果和已发现并修复的问题。
复现脚本：[tools/bench_lap.py](../tools/bench_lap.py)（仅依赖 Python 标准库与 LAP Unix socket）。

## 环境

- 机器：Intel Core Ultra 7 270K Plus；Arch Linux；内核 7.3.9-x64v3-xanmod-custom。
- 桌面：KDE Plasma / Wayland（KWin 6.8.4）；Intel ARL 显卡（Mesa radv Vulkan）。
- litty：960×600 逻辑窗口，scale 1.5（窗口帧 1440×900），默认字体/主题，bash 会话，
  `./build/litty --agency-auto-allow /run/user/1000/litty-debug.sock`。
- 时间：2026-12-28；单机单次测量，未做重复统计。

## 方法

```sh
python3 tools/bench_lap.py --socket /run/user/1000/litty-debug.sock --pid "$(pgrep -x litty)"
```

- 空闲 CPU：`/proc/<pid>/stat` 的 utime+stime 差值 / 采样时长，分别在无客户端与已连接
  （空闲）时采样 3–4 秒。
- `hello`：`session.hello` 请求到响应的耗时（首个连接，包含空闲慢 tick 的接纳延迟）。
- `terminal.status`：30 次请求-响应往返（p50/p95/max）。
- 按键回显：LAP `input.inject` 注入 `q` 并按 release，直到 `observe.snapshot` 的可见
  terminal 值最后一行出现回显（提示符本身不含 `q`），15 次；随后 Backspace 清空。
- 输出吞吐：`seq 1 N; echo SEQ-DONE-$((N + 1))`，轮询直到可见值出现 `SEQ-DONE-<N+1>`
  （shell 展开避免命令回显误判完成）。
- 长输出：`for i in $(seq 1 80); do seq 1 8000; sleep 0.05; done; echo LONGRUN-$((76 + 1))`
  （640,000 行，约 5 秒）；期间每 0.25 秒采样 RSS；完成后再等 1 秒读取最终值。
- 回滚与内存：`terminal.status` 的 `scrollback_rows`/`total_rows`、`/proc/<pid>/status`
  的 VmRSS/VmHWM。

## 结果（最终构建，回滚预算 10 MiB）

| 项目 | 结果 |
| --- | --- |
| 空闲 CPU（无客户端，LAP 开启） | 0.25% |
| 空闲 CPU（无 LAP / LAP 无客户端，另测） | 0.17% / 0.25–0.5% |
| 首个 `session.hello` | ~48 ms |
| 空闲 CPU（客户端已连接） | 1.33%（长输出后 1.67%） |
| `terminal.status` 往返 | p50 17.2 ms · p95 17.3 ms · max 17.3 ms |
| 按键回显（inject → 可见） | p50 22.5 ms · p95 22.6 ms · max 22.6 ms |
| `seq 1 100000` | 0.13 s（~763k 行/s）；scrollback 11,249 行；RSS 67.0 → 77.9 MB |
| `seq 1 500000` | 0.36 s（~1.37M 行/s）；scrollback 11,285 行；RSS 77.9 → 80.5 MB |
| 长输出 640,000 行 | 5.13 s；scrollback 11,277 行；RSS 80.5 → max/final 84.8 MB（HWM 84.8） |

`seq 1 100000` 的 0.11–0.13 s 与 `seq 1 500000` 的 0.24–0.36 s 为多次运行范围；
回滚行数在 103 列、10 MiB 字节预算下约 11,250 行（页粒度估算）。

## 长跑验收（2026-12-28）

工具：`python3 tools/longrun_check.py --socket SOCKET --pid PID --seconds 30
--churn 20`（同一 litty 实例，bash 会话，auto-allow）。

- 基线：RSS 63,688 kB、HWM 63,688 kB、fd 41、线程 6；i915 fdinfo
  `drm-total-system0` 86,188 KiB；空闲 `terminal.status` 17.2ms。
- 阶段 1（主标签持续输出）：`for` 300 轮 × 1000 行 = 300k 行、31.9s；RSS 峰值
  76,488 kB，HWM 76,488 kB；DRM 峰值 88,240 KiB；fd 41、线程 6 保持不变；
  负载中 `terminal.status` p50 10.1ms / max 10.3ms（31 次采样）。
- 阶段 2（Agent 标签 open/exit 循环 20 次）：RSS 76,488 → 77,876 kB（+1.4MB，
  分配器保留），fd 41 → 41、线程 6 → 6、DRM 88,240 → 88,240 KiB 均无增长。
- 阶段 3（两个后台 Agent 标签同时持续输出）：RSS 峰值 98,708 kB、fd 峰值 43；
  关闭两个标签后 RSS 回落到 78,624 kB（HWM 97,520 kB），fd 回到 41，DRM 仍
  88,240 KiB。
- 收尾：空闲 `status` 17.2ms；LAP 客户端保持连接时空闲 CPU 1.67%（16ms tick）。

结论：30s 级长跑下 RSS 随回滚/渲染缓冲有界波动并可回落，无 fd、线程或 i915 DRM
客户端内存增长；标签开关不泄漏会话/PTY/World 节点；负载下 LAP 交互保持约 10ms。

## 本轮发现并修复

1. **libliui 定时器默认 250ms 松弛**：`Loop::at` 给 `sd_event_add_time` 传 `accuracy=0`，
   systemd 按默认 250ms 定时器松弛调度，导致 16ms 的 World tick 实际约 250ms 一次——
   `terminal.status` 往返 250ms、首个 hello 约 500ms、`lap capture` 很慢。
   修复：accuracy 改为 1ms（libliui `ac99817`）；`core.cpp_application` 增加 1ms 周期
   定时器精度回归（3 个周期 <150ms，旧值约 750ms）。修复后 status 17ms、首 hello ~48ms。
2. **空闲 CPU 与 tick 频率**：准确的 16ms tick 在空闲时约占 1–2%（单核），主要开销是
   每次 `agency_host_tick` 的 AT-SPI sync（约 0.13ms）与循环唤醒。litty 改为双定时器：
   空闲 64ms；存在 LAP 客户端、Agent 活动或待审批时切换到 16ms，通过 `post` 任务安全
   销毁快速定时器。空闲 CPU 降到 0.25%（有 LAP 无客户端）/ 0.17%（无 LAP）。
   **2027-01-02 LAP 0.3 更新**：在双定时器之外增加 server `fd_listener` + `watch_fd` +
   `post` 合并驱动，socket 读写与订阅推送由 sd_event 即时唤醒，不再等 16/64ms tick。
   虚拟 KWin 实测 `input.inject` 平均 RTT 0.26ms、`terminal.status` 往返约 0.5–3.5ms。
3. **回滚默认值过小**：libghostty-vt 默认 `SCROLLBACK_MAX_BYTES = 10,000` 字节（页粒度
   下仅约 550 行）；终端不可接受。litty 设为 10 MiB（Ghostty 默认），103 列约 11,250 行；
   单测 `test_scrollback_budget` 覆盖 3000 行历史保留。

## World 事件日志有界（2026-12-28，libliui 0b259af）

- 问题：`World::events_` 无界；终端每帧 `node.changed` 携带完整节点 JSON，持续输出
  会随事件数增长内存（G11 高频发布控制的剩余项）。
- 修复：事件日志按约 8 MiB 序列化预算 / 32768 条裁剪，旧事件折叠进回放基线；
  `observe.subscribe` 游标落后时发送 `events.dropped`，`time.control replay` 增加
  `truncated/oldest_seq`，旧事件仍可经基线与保留事件重建快照。
- 实测（临时 C ABI 程序，8 KiB 节点值更新）：30,000 次更新 RSS 从约 14.3 MiB 稳定在
  14.4 MiB（seq=30002），不再随更新数增长。
- litty 发布仍按帧：600k 行输出约 4s 内只产生 35 条 `node.changed`（约 9 条/s；
  窗口被遮挡时 Wayland 无帧回调，事件更少）。

## 备注与尚未覆盖

- 单机单次结果，受桌面/其他进程影响；scale 1.5、bash、默认主题。
- 有 LAP 客户端连接时保持 16ms 快 tick（保即时性），空闲 CPU ~1.3–1.7%（单核）；
  后续可在 World 未变化时跳过 AT-SPI sync，或把 server/AT-SPI 改成事件驱动进一步降低。
- 长跑已覆盖 30s/phase、300k 行持续输出、20 次标签开关与双后台标签；World 事件
  日志已加 8 MiB/32768 条上限（见上节，内存回归在 libliui C ABI 层完成）；i915 DRM
  内存通过 `/proc/<pid>/fdinfo` 观测（88,240 KiB 稳定）。分钟/小时级、帧调度抖动、
  IME/读屏并发、多客户端并发仍尚未覆盖。
- 回滚行数随列数/样式密度变化（页粒度）；10 MiB 是字节预算而非固定行数。
- 本轮未重新测 `lap capture` 与 PNG 渲染耗时；`render.snapshot` 仍可能返回上一帧
  （内容变化后先丢弃一帧再比较）。
