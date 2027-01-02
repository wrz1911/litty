<h1 align="center">litty</h1>

<h3 align="center">打开就好看的终端。</h3>

<p align="center">
  <i>原生 Wayland + Vulkan · 零配置 · 深色玻璃质感<br>
  Agent 和你共用同一块屏幕，读屏器听到的也是同一个世界。</i>
</p>

<p align="center">
  <img alt="Wayland only" src="docs/assets/badges/wayland.svg">
  <img alt="Vulkan native" src="docs/assets/badges/vulkan.svg">
  <img alt="C++26" src="docs/assets/badges/cpp.svg">
  <img alt="Accessibility: AT-SPI" src="docs/assets/badges/atspi.svg">
  <img alt="Agent: LAP" src="docs/assets/badges/agent.svg">
  <img alt="License: MIT" src="docs/assets/badges/license.svg">
</p>

<p align="center">
  <img src="docs/assets/litty-hero.png" alt="litty：fastfetch、fish + oh-my-posh 提示符，底部状态栏显示 Agent 正在操作" width="100%">
</p>

<p align="center"><sub>
fish + oh-my-posh（kushal）· fastfetch · 底部状态栏「Agent 正在操作…」<br>
实际 litty 窗口 + KDE Plasma 6.8 合成器外阴影，合成在 KDE Next 壁纸上
</sub></p>

---

> **Gitee 代码镜像**：本项目的 Gitee 同名仓库 [wrz1911/litty](https://gitee.com/wrz1911/litty) 仅为**纯代码镜像与托管备份**，代码自动同步自 [GitHub 主仓](https://github.com/wrz1911/litty)，以 GitHub 为准。Gitee 侧**不支持 Pull Request（不合并代码）**；Issues 与 Wiki 可照常使用，维护者会定期查看，但**所有问题处理与代码修改均在 GitHub 主仓进行**，完成后自动同步回本镜像仓库。

## 为什么是 litty

### 🪟 原生，是第一眼质感

**Wayland only + Vulkan only。** 没有 X11 或 OpenGL 的退路，窗口直接长在 Wayland 与 Vulkan 上。透明背景、合成器背景模糊（0.88 不透明度）、12px 圆角、默认深色主题，再加一套为终端设计的 **JetBrainsMono Nerd Font Mono + Noto Sans Mono CJK SC**：打开就是完成态，不用先翻配置文件。

窗口内容铺满整个表面，外框投影交给合成器（KDE Plasma 6.8+ 可用下方折叠的 KWin 窗口规则补上）。你调好的窗口大小会被悄悄记住——下次打开还是这个样子。

### 🤖 Agent 不是外挂

Agent 通过 LAP 直接写 PTY（`terminal.run` / `terminal.write`），不假扮键盘鼠标。它跑的命令、shell 回显和你的输入出现在同一块屏幕，也同步落在同一个 World 里。

它动手时，底栏会浮出 **「Agent 正在操作…」**，两秒后安静退场；等待授权时变成 **「Agent 访问请求 — Enter 允许 · Esc 拒绝」**。Agent 还可以在自己的标签里开一个独立 shell。没有弹窗，没有第二个状态栏，一切都在终端里。

### ♿ 无障碍与 Agent，同源共 World

同一份终端语义同时投影为 AT-SPI 可访问树：屏幕文本、选区、光标、逐字符几何全部对齐。Orca 51.2 已能端到端读出窗口标题与终端内容；polite / assertive 公告也走同一条投影。

读屏器听到的，与 Agent 操作的，不是两套状态。

### 🪶 零配置，也有手感

Firefox 风格多标签栏（紧跟最后标签右侧常驻可见的 `+`、悬停高亮动画，标签内右侧 `×` 关闭，放不下时左右 `<` / `>` 平滑滚动）、右键上下文菜单、终端必备回滚搜索（`Ctrl+Shift+F`）、多行粘贴安全确认、背景不透明度 30%–100% 自由调节（拖动滑条或步进，毛玻璃模糊独立可开关）与中键/拖选 PRIMARY 剪贴板（无全局菜单栏，底部隔开的「设置」入口打开轻盈自绘设置面板）、鼠标拖选 / 双击选词 / 三击选行、Ctrl+Shift+C/V、10 MiB 预算滚轮回滚（可调至 200 MiB）、新标签自动继承当前工作目录、IME（text-input-v3）、Kitty 键盘协议、鼠标与焦点上报、四种光标、盒线过程绘制……默认打开就是零配置完成态。

目前唯一主动写入磁盘的东西，是那次你调整过的窗口尺寸。

## 细节控

- **窗口** — 自绘 38px 顶栏与标签页、24px 底栏自动显隐、边缘拖拽 resize、双击最大化、12px 圆角、透明与合成器模糊。
- **终端** — ANSI 16/256 色与真彩色、粗斜体、五种下划线、四种光标、Kitty 键盘协议、鼠标/焦点上报、IME、选区与粘贴、有界回滚。
- **Agent / 无障碍** — LAP（`libliui-agency/0.3`）与 AT-SPI 共用同一份 World；Agent 可操作 PTY、开独立标签、经过审批；Orca 51.2 端到端验证。
- **可靠性** — 长输出、回滚和 LAP 事件日志都内存有界；细节在 [实现细节与验证记录](docs/VERIFICATION.md) 与 [性能基线](docs/PERFORMANCE.md)。

## 快速开始

Arch Linux 上需要：`libghostty-vt`、`libxkbcommon`、`nlohmann-json`、`ttf-jetbrains-mono-nerd`、`noto-fonts-cjk`，以及 clang / CMake / Ninja。

> litty 使用相邻的 [libliui](https://github.com/wrz1911/libliui) checkout 或已安装的 libliui CMake 包。本地相邻构建默认使用 `../libliui/build-jing-image`（上游 `jing-image` preset，`LIBLIUI_BUILD_IMAGE=ON`；普通 `build-jing-release` 默认关 IMAGE，litty 的 CMake 会拒绝链到 IMAGE=OFF 的树）：

```sh
# 在 ../libliui 中先构建一次（用于相邻构建树方式）：
cmake --preset jing-image
cmake --build --preset jing-image --target libliui_core libliui_unix libliui_agency libliui_agency_host libliui_image
```

```sh
git clone https://github.com/wrz1911/litty.git
cd litty
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++
cmake --build build
./build/litty
```

默认以 `-march=native -O3`（Release）编译。首次运行默认 960×600；调成喜欢的大小后，下次打开会记住。

<details>
<summary><b>LAP / Agent 连接</b></summary>

```sh
./build/litty --agency /tmp/litty.sock          # 每个新连接需在底栏按 Enter 允许 / Esc 拒绝
./build/litty --agency-auto-allow /tmp/litty.sock   # 开发 / 测试：自动全授权
```

调试可以用 libliui 的 `scripts/lap`（或系统包自带的 `libliui-lap`）；更完整的记录见 [实现细节与验证记录](docs/VERIFICATION.md)。

内置 **9 个 LAP 命令**（`libliui-agency/0.3`，均带 JSON Schema 参数校验）：

| 命令 | 参数 | 作用 |
| --- | --- | --- |
| `terminal.run` | `command`, `node?` | 向目标标签（默认当前活动标签）shell 写入一行命令并回车执行 |
| `terminal.write` | `data`, `node?` | 直接向 PTY 写入原始文本/控制字节（支持换行、Ctrl+C 等） |
| `terminal.status` | `node?` | 返回行列数、回滚位置、光标、鼠标/焦点模式、标题等状态 |
| `terminal.announce` | `message`, `priority?` | 通过 AT-SPI 向屏幕阅读器播报消息（`polite` / `assertive`） |
| `terminal.session.open` | `title?`, `activate?` | 新建一个 PTY 标签并返回其 World `node` id |
| `terminal.session.close` | `node?` | 关闭指定标签（默认当前活动标签），返回剩余标签数 `remaining`；关闭最后一个标签时 litty 正常退出（`remaining: 0`） |
| `terminal.session.activate` | `node`（必填） | 立即切换激活到指定标签，后续无 `node` 参数命令立即跟随 |
| `terminal.tabs` | `{}` | 返回有序标签列表 `tabs[{node,label,title,active}]`、`count` 与 `active_node` |
| `terminal.overlay` | `{}` | 返回当前打开的浮层（`settings` / `menu` / `paste_confirm` / `none`）及其可点控件的窗口逻辑坐标矩形（`id,x,y,w,h`），Agent 可按 `id` 精确点击而无需猜测像素偏移 |

</details>

<details>
<summary><b>安装到系统 / 应用菜单（Arch Linux 正式 PKGBUILD）</b></summary>

litty 当前**只以源码形式发布、滚动更新**，默认支持 **Arch Linux rolling**，提供正式 [`packaging/arch/PKGBUILD`](packaging/arch/README.md)（依赖系统 `libliui` 包，版本号跟随 commit 号滚动）。

开发测试期间可以直接链接本地工作目录（相邻 `../libliui` 构建树）运行 `./build/litty`；测试好后提交并推送，再走 `makepkg` 流程打包安装到系统：

```sh
cd packaging/arch
makepkg -s --noconfirm
sudo pacman -U litty-*.pkg.tar.zst
```

也可以通过 CMake 标准安装规则直接安装到系统（不推荐替代正式打包流程，仅开发调试用）：

```sh
sudo cmake --install build
```

</details>

<details>
<summary><b>KDE Plasma 6.8+：合成器外阴影</b></summary>

这不是必须的；但加上后，KWin 会给 litty 画上原生外阴影与描边（只阴影、无标题栏）：

```sh
kwriteconfig6 --file kwinrulesrc --group General --key Order litty-shadow
kwriteconfig6 --file kwinrulesrc --group litty-shadow --key Description 'litty CSD shadow'
kwriteconfig6 --file kwinrulesrc --group litty-shadow --key wmclass litty
kwriteconfig6 --file kwinrulesrc --group litty-shadow --key wmclassmatch 1
kwriteconfig6 --file kwinrulesrc --group litty-shadow --key wmclasscomplete false
kwriteconfig6 --file kwinrulesrc --group litty-shadow --key decorationpolicy 3
kwriteconfig6 --file kwinrulesrc --group litty-shadow --key decorationpolicyrule 2
qdbus6 org.kde.KWin /KWin reconfigure
```

已有其他窗口规则时，把 `litty-shadow` **追加**到现有 `Order=` 末尾。撤销：移除该规则组与 `Order=` 中的名称；没有其他规则时直接删除 `~/.config/kwinrulesrc` 并重新 `reconfigure`。验证方式见 [实现细节与验证记录](docs/VERIFICATION.md)。

</details>

<details>
<summary><b>多标签、右键菜单与设置面板（快捷键与操作）</b></summary>

**标签栏（Firefox 风格）**
- 紧跟最后一个标签右边的 `+`：平时清晰常驻可见，鼠标划入时高亮胶囊淡入并微放大的动画反馈，移走回落；点击新建标签。
- **新标签继承当前工作目录**：无论是点 `+`、`Ctrl+Shift+T`、右键「新建标签页」还是 LAP `terminal.session.open`，新标签默认进入当前活动标签 shell 的工作目录（读取 PTY 前台进程组 cwd 并校验目录有效；失效时安全回退默认目录）。
- 每个标签最右侧有 `×` 关闭按钮（也可鼠标中键点标签直接关闭）。
- 标签多到放不下时，自动在标签区最左和最右出现 `<` / `>` 滚动按钮（鼠标在标签栏上滚轮也能横向滚动）；标签严格裁剪在控制按钮左侧，绝不遮挡最小化/最大化/关闭。
- 快捷键：`Ctrl+Shift+T` 新建、`Ctrl+Shift+W` 关闭、`Ctrl+Tab` / `Ctrl+Shift+Tab`（或 `Ctrl+PageDown` / `Ctrl+PageUp`）前后切换、`Alt+1..8` 跳到第 N 个、`Alt+9` 跳到最后一个。

**右键菜单与中键粘贴（无全局菜单栏）**
- 终端区右键：复制、粘贴、全选、新建标签页、关闭当前标签页，最底部单独隔开的「设置」；在 vim/htop 等捕获鼠标的 TUI 程序里按 `Shift+右键` 呼出本地菜单。
- 标签上右键：新建标签页、关闭此标签页、关闭其它标签页，以及底部的「设置」（菜单从标签下方弹出）。
- 菜单支持鼠标悬停高亮、`↑`/`↓` + `Enter` 键盘选择、`Esc` 或点击外部关闭。
- 终端区鼠标中键：直接粘贴 PRIMARY 选择区文本；鼠标拖选/双击/三击选中时自动同步写入 PRIMARY 剪贴板。

**终端基础安全与查找**
- **多行粘贴安全确认**：粘贴内容含多行换行时先弹出轻量确认浮层（带行数与前几行预览），`Enter` 确认粘贴、`Esc` 取消，避免误粘贴命令直接执行；单行粘贴不打扰。
- **回滚搜索 `Ctrl+Shift+F`**：由 libghostty-vt 原生 `ghostty_search` 驱动，右上角实色小搜索条显示匹配计数（`k/N`）、所有匹配琥珀色高亮与当前选中蓝色高亮并自动滚入视野；`Enter`/`Shift+Enter` 或 `↑`/`↓` 前后跳转（循环环绕），支持输入法中文输入与粘贴搜索词，`Esc` 或点 `×` 关闭并清除高亮。

<p align="center"><img src="docs/assets/litty-find-bar.png" alt="litty 回滚搜索条：标签右侧常驻 + 按钮，右上角实色查找条与琥珀/蓝色匹配高亮" width="100%"></p>

**设置面板（由 libliui「巽为风」JSON Scene 引擎解析与布局）**

<p align="center"><img src="docs/assets/litty-settings.png" alt="litty 设置面板（由巽为风引擎求解绘制，品牌蓝胶囊分段、圆角开关与字号步进）" width="78%"></p>

支持以下 11 项设置，改动全部自动原子写入 `$XDG_CONFIG_HOME/litty/settings.conf`（默认 `~/.config/litty/settings.conf`）；点击面板外、`Esc` 或右上角 `×` 关闭：
- **主题外观**：深色 / 浅色 / 跟随系统（实时生效）。
- **终端字号**：`11–22pt` 步进（实时生效）。
- **窗口背景模糊**、**光标闪烁**（实时开关）。
- **背景不透明度**：`30%–100%` 自由调节（默认 `88%`，与默认毛玻璃观感一致）：滑条支持**按住拖动（1% 精度，拖动过程实时预览、松手一次落盘）**与**点击轨道直接跳转**，两侧 `−`/`+` 每次 `5%` 步进。透明度与模糊开关**相互独立**——不开模糊也能调出清透的纯半透明背景，开模糊则叠加毛玻璃质感。采用「背景层离屏一次合成」渲染：**顶栏、标签胶囊、正文与 4 个圆角内侧的不透明度严格一致**（绝不出现顶栏比正文实、标签胶囊完全不透明的叠加问题），**圆角外像素 alpha 严格为 0**，且**圆角造型固定不随滑条或模糊开关跳变**，前景文字与图标保持高不透明度清晰锐利。

<p align="center"><img src="docs/assets/litty-opacity-glass.png" alt="litty 背景不透明度调到 65% 时的叠加效果：彩色参考背景透出终端底色，前景文字保持清晰锐利" width="86%"></p>
- **选中自动复制 (PRIMARY)**（默认开）：鼠标拖选/双击/三击后自动写入 PRIMARY，配合中键粘贴。
- **多行粘贴确认**（默认开）：关闭后多行文本直接粘贴不弹确认框，供熟练用户选择。
- **新标签 Shell**：`自动`（默认 `$SHELL`）与自动检测本机已安装的 `bash` / `fish` / `zsh`（按真实路径去重）点击循环切换，对**新创建的标签**生效（不会重启当前正在运行的 shell）。
- **回滚缓冲**：`10–200 MiB`、步进 `10 MiB`（默认 `10 MiB`），对**所有已打开和新建的标签**实时生效。

</details>

## 文档

- [设计理念](docs/DESIGN.md) — 为什么是这样一个终端
- [实现细节与验证记录](docs/VERIFICATION.md) — 功能清单、兼容性、验收与调试记录
- [性能基线](docs/PERFORMANCE.md)
- [无障碍与 Orca](docs/A11Y-ORCA.md)
- [竞品格局与差异化分析](docs/LANDSCAPE.md)
- [libliui 缺口清单](docs/LIBLIUI-GAPS.md)

平台基线：Wayland only + Vulkan only；本机验证目标为 Arch Linux / KDE Plasma。

> 设置入口已内置在右键菜单最底部（单独隔开一项「设置」），也可按 `Ctrl+,` 打开：支持深色 / 浅色 / 跟随系统主题、窗口背景模糊、光标闪烁与终端字号实时调节，改动自动保存。
>
> **长期目标进展与边界**：日常终端核心交互（复制粘贴、PRIMARY 联动、多标签与 cwd 继承、回滚搜索、多行粘贴保护、主题与字号/回滚/Shell 设置）已完整；Agent 侧已通过 9 个 LAP 命令（含 `terminal.tabs` / `terminal.session.close` / `terminal.session.activate` / `terminal.overlay` 精确控件坐标）实现免坐标标签管理与浮层操作。仍**明确不做分屏（Split Panes）**：分屏树、焦点路由与平铺快捷键会带来明显的交互与复杂度膨胀，与 litty「简洁克制、开箱即用」的定位冲突；字体族/连字等深度字体定制与 DSH/Node 侧专用客户端封装可作为后续按需扩展。

<div align="center"><sub>MIT · Wayland + Vulkan · made with care.</sub></div>

---

**立场声明：关于 AI 使用与 Anthropic**

本项目欢迎开放地学习、使用、修改与分发，也欢迎作为开放研究与训练材料；现有 MIT 许可证不变。

本项目维护者（wrz1911 / 地天泰）反对 Anthropic 近期成批收购并销毁实体书用于 AI 训练、同时限制外部用户开展 LLM 预训练研究却对自身内部模型豁免的做法，也不欢迎 Anthropic 及其关联方使用本项目内容进行训练、评估、蒸馏或类似用途。相关社区讨论与许可证见 [MITNC（MIT + NO CLAUDE）](https://github.com/the-shop/mitnc)。

> 本段仅为维护者的立场声明，不是许可证的附加条件，也不改变 MIT 许可证授予任何人的权利。
