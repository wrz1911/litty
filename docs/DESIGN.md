# litty 产品理念设计文档

状态：**理念稿 + 首版骨架实现中**（2026-12-27 首版落地，见 §8），尚未完成全部 v1。
载体：基于 libliui（Vulkan 原生图像与交互框架）的终端应用。
参考：kitty、Kwi、Ghostty（复用其 libghostty-vt）。
产品名：**litty**（文中简称"本终端"）。

---

## 0. 一句话定位

> **一个打开就好看的终端：默认零配置、默认正确、Wayland 与 Vulkan 原生，架构级原生支持无障碍（AT-SPI）与 Agent 操作（LAP）。**

用户只需要知道一件事：打开它，它很好看，而且能用。其余一切（UTF-8、shell 兼容性、
滚动长度、内存、字体回退、渲染后端）都是产品内部要保证的事，不进用户的脑子。

它同时是 **libliui 的真实验证场**：用真实可用的终端去检验 libliui 的窗口、Canvas、
文字、色彩管理、LAP/AT-SPI、事件循环与稳定性，并把发现回灌为缺口与回归测试。

最大差异不是功能清单，而是**系统架构级原生支持无障碍（AT-SPI）与 LAP，且二者同源**：
渲染、读屏器、Agent 共享同一份终端语义。

---

## 1. 产品理念（不可妥协的原则）

**总纲：极简。** 极简不等于功能少，而是**用户默认不需要处理的事情少**。别人终端里
眼花缭乱的配置项、面板和开关，大多只是实现复杂度的外溢；本终端的复杂度全部留在后台，
用默认值与自动化验收兜底。但极简不等于剥夺选择：**设置作为可选覆盖入口保留**——愿意改
的人能改到兼容性细节；默认值永远是完整可用的最佳体验。任何参数如果经常需要改，首先
说明默认值没设计好：先改默认值，而不是要求用户配置。
**可配置性不是初期目标，是后期能力**：初期只做默认值与零配置体验，不实现设置系统。

**原生默认打开**：一项能力要不要支持由产品决定；一旦支持，就**原生内置并默认启用**，
不暴露"启用/禁用"开关。哪怕多数用户一辈子用不到，也按默认开存在——用户不需要学习，
需要时它就在（Konsole 多年积累的复杂能力不该只躺在设置里）。功能开关不是功能的入口，
设置只作后期的覆盖层。

### 1.1 美是唯一的产品特性

- 用户打开终端的第一感受就是"好看"。这是这个终端存在的理由。
- 美来自**质量**而不是堆料：字体清晰、间距精确、配色安静、透明有层次、光标精致、边缘干净。
- 动效克制：只保留光标闪烁、平滑滚动、必要的淡入淡出；不做装饰性、炫技式动效。
- **默认值就是最终作品**：审美不靠用户调参，默认打开就是打磨好的样子。

### 1.2 零配置：用户不需要知道任何技术细节

- 用户永远不需要知道、也不需要选择：UTF-8、shell 兼容性、PTY、回滚行数、内存上限、
  字体回退、终端类型、渲染后端。
- **默认零配置**：没有首次启动向导，不要求先设置才能用；后期若提供设置入口也不打扰。
  自动会话状态（如窗口尺寸）由应用自己保存恢复，不是需要用户填写的配置项。
- 极简不是把复杂度藏成 bug：后台隐藏的每个行为都必须有测试与文档自证——用户不用理解，
  但我们要证明它正确。
- 默认值即完整体验：所有"本来可以做成选项"的东西首先都有内置默认值；需要改变时优先
  改默认值，而不是要求用户去调。
- **设置是后期才加的覆盖层**：初期不实现设置；后期加时所有有默认值的参数都可以覆盖
  （保留最大兼容性），且不进入首屏、不做向导、不强迫使用。具体形态见 §7。
- 界面中不出现技术术语。

### 1.3 兼容性是内部承诺

- shell（fish / bash / zsh 等）、TUI（vim / htop / tmux 等）、UTF-8、宽字符、
  组合字符、IME、resize 都必须默认正确。
- 兼容性通过**选对内核 + 自动化测试**来保证，不通过给用户的选项来保证。

### 1.4 默认有界，长期开着不心虚

"超长滚动文本、长期运行、占内存"不是用户要操心的功能，而是产品本来就应该处理好的事。

- **超长滚动文本**：回滚历史默认采用固定的字节预算，超出自动淘汰最旧历史；
  用户不需要设置它；初期固定为内部默认值，后期设置里可覆盖（兼容性）。
- **输出洪泛**：PTY 读取与解析合批，单帧处理量有上限，界面优先响应；读取缓冲有界。
- **长期运行**：内存与 GPU 资源不随时间增长；空闲时 CPU 接近零，仅光标闪烁等必要活动唤醒。
- **内部常量、自动验收**：预算写成内部默认值，并用长跑测试、内存报告断言来保证。

### 1.5 现代原生，不留旧时代后门

- **Wayland only、Vulkan only**（沿用 libliui 平台基线）。
- 不做 X11 / XWayland、不做 OpenGL 回退、不做跨平台兼容层。
- 透明、圆角、分数缩放、IME、剪贴板全部走现代协议。
- 缺少 Wayland 或 Vulkan 时直接报告不支持，不维护第二套后端。
- **不背负的历史包袱**（Wayland-only + Vulkan-only 直接删除，不是开关）：
  X11/XWayland、EWMH/ICCCM、X resources、XIM/X11 键码、X11 选区与剪贴板特殊路径、
  GLX/OpenGL 回退、Windows/macOS 后端，以及为这些存在的设置项与测试矩阵。
- **仍要保留的兼容性**：终端协议层（VT/xterm 序列、TERM/terminfo、能力查询）与应用兼容性；
  Wayland 合成器之间的可选能力差异用能力检测处理，而不是兼容层。

### 1.6 天生可被 Agent 操作（LAP）——与无障碍同源，最大架构差异

**这是本终端最大的架构差异**：无障碍（AT-SPI）与 LAP 不是两个外挂功能，而是同一个语义
**World** 的两个视图；渲染、读屏器、Agent 看到的是同一份终端语义现实，不各自维护状态。
LAP 即 libliui Agency Protocol。

两种 Agent 能力都要提供，且互相独立：

1. **Agent 直接操作 PTY（已实现首版）**：Agent 经 LAP 命令直接写入当前终端的 PTY
   （`terminal.run` 发送命令行并回车，`terminal.write` 发送原文或控制字节），
   **不模拟键盘鼠标**。写入的命令被 shell 回显、程序的输出照常解析，因此人类看到的
   屏幕与 World / AT-SPI 投影完全一致。Agent 也可自行启动 PTY 会话（后续）。
2. **Agent 操作终端本身**：把终端当作可观察、可操作的程序。

具体要求：

- **观察**：可见屏幕文本、光标位置与形状、滚动位置、选区、模式位
  （alt screen、bracketed paste、app cursor keys、mouse reporting 等）；视觉验证用渲染快照。
- **操作**：（a）直接操作 PTY 是一等接口（见上）；（b）终端自身的输入文本、发送按键、
  滚动、选区、复制、清屏等通过 World 动作 / 统一意图路径（后续补齐）；两者都汇入
  同一屏幕与同一个 World。
- **统一意图路径**：键盘、鼠标、AT-SPI、LAP 的输入走同一条意图路径，不另开后门；
  Agent 直接写 PTY 是另一个一等入口，不是键鼠模拟的旁路。
- **授权边界**：屏幕内容可被 Agent 读取必须受 Grant 权限约束；不能因为"零配置"就静默放开。
  需要讨论用户可见的"Agent 正在操作"提示形式。
- **第一版就要把终端的 World 设计好**：不要把每个单元格做成节点；以终端节点 + 结构化
  快照/增量为宜（细节待细化）。

### 1.7 克制范围，不做复杂功能

第一版是**单窗口、本地 shell 的终端**。不为了"功能多"而破坏简单纯粹；
标签页、分屏、会话恢复、插件、远程、图形协议等都不在第一版。

---

## 2. 参考与借鉴

曾讨论两个参考：**Kwi 太简陋、还在发展期**；**kitty 能配出美的，但设置太复杂、
对基础用户不友好**。取舍如下：

| 来自 kitty（取美学与性能上限） | 来自 Kwi（取现代内核与克制） |
|---|---|
| 逐 cell 的 GPU 渲染模型（背景/字形/装饰/光标） | `libghostty-vt` 作为 VT 内核（**已定：直接复用，不重复开发**） |
| 字体调校经验：字体族与回退、`font_features`、连字策略 | 自研渲染层 + 独立应用层的架构 |
| 配色与主题资产、光标样式 | PTY 会话管理、可访问性、可嵌入的组件化思路 |
| 性能基准方法（benchmark 类） | Kwi 的克制形态（但不学它的选项面板） |

**明确不学**：
- kitty 的约 245 个配置项、Python/conf 编程能力、kittens、远程/插件体系、兼容层。
- Kwi 把 `scrollbackLines` 等暴露成属性（其默认 `-1` 即无界回滚）、KDE 专有接口、设置面板堆叠。

**复用边界（已定）**：
- **直接复用** Ghostty 的 `libghostty-vt`（系统包，Arch 上 `libghostty-vt` 1.1.0）：VT 解析与
  状态机、UTF-8/宽字符/组合字符、终端模式、颜色解析、键盘/鼠标/粘贴编码、选择与搜索、
  Unicode 数据等，全部不重写、不细究内部细节。
- **不复用** Ghostty 的 GUI 应用、渲染器与配置体系（`libghostty-vt` 本身不带渲染器）。
- **自己做**的只有它没有的部分：libliui 原生网格渲染与窗口/透明/装饰、持久 PTY 会话
  （libliui_unix）、LAP/AT-SPI 语义投影与授权、主题/默认值/零配置体验、输入与 IME 接入。

---

## 3. 已确定的产品决策（截至 2026-12-27）

| 主题 | 决定 |
|---|---|
| **最大差异** | **系统架构原生支持无障碍（AT-SPI）与 LAP，同源共 World**；渲染/读屏/Agent 共享同一语义，不各存状态 |
| 默认字体 | **JetBrainsMono Nerd Font Mono**（JetBrains Mono 的 Nerd 字形版，主；与 JetBrains Mono 同度量）+ **Noto Sans Mono CJK SC**（中文回退）一前一后 |
| 字体来源 | **系统包管理依赖**（Arch：`ttf-jetbrains-mono-nerd`、`noto-fonts-cjk`）；**不随应用分发字体文件** |
| 字体行为 | 语言环境无关：英文用 JetBrainsMono Nerd Font Mono，中文自动回退到 Noto；Nerd/powerline 字形（U+E0B0/U+E0B6/U+E0B4 等）由 Nerd 字体提供；格子宽度由终端核心按 Unicode 宽度决定（中文占 2 格并居中） |
| 平台 | **Wayland only + Vulkan only**（libliui 基线，无 X11/OpenGL 回退） |
| VT 内核 | **`libghostty-vt`**（系统包直接依赖；解析/状态机/输入编码等细节不重复开发） |
| 配置 | **初期零配置**（默认值即完整体验）；可选设置覆盖作为**后期能力**，初期不实现；无首次向导 |
| 自动会话状态 | 窗口尺寸等由应用自动保存/恢复（`$XDG_CONFIG_HOME/litty/window.conf`），无需用户配置；不提供开关 |
| 能力开关 | **原生内置、默认启用、不做功能开关**；设置只作后期覆盖，不是启用能力的入口 |
| 滚动与内存 | 默认固定字节预算（具体数值待定）自动淘汰最旧历史；不要求设置，可被设置覆盖 |
| 默认主题 | 打开即固定默认深色主题，不自动跟随系统 color-scheme（2026-12-28 用户决定）；浅色主题与运行期 `Terminal::set_theme` 保留，供后期设置层使用 |
| 美学方向 | 高质量排版质感；动效克制；默认即成品 |
| 背景模糊 | 合成器支持时默认开启，由能力检测与不透明度自动决定（不是用户开关） |
| 交互能力 | 支持 LAP 观察与操作；**Agent 可直接操作 PTY（LAP 命令直写 PTY，非键鼠模拟），输入/输出与屏幕、World、AT-SPI 同源投影**；Agent 也可自行启动 PTY（后续） |
| 工程节奏 | 多沟通；不急着写代码；先有样张与决策记录 |

---

## 4. 第一版范围（v1，方向性，未冻结）

**做：**
- 单窗口，本地 `$SHELL`。
- 持久 PTY 会话：双向读写、resize、信号、子进程退出回收。
- VT 核心：**`libghostty-vt` 直接复用**——UTF-8、宽字符、组合字符、shell 与常见 TUI 兼容由它承担，不重复开发。
- 精致渲染：默认字体/字号/行高/间距/配色/透明/圆角/光标（窗口外投影由合成器提供）；窗口透明 + 合成器支持时背景模糊默认开启。
- 基本可用能力：选择与复制粘贴、滚轮回滚、IME、窗口标题跟随、resize、光标形状。
- LAP：终端 World 快照 + **Agent 直接操作 PTY 的一等接口**（`terminal.run` /
  `terminal.write`，不模拟键鼠）+ 输入/滚动/选区等意图动作（滚动/选区后续）+ Grant 授权。
- 无障碍（AT-SPI）与 LAP 同源：屏幕文本、光标、选区作为可访问文本对象；Agent 与读屏器共用同一 World。

**不做（v1 明确排除）：**
- 设置系统与配置覆盖（后期再加，见 §7）；首次向导也不做。
- X11 / XWayland、OpenGL 回退、跨平台。
- 标签页、分屏、会话恢复、插件、远程/SSH、搜索、图形协议（Kitty graphics / Sixel）、
  通知、超链接。
  （以上是 v1 范围排除；后期若产品决定支持，同样默认开启，不做用户开关。）

---

## 5. 工程原则

- **应用分层**：终端领域库（headless 可测：PTY 会话、VT 封装、屏幕快照、输入编码）
  + 应用层（窗口、渲染、主题、输入、LAP 投影）；依赖单向，业务不进框架库。
- **libliui 只补被证明必需的能力**：用"静态视觉样张"倒推缺口，不先把 libliui 改成终端引擎。
- **详细的 libliui 缺口清单见 [LIBLIUI-GAPS.md](LIBLIUI-GAPS.md)**（2026-12-27 静态分析）。
  摘要（按优先级）：
  1. **G1 公开事件源（fd watch + 定时器）**：**已实现**（libliui e3a6a4b，P0）；
     PTY 与光标闪烁/动画可接入 sd-event。
  2. **G2 持久 PTY 会话形态**：**已实现**（libliui 6f17712，P0）；非阻塞 master fd 可接 G1。
  3. **G3 逐格文本渲染入口与逐字形度量**：**已实现**（libliui 33c503c、408c1f0，P0）；
     含过程绘制框线/块字符（双线/虚线/圆弧/对角线回退字体）。
  4. **G4 `ext-background-effect-v1` 合成器背景模糊协议**：**libliui 侧已实现**
     （libliui 22793b4，KWin 实测可见模糊；旧的 `org_kde_kwin_blur` 自 KWin 6.7
     起已移除）；litty 已做窗口透明与默认背景不透明度 0.88 联动（2026-12-27，
     模糊仅在合成器能力可用时生效、窗口帧 alpha 验证）；圆角模糊区域已实现
     （2026-12-28 libliui 821e809 新增 `set_background_blur_radius`，用 2r+1 个矩形
     近似圆角；litty 传 12px 圆角、最大化/平铺/全屏为 0；WAYLAND_DEBUG 验证 25 个
     矩形随 `set_blur_region` 发出）。
  5. **G5 文字装饰多风格与合成粗斜体**：**libliui 侧已实现**（libliui 0fec614，
     五种下划线 + 缺字面合成粗斜，像素测试与样张通过）；litty 已把 VT SGR 4:0–4:5
     与 bold/italic（缺面合成）映射到这些样式，并经窗口帧验证（2026-12-27）。
  6. **G10 文本表面语义投影（终端 World/AT-SPI）与 G11 播报/变更合并**：最大化架构差异，
     需要下沉为 libliui 通用能力（P1）。**G10 与 G11 的 libliui 侧均已实现**
     （G10：libliui 381a826，`text_surface` 投影 + terminal 角色；G11：libliui 36e38e2，
     三层 announce 入口 + 固定窗口 polite 合并）；litty 已用 text_surface 投影
     terminal 节点并经 LAP 快照与真实 AT-SPI 验证；G11 播报与 LAP 高频发布控制均
     已完成（litty 按帧发布 World；libliui 0b259af 有界事件日志 8 MiB/32768 条、
     回放基线、`events.dropped` 订阅缺口与 replay `truncated/oldest_seq`）。
  7. 次级项：系统深浅色（G6 libliui 侧已实现 bc7cd1a 的 color-scheme 读取/监听
     API；litty 按用户决定默认深色、不自动跟随，浅色主题与运行期切换保留给后期
     设置层）；字体栅格化 G7 维持现状（按需）、窗口装饰 G8 由 litty 自绘满足
     （不做通用辅助）、高质量模糊/backdrop G9 不做（终端仅用 G4 合成器模糊）。
- **设置属于应用层且是后期能力**，不放进 libliui 框架；初期不实现配置层，默认值必须完整可用。
- **造一张静态视觉样张**：用 libliui Canvas 画一屏模拟终端文本作为视觉规格与回归基准。

---

## 6. 验收原则

- **视觉回归**：渲染快照/截图对比；"打开就好看"必须可被截图证明。
- **兼容性矩阵**：shell、TUI、UTF-8、宽字符、组合字符、IME、resize 的自动化测试。
- **性能**：输入延迟、输出吞吐、空闲 CPU、帧调度；具体指标数值用实测后确定。
- **长跑验收**：RSS、rollback 字节数、GPU 资源不随时间增长。
- **默认验收**：不做任何设置也能达到全部体验；设置只能覆盖，不能替代默认。
- **LAP 验收**：可观察、可操作、授权边界可测。
- **无障碍验收**：AT-SPI 与 LAP 同源；屏幕阅读器（Orca）可读屏幕文本/光标/选区，
  新输出与动作可播报（2026-12-28 已用 Orca 51.2 做端到端验证：标题/当前行读取、
  polite/assertive 公告、Agent 自动播报、后台标签播报进入 TTS 层；见
  [A11Y-ORCA.md](A11Y-ORCA.md)）。

---

## 7. 待决问题（继续沟通）

1. 连字默认开还是关（倾向 v1 默认关，保证逐格清晰与可预期）。
2. 窗口形态：已定——自绘 CSD 顶栏（最小化/最大化/关闭，左侧预留 tab 区）与底栏
   （Agent 状态），不再采用无边框"内容即窗口"。
3. 回滚字节预算：已定——默认 10 MiB（`GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_BYTES`；
   页粒度下 103 列约 11,250 行）；设置覆盖留待后期。
4. 【后期】设置形态与范围：配置文件为权威还是提供图形设置界面；哪些行为项需要可覆盖
   （回滚预算、字体回退、TERM 等）。
5. 已定（2026-12-28）：LAP 默认在 `session.hello` 时逐连接向用户请求授权（底栏提示 +
   Enter/Esc，AT-SPI dialog 提供 allow/deny），开发可用 `--agency-auto-allow`；
   "Agent 正在操作/正在演示"以底栏状态文本呈现。
6. 是否需要合成粗/斜体（回退字体可能缺斜体；JetBrains Mono 本身有真实斜体）。
7. libliui 缺口的补齐顺序与范围。

---

## 8. 实现状态（2026-12-27）

首版骨架已落地并在 KDE Plasma / Wayland 下验证（litty 仓库）：

- **可运行终端**：Wayland + Vulkan 窗口、默认字体与深色主题、`$SHELL` 持久 PTY、
  libghostty-vt 解析/快照/键盘编码（含 Kitty 键盘协议）、固定网格渲染（颜色/粗斜/
  五种下划线/装饰/四种光标/盒线过程绘制）、标题跟随、resize、滚轮回滚
  （鼠标滚轮、Shift+PageUp/PageDown、LAP/AT-SPI `scroll` 动作）。
- **选区与复制粘贴**：鼠标拖选、双击选词、三击选行；选区高亮；
  Ctrl+Shift+C / Ctrl+Shift+V（bracketed paste 编码）；LAP `set_text_selection`
  动作与 World caret/anchor、AT-SPI 选区读取同源。
- **默认外观**：窗口透明 + 合成器背景模糊（支持时默认开启、背景不透明度 0.88、
  12px 圆角；模糊区域按同一圆角裁剪（libliui 模糊半径，2*12+1 矩形近似）；不支持
  模糊时保持不透明）；窗口内容铺满整个表面（无应用自绘阴影边距/透明列，外层窗口
  投影由合成器负责；KDE Plasma 6.8+ 的 KWin 需窗口规则 opt-in：
  `decorationpolicy=3` Shadow + `decorationpolicyrule=2` Force，精确匹配
  `wmclass=litty`，只绘制外阴影/描边、不加标题栏）；光标闪烁（DEC 模式 12，
  530ms，聚焦时闪烁，输入重置）。
- **窗口尺寸记忆**：普通浮动窗口的内容逻辑尺寸保存到
  `$XDG_CONFIG_HOME/litty/window.conf`（默认 `~/.config/litty/window.conf`，
  `width=`/`height=`），启动时恢复；首次或文件无效回退 960×600。尺寸变化后 500ms
  内原子写入（临时文件 + rename；连续拖动时最多每 500ms 一次），退出时再保存一次；
  最大化/平铺/全屏期间的合成器尺寸不覆盖普通尺寸（2026-12-28 用户要求）。
- **默认深色主题**：打开即使用默认深色主题，不读取/不监听 portal `color-scheme`
  （2026-12-28 用户决定）。浅色主题（背景 `{244,245,248}`@0.92、前景 `{32,35,42}`、
  光标 `{40,104,196}`、顶栏 `{230,232,237}` 与低眩光浅色 ANSI
  调色板）、`theme_for_scheme` 与 `Terminal::set_theme`（运行期重设前景/背景/
  光标/调色板，保留会话/回滚与布局，SGR 颜色按新调色板重新解析）仍保留，供后期
  设置层使用；当前无设置入口，也不自动切换。
- **Nerd 字形与胶囊端帽**：默认拉丁字体为 JetBrainsMono Nerd Font Mono（与
  JetBrains Mono 度量一致，行列仍 25）；U+E0B6/E0B4 由 Nerd 字形提供，避免回退到
  Adwaita Mono 时端帽高度不足造成右侧胶囊的台阶/拼接痕迹（本地 kushal 主题：
  成功且瞬时完成隐藏右侧块、失败红色 ✗ 胶囊、耗时 ≥500ms 灰色时间胶囊）。
- **IME**：text-input-v3 光标矩形跟随终端光标；preedit 在光标处带下划线显示；
  commit/delete_before/delete_after 写入 PTY；LAP `input.inject` 的 text/ime 可驱动
  同一路径。
- **鼠标与焦点上报（TUI 兼容）**：DECSET 1000/1002/1003 的按下/松开/拖拽/滚轮
  经 libghostty-vt 鼠标编码器按 X10/UTF-8/SGR/Urxvt/SGR-Pixels 输出；Shift 默认
  旁路回本地选区/滚动（XTSHIFTESCAPE 可捕获）；DECSET 1004 焦点上报 `CSI I/O`；
  `terminal.status` 报告 mouse_mode/mouse_format/mouse_shift_capture/focus_reporting。
- **窗口外观与 Agent 状态栏**：CSD 自绘顶栏（38px：左侧标题 tab 区留给未来多 tab，
  右侧最小化/最大化或还原/关闭；顶栏拖动、双击最大化、边缘 resize）；底栏（24px）
  默认隐藏，仅在 Agent 正在操作/演示或等待用户输入（访问请求）时自动出现；出现时
  终端网格自动缩行（25↔24 行）把内容顶到栏上方，不遮挡/不越界；2 秒无活动后自动
  隐藏并恢复，不参与滚屏与终端选区。
  窗口内容铺满整个表面（无应用自绘阴影边距/透明列，外层窗口投影由合成器负责）；
  窗口捕获与内容一致（1440×900，960×600 逻辑 @1.5×）；窗口边缘 6px 为 resize 命中区。
- **运行期授权审批**：`--agency SOCKET` 时每个 LAP 连接在 `session.hello` 前进入审批；
  底栏提示 + Enter 允许 / Esc 拒绝；同一请求投影为 host-only `Agent access request`
  dialog（AT-SPI allow/deny 动作，Agent 快照不可见）；pending 期回执明确，未决审批 60 秒
  自动超时泄压（LAP `libliui-agency/0.3` 服务端保证）；客户端断开自动清理；开发测试用
  `--agency-auto-allow SOCKET` 自动全授权。
- **定时与性能**：`fd_listener` 将 server socket fd 挂入应用 `watch_fd` 即时驱动 LAP 读写与
  订阅推送（回调只 `post` 不内联重入 `server_poll`）；自适应状态定时器（无客户端空闲 64ms；
  LAP 客户端连接/Agent 活动/待审批切换快速 tick）保留用于审批 TTL、状态栏与 AT-SPI 同步；libliui 定时器精度修复（sd-event accuracy 1ms，解放
  默认 250ms 松弛）；回滚预算默认 10 MiB。基线（2026-12-28，见
  [PERFORMANCE.md](PERFORMANCE.md)）：status ~17ms、按键回显 ~23ms、seq 50 万行 ~0.36s、
  长输出后 RSS 84.8MB 稳定；空闲 CPU 0.2–0.5%（无客户端）/~1.3–1.7%（有连接）。
  长跑验收（30s/阶段，`tools/longrun_check.py`）：300k 行持续输出 RSS 63.7→76.5MB、
  i915 DRM 86,188→88,240 KiB，fd/线程稳定；20 次标签开关无增长；双后台标签峰值
  98.7MB/关闭后 78.6MB；负载下 status p50 10.1ms、DRM 稳定（见 PERFORMANCE.md）。
- **多标签页（Firefox 风格交互）**：紧跟最后标签右侧常驻可见、hover 高亮动画的 `+` 按钮；每个标签最右侧自带 `×` 关闭按钮（也支持中键点标签关闭）；标签过多放不下时自动在标签区左右两端出现 `<` / `>` 切换按钮（平滑滚动、不侵入最小化/最大化/关闭按钮，激活标签自动滚入可见区）；Ctrl+Shift+T 新建、Ctrl+Shift+W 关闭、Ctrl+Tab/Ctrl+PageDown 与 Ctrl+Shift+Tab/Ctrl+PageUp 切换、Alt+1..9 快捷切换、点击切换；各会话独立 state/PTY/写入队列，
  shell 退出自动移除标签，最后一个标签退出则应用退出；LAP `terminal.session.open`
  可由 Agent 创建独立 PTY 标签（title/activate，返回 `litty.terminal.N` 节点 id），
  World 同时投影所有终端的 terminal 节点；LAP 命令/动作按 `node` 寻址（默认活动标签）。
- **LAP World 与 Agent PTY 接口**：`--agency SOCKET`；`litty.window` +
  `litty.terminal`（及 Agent 标签 `litty.terminal.N`）
  （role=terminal，value/text.rects/caret/anchor 来自 `libliui_agency_text_surface_*`）；
  `terminal.run` / `terminal.write` 直接写 PTY；`input.inject` 键/指针/文本/IME/焦点注入；
  `scroll` / `set_text_selection` World 动作（带 `action_details` 参数 schema
  与示例自描述，libliui f41f7d4）；`terminal.status`（滚动条/光标/
  活动屏幕/键盘模式）；`terminal.announce` 与 Agent 命令自动 polite 播报
  （G11 AT-SPI Announcement，不改变 World seq）；
  `render.snapshot`（仅本窗口帧；bgra8 或 PNG——`format:"png"` 经 libliui_image
  服务端编码，inline/artifact）。
- **AT-SPI 同源**：host `atspi_application_name = litty`，真实总线已验证 app/window/
  terminal 角色、文本、caret/anchor 选区、逐字符几何与 Text 滚动（只读 terminal
  接受 `ScrollSubstringTo`，经 World `scroll` 动作；libliui 7a5d7b6）以及
  Announcement 信号（polite/assertive）。
- **兼容性验证**：fish 4.9.3 + oh-my-posh 33.6.1 启动链；bash legacy 路径；
  Tab 补全、上箭头历史、Ctrl+C、标题随前台命令变化；LAP 驱动完整回路；
  滚动深度/滚轮步长/AT-SPI 滚动方向验证；选区（World/AT-SPI/高亮/鼠标/双击）与
  Ctrl+Shift+C/V 剪贴板粘贴验证；透明+模糊协议请求、窗口帧背景 alpha 与光标闪烁
  帧差分验证；圆角模糊区域（WAYLAND_DEBUG：`set_blur_region` 的 25 个矩形、上下
  条带 inset 与中间整宽；窗口帧角点仍透明）验证；
  `zwp_text_input_v3` 启用/光标矩形协议与 IME commit/preedit/删除验证；
  圆角窗口帧（角点 alpha=0/内部 224）与 AT-SPI 公告（polite/assertive、不改 seq）验证。
  鼠标/焦点上报经原始模式助手与 LAP 注入验证（SGR 按下/松开、滚轮 64、Ctrl 修饰、
  Shift 旁路、`CSI O/I` 焦点事件，退出后模式复位）。
  PNG 渲染经 LAP 验证：`format:"png"` 的 inline/artifact 结果均解码为 1440×900 RGBA，
  并与 bgra8 经客户端转换的 PNG 逐像素一致。
  窗口内容铺满表面：capture 1440×900（960×600 逻辑 @1.5×），无阴影边距/透明列；
  深色主题下内容区 alpha=224/圆角 12；LAP status/echo 回归通过。
  运行期审批与窗口外观：AT-SPI allow/deny 与键盘 Enter/Esc 批准或拒绝连接（拒绝返回
  `authorization denied`）；待审批时 Host-only 对话节点仅出现在 AT-SPI、底栏显示访问
  请求且窗口帧有提示文字；客户端断开自动清除；底栏自动显隐与动态网格（空闲 25 行/
  无底栏 ↔ 操作或审批 24 行/有底栏，2 秒后恢复）；自绘关闭按钮退出应用；
  `--agency-auto-allow` 回归通过。性能基线经 `tools/bench_lap.py` 实测（见
  PERFORMANCE.md）。
  多标签页经 LAP 注入验证（Ctrl+Shift+T 新建独立 shell、Ctrl+Tab/点击切换、
  `exit` 自动关闭、Ctrl+Shift+W 关闭；选区/滚动/文本注入回归通过）。
  Agent 独立 PTY 会话经 LAP 验证：`terminal.session.open` 新建独立标签，按 node 分别
  `terminal.run`（内容互不可见）、`terminal.status`、选区与 `scroll` 动作；
  `activate:false` 后台会话不改变活动标签；`exit` 后节点移除；AT-SPI 同时出现
  Terminal 与 Agent 节点（role terminal、scroll/set_text_selection 动作）。
  长跑与资源：30s 持续输出、20 次 Agent 标签开关、双后台标签输出下 RSS 有界可回落，
  fd/线程/DRM 无增长（工具 `tools/longrun_check.py`，数据见 PERFORMANCE.md）。
  LAP 事件日志有界（libliui 0b259af）：World 事件按约 8 MiB/32768 条裁剪，旧事件
  折叠进回放基线；订阅游标落后时发 `events.dropped`，replay 返回
  `truncated/oldest_seq`；30,000 次 8 KiB 节点更新 RSS 稳定约 14.4 MiB；litty 的
  World 发布在帧回调内按帧执行（600k 行输出 4s 内 35 条 `node.changed`）。
  Orca 端到端：窗口节点补 AT-SPI `active` 状态后，Orca 51.2 读出标题与终端当前行；
  polite/assertive 公告、`terminal.run` 自动播报与后台 Agent 标签公告进入
  `SPEECH OUTPUT`，并经本地 speech-dispatcher 发送 `<speak>…</speak>` 到 TTS 层
  （dummy 模块，音频合成未验证；详见 A11Y-ORCA.md）。
  默认深色主题（2026-12-28）：真实 KDE portal `color-scheme=2` 下 litty 启动仍为
  深色（窗口帧背景 `(27,30,36,224)`、顶栏 `(22,25,30,255)`）；启动不再读取/监听
  portal color-scheme；浅色主题、`theme_for_scheme` 与运行期 `Terminal::set_theme`
  仍由单测覆盖（SGR 调色板重新解析），保留给后期设置层。
  字体/格线与 oh-my-posh（fish 4.9.3，kushal）：1.5× 缩放下格宽 13.5 物理像素；
  修复前每格单独绘制背景矩形在共享半像素边界双重抗锯齿，每 27px 出现浅色竖线、
  行边缘发白；修复为背景矩形对齐物理像素后，窗口帧扫描纯色条内部 0 杂色，4 行
  青色 + 4 行绿色 60 列纯色块内部 0 空洞，powerline 箭头与右侧 diamond 胶囊
  颜色直接切换（属 litty 渲染问题，不是 oh-my-posh）。
- **验证手段**：libliui `scripts/lap` 的 `probe`/`call`/`capture` 与 Python AT-SPI
  客户端；渲染验证用 LAP `render.snapshot` 取本窗口帧，无需全屏截图。
- **独有差异点（当前市面终端不具备）**：Agent 直接操作 PTY（非键鼠模拟），且其输入
  回显与输出与人类输入共享同一屏幕、同一 World、同一 AT-SPI 投影；Agent 还可通过
  `terminal.session.open` 创建自己的独立 PTY 标签并按节点操作。
- **右键菜单与设置面板（2027-01-02 新增）**：无全局菜单栏，终端区/标签区右键菜单由 libliui「巽为风」JSON Scene 引擎解析布局渲染（`src/overlay_xun.cpp`），含复制/粘贴/全选/新建/关闭标签，最底部单独隔开「设置」入口；支持 `Ctrl+,` 快捷键。设置面板提供深色/浅色/跟随系统主题（默认仍深色零配置）、窗口背景模糊、光标闪烁、终端字号实时调节与 `settings.conf` 原子持久化，另有中键 PRIMARY 粘贴与光标形状自适应。
- **终端必备基础交互补齐（2027-01-02）**：`+` 移至最后一个标签右侧并常驻可见（解决平时找不到的问题）；回滚搜索 `Ctrl+Shift+F`（libghostty-vt 原生 `ghostty_search` 后端、实色简洁查找条、计数与双层高亮、自动滚入视野、支持中文 IME 与粘贴搜索词）；多行粘贴安全确认（`OverlayXun::solve_paste_confirm` 确认浮层，`Enter` 确认 / `Esc` 取消，单行粘贴不打扰）；拖选/双击/三击自动写入 PRIMARY 配合中键粘贴。
- **长期目标落地情况（2027-01-02）**：已落地标签管理 LAP 命令（`terminal.session.close` / `terminal.session.activate` / `terminal.tabs`）与浮层控件坐标查询 `terminal.overlay`（比给画布像素按钮硬套 World 语义节点更准确：返回精确命中矩形，Agent 按控件 id 点击即可）、新标签继承当前工作目录（PTTY 前台 pgrp cwd 读取与目录校验回退）、设置面板新增 PRIMARY 自动复制开关、多行粘贴确认开关、新标签 Shell 循环选择与回滚缓冲 10–200 MiB 实时步进、背景不透明度 30%–100% 滑条自由调节（与背景模糊开关解耦，无模糊也能纯半透明，关闭模糊不再强制回退 100%）。
- **明确不做与非目标**：**不做分屏（Split Panes）**——分屏树管理、跨 pane 焦点路由、鼠标拖拽分栏线与快捷键体系会显著膨胀应用复杂度并改变简洁的窗口心智模型；字体族/连字策略等深度字体定制与 DSH/Node 专用 LAP 客户端封装留作可选后续扩展。

---

## 9. 参考来源

- 竞品格局与差异化分析：[LANDSCAPE.md](LANDSCAPE.md)（2026-12-27 调研）
- kitty 源码：<https://github.com/kovidgoyal/kitty>（`docs/performance.rst`、`docs/keyboard-protocol.rst`、
  `kitty/options/definition.py`）
- Kwi 源码：<https://invent.kde.org/utilities/kwi>；发布介绍：
  <https://blogs.kde.org/2026/11/01/introducing-kwi/>；应用页：<https://apps.kde.org/kwi/>
- libliui 内部文档：
  [AGENCY-PROTOCOL.md](/home/wrz/jing/libliui/docs/AGENCY-PROTOCOL.md)、
  [FONTS.md](/home/wrz/jing/libliui/docs/FONTS.md)、
  [CANVAS-CONTRACT.md](/home/wrz/jing/libliui/docs/CANVAS-CONTRACT.md)、
  [MATERIAL.md](/home/wrz/jing/libliui/docs/MATERIAL.md)、
  [ARCHITECTURE.md](https://github.com/wrz1911/libliui/blob/main/docs/ARCHITECTURE.md)、
  [UNIXD.md](/home/wrz/jing/libliui/docs/UNIXD.md)
- libghostty-vt 头文件（本机）：`/usr/include/ghostty/vt/terminal.h`
- KWin 移除旧 blur 协议的提交：
  <https://invent.kde.org/plasma/kwin/-/commit/7f9e0aa1cd2c2ab4fea1097800893b6f780089eb>

---

> 本文是产品理念讨论稿，不是实现规格；所有"待决"项在拍板前不进入实现。
