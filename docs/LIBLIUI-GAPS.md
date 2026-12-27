# libliui 缺口清单（litty 终端视角）

状态：**详细缺口清单** · 2026-12-27（2026-12-28 更新验收状态）
依据：对 libliui 当前工作树与本机环境（Arch / KDE Plasma / KWin 6.8.4 /
wayland-protocols 1.50 / libghostty-vt 1.1.0）的静态分析。
注意：早期「无真实 Wayland 会话」的说明已过时；窗口、模糊、主题、Orca 与 LAP
等已在真实 KDE/KWin 会话验证（见 litty README/DESIGN/PERFORMANCE/A11Y-ORCA）。
本文不是实现计划：缺口是为终端需要而列的，是否补、何时补以各条状态为准。
文中 API 草图只是讨论用，不是 ABI 提案。

优先级定义：

- **P0**：阻塞终端 v1 核心（没有它，终端做不成或做不好）。
- **P1**：决定"美"与"原生整合"体验，v1 强烈需要。
- **P2**：打磨项，按需。
- **不做**：已决定不补的边界（见最后一节），避免被误当缺口。

## 总览

| 编号 | 缺口 | 优先级 | 现状一句话 |
|---|---|---|---|
| G1 | 公开事件源（fd watch + 定时器） | P0 · 已实现 | 已公开 `application_watch_fd` / `add_timer` / `event_source_cancel`（libliui e3a6a4b） |
| G2 | 持久 PTY 会话形态 | P0 · 已实现 | 已公开 `libliui_unix_pty_session_*` 与 `PtySession`（libliui 6f17712） |
| G3 | 逐格文本渲染入口与逐字形度量 | P0 · 已实现 | 已公开 `draw_text_cells` 与过程绘制框线/块字符（libliui 33c503c、408c1f0） |
| G4 | 合成器背景模糊协议 | P1 · libliui 侧已实现 | 已接入 `ext-background-effect-v1`，KWin 实测可见模糊（libliui 22793b4）；litty 已联动（窗口透明、默认背景不透明度 0.88、能力可用才生效，2026-12-27）；圆角模糊区域已实现（libliui 821e809 `set_background_blur_radius`，2r+1 矩形近似；litty 12px/最大化等为 0；WAYLAND_DEBUG 验证 25 个矩形，2026-12-28） |
| G5 | 文字装饰多风格与合成粗斜体 | P1 · libliui 侧已实现 | 多风格下划线 + 缺字面合成粗斜（libliui 0fec614）；litty 已映射 SGR 4:0–4:5 与粗/斜（缺面合成）并通过窗口帧验证（2026-12-27） |
| G6 | 跟随系统深浅色（portal color-scheme） | P2 · 已完成 | libliui bc7cd1a：读取并监听 `org.freedesktop.appearance` 的 `color-scheme`（0/1/2），公开 `libliui_core_color_scheme_read` / `libliui_core_application_watch_color_scheme`（C++ `Application::read_color_scheme` / `watch_color_scheme`）；假 portal（ReadOne 与旧 Read 回退、回调内取消）与真实 KDE portal 读取验证；litty 已接入（2026-12-28）：启动读取 + 运行期监听，2=浅色/0/1 或无 portal=深色默认，浅色主题与 `Terminal::set_theme`，真实 KDE portal 浅色启动、私有总线假 portal 浅→深→浅、无 portal 回退深色与 LAP 回归已验证 |
| G7 | 字体栅格化策略 | P2 · 维持现状（按需） | 灰度渲染（`FT_LOAD_TARGET_LIGHT`/`FT_RENDER_MODE_LIGHT`）+ 1/4px 水平子像素 + 1–4× 超采样；未加 gamma/stem darkening/LCD 子像素策略；当前 1.5× scale 下窗口帧清晰度与字体度量检查通过，无参考样张要求 |
| G8 | 窗口装饰绘制辅助 | P2 · 应用层满足（不做通用辅助） | 无内置装饰组件；litty 用现有 Canvas 自绘顶栏/tab/阴影（`draw_shadow_cutout` 在 CSD margin 24px、resize band 16px 绘制圆角软阴影 blur 14/黑 0.40，最大化/平铺/全屏时消失）；libliui 保持不扩通用窗口框架 |
| G9 | 高质量模糊 / backdrop 采样 | P2 · 不做（按需关闭） | Layer blur 为 9×9 近似、Material 不读 backdrop（C1 决定）；终端只使用 G4 合成器背景模糊，不做应用内玻璃卡片，不扩大 Material 边界 |
| G10 | 文本表面语义投影（World / AT-SPI） | P1 · libliui 侧已实现 | 已公开文本表面投影与 terminal 角色（libliui 381a826）；litty 已投影 terminal 节点并经 LAP 快照/真实 AT-SPI 验证；2026-12-27 修复只读 terminal 的 AT-SPI 文本滚动（libliui 7a5d7b6）；World 动作参数自描述 action_details 已加入（libliui f41f7d4），litty 为 scroll / set_text_selection 带 schema 与示例；litty 已接入两动作、terminal.status、选区高亮与复制粘贴；Orca 端到端已通过（2026-12-28，window 补 active 状态；litty docs/A11Y-ORCA.md），大文本性能见 litty docs/PERFORMANCE.md |
| G11 | 主动播报与变更合并（announce / text.changed） | P1 · 已完成 | 已公开三层 announce 入口与固定窗口 polite 合并（libliui 36e38e2）；litty 已接入 `terminal.announce`（polite/assertive）与 Agent 命令自动 polite 播报，真实 AT-SPI Announcement 事件验证且不改 World seq；Orca 真实朗读已通过（2026-12-28，Orca 51.2 debug SPEECH OUTPUT + speech-dispatcher；litty docs/A11Y-ORCA.md）；高频发布控制已完成：litty 按帧发布 World，libliui 0b259af 有界事件日志（8 MiB/32768 条，旧事件折叠进回放基线）、`events.dropped` 订阅缺口与 replay `truncated/oldest_seq`，内存回归 30,000 次 8 KiB 节点更新 RSS 稳定约 14.4 MiB |

> **最大架构差异**：无障碍（AT-SPI）与 LAP 同源共 World；G10/G11 是把这项差异发挥出来
> 并下沉到 libliui 的关键项。

**验收状态（2026-12-28）**：v1 需要的缺口已补齐（G1–G6、G10、G11，见各行/上文）；
G7 维持现状、G8 由 litty 自绘满足、G9 不做，均为按需项。应用层设置/配置层与
DSH/Node LAP 客户端为后期项，不属于本次目标。

---

## G1. 公开事件源（fd watch + 定时器）—— P0（已实现）

**状态（2026-12-27）**：已在 libliui 提交 `e3a6a4b` 补齐：公开
`libliui_core_application_watch_fd`、`libliui_core_application_add_timer`
（一次性/周期）、`libliui_core_event_source_cancel` 与 C++ 的 `EventFlag` / RAII
`EventSource`。下方“现状”保留作缺口历史记录。定向测试 `core.cpp_application`、
`core.c_abi`、`core.abi_symbols`、`core.abi_headers`、`core.abi_inventory`、
`core.llm_api_index` 通过（未跑全量）。

**现状**
- libliui 的 Linux 事件循环是单线程 sd-event；内部 `Loop` 已有
  `watch(fd, events, handler)`、`modify_watch`、`unwatch`、
  `at(when, fn)` / `after(delay, fn)` / `cancel(id)`：
  [loop.hpp](/home/wrz/jing/libliui/src/core/detail/core/loop.hpp:37)。
- 但这是**内部**实现，公开生命周期只有 `libliui_core_application_post`（线程安全地投递任务）
  和 `window_request_frame`（[application.h](/home/wrz/jing/libliui/include/libliui/core/application.h:67)）。
- 没有公开的 fd 监听或定时器；当前应用要驱动光标闪烁只能自建线程 + `post`。

**为什么终端需要**
- PTY master fd 可直接接入 sd-event，无需读线程 + 跨线程搬运；读 PTY、输入、
  渲染、LAP、portal 都在同一条事件循环里。
- 光标闪烁、平滑滚动、淡入淡出都依赖精确定时器。
- 这才是"systemd 原生整合"的真实落点。

**建议（最小形态）**
- 公开抽象事件源 API，**不暴露** epoll/sd_event 细节：
  - fd 监听：events（可读/可写）、回调、取消；
  - 定时器：一次性/周期性、回调、取消；
  - 回调都在事件循环线程运行；取消在回调内安全；应用停止后不再回调。
- 草图（仅讨论用）：

  ```c
  libliui_result libliui_core_application_watch_fd(
      libliui_core_application *app, int fd, uint32_t events,
      libliui_core_event_fn fn, void *userdata,
      libliui_core_event_source **out);
  libliui_result libliui_core_application_add_timer(
      libliui_core_application *app, uint64_t delay_ns, uint64_t interval_ns,
      libliui_core_event_fn fn, void *userdata,
      libliui_core_event_source **out);
  libliui_result libliui_core_event_source_cancel(
      libliui_core_event_source *source);
  ```

**验收**
- PTY 可读时回调触发；定时器按预期触发；回调内取消安全；
  取消后/应用停止后无回调；不引入忙轮询；无泄漏。

**风险**：公共 ABI 增加；需明确线程与生命周期约束；与 `application_post` 的语义区分
（事件源只能主线程注册，`post` 可跨线程）。

---

## G2. 持久 PTY 会话形态 —— P0（已实现）

**状态（2026-12-27）**：已在 libliui 提交 `6f17712` 补齐：
`libliui_unix_pty_session_*`（start/destroy/fd/pid/resize/signal/reap）与 C++
`native::PtySession` / `PtySessionOptions` / `PtyExit`；master fd 非阻塞，可接 G1
`application_watch_fd`。下方保留作缺口历史记录。定向测试 `unix.shell`、
`unix.abi_symbols`、`unix.abi_headers`、`core.llm_api_index` 通过（未跑全量）。

**现状**
- `libliui_unix` 有正确 PTY 原语：`posix_openpt(O_RDWR|O_NOCTTY|O_CLOEXEC|O_NONBLOCK)`、
  `grantpt/unlockpt`、`ptsname_r`、`TIOCSWINSZ` 初值；子进程 `setsid`/`TIOCSCTTY`。
- 但公开入口 `shell_run_pty` 是**一次性 run 模型**：默认 `timeout_ms=30000`、
  合并 stdout/stderr、回调借用 master fd、有捕获上限
  （[unix.hpp](/home/wrz/jing/libliui/include/libliui/unix/unix.hpp:160)）。实现是带
  20ms poll 超时的阻塞循环（[unix.cpp](/home/wrz/jing/libliui/src/unix/unix.cpp:741)）。
- unixd 的 `shell.start/poll/input/signal/stop` 已有持久会话语义
  （[UNIXD.md](/home/wrz/jing/libliui/docs/UNIXD.md:115)），但那是远端服务协议，本地没有对应
  持久 API。

**为什么终端需要**
- 终端就是持久会话：长期运行的 shell、无超时、持续双向读写、动态 resize、
  Ctrl-C/job control、子进程退出回收、输出流式消费（不能截断在 4 MiB）。

**建议**
- 在 `libliui_unix` 提供本地持久 PTY 会话：start（program/args/cwd/env/rows/cols）
  → session；非阻塞读写（部分写/背压）；resize；发信号；wait/reap；stop。
- 会话 fd 能接到 G1 的事件源上；或会话自带 poll fd，由应用事件循环驱动。
- 若决定不在 `libliui_unix` 做，终端领域库需自己实现这些原语（会重复代码，需权衡）。

**验收**
- 交互式 shell 正常；Ctrl-C/作业控制；resize 触发 `SIGWINCH`；EOF；
  退出状态；无僵尸进程；大输出不卡死、不截断；部分写处理；并发会话不互相干扰；
  子进程不继承多余 fd；信号屏蔽清理（与现有 UNIXD 细节对齐）。

**风险**：`SIGCHLD` 与多会话回收；阻塞/非阻塞边界；控制终端语义；安全（fd 清理）。

---

## G3. 逐格文本渲染入口与逐字形度量 —— P0（已实现）

**状态（2026-12-27）**：已在 libliui 提交 `33c503c` 补齐核心：`libliui_core_text_cell`、
`libliui_core_canvas_draw_text_cells` 与 C++ `core::TextCell` / `draw_text_cells`。
按 (column,row,span) 精确定位；簇在跨格内水平居中、在 cell_height 内垂直居中；
下划线/删除线/上划线覆盖整 span；复用现有 shaping/atlas 与 Canvas 变换、裁剪、透明度、
图层；度量继续用 `measure_text` / `text_metrics`。定向测试 `core.cpp_application`、
`core.canvas_core_offscreen`（本机 Wayland 会话像素：字形落格、下划线跨 span）、ABI 符号/头/
库存/LLM 索引通过。过程绘制已在 `408c1f0` 补齐：U+2500–U+257F 的 80 个
light/heavy 单线框线字符与 U+2580–U+259F 全部 32 个块元素由几何绘制；双线、虚线、
圆弧和对角线回退字体字形。离屏像素测试验证框线跨 cell、块元素落格。
下方保留原缺口记录作背景。

**现状**
- `Text` 是段落对象：create / measure / draw / hit_test / position / selection /
  caret / outline（[text.h](/home/wrz/jing/libliui/include/libliui/core/text.h:25)）；
  整段 shaping 由 HarfBuzz 完成。
- 有文本度量 `ascent/descent/line_height`
  （[canvas.h](/home/wrz/jing/libliui/include/libliui/core/canvas.h:116)、
  [canvas.h](/home/wrz/jing/libliui/include/libliui/core/canvas.h:422)）与整行宽度测量，
  但**没有逐字形位置/advance 查询，也没有逐单元格定位绘制入口**。
- Material 是受控能力：最多 4 顶点 strip、112B push constant、256B UBO、
  4 个额外纹理槽（[MATERIAL.md](/home/wrz/jing/libliui/docs/MATERIAL.md:28)），
  不适合一次提交数千单元格四边形；它不是任意几何管线。
- 内部已有字形图集：灰度覆盖率 + 彩色/位图字形（`FT_LOAD_COLOR`/BGRA）、
  水平 1/4 像素子像素定位、可选 1–4× 超采样
  （[canvas.h](/home/wrz/jing/libliui/include/libliui/core/canvas.h:426)）——资源可复用。

**为什么终端需要“美”**
- 网格对齐：宽字符占 2 格并居中；组合字符、变体选择符、emoji 落在同一簇；
  回退字体（中文）宽度不一致时仍要落在格子上。
- 每个单元格的背景、前景、粗体/斜体、装饰线、光标都要精确对齐。
- 性能：不能每格建一个 Text 对象每帧 shaping；必须批量提交、增量按脏行更新。
- 这也是“字体一前一后”真正好看的前提。

**建议（两条路，待选）**
- **A. 公开网格文本/字形批 API**：输入是“簇（UTF-8）+ 单元格列/跨列数 + 样式 +
  位置（由 cell 坐标换算）”，一次提交一批；可选的整行 shaping 支持跨格连字
  （默认开/关待决，倾向 v1 关闭）。输出可测量结果供选区/命中测试。
- **B. 在 libliui 内核里做终端专用渲染路径**（复用现有 atlas/管线），应用只喂
  终端核心的 cell 帧。改动更集中，但要防框架被终端需求塑形。
- **过程绘制 box-drawing / block 字符**：由网格渲染层按几何绘制（不依赖回退字体），
  保证像素级对齐（来自竞品调研，建议并入网格渲染设计）。**已实现**（libliui 408c1f0）
  覆盖 light/heavy 单线框线与全部块元素；双线/虚线/圆弧/对角线回退字体。

**需要一起明确的度量**
- 代表字形的 advance（确定 cell 宽）、字体 ascent/descent（已有）、
  cluster 包围盒；宽字符的 2 格居中规则由谁决定（建议终端核心给宽度，渲染层只负责放）。

**验收**
- DPR 1 / 1.25 / 1.5 / 2 下格线对齐不抖动、无缝；CJK 双宽、组合字符、emoji、
  彩色字形正确；80×24 与 300×80 场景的绘制/同步开销可测；视觉回归截图通过。

**风险**：这是会动到 libliui 公共 API 的最大项；须按 ABI 方法论、补测试与文档；
不要顺手把它做成通用文本框布局引擎。

---

## G4. 合成器背景模糊协议 —— P1（libliui 侧已实现）

**状态（2026-12-27）**：已在 libliui 提交 `22793b4` 补齐 libliui 侧：绑定 staging
`ext-background-effect-v1`，`Display` 读取 blur capability 并在能力变化时触发
重绘；窗口提供 `Window::set_background_blur(bool)` /
`background_blur_active()`（C：`libliui_core_window_set_background_blur` /
`libliui_core_window_background_blur_active`）。模糊区域为窗口内容
`(margin, margin, width, height)`（不含 CSD 阴影边距），随 resize/maximize/restore
重发；仅在窗口调用 `set_transparent(true)` 且合成器声明 blur capability 时生效；
无协议/能力时静默无效果并返回 OK；effect 对象随窗口销毁。本机 KWin 实测协议与
capability 存在，`core.background_blur_wayland` 通过；WAYLAND_DEBUG 确认
`set_blur_region` 区域，spectacle 截屏确认 Konsole 密集文本在窗口后明显模糊。
**litty 应用情况（2026-12-27）**：litty 已按自身背景不透明度联动（仅在
`background_blur_active()` 时以 0.88 绘制背景并启用 12px 圆角；
WAYLAND_DEBUG 确认 `set_blur_region`，窗口帧验证 alpha=224 与角点透明）。
**圆角模糊区域（2026-12-28）**：libliui `821e809` 新增
`libliui_core_window_set_background_blur_radius(window, radius)`：0 为整内容矩形，
>0 时以 `2*r+1` 个水平矩形（上下各 r 条 1px 条带 + 中间整宽；条带按圆方程取整左右
inset，半径 clamp 到 `min(w,h)/2`）近似圆角区域，半径变化触发区域重建，关闭模糊时
applied 半径归零。litty 每帧按 `window_corner_radius()`（激活模糊且非最大化/平铺/
全屏时 12px，否则 0）设置；WAYLAND_DEBUG 验证 `set_blur_region` 使用 25 个矩形
（上下条带 + 中间整宽），窗口帧角点 alpha 仍为 0。
**应用级视觉观感（2026-12-28）**：litty 在 KWin 下已用窗口帧/截图验证默认、
浅色与深色主题下的背景模糊与圆角效果；不同合成器未逐一验证。下方保留原缺口
记录作背景。

**现状**
- 窗口支持透明清屏与预乘 alpha swapchain
  （[window.h](/home/wrz/jing/libliui/include/libliui/core/window.h:508)），但协议清单里
  **没有**背景效果协议；`protocols/` 只有 fake-input 与 wlr-layer-shell。
- 本机 wayland-protocols 1.50 自带 staging 的
  [ext-background-effect-v1.xml](/usr/share/wayland-protocols/staging/ext-background-effect/ext-background-effect-v1.xml)；
  本机 KWin 6.8.4 的 `libkwin` 含 `ext_background_effect` 字符串。
- KWin 6.7 起移除了旧的 `org_kde_kwin_blur`，由上游协议取代
  （[KWin 提交 7f9e0aa1](https://invent.kde.org/plasma/kwin/-/commit/7f9e0aa1cd2c2ab4fea1097800893b6f780089eb)）。

**为什么终端需要**
- “毛玻璃/亚克力”只能由合成器模糊窗口后面的桌面；自绘模糊做不到。
- 透明没有模糊只是“能看见后面”，有模糊才是“好看的玻璃感”。

**建议**
- 绑定 `ext_background_effect_manager_v1`，读取 blur capability；
  每个 toplevel 表面创建 effect 对象，设置模糊区域（整窗或圆角区域）。
  **已实现**（libliui 22793b4；当前区域为整个窗口内容矩形）。
- 处理 capability 消失/变化；不支持时静默退化为纯透明。**已实现**。
- 窗口 API 建议（内部能力接口，不是用户设置）：`window_set_background_blur(window, bool)`（区域参数可选）。**已实现** `set_background_blur`。
- 与背景不透明度联动：完全不透明时不应请求模糊。**libliui 侧已用
  transparent 标志门控**；litty 需按自身背景不透明度调用（背景 100% 不透明时
  不请求）。

**验收**
- 真实 KWin 会话中可见模糊；无协议时无报错、无效果；启用/停用逻辑正确（由能力与不透明度自动驱动）；
  最大化/还原/缩放后区域正确；日志可诊断。

**风险**：staging 协议仍可能变动；不同合成器支持不一；需能力检测。

---

## G5. 文字装饰多风格与合成粗斜体 —— P1（libliui 侧已实现）

**状态（2026-12-27）**：已在 libliui 提交 `0fec614` 补齐 libliui 侧：
`libliui_text_underline_style`（single=1/double=2/curly=3/dotted=4/dashed=5，
对应 SGR 4:1–4:5）与 `libliui_text_style.underline_style`（0/缺省=单线，旧
struct_size 仍合法）；只有 underline 使用该样式，strikethrough/overline 仍单实线。
缺真实斜体/粗体字面时自动合成：约 12° 剪切 + FreeType embolden，仅影响字形轮廓/
图集与文本轮廓 Path，不改变 shaping advance、布局、命中、选区或光标；颜色/位图
字形不合成；JetBrains Mono 真实 Italic/SemiBold 不受影响，Noto Sans Mono CJK SC
无斜体时自动合成斜体。验证：`core.cpp_application`（样式值/旧尺寸、JetBrains 与
CJK 合成元数据）、`core.canvas_core_offscreen`（五种下划线图案像素、合成粗体墨量
+≥10%、合成斜体 centroid 右移 >1px）、`core.xun_draw`、ABI/索引通过；临时 PPM
样张人工确认 SGR 4:1–4:5 与 CJK 合成样例（转储代码已移除）。
**litty 应用情况（2026-12-27）**：litty 已把 VT SGR 4:0–4:5 与 bold/italic
（缺面合成）映射到这些样式，并经 LAP 窗口帧验证；OpenType 特性选择（默认关连字/`zero`
等）未实现，留作后续。下方保留原缺口记录作背景。

**现状**
- 文本样式标志只有 bold / underline / strikethrough / overline / italic + weight +
  family + line_height + letter_spacing + decoration_color + decoration_thickness
  （[canvas.h](/home/wrz/jing/libliui/include/libliui/core/canvas.h:101)）；装饰是**单线**。
- 斜体由 Fontconfig 选真实字面，**不做合成倾斜**（[CANVAS-CONTRACT.md](/home/wrz/jing/libliui/docs/CANVAS-CONTRACT.md:60)）；
  没有合成粗体。
- JetBrains Mono 自带真实 Italic/Bold Italic，默认字体不受影响；但中文回退字体或
  其他回退字体可能缺斜体/粗体。

**为什么终端需要**
- 终端要表达 SGR 4:1–4:5（单线/双线/波浪/点线/虚线）与独立颜色的装饰。
- TUI（vim diff、git、ls 高亮）大量依赖粗体/斜体/暗淡；回退字体没有对应字面时，
  没有合成就会“样式丢失”。

**建议**
- 装饰样式枚举（solid / double / curly / dotted / dashed）+ 位置/粗细覆盖；
  可作为 G3 网格 API 的一部分，或先由终端应用用 Path 自绘（需要 G3 给出位置）。
  **已实现**（libliui 0fec614；粗细覆盖沿用 decoration_thickness，位置沿用字体度量）。
- 合成粗体/斜体：缺字面时自动生效（内部行为，不暴露开关）。**已实现**（libliui 0fec614）。
- OpenType 特性选择（如默认关连字、`zero` 等）若需要，也在这里一次想清楚。
  **未实现**，留作后续。

**验收**
- SGR 4:1–4:5 截图对比；缺斜体字体的测试样张；默认字体不受影响；
  IME/选区/光标不受影响。

---

## G6. 跟随系统深浅色（portal color-scheme） —— P2

**状态（2026-12-28）**：libliui 侧已实现（`bc7cd1a`）：`Appearance.color_scheme`
读取与 `SettingChanged` 监听；公开读取与 Application 监听 API（仅 color-scheme
变化回调，库不自动切换主题）；`core.color_scheme_api` 与
`core.color_scheme_portal`（`dbus-run-session` 假 portal，含旧 `Read` 回退与回调内
取消）通过，真实 KDE portal 读到 `color-scheme=2`（未切换系统主题）。**litty 已接入
（2026-12-28）**：启动读取 `Application::read_color_scheme()` 选择内置浅色/深色主题，
`Application::watch_color_scheme()` 监听运行期切换，`Terminal::set_theme` 重设终端配色
并保留会话/回滚；真实 KDE portal 浅色启动、私有 D-Bus 假 portal 浅→深→浅、无 portal
回退深色与浅色下 LAP `terminal.status`/echo 回归通过；单测覆盖 `theme_for_scheme`、
运行期 `set_theme` 与 SGR 调色板重新解析。

**现状**
- 只读 `org.freedesktop.appearance` 的 `reduced-motion` 与 `contrast`
  （[system_appearance.cpp](/home/wrz/jing/libliui/src/core/detail/core/system_appearance.cpp:52)）；
  没有读 `color-scheme`（0=无偏好 / 1=暗 / 2=亮）。

**为什么终端需要**
- “打开就好看、默认跟随系统”的最自然实现；不需要设置面板。
- 是否启用自动深浅由产品决定（可固定一套默认主题）。

**建议**：读取并监听 `color-scheme`，提供当前值给应用；应用据此切换内置主题。

**验收**：portal 假服务测试 + KWin 真实切换验证；reduced-motion 行为不受影响。

---

## G7. 字体栅格化策略 —— P2

**状态（2026-12-28）**：维持现状（按需）。当前使用灰度渲染
（`FT_LOAD_TARGET_LIGHT`/`FT_RENDER_MODE_LIGHT`）+ 1/4px 水平子像素 + 1–4× 超采样；
未增加 gamma、stem darkening、LCD 子像素等策略。litty 在 1.5× scale 下窗口帧
文本清晰、格线与度量一致；没有参考样张的明确要求，v1 不将其作为阻塞缺口，
后续按需另开调校。

**现状**
- 灰度抗锯齿 `FT_RENDER_MODE_LIGHT`；水平 1/4 像素子像素定位
  （[atlas.cpp](/home/wrz/jing/libliui/src/core/detail/text/atlas.cpp:198)）；
  `set_text_oversample`（1–4×，[canvas.h](/home/wrz/jing/libliui/include/libliui/core/canvas.h:426)）已在。
- 没有 hinting、gamma、stem darkening、LCD 子像素抗锯齿等策略；默认固定。

**为什么终端需要**
- 终端是“字为主”的界面，字形的清晰/润泽/均匀度直接决定“美”；不同字体在
  不同 DPR 下的最优策略不同。

**建议**：由 libliui 定一组好默认（内部策略，不是用户选项）；
可选做“轻 hinting/无 hinting”“stem darkening”“gamma”“对比度”。LCD 子像素
与灰度之间要权衡（彩色边缘 vs 清晰度）。

**验收**：1×/2×/分数缩放下与参考渲染对比；字体度量不变；无性能回退。

---

## G8. 窗口装饰绘制辅助 —— P2

**状态（2026-12-28）**：应用层满足。窗口形态已定为 CSD 自绘顶栏（tab + 窗口控制）
与底栏；litty 已用现有 Canvas 自绘圆角、阴影（`draw_shadow_cutout`）、顶栏/tab 等，
libliui 不新增通用标题栏/装饰绘制组件，避免把终端窗口框架下沉进核心。

**现状**
- 有 `set_shadow(margin, resize_border)`（[window.h](/home/wrz/jing/libliui/include/libliui/core/window.h:497)）
  与透明清屏；CSD 模式走 `xdg-decoration`。
- 没有内置的标题栏/装饰绘制组件；圆角、阴影本体、描边需应用自己画。

**为什么终端需要**
- 若默认做成“无标题栏、内容即窗口”，就不需要装饰（终端自己画圆角/阴影即可）。
- 若要做极简自绘标题栏，缺一套一致的绘制辅助。

**建议**：先定窗口形态（待决）。若做标题栏，提供最小 CSD 绘制辅助或在终端应用里画；
不把它做成通用窗口框架。

---

## G9. 高质量模糊 / backdrop 采样 —— P2（按需）

**状态（2026-12-28）**：不做（按需关闭）。终端背景模糊走 G4 合成器路径（已在
KWin 实测），当前不做应用内玻璃卡片/backdrop 采样；Material 不读其他 Layer 的
C1 边界保持不变。

**现状**
- Layer blur 是 9×9 2D 近似（[CANVAS-CONTRACT.md](/home/wrz/jing/libliui/docs/CANVAS-CONTRACT.md:80)），
  大半径/大面积质量一般。
- Material 不能直接读 backdrop 或其他 Layer（C1 决策，[MATERIAL-C-DECISIONS.md](/home/wrz/jing/libliui/docs/MATERIAL-C-DECISIONS.md:10)）：
  “玻璃卡片覆盖在内容上”做不了。

**为什么终端需要**
- 窗口背景模糊走 G4 合成器即可；只有“自绘氛围层/玻璃卡片”才需要这个。
- 终端若不做玻璃卡片，此项可不动。

**建议**：按样张需要再决定；不要为了特效扩大 Material 边界。

---

## G10. 文本表面语义投影（World / AT-SPI）—— P1（libliui 侧已实现）

**状态（2026-12-27）**：已在 libliui 提交 `381a826` 补齐 libliui 侧：
`libliui_agency_text_surface_measure/_project/_offset/_position`
（`include/libliui/agency/text_surface.h`）把可见窗口的 cell 簇投影为 terminal
World 节点：`value` 以 `\n` 连接行、逐码点 `text.rects`（宽字符/组合/emoji
簇共享跨列矩形，补位空格每列一个，换行为行尾零宽矩形）、`caret`/`anchor` 为
UTF-8 字节偏移（须在码点边界），并提供 cell ↔ 字节偏移双向映射。
节点固定 `role="terminal"`、置 `HAS_TEXT`、默认只读；上限 16 MiB / 4,194,304
码点 / 列 1,048,575，只投影可见窗口。角色 `terminal` 已贯通
`LIBLIUI_UI_A11Y_ROLE_TERMINAL` 与 AT-SPI role 60。定向测试
`agency.text_surface` 覆盖几何/校验/滚动/重复发布；`agency.atspi` 用投影生成
Terminal，经真实 AT-SPI 总线验证 terminal 角色、宽/组合字符矩形、caret/选区与
文本内容（验证通过，未跑全量）。**Orca 端到端（2026-12-28）**：litty 通过（Orca 51.2；
窗口补 AT-SPI active 状态；见 litty docs/A11Y-ORCA.md）。性能基线与长跑（见 litty
docs/PERFORMANCE.md）已完成。下方保留原缺口记录作背景。

**动作自描述（2026-12-27）**：libliui `f41f7d4` 为 World 动作补齐
`action_details`（与命令同构的 description + arguments JSON Schema + example；
校验名字匹配已声明 actions 且唯一、arguments 为 JSON 对象、旧 struct_size 兼容）。
litty 已为 `scroll` / `set_text_selection` 提供 schema 与示例，经 LAP
`observe.snapshot` 检查及两动作回归验证（bash 会话）。

**现状**
- libliui 的 AT-SPI 桥已能把 World 节点的 role/state/value、caret/anchor、actions 与
  `text.rects`（每字符矩形）投到 AT-SPI 的 Text 接口
  （[AGENCY-AT-MAPPING.md](/home/wrz/jing/libliui/docs/AGENCY-AT-MAPPING.md:28)、
  [agency.h](/home/wrz/jing/libliui/include/libliui/agency/agency.h:66)）。
- 角色表有 `text_field`/`text_area`（→ AT-SPI `text`），**没有 `terminal` 角色**
  （[AGENCY-AT-MAPPING.md](/home/wrz/jing/libliui/docs/AGENCY-AT-MAPPING.md:40)）。
- 但没有通用的“文本表面（行/字符/单元格/光标/选区）→ World 文本节点 + 文本矩形”投影模块：
  每个应用要自己拼 `value`、`text.rects`、caret/anchor 与 actions。

**为什么终端需要（也是最大差异化）**
- 终端屏幕要作为可访问文本对象：屏幕阅读器能读内容、光标、选区与字符范围几何；
  Agent 通过 LAP 读同一份语义。
- 宽字符（占 2 格）、组合字符、emoji 的“码点 ↔ 单元格 ↔ 像素矩形”映射必须稳定；
  回滚视图滚动时 value/caret/selection 同步变化。
- 大屏幕/回滚文本的偏移与分段：不能每次整屏返回巨大字符串与每字符矩形。
- 结构角色（terminal）与只读语义（读屏可读，写入走输入意图）。

**建议（下沉到 libliui 通用能力）**
- 提供通用的文本表面投影辅助（例如放在 `libliui_agency`）：输入“可见行文本 +
  每码点矩形 + 光标/选区 + 动作名”，输出 World 节点描述与增量更新策略。
  **已实现**（libliui 381a826）。
- 角色表补 `terminal`（AT-SPI2 有该角色 `ATSPI_ROLE_TERMINAL`，
  [atspi-constants.h](/usr/include/at-spi-2.0/atspi/atspi-constants.h:1575)），
  或明确用 `text_area` 的等价语义并实测读屏器行为。**已实现** terminal 角色。
- 与 G3 一起定 geometry 契约：cell ↔ 码点 ↔ 像素矩形；单元测试覆盖宽字符、组合字符、emoji、
  选区偏移和滚动后的值更新。**已实现并测试**（宽/组合/emoji/滚动/偏移往返）。

**验收**
- Orca 能读出屏幕文本、光标位置与选区；键盘移动/选择有正确反馈；大文本不阻塞；
  AT-SPI 与 LAP 快照内容一致（同一个 World）。

---

## G11. 主动播报与变更合并（announcement / text.changed）—— P1（libliui 侧已实现）

**状态（2026-12-27）**：已在 libliui 提交 `36e38e2` 补齐 libliui 侧：无障碍桥新增
`libliui_ui_a11y_announce`（AT-SPI `Announcement` 信号，politeness 1/2），
World 适配器与宿主分别提供 `libliui_agency_atspi_announce` /
`libliui_agency_host_announce`。策略在桥内按目标对象实现：polite 在固定时间窗
（`libliui_ui_a11y_desc.announce_window_ms`，缺省 100 ms、最大 60000 ms）内合并，
最后一条胜出、窗口结束发一次；assertive 立即发出；窗口由桥的 sd-event 定时器驱动。
公告不改变 World/World seq/LAP 事件；消息须为非空合法 UTF-8 且 ≤4096 字节。
真实 AT-SPI 测试验证 50 条 polite + 1 条 assertive 只收到 2 条事件且最终消息不丢；
`ui.a11y_announce_api`/`agency.atspi_api`/`agency_host.c_abi` 覆盖参数与旧描述符兼容。
**litty 应用情况（2026-12-27）**：litty 通过 `terminal.announce`（polite/assertive）
与 Agent `terminal.run` 的自动 polite 播报接入；真实 AT-SPI 监听器验证公告事件、
politeness 且不改 World seq。**Orca 端到端（2026-12-28）**：litty 的标题、终端当前行、
polite/assertive 公告、Agent 自动播报与后台标签公告均被 Orca 51.2 朗读，并经本地
speech-dispatcher 送达 TTS 层（见 litty docs/A11Y-ORCA.md）。**高频发布控制
（2026-12-28）**：litty 的 World 发布在帧回调内按帧执行（实测 600k 行输出 4s 内只产生
35 条 `node.changed`，约 9 条/s；窗口被遮挡时 Wayland 无帧回调）；libliui `0b259af`
将事件日志改为有界（8 MiB/32768 条）并把旧事件折叠进回放基线，`observe.subscribe`
游标落后时发送 `events.dropped`，`time.control replay` 增加 `truncated/oldest_seq`；
30,000 次 8 KiB 节点更新 RSS 稳定约 14.4 MiB（seq=30002）。性能基线与长跑见
litty docs/PERFORMANCE.md。
下方保留原缺口记录作背景。

**现状**
- LAP 已有 `observe.subscribe` 与事件类型（含 `text.changed`，按 `seq` 排序）
  （[AGENCY-PROTOCOL.md](/home/wrz/jing/libliui/docs/AGENCY-PROTOCOL.md:457)）。
- 在公开头与文档中未找到主动播报/公告（announce / live region）API；
  也没有通用的“文本变更合并/节流”策略。

**为什么终端需要**
- 读屏器场景要“新输出朗读”，高频输出要合并而不是每字符播报；光标/标题/模式变化也要通知。
- Agent 订阅同样需要节流与稳定快照（高频 `text.changed` 不能淹没 LAP 连接）。
- 这是无障碍与 LAP“充分发挥”的公共底座，应用层各自实现会不一致。

**建议**
- libliui 无障碍桥提供 announce/公告入口，并规定合并/节流策略；或由 World 提供统一的
  text.changed 增量事件，由 AT-SPI 桥与 LAP 订阅共用。**已实现前者**（libliui 36e38e2）。
- 默认策略：高频输出合并到固定时间窗；动作/模式变化即时；受 reduced-motion/用户偏好影响。
  **已实现**固定窗口 polite 合并（last wins）与 assertive 立即；偏好由应用/宿主选择窗口。

**验收**
- 高频输出下 AT-SPI 与 LAP 事件数量受控、最终状态不丢；Orca 朗读合理；
  订阅端“先快照后订阅、丢弃旧 seq”可正常使用。

---

## 明确不补 / 已决定不做

- **字体文件加载 API**（`FcConfigAppFontAdd*`）：已决定依赖系统字体包
  （Arch：`ttf-jetbrains-mono`、`noto-fonts-cjk`），不随应用分发字体；不补。
- **PipeWire 默认依赖**：不进终端默认依赖；libliui 的 media 模块是可选且默认 OFF。
  可听提示音/内嵌媒体以后若需要再议。
- **systemd 单元 / per-window scope / journald 记录终端内容**：不做。
- **Material 任意几何 / backdrop**：不扩（保持 C1/C3 边界）。
- **配置系统、选项解析、设置 UI**：不属于 libliui 框架，属终端应用层（后期能力，初期不做）；
  框架侧不提供。
- **X11 / XWayland / OpenGL 回退 / 多平台**：不做。
- **终端功能**（标签页、分屏、会话恢复、图形协议、搜索……）：属于应用层需求，
  不是 libliui 缺口。

## 不算缺口、已具备的能力

- VT 语义与输入编码：由系统包 `libghostty-vt`（1.1.0，MIT）提供——解析/状态机、UTF-8/宽字符、
  键鼠/粘贴编码、选择/搜索、Unicode 数据等；**不重复开发**，也不作为 libliui 缺口。
- PTY 原语（`posix_openpt`/`ptsname_r`/`TIOCSWINSZ`/`setsid`/`TIOCSCTTY`）。
- 透明窗口、预乘 alpha、CSD 阴影边距、`set_text_oversample`、文本 shaping、
  彩色字形、色彩管理（P3/scRGB/PQ 路径）、主题系统、motion 原语
  （Bezier/Spring/AnimatedValue）、`Application::post`、LAP（World/Session/Grant/
  observe/act/input.inject/render.snapshot）、IME（text-input-v3）与剪贴板。
- 字体链：`libliui_core_font_desc` 的 latin/cjk 槽可显式设置
  “JetBrains Mono + Noto Sans Mono CJK SC”。
- AT-SPI/World 已有基础：节点 role/state/value、caret/anchor、actions、`text.rects`、
  text 选区/滚动请求回 World（[AGENCY-AT-MAPPING.md](/home/wrz/jing/libliui/docs/AGENCY-AT-MAPPING.md:77)）；
  LAP 有 `observe.subscribe`（含 `text.changed`）。

## 下沉 vs 应用层（哪些该进 libliui）

**下沉进 libliui（其他应用也受益）**
- G1 事件源、G2 持久 PTY（`libliui_unix`）、G3 网格文本渲染与度量（Canvas/text）、
  G4 合成器背景模糊（window）、G5 装饰/合成粗斜（text）、G10 文本表面语义投影、
  G11 播报/变更合并（agency/atspi）；G6 已补齐；G7 维持现状、G8 由 litty 自绘满足、
  G9 不做（见各行状态）。

**留在终端应用/领域层（不污染框架）**
- VT 封装与终端屏幕模型、主题/ANSI 调色板默认值、设置/配置解析与默认值表（后期）、
  选择/复制粘贴、滚动条、shell 集成、LAP 终端 World 的具体 schema 与动作映射、
  快捷键绑定、TERM/terminfo 与启动参数。

**判断标准**：只有终端需要且与终端语义强相关 → 应用/领域层；若是“通用能力的一次具体使用”
（事件循环、PTY、网格文本、文本无障碍投影）→ 下沉。

## 建议的补齐顺序（供讨论，非计划）

1. **G1 事件源** —— 已实现（libliui e3a6a4b）；解锁 PTY 与动画的原生接线。
2. **G2 持久 PTY 会话** —— 已实现（libliui 6f17712）。
3. **G3 逐格文本渲染与度量** —— 已实现（libliui 33c503c、408c1f0，含过程绘制框线/块字符）；
   **G10/G11 的投影设计应与 G3 一起确定**。
4. **G10/G11 文本表面语义投影与播报/变更合并** —— 两者的 libliui 侧均已实现
   （G10：libliui 381a826；G11：libliui 36e38e2）；litty 已用 G10 投影 terminal
   节点并经 LAP 与真实 AT-SPI 验证（含 Agent 直接 PTY 接口的输入/输出投影）；
   选区/滚动 World 动作、复制粘贴与 AT-SPI 选区读取已接入；G11 已接入
   `terminal.announce` 与 Agent 命令播报；Orca 端到端已验证（litty docs/A11Y-ORCA.md）；
   LAP 高频发布控制已完成（litty 按帧发布 + libliui 0b259af 有界事件日志/订阅缺口/
   replay 截断）；性能基线与长跑见 litty docs/PERFORMANCE.md。
5. **G4 背景模糊协议** —— libliui 侧已实现（libliui 22793b4）；litty 已做透明与
   默认不透明度联动（2026-12-27，KWin 协议请求与窗口帧 alpha 验证）；圆角模糊区域
   已实现（libliui 821e809；2026-12-28，WAYLAND_DEBUG 验证 25 个矩形）。
6. **G5 装饰/合成粗斜** —— libliui 侧已实现（libliui 0fec614）；litty 已完成
   SGR 映射与窗口帧验证（2026-12-27）。**G6 color-scheme** libliui 侧已实现
   （libliui bc7cd1a，公开读取/监听 API），litty 已接入（2026-12-28，浅色主题与
   运行期切换验证）。
7. **G7–G9** —— G7 维持现状（按需）；G8 由 litty 自绘满足；G9 不做（终端仅用
   G4 合成器模糊，不做玻璃卡片）。

## 进一步验证项（非 v1 阻塞，2026-12-28 状态）

- G4：KWin 6.8.4 实测可见模糊与能力检测通过（libliui 22793b4；圆角模糊区域
  libliui 821e809、WAYLAND_DEBUG 25 个矩形）；不同合成器的观感未逐一验证。
- G3：litty 在 1.5× scale 下窗口帧的文本清晰度与格线对齐通过；1.25× 专项对比未做；
  字体度量不变由文本/布局测试覆盖。
- 中文 IME 预编辑：LAP text/ime 注入与窗口帧下划线验证（2026-12-27）；真实物理
  输入法端到端未测。
- 应用层长跑：30s/阶段长跑、World 事件日志内存回归（30,000 次 8 KiB 更新稳定约
  14.4 MiB）、主题与 Orca 抓帧验证通过；小时级、帧调度抖动、多客户端并发未覆盖；
  `render.snapshot` 首个抓帧可能滞后一帧（已在文档记录）。

---

参考文件：
[loop.hpp](/home/wrz/jing/libliui/src/core/detail/core/loop.hpp:37)、
[application.h](/home/wrz/jing/libliui/include/libliui/core/application.h:67)、
[unix.hpp](/home/wrz/jing/libliui/include/libliui/unix/unix.hpp:160)、
[unix.cpp](/home/wrz/jing/libliui/src/unix/unix.cpp:741)、
[text.h](/home/wrz/jing/libliui/include/libliui/core/text.h:25)、
[canvas.h](/home/wrz/jing/libliui/include/libliui/core/canvas.h:101)、
[MATERIAL.md](/home/wrz/jing/libliui/docs/MATERIAL.md:28)、
[window.h](/home/wrz/jing/libliui/include/libliui/core/window.h:497)、
[fonts.cpp](/home/wrz/jing/libliui/src/core/detail/text/fonts.cpp:35)、
[system_appearance.cpp](/home/wrz/jing/libliui/src/core/detail/core/system_appearance.cpp:52)、
[PLATFORMS.md](/home/wrz/jing/libliui/docs/PLATFORMS.md:53)、
[MEDIA-PIPELINE.md](/home/wrz/jing/libliui/docs/MEDIA-PIPELINE.md:8)。
