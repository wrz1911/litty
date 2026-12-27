# littyy 竞品格局与差异化分析

状态：**调研记录** · 2026-12-27
范围：Linux 常见与新兴终端模拟器；只服务于本终端的产品决策，不是行业完整综述。
定位前提：本终端基于 libliui，**这个程序同时是 libliui 的真实验证场**——
用真实用户可用的终端去检验框架能力，并把发现回灌为缺口、测试与基准。

---

## 0. 一句话结论

2026 年的终端几乎人人都是 GPU 加速、功能都在向"大而全"堆叠；**真正稀缺的不是
再多几个功能，而是"默认就好看、默认零配置、原生现代、可被 Agent 操作且可无障碍访问"**
这组交集。我们的差异化应当建立在这个交集上，而不是追功能对齐。

---

## 1. 调研方法与来源

- 读取 kitty 与 Kwi 源码（本机克隆）核对实现事实；
- 阅读各项目官方文档/发布说明（Ghostty、kitty、WezTerm、foot、Alacritty、Contour、KDE Kwi）；
- 检索 2026 年的终端对比文章、发布信息与新兴项目（无障碍优先终端等）；
- 所有外部事实都带来源链接；未直接核实的内容在文中标注。

---

## 2. 格局速览（2026-12）

| 终端 | 渲染 | 配置形态 | 值得注意 | 对我们的启示 |
|---|---|---|---|---|
| **kitty** | OpenGL，GPU | 单文件 `kitty.conf`，约 **245 个选项**（`definition.py` 实测）+ Python | 键盘优先；自研丰富协议（键盘、图形、超链接等）；`kitten @` 远程控制；0.51.1（2026-11-23）仍在迭代，新增 docked windows 等 | 借渲染与调校经验；**不借**配置复杂度与功能堆叠 |
| **Ghostty** | GPU；1.4.0（2026-10-27）Linux/FreeBSD 改用 EGL 在有自己线程的渲染器上渲染、以 DMABUF 交给 GTK | 配置文件 + 原生 UI | `libghostty-vt` 内核同源；动画 Kitty 图形、图像解析约 16× 提速、键盘编码对齐 xterm、quick terminal 等 | 证明"库内核 + 自研渲染"可行；渲染线程分工值得学 |
| **Alacritty** | OpenGL | 单文件 TOML | 极简、无标签页；0.17.0（2026-04）加 TOML 1.1、Wayland resize_increments 等 | 极简可以立足；我们还多要"美"与零配置 |
| **WezTerm** | GPU | **Lua 编程**；页面列出数百项配置（含字体 hinting、blur、渐变、超链接规则等） | 内建多路复用、SSH、串口、iTerm2 图像协议、quick select/copy mode；2026-12 报道称近期无新 tagged 版本 | 配置复杂度反例；多路复用/SSH/串口明确不做 |
| **foot** | Wayland 原生（CPU/pixman，渲染线程） | `foot.ini` | 轻量 Wayland；键盘驱动 URL 模式、滚回搜索、OSC 7/133 集成、XTGETTCAP；`--server` 模式并提供 systemd socket 单元 | Wayland/输入细节参考；server 模式暂不做 |
| **Contour** | GPU | 配置 | Sixel、Kitty graphics、ReGIS 向量图形、Unicode placeholders | 图形协议明确不做（v1） |
| **Rio** | wgpu（Linux 走 Vulkan 后端，如 RADV） | 配置 | 现代 GPU 栈路线 | 同样是"新栈"；我们是原生 Vulkan + libliui |
| **Kwi** | Qt Quick / SceneGraph（Vulkan/OpenGL） | Kirigami 设置（`kwi.kcfg` 29 项） | `libghostty-vt` 内核 + 自研渲染节点；0.2.0（2026-12-07）仍发展期；KWin 背景模糊走 KDE 接口 | 内核路线最接近；我们靠美 + LAP + 零配置区分 |
| **Konsole** | Qt（KDE） | 大量设置 | KDE 生态成熟、功能全 | 成熟 UX 参考，不追功能 |
| **GNOME Console** | GTK4/libadwaita | 极少设置 | 极简、现代外观、系统集成 | "零配置/简单"的平民化参考 |
| **Pibble**（新兴） | winit + wgpu（Vulkan 优先）/AccessKit | — | **无障碍优先**：AT-SPI accessible text（内容/光标/选区/范围）、合并变更播报 | 无障碍正在成为新差异点 |
| **rsterm**（新兴） | wgpu（Vulkan 或 GL 回退），每帧单实例化绘制；PTY 读与 VT 解析各自线程 | 配置文件（约 30 项）+ 设置界面 | **无障碍优先**（AT-SPI/AccessKit，Orca 朗读新输出与动作）；**自动 shell 集成**（zsh/bash 经 `ZDOTDIR`/`--rcfile` 注入，不改 dotfile）；**过程绘制 box-drawing/block 字符保证对齐**；OSC 8/52/4/10/11/12、同步输出、Kitty 键盘协议、搜索、字体缩放、下拉模式 | 可直接借鉴：自动 shell 集成、过程绘制框线/块字符、无障碍实现方式 |
| **xterm** | CPU | X resources | VT 兼容参考实现 | 兼容性基线由 libghostty-vt 承担 |

来源见文末。

---

## 3. 趋势（2025–2026）

1. **GPU 加速已是标配**，竞争转向输入到显示的延迟、帧调度、CPU/内存效率（kitty 的性能文档明确按延迟、流畅、能耗三条轴衡量）。
2. **协议/兼容是基本盘**：真彩色、Unicode 宽字符、键盘协议、鼠标上报、括号粘贴、同步输出（DEC 2026）、剪贴板、超链接、shell 集成（OSC 7/133）。
3. **功能在向"大而全"扩张**：标签页、分屏、docked windows、下拉模式、会话恢复、内建多路复用/SSH、图像协议（Kitty graphics/Sixel/ReGIS）、插件与脚本。kitty 0.50/0.51 的 workspace/docked windows、WezTerm 的 multiplexing 都是这个方向。
4. **配置复杂度在分化**：kitty/WezTerm 的配置面巨大（数百项 / Lua 编程）；Alacritty、GNOME Console 走极简。普通用户被夹在中间。
5. **shell 集成与"提示符感知"成为高端体验点**：跳转到提示符、在编辑器里编辑命令、自动注入 shell hook（rsterm 做到不改 dotfile）；不少终端把它当可选项。
6. **无障碍开始被看见**：出现了把 AT-SPI 屏幕阅读、朗读新输出、朗读动作播报当第一目标的终端（Pibble、rsterm）。主流终端仍普遍薄弱。
7. **Wayland 分数缩放/输入法仍是普遍痛点**（公开 issue 中可见 1.25/1.5 缩放裁剪、错位等），这正好是 libliui 原生 Wayland 栈要验证的地方。
8. **Agent 化趋势**：MCP 的终端控制服务大量以 tmux/PTY 包装实现；商业终端把 AI 聊天嵌进界面。**缺少的是终端自身对外暴露结构化语义与操作权限的标准入口**——这正是 LAP 的位置。
9. **安全细节常态化**：OSC 52 剪贴板读写限制、图像/未知序列内存上限、超链接等需要默认安全策略。

---

## 4. 用户已经默认期待的基本盘

终端能做到这些才"能用"（与"美"无关，但缺了就会被弃用）：

- 文本选择与复制/粘贴（剪贴板 + 主选区）、鼠标选择；
- 回滚滚动（固定字节预算已定）、resize/SIGWINCH；
- 真彩色/256 色、粗体/斜体/下划线/反色/暗淡等 SGR 基础；
- 中文/宽字符/组合字符/emoji 正确显示；IME 输入与预编辑；
- 键盘协议与常用键序（方向键应用模式、Backspace、功能键、修饰键）、鼠标上报、焦点事件、括号粘贴、同步输出；
- 光标形状随程序变化（CSI q 等）；
- 窗口标题（即使不显示标题栏，桌面与任务栏仍会用到）、cwd（OSC 7）与 shell 集成；
- **TERM 与 terminfo**：决定子进程如何识别终端能力；需决定是自带 terminfo 还是沿用 `xterm-256color`（建议 v1 先用成熟的 terminfo，后续再评估自有 `TERM`）；
- 环境变量正确（`TERM`、`COLORTERM`、`PWD`、`SHELL` 等）；
- 退出行为、子进程回收、无僵尸/无泄漏。

---

## 5. 建议增加的（按价值与契合度排序）

> 原则：一切建议都必须服从"默认零配置、默认正确、克制"。能被内置成默认的就不做成默认
> 选项；设置是后期才加的覆盖层（初期不做，见 DESIGN.md §1.2），不是功能的启用入口。

### 5.1 值得做、且能形成差异化

1. **无障碍（AT-SPI + LAP 同源）——已定为最大架构差异，列入 v1**
   - 把终端屏幕文本投影为可访问文本对象：内容、光标、选区、范围/几何；新输出可朗读、动作可播报。
   - libliui 已有基础：UI 无障碍角色（含 `TEXT_AREA`/`TEXT_FIELD`、`HAS_TEXT` 等）、
     `libliui_agency_atspi` 可把 World 镜像为 AT-SPI 并回调 World 动作（含 text.rects、
     set_text_selection、scroll）。
   - 与其他终端相比，主流仍薄弱；与 LAP 共用同一份 World 几乎零重复。
   - 需要一次专门的实现与验收（Orca 实测），可能暴露 libliui 无障碍侧的小缺口。
2. **LAP 结构化屏幕与操作（已有方向，继续做深）**
   - 快照包含文本+属性/选区/光标/模式/滚动位置；动作是意图级；授权走 Grant。
   - 对照：kitty 的 `kitten @` 远程控制、WezTerm CLI、foot --server 只有「发字节/控制窗口」层操作，没有「语义化屏幕 + 权限」的统一入口。
   - 终端侧要把 World 设计得"少而稳"，并给 Agent 可见的操作提示。
3. **自动 shell 集成（不改 dotfile）**
   - 参考 rsterm：zsh/bash 通过 `ZDOTDIR`/`--rcfile` 注入轻量 hook，fish 4+ 自带提示符标记；用户什么都不用配。
   - 收益：跳到上/下一个命令提示符、更可靠的窗口标题/cwd、给 LAP/无障碍提供命令边界（OSC 133）——结构化语义的自然来源。
   - 需评估对用户 shell 配置的干扰与失败回退（注入失败则静默退化）。列为 P1 候选，待讨论。
4. **过程绘制 box-drawing / block 字符**
   - 终端里 `─│┌┐└┘`、`█▀▄` 经常来自回退字体，宽高/基线不齐；过程绘制（按网格几何画）能保证像素级对齐——直接服务"美"。
   - 应并入 G3 网格渲染设计，而不是事后补丁。
5. **默认即最优的自动行为（默认开启，不做开关）**
   - 跟随系统深浅色（G6）、reduced-motion 时关闭光标闪烁/平滑滚动、背景模糊随合成器能力自动开/关（G4）、字体缩放快捷键（Ctrl+/−/0，属于交互不是配置）、视觉铃铛默认替代声音。
6. **滚回搜索 + 键盘驱动的 URL/链接选择**
   - foot 的键盘 URL 模式、kitty 的 hints、WezTerm 的 quick select 都证明这项对键盘用户有价值；可后置到 v1.5，但接口要早留（选择、高亮、动作三类）。
7. **基本交互快捷键要默认齐全**
   - 复制/粘贴（Ctrl+Shift+C/V）、主选区（Shift+Insert）、字体缩放、清屏、滚动页、全选；默认绑定写死、开箱即用；后期设置可覆盖（不是必经）。

### 5.2 可以后置

- 滚回搜索（若 v1 不做，至少预留文本选择与查找接口）；
- 超链接（OSC 8）支持与键盘打开；当前 libliui/ghostty-vt 有超链接解析能力但渲染/命中要自己实现；
- 桌面通知（OSC 9/777）、进度（OSC 9;4）、查询颜色（OSC 4/10/11/12）——多为解析层能力，成本低，但先把基础做稳；
- 下拉（quake）模式、标签页、分屏、会话恢复——功能诱惑，v1 明确不做；
- OSC 52 剪贴板：写默认允许、读默认拒绝或受授权（安全默认，需要讨论）。

### 5.3 明确不做（v1 及以后也不因"别人有"而追加）

- 首次向导与“必须先设置才能用”的流程（设置覆盖是后期能力；初期只做默认值，不实现设置）；
- 标签页/分屏/docked windows/下拉模式/会话恢复；
- 内建多路复用、SSH、串口、远程域、AI 聊天；
- 插件/脚本/配置编程；
- 图像协议（Kitty graphics / Sixel / ReGIS）；
- 远程控制 CLI/命令（LAP 取代）；
- Windows/macOS 适配、X11/XWayland、OpenGL 回退。

---

## 6. 差异化定位（五条）

1. **架构级原生支持无障碍（AT-SPI）与 LAP —— 最大差异**：二者不是两个外挂功能，
   而是同一份终端 World 的两个视图；渲染、读屏器、Agent 共享同一语义现实，输入走同一条
   意图路径。其他终端没有 LAP，主流终端的无障碍也薄弱；新兴无障碍终端又没有 LAP。
2. **默认即成品的美**：字体（JetBrains Mono + Noto CJK）、排版、配色、透明、圆角、模糊、
   光标、动效全部出厂调好；截图可验证的视觉回归。别人把它做成可配项，我们做成默认值。
3. **现代原生栈**：Wayland-only + Vulkan-only + systemd sd-event + 系统字体包；
   没有 X11/GL/多平台兼容层——少一层适配就少一层 bug，也正好是 libliui 的基线。
4. **有界默认**：固定字节预算的回滚、洪泛合批、空闲近零 CPU、长跑不增长、GPU 设备丢失可恢复；
   用户不需要知道、也不需要调这些。
5. **验证驱动的开发**：这个终端就是 libliui 的真实验证场；每项用到的框架能力都有真实
   用户场景、可重复验收，并把缺口回灌给 libliui。

对照：kitty 强在协议与可调；Ghostty 强在原生体验与速度；Alacritty 强在极简；
WezTerm/foot 强在扩展/多路复用；Kwi 强在新内核但仍在成长。**我们只取"美"与"可操作/可访问"
这两件别人没有同时做好的事。**

---

## 7. 作为 libliui 的验证场

这个终端是 libliui 的第一个"真用户"：不是演示，而是每天能用的程序。每个 libliui 能力
在这里都要有一个真实用户场景与可验收结果，并把缺口回灌。

| libliui 能力 | 终端里的验证点 | 验收方式 |
|---|---|---|
| 窗口/透明/CSD | 透明背景、圆角、阴影、最大化/平铺 | 真实 KWin 会话截图；缩放手测 |
| 分数缩放/viewporter | 1.25/1.5/2 下格线对齐与文字清晰 | 截图对比 + 现有 issue 类回归场景 |
| Canvas/Text / 字形图集 | 网格渲染、CJK 双宽、组合字符、emoji、彩字、装饰线（需 G3） | 离屏及真实窗口像素断言；视觉回归 |
| 色彩管理 | 默认配色、P3/HDR 输出路径 | 色域查询与可见对比 |
| 主题与 token | 内置主题、深浅跟随 | 主题快照对比 |
| motion 原语 | 光标闪烁、平滑滚动、淡入淡出、reduced-motion | 帧时间与截图；portal 假服务测试 |
| 事件循环 sd-event（需 G1） | PTY fd、定时器、与 Wayland/LAP 同循环 | 回调/取消/空闲 CPU 测试 |
| UNIX PTY（需 G2） | 交互 shell、Ctrl-C、resize、退出回收 | 集成测试（含压力输出） |
| LAP/Agency | World 快照、动作、输入注入、授权 | LAP 自动化测试；Agent 实操 |
| AT-SPI 桥 | 屏幕文本可被 Orca 读取与操作 | Orca/at-spi 实测 |
| 合成器背景模糊（需 G4） | 透明+模糊窗口在 KWin 6.8.4 的效果 | 真实会话截图；能力缺失回退 |
| Vulkan 稳定性 | 设备丢失重建、长跑显存 | 故障注入/长跑日志 |
| 性能 | 输入延迟、输出吞吐、帧调度、内存/CPU | vtebench 类基准 + 自测 |

**验证产物**：缺口清单（[LIBLIUI-GAPS.md](LIBLIUI-GAPS.md)）随真实使用更新；
可重复的基准数字；视觉回归基准图；无障碍与 LAP 的自动化验收用例。

---

## 8. 待讨论

1. 自动 shell 集成（不改 dotfile）是否做？会不会碰用户的 shell 配置？
2. 滚回搜索与 URL 提示是否在 v1？
3. `TERM` 与 terminfo：先用 `xterm-256color` 还是提供自有 terminfo？
4. OSC 52 剪贴板读写的默认安全策略。
5. 字体缩放等快捷键默认绑定清单。

---

## 9. 参考与来源

**源码/本地资料**
- kitty 克隆：`docs/overview.rst`（设计哲学、键盘优先、配置单文件）、
  `docs/performance.rst`（延迟/流畅/能耗、PTY 线程与渲染分离、按需重绘与帧同步）、
  `docs/remote-control.rst`（`kitten @` 远程控制）、`docs/shell-integration.rst`、
  `kitty/options/definition.py`（约 245 个 `opt()` 选项）。
- libliui：`include/libliui/ui/accessibility.h`（角色含 `TEXT_AREA`/`TEXT_FIELD`、`HAS_TEXT`）、
  `include/libliui/agency/atspi.h`（World→AT-SPI 镜像与动作回调）。
- Kwi：`libs/ghostty-qt*`、`libs/kwi-terminal`、`src/settings/kwi.kcfg`（29 项）。

**外部来源**
- kitty 源码与文档：<https://github.com/kovidgoyal/kitty>（仓库内 `docs/`）
- kitty 0.51.1 发布与 docked windows 报道：
  <https://github.com/kovidgoyal/kitty/blob/master/docs/changelog.rst>、
  <https://www.yahoo.com/computing/articles/terminal-puts-command-line-tools-210016552.html>
- Ghostty 1.4.0 发布说明：<https://ghostty.org/docs/install/release-notes/1-4-0>
- Alacritty 0.17.0 更新：<https://alacritty.org/changelog_0_17_0.html>
- WezTerm 功能与配置列表：<https://wezterm.org/features.html>
- foot 手册页（含 URL 模式、搜索、OSC 7/133、server/systemd socket 单元）：
  <https://manpages.debian.org/testing/foot/foot.1.en.html>
- Contour 功能（Sixel/Kitty graphics/ReGIS）：
  <https://github.com/contour-terminal/contour/blob/master/docs/features.md>
- Rio（wgpu/Vulkan 路线）：<https://github.com/raphamorim/rio>
- Kwi：<https://invent.kde.org/utilities/kwi>、<https://blogs.kde.org/2026/11/01/introducing-kwi/>、
  <https://apps.kde.org/kwi/>
- rsterm（无障碍、自动 shell 集成、过程绘制框线字符）：
  <https://github.com/ui-hater/rsterm>
- Pibble（无障碍优先，Vulkan 优先；来自搜索摘要）：<https://github.com/UmbralCouncil/pibble>
- 2026-12 终端/SSH 对比文章（WezTerm 无新 tagged 版本等）：
  <https://github.com/adramelech/myxterm/blob/main/website/articles/terminals-and-ssh-clients-2026.html>
- Wayland 分数缩放问题示例（终端裁剪到子矩形）：
  <https://github.com/am-will/limux/issues/82>
- 终端控制 MCP 服务（以 tmux/PTY 包装的 Agent 集成现状）：
  <https://pypi.org/project/terminal-mcp/>、<https://pypi.org/project/iflow-mcp_wehnsdaefflae-terminal-control-mcp/>
