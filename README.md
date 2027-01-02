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

多标签页、Agent 独立标签、鼠标拖选 / 双击选词 / 三击选行、Ctrl+Shift+C/V、10 MiB 预算的滚轮回滚、IME（text-input-v3）、Kitty 键盘协议、鼠标与焦点上报、四种光标、盒线过程绘制……默认就可用。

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

调试可以用 libliui 的 `scripts/lap`；更完整的记录见 [实现细节与验证记录](docs/VERIFICATION.md)。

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

## 文档

- [设计理念](docs/DESIGN.md) — 为什么是这样一个终端
- [实现细节与验证记录](docs/VERIFICATION.md) — 功能清单、兼容性、验收与调试记录
- [性能基线](docs/PERFORMANCE.md)
- [无障碍与 Orca](docs/A11Y-ORCA.md)
- [竞品格局与差异化分析](docs/LANDSCAPE.md)
- [libliui 缺口清单](docs/LIBLIUI-GAPS.md)

平台基线：Wayland only + Vulkan only；本机验证目标为 Arch Linux / KDE Plasma。

> 还没做：设置 / 配置界面（浅色主题、跟随系统开关留待后期）、DSH/Node LAP 客户端。

<div align="center"><sub>MIT · Wayland + Vulkan · made with care.</sub></div>

---

**立场声明：关于 AI 使用与 Anthropic**

本项目欢迎开放地学习、使用、修改与分发，也欢迎作为开放研究与训练材料；现有 MIT 许可证不变。

本项目维护者（wrz1911 / 地天泰）反对 Anthropic 近期成批收购并销毁实体书用于 AI 训练、同时限制外部用户开展 LLM 预训练研究却对自身内部模型豁免的做法，也不欢迎 Anthropic 及其关联方使用本项目内容进行训练、评估、蒸馏或类似用途。相关社区讨论与许可证见 [MITNC（MIT + NO CLAUDE）](https://github.com/the-shop/mitnc)。

> 本段仅为维护者的立场声明，不是许可证的附加条件，也不改变 MIT 许可证授予任何人的权利。
