# litty 项目记忆（AGENTS）

> litty 是基于 libliui 的原生 Wayland/Vulkan 终端（Agent 与用户共用同一块屏幕）。每次会话先读本文件。

## 1. 定位与依赖

- 仓库：GitHub `wrz1911/litty`（`main` 为唯一主仓；Gitee `wrz1911/litty` 为自动同步的纯代码镜像，不合并 Gitee PR）。本地只配 GitHub `origin`。
- 技术栈：Arch Linux、Wayland only、Vulkan、C++26、Clang ≥ 23、libghostty-vt、libliui（LAP `libliui-agency/0.3`，链 `libliui::core`/`ui`/`unix`/`agency`/`agency_host`/`image`）、xkbcommon、nlohmann-json。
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

## 4. UI 浮层（巽为风）与测试踩坑经验（新增）

- **模块结构**：菜单与设置浮层在 `src/overlay_xun.hpp/.cpp`（用公库 header-only 巽为风引擎：构造 JSON Scene → `libliui::xun::json::scene_from_json` 严格解析 → `Engine::solve` 求解 → `Engine::hit_test` 命中 → `libliui::xun::draw_plan` 绘制；Switch 等自定义控件用 `Kind::custom` + `LeafDrawFn` 自绘）。设置持久化在 `src/settings.hpp/.cpp`（`~/.config/litty/settings.conf` 原子写）。litty 现在链接 `libliui::ui`（`Theme` 等公开接口）。终端搜索用 libghostty-vt 原生 `ghostty_search_*`（封装在 `src/terminal.cpp` 的 `set_search`/`search_next`/`search_prev`/`search_highlights`，随 Terminal 析构先 `ghostty_search_free` 再 free terminal）；多行粘贴确认在 `on_paste` 拦截含内部换行的文本交 `OverlayXun::solve_paste_confirm` 渲染（`Enter` 确认 / `Esc` 取消），搜索条打开时 IME 提交与粘贴进入搜索词而非 PTY。拖选/双击/三击结束自动 `copy_text_primary` 同步 PRIMARY。`+` 位置在 `tab_strip_metrics().plus_x`：未溢出紧跟最后一个标签右侧、溢出时固定右端槽位，`+` 平时 `plus_alpha_=0.58` 常驻可见，hover 动画到 1.0。**不加全局菜单栏**，设置入口只在右键菜单最底部隔开的「设置」与 `Ctrl+,`。
- **长期目标实现约定（2027-01-02）**：① LAP 共 9 个命令，注册在 `src/lap.cpp` `Lap::start`（数组循环 `libliui_agency_world_add_command`），统一由 `Impl::handle_command` 分发（新命令必须加入函数开头的白名单布尔并放在 `field` 检查之前 return；错误用 `fail` 或依赖 JSON Schema 预检）；标签回调在 `LapOps`（`close_session` 返回剩余数或负值表示未找到，通过 `schedule_session_close` post 延迟关闭，禁止在 LAP 回调栈里直接析构 Session）与 `app.cpp` `ops` 绑定。② 新标签 cwd 继承在 `add_session` 开头取 `session_cwd(active_session())`（`tcgetpgrp(pty->fd())` 取前台 pgrp、失败回退 `pty->pid()`，`process_read` 读 `cwd` 并用 `std::filesystem::is_directory` 校验）传入 `start_shell` 的 `options.cwd`（`options.argv` 留空让 libliui 用 `program` 作 argv[0]，空 `program` 走 `$SHELL`）。③ `settings.hpp` 字段：`theme_mode`/`blur`/`cursor_blink`/`font_size`/`auto_primary`/`paste_confirm`/`shell`（空=自动）/`scrollback_mb`（10–200 MiB，`Terminal::set_scrollback_bytes` 运行时实时调整）/`background_opacity`（30–100 整数百分比，默认 88 对应历史默认 0.88 毛玻璃观感）。④ `OverlayXun` 设置面板前缀含 `sh:`/`rb:`/`op:`（`hit_id` 与 `control_boxes` 两处列表同步，`fs:val`/`rb:val`/`op:val` 排除非交互文本）。背景不透明度滑条为自绘 leaf `litty.slider`（`pad=7` 内缩轨道，绘制圆心与 `update_opacity_drag` 命中比例公式严格一致）：拖动 `move` 实时 `apply_settings_now` 预览但**不写盘**，`release` 一次 `save_settings`（依赖 Wayland 隐式指针抓取，即使拖出面板也能收到 release）；窗口背景渲染（`draw_window_background` + 持久 `bg_layer_`）：所有背景（窗口圆角底、非默认 cell 背景 `render_cell_backgrounds`、顶/底栏底与标签胶囊底 `draw_chrome_backgrounds`）先在离屏 Layer 内按 alpha=1 画好保留层次，再以 `set_alpha(background_opacity/100)` 一次 `end_layer` 合成到主 canvas；`render` 的文字/选区/光标与 `draw_chrome` 的文字/图标/浮层画在主 canvas 保持清晰——严禁把半透明底色多层叠画到同一区域（会导致 src-over alpha 叠加不均）。圆角半径 `window_corner_radius()` 只取决于 `maximized_`/`fullscreen_`/`tiled_`（浮动窗口固定 `theme_.corner_radius`），绝不随不透明度滑条或模糊开关改变（避免四角造型与 `set_background_blur_radius` 跳变）。**测窗口 BGRA 像素 alpha 前必须先清选区（如按一次 Esc 触发 `on_key` 清选区）**，否则选区高亮色块会把采样点 alpha 抬到 255。**GUI 沙箱测试点击浮层控件一律用 LAP `terminal.overlay` 返回的控件矩形中心坐标（按 id 查），严禁写死面板局部像素偏移**，避免布局调整后测试误点。
- **巽为风绘制坐标坑（实测）**：`draw_plan` 内背景矩形吃 `canvas_translate`，但文字 `draw_text_runs` 按传入的 `node.content.x/y` 当屏幕绝对坐标绘制、不吃 canvas translate。因此 `OverlayXun::draw` **禁止用 `canvas_translate` 平移面板**，必须复制 `plan` 并递归给每个节点的 `box` 和 `content` 加上面板屏幕原点 `(ox, oy)` 后直接 `draw_plan`。
- **场景 JSON schema**：`scene_from_json` 顶层必须是 `{"revision":N,"root":{...Node...}}`；`Kind::custom` 不能有 `children` 且必须给固定尺寸；`hit_test` 返回的 `HitResult.chain` 是**最深子节点在前**（`[label, row, root]`），遍历 `chain` 按 `"item:"`/`"theme:"`/`"sw:"`/`"fs:"`/`"st:"` 前缀取业务行 id。
- **自动化测试抓帧坑（实测）**：litty `render.snapshot` 立即返回最近一次已完成的 `capture_next` 缓存（`frame_generation` 是完成计数），连续密集调用会把大量 capture 排入 FIFO 队列导致读到 2 秒前的旧像素，甚至并发回调乱序覆盖 `impl.frame`。测试静态画面必须先安静等待排空，再按「连续两次新 capture 像素完全一致」的稳定帧判据取帧；`input.inject` 顶层方法的参数格式为 `{"event": {...}}`。
- 定点测试：`ctest --test-dir build -R '^litty\.' --output-on-failure`（`litty.ui_chrome` 为私有 `VirtualKWinSandbox` 端到端验收，依赖相邻 `../libliui/tests/testkit`，缺失时自动 `SKIP:`）。
