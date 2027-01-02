# litty 项目记忆（AGENTS）

> litty 是基于 libliui 的原生 Wayland/Vulkan 终端（Agent 与用户共用同一块屏幕）。每次会话先读本文件。

## 1. 定位与依赖

- 仓库：GitHub `wrz1911/litty`（`main` 为唯一主仓；Gitee `wrz1911/litty` 为自动同步的纯代码镜像，不合并 Gitee PR）。本地只配 GitHub `origin`。
- 技术栈：Arch Linux、Wayland only、Vulkan、C++26、Clang ≥ 23、libghostty-vt、libliui（LAP `libliui-agency/0.3`，链 `libliui::core`/`unix`/`agency`/`agency_host`/`image`）、xkbcommon、nlohmann-json。
- 只使用 libliui **公开 API 与公开共享库**（不复制、不编译 libliui 私有源码）。

## 2. 源码滚动发布与打包/部署流程（用户约定）

- **发布形式**：当前只以源码发布、滚动更新，默认支持 Arch Linux rolling，提供正式 `packaging/arch/PKGBUILD`（单包 `litty`，版本号跟随 commit 号 `0.1.0.r<N>.g<hash>`）。不维护二进制发行版仓库或 deb/rpm 包。
- **开发新功能、测试期间**：**可以直接链接本地工作目录**（相邻 `../libliui` 构建树如 `../libliui/build-jing-image`，或 `~/jing` 下 `libliui` / `jing` 工作目录的构建产物）增量编译、直接运行 `./build/litty` 或跑定点测试，**不需要每改一次就走系统包安装**。
- **测试好后直接推送系统包（走 makepkg 流程）**：
  1. 先 commit 到 `main` 并 push GitHub（`PKGBUILD` 的 `source` 取本地 git `main`，**未 commit 的改动打不进包**）；
  2. `cd packaging/arch && makepkg -s --noconfirm` 正式出包（从干净克隆构建并验证 CMake `install()` 规则）；
  3. 用 `sudo pacman -U` 直接安装到本机系统包（已授权），并通过 `ssh note` scp 包后在 `note` 上 `sudo pacman -U` 推送安装到系统（`note` 可达）。依赖 `libliui` 时确保系统 `libliui` 包先装或同一条 `pacman -U` 一起装。

## 3. 构建、测试与安全红线

- 本地构建：默认 `cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++`；`find_package(libliui)` 优先使用已安装系统包，未安装时回退 `LITTY_LIBLIUI_BUILD_DIR`（默认 `../libliui/build-jing-image`）。
- 桌面安全：**绝不操作用户桌面 KWin 或 `wayland-1` 测试窗口**；GUI 测试用私有虚拟 KWin（`kwin_wayland --virtual`）或 `../libliui/tests/testkit` 的 `VirtualKWinSandbox`。增量测试优先，不默认跑全量无关测试。
- 进程清理只用精确 PID 或 `pgrep -x litty` 精确名，**严禁 `pkill -f` / `pgrep -f`**；删临时目录只删精确路径。
- Git：简体中文 commit message 写 `/tmp/<name>_msg.txt` 后 `git commit -F`；**只 `git add <明确文件>`，严禁 `git add .`**；push 前 `git fetch origin main`，落后先 `rebase`，**严禁 `--force`**；不提交 `build/`、`pkg/`、`src/` 打包缓存或 `*.pkg.tar.zst`。
