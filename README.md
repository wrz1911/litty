# litty

一个基于 [libliui](https://github.com/wrz1911/libliui) 的 Vulkan 原生终端：
默认零配置、打开就好看，架构级原生支持无障碍（AT-SPI）与 LAP（Agent 操作）。

**当前状态：首版骨架已可运行（2026-12-27）。** 已能在 KDE Plasma / Wayland 上打开真实终端、
运行 `$SHELL`、渲染 libghostty-vt 的网格，并通过 LAP 暴露与 AT-SPI 同源的终端 World。

## 独有之处

- **Agent 直接操作 PTY**：LAP 命令 `terminal.run` / `terminal.write` 直接写入 PTY，
  不模拟键盘鼠标；Agent 输入的命令、shell 回显与程序输出和人类输入显示在同一块
  终端屏幕上，并同步投影到同一个 World（LAP 快照 / AT-SPI 可访问文本）。
- **LAP 与 AT-SPI 同源共 World**：屏幕文本、光标、逐字符几何来自同一份终端语义，
  读屏器与 Agent 不是两套状态。

## 目前已实现

- Wayland + Vulkan 窗口（libliui core），默认字体 JetBrainsMono Nerd Font Mono（与
  JetBrains Mono 同度量）+ Noto Sans Mono CJK SC。
- 持久 PTY 会话（libliui_unix `PtySession`）：启动 `$SHELL`、双向读写、resize、信号/退出回收。
- VT 内核：libghostty-vt 1.1.0（UTF-8/宽字符/组合字符、SGR、光标、标题、键盘编码）。
- 固定网格渲染：ANSI 16 色 + 256 色、真彩色、粗体/斜体（缺面时合成）、五种下划线、
  faint/inverse/invisible、strikethrough/overline、四种光标样式、盒线/块字符过程绘制。
- 键盘：经 libghostty-vt KeyEncoder（含 Kitty 键盘协议 flags、app cursor keys、
  modifyOtherKeys）；Tab 补全、方向键/Home/End/F 键、Ctrl/Alt 组合。
- 鼠标上报（TUI 兼容）：DECSET 1000/1002/1003，输出格式 X10/UTF-8/SGR/URxvt/
  SGR-Pixels 由 libghostty-vt 鼠标编码器生成；滚轮编码为按钮 4/5，拖拽携带按住的
  按钮；Shift 默认旁路回本地选区/滚动（XTSHIFTESCAPE 可捕获）。
- 焦点上报：DECSET 1004 开启时窗口焦点变化向 PTY 发送 `CSI I`/`CSI O`。
- 窗口标题跟随（OSC 0/2）、resize 重排、光标位置/形状。
- 滚轮回滚：鼠标滚轮、Shift+PageUp/PageDown、LAP/AT-SPI `scroll` World 动作；
  回滚历史默认 10 MiB 字节预算（超出淘汰最旧历史，页粒度下约 11,250 行）；
  `terminal.status` 报告滚动条位置/光标/活动屏幕/键盘模式。
- 选区与复制粘贴：鼠标拖选、双击选词、三击选行；Ctrl+Shift+C 复制、
  Ctrl+Shift+V 粘贴（按终端模式做 bracketed paste 编码）；选区高亮。
- 默认外观：窗口透明 + 合成器背景模糊（支持时默认开启，背景不透明度 0.88；
  合成器不支持模糊时保持不透明；支持模糊时窗口背景为 12px 圆角，模糊区域也按
  圆角裁剪（`set_background_blur_radius`，2*12+1 个矩形近似），不向透明角扩散）；
  窗口内容铺满整个表面（无应用自绘阴影边距/透明列；外层窗口投影由合成器负责）；
  默认深色主题：打开即为深色，不读取/不监听 portal `color-scheme`（2026-12-28
  产品决定）；浅色主题（背景 `{244,245,248}`@0.92、前景 `{32,35,42}` 等）与
  运行期 `Terminal::set_theme` 保留，供后期设置层使用；
  光标闪烁（DEC 模式 12，530ms，聚焦时闪烁，按键输入重置）。
- 窗口尺寸记忆：启动时从 `$XDG_CONFIG_HOME/litty/window.conf`（默认
  `~/.config/litty/window.conf`）恢复上次普通浮动窗口的逻辑尺寸（`width=`/`height=`）；
  首次或文件无效时默认 960×600。尺寸变化后 500ms 内写入（临时文件 + 原子 rename；
  连续拖动时最多每 500ms 一次），退出时再落盘；最大化/平铺/全屏期间的合成器尺寸
  不覆盖已保存的普通尺寸。这是自动会话状态，不需要设置界面。
- IME（text-input-v3）：光标矩形随终端光标更新；preedit 在光标处带下划线显示，
  commit / delete_before / delete_after 写入 PTY；LAP `input.inject` 支持 text/ime
  事件（可在无真实输入法时驱动测试）。
- 窗口外观：客户端自绘（CSD）顶栏 38px——左侧标题 tab 区（预留未来多 tab）、右侧
  自绘最小化/最大化或还原/关闭按钮；顶栏拖动移动、双击最大化、窗口边缘拖动调整大小；
  底栏 24px 默认隐藏，仅在 Agent 正在操作/演示或等待用户输入（访问请求）时自动出现；
  出现时终端网格自动缩短行数（25↔24 行）顶起内容到栏上方，不遮挡/不越界；2 秒无活动
  后自动隐藏并恢复 25 行，不参与滚屏与选区。
- 运行期授权审批：`--agency SOCKET` 开启 LAP 时每个连接在 `session.hello` 前由用户
  审批——底栏提示 + Enter 允许 / Esc 拒绝；同一请求在 AT-SPI 暴露 host-only
  `Agent access request` dialog（`allow`/`deny` 动作，Agent 快照不可见）；客户端断开
  自动清理；审批期间终端键盘/指针/粘贴输入被拦截（顶栏窗口控制仍可用）；开发/测试
  可用 `--agency-auto-allow SOCKET` 自动全授权。
- 多标签页：顶栏 tab 区显示每个终端标签（标题跟随 shell，活动标签高亮）；Ctrl+Shift+T
  新建标签（独立 shell/PTY）、Ctrl+Shift+W 关闭、Ctrl+Tab / Ctrl+PageDown 下一个、
  Ctrl+Shift+Tab / Ctrl+PageUp 上一个；点击 tab 切换；标签的 shell 退出自动关闭该标签，
  最后一个标签退出即退出应用；LAP `terminal.session.open` 可由 Agent 创建独立 PTY
  标签（可选 title/activate，返回 `litty.terminal.N` 节点 id），World 同时投影所有
  标签的 terminal 节点。
- LAP（`--agency SOCKET`）：`litty.window` + `litty.terminal`（以及 Agent 创建的
  `litty.terminal.N`；role=terminal，value/
  text.rects/caret/anchor）、`scroll` 动作（`delta`/`to`/`row` 以及 AT-SPI
  的 `type`/`start`/`end`/`to_point`）、`set_text_selection` 动作（caret/anchor
  为 UTF-8 字节偏移；两个动作均带 `action_details`：说明、JSON Schema 参数与示例，
  可从 `observe.snapshot` 直接发现参数约定）、`input.inject` 键/指针/文本/IME/焦点注入、
  `terminal.session.open`（title/activate → 新标签与节点 id）、`terminal.run`/
  `terminal.write` 直接 PTY 命令与 `terminal.status`（均可选 `node` 参数，默认活动标签）、
  `terminal.announce`（polite/assertive 屏幕阅读器公告，Agent 执行
  `terminal.run` 时自动 polite 播报）、`render.snapshot`（仅 litty 自己窗口帧；
  bgra8 或 PNG（`format:"png"`，经 libliui_image 服务端编码），支持 inline/artifact）。
- AT-SPI：同一 World 自动投影（host `atspi_application_name = litty`），终端角色、
  文本、caret/anchor 选区、逐字符几何、Text 滚动（`ScrollSubstringTo`）经真实
  AT-SPI 总线验证（只读终端不经 AT-SPI 修改选区）；`Announcement` 信号经真实
  AT-SPI 监听器验证（polite/assertive 与合并，公告不改变 World seq）；窗口节点在
  聚焦时带 AT-SPI `active` 状态（供 Orca 识别活动窗口），已被 Orca 51.2 端到端
  验证（见 [docs/A11Y-ORCA.md](docs/A11Y-ORCA.md)）。

## 已验证的兼容性

- 功能测试以 bash 为主（大多数用户的默认 shell）；fish 4.9.3 + oh-my-posh 33.6.1
  作为启动链装饰的兼容性样例单独验证。
- fish 4.9.3 + oh-my-posh 33.6.1 启动链（powerline、Nerd 图标、CJK、git/cmake 段、右对齐段）。
- bash 5.x legacy 键盘模式（Ctrl+C 中断、Tab 补全、上箭头历史）。
- LAP 驱动：`echo` 输出、Tab 补全、历史、Ctrl+C、标题随 `sleep` 变化、直接 PTY 命令、
  滚动（`scroll` 动作/滚轮/Shift+PageUp/PageDown/`terminal.status`）。
- 选区与剪贴板：World/AT-SPI 选区同步、鼠标拖选/双击选词、窗口帧高亮采样、
  Ctrl+Shift+C/V（配合 `wl-copy` 粘贴验证）。
- 默认外观：`WAYLAND_DEBUG` 确认 `get_background_effect`/`set_blur_region` 请求，
  深色主题下窗口帧背景 alpha=224（0.88）；圆角模糊区域由 25 个矩形组成（上下各 12 条 1px
  条带 + 中间整宽矩形），与 12px 圆角一致；开启/关闭 DEC 模式 12 的闪烁帧差分验证。
- 窗口内容铺满表面：窗口帧 1440×900（960×600 逻辑 @1.5×），无 24px 阴影边距/
  透明列；左缘即终端背景（深色 alpha=224），圆角 12px 角点透明；LAP status/echo
  回归通过；外层窗口投影由合成器负责。
- IME：`WAYLAND_DEBUG` 确认 `zwp_text_input_v3` enable 与 `set_cursor_rectangle`；
  LAP 注入 text/ime 验证 commit、preedit（窗口帧确认 `ni` 带下划线）、`你` 提交与
  delete_before；启用 IME 后键盘输入仍正常。
- 鼠标/焦点上报：bash 会话中原始模式助手开启 1000/1006/1004；LAP 注入左键按下/
  松开（SGR `0;5;3M`/`m`）、滚轮（按钮 64）、Ctrl 修饰点击、Shift 点击不发给
  PTY（本地选区）、焦点失去/得到（`CSI O`/`CSI I`）；助手退出后模式复位。
- PNG 渲染：`render.snapshot` 的 `format:"png"` 返回 1440×900 RGBA PNG（inline
  与 artifact 两种传输均可解码），与 bgra8 经客户端转换的 PNG 逐像素一致；未知格式报错。
- 运行期审批与窗口外观（bash 会话）：AT-SPI `allow` 批准首个连接；已授权会话注入
  Enter/Esc 分别批准/拒绝；AT-SPI `deny` 拒绝（返回 `authorization denied`）；
  待审批时底栏显示「Agent 访问请求（pid …）— Enter 允许 · Esc 拒绝」、Agent 快照不含
  host-only 节点、窗口帧底栏有提示文字；客户端断开后提示自动清除；底栏自动显隐与
  动态网格：空闲 25 行/无底栏，`terminal.run` 或按键注入时 24 行/出现
  「Agent 正在演示…」「Agent 正在操作…」，2 秒后隐藏并恢复 25 行；自绘关闭按钮退出
  litty；`--agency-auto-allow` 回归通过。
- 多标签页（bash 会话）：Ctrl+Shift+T 新建（新 shell 与首标签内容互不可见）、
  Ctrl+Tab 往返切换、点击 tab 切换、`exit` 自动关闭标签回到首标签、Ctrl+Shift+W
  关闭；选区 caret/anchor、滚动 offset、LAP 文本注入回归通过。
- Agent 独立 PTY 会话：`terminal.session.open` 返回 `litty.terminal.1`；
  `terminal.run` 按 node 分别写入两个标签、内容互不可见；`terminal.status`/选区
  `set_text_selection`/`scroll` 均按 node 定位；`activate:false` 后台标签不改变活动
  标签；`exit` 后节点被移除；AT-SPI 同时出现 Terminal 与 Agent 节点的 terminal
  角色/动作。
- 性能基线（2026-12-28，详见 [docs/PERFORMANCE.md](docs/PERFORMANCE.md)）：
  `terminal.status` 往返 ~17ms、按键回显 ~23ms、`seq` 50 万行 ~0.36s、回滚 ~11,250 行、
  长输出后 RSS 84.8MB 稳定；空闲 CPU 0.2–0.5%（无客户端）、~1.3–1.7%（Agent 连接中）。
- 长跑验收（30s/阶段，`tools/longrun_check.py`）：持续输出 300k 行 RSS 63.7→76.5MB、
  i915 DRM 86,188→88,240 KiB、fd/线程 41/6 稳定；20 次 Agent 标签开关无 fd/线程/DRM
  增长；双后台标签峰值 RSS 98.7MB、关闭后回落 78.6MB；负载下 status p50 10.1ms、
  结束后 17.2ms。
- LAP 事件与日志有界（2026-12-28，libliui 0b259af）：litty 的 World 发布按帧执行
  （600k 行输出约 4s 内只产生 35 条 `node.changed`）；libliui 将 World 事件日志
  限制为约 8 MiB/32768 条并把旧事件折叠进回放基线，订阅游标落后时发送
  `events.dropped`，`time.control replay` 标记 `truncated/oldest_seq`；30,000 次
  8 KiB 节点更新 RSS 稳定约 14.4 MiB。
- 外观与播报（深色主题）：窗口帧角点 alpha=0、内部 alpha=224（12px 圆角 + 0.88 不透明度）；
  AT-SPI 监听器收到 `hello-announce`(polite)、`Agent ran: …`(polite) 与
  `urgent`(assertive)，World seq 不变。
- Orca 端到端朗读（2026-12-28，Orca 51.2，详见 [docs/A11Y-ORCA.md](docs/A11Y-ORCA.md)）：
  窗口节点补 AT-SPI `active` 状态后，Orca 读出窗口标题与终端当前行；`terminal.announce`
  polite/assertive（事件 `(1,0,…)`/`(2,0,…)`，优先级 HIGH/HIGHEST）、`terminal.run`
  自动播报与后台 Agent 标签公告均出现在 `SPEECH OUTPUT`；连接本地 speech-dispatcher
  后实际发送 `<speak>…</speak>` 到 TTS 层（dummy 模块，不验证音频合成）。
- 默认深色主题（2026-12-28）：真实 KDE portal `color-scheme=2` 下 litty 启动仍为
  深色，窗口帧背景 `(27,30,36,224)`、顶栏 `(22,25,30,255)`；启动不再读取/监听
  portal color-scheme；浅色主题、`theme_for_scheme` 与运行期 `Terminal::set_theme`
  仍由单测覆盖（SGR 调色板重新解析），保留给后期设置层，真实运行时不自动切换。
- 终端格背景无缝（2026-12-28，fish 4.9.3 + oh-my-posh 33.6.1 kushal 主题）：
  1.5× 缩放下格宽 13.5 物理像素；修复前每 27px 出现一条抗锯齿浅色竖线
  （154/181/208 列 `(126,211,251,250)`），行边缘半像素发白。根因在 litty
  每格单独绘制背景矩形，与 oh-my-posh 无关；背景对齐物理像素后窗口帧扫描
  纯色条内部 0 杂色，4 行青色 + 4 行绿色 60 列纯色块内部 0 空洞，powerline
  段间箭头与右侧 diamond 胶囊颜色直接切换。
- Nerd 字形与右侧胶囊（2026-12-28）：默认拉丁字体改为 JetBrainsMono Nerd Font
  Mono（advance 600/upm 等度量与 JetBrains Mono 一致，仍为 25 行）；原先
  U+E0B6/E0B4 端帽回退到 Adwaita Mono，端帽高度约 29px 对背景 31px 出现台阶和
  拼接感；Nerd 字形端帽高度 30→31px，红色/灰色胶囊圆润贴合。本地 kushal 主题同步：
  成功且瞬时完成隐藏右侧块，失败显示红色 ✗ 胶囊，耗时 ≥500ms 显示灰色时间胶囊。
- 窗口尺寸记忆（2026-12-28）：配置缺失时以默认 960×600 启动；用 KWin 脚本把测试
  窗口调为 1100×700 后，500ms 内 `window.conf` 写入 `width=1100`/`height=700`；
  最大化（1707×914）再还原后配置保持 1100×700；正常关闭后以同一
  `XDG_CONFIG_HOME` 重启，新窗口直接以 1100×700 打开。测试实例使用临时配置目录，
  不改动真实用户配置；`litty.window_config` 单测覆盖解析、格式校验与原子写入回读。
- 验证方式：libliui `scripts/lap` 的 `probe`/`call`/`capture` 与 Python AT-SPI 客户端；
  窗口帧通过 LAP `render.snapshot` 获取，不依赖全屏截图。

## 验收状态（2026-12-28）

- libliui 基础缺口：v1 所需的 G1–G6、G10、G11 已补齐并验证；G7（字体栅格化）
  维持现状、G9（高质量模糊/backdrop）不做，均为按需项；G8（窗口装饰）由 litty
  用现有 Canvas 自绘满足（详见 [docs/LIBLIUI-GAPS.md](docs/LIBLIUI-GAPS.md)）。
- 终端 v1（DESIGN）：Wayland/Vulkan 窗口、默认字体与深色主题、持久 PTY、格子渲染、
  选区/复制粘贴、滚轮回滚、IME、resize/标题/光标、CSD 自绘顶栏（内容即窗口、无自绘阴影边距）、默认背景
  模糊与圆角、窗口尺寸记忆、LAP + AT-SPI 同源 World、Agent 直接 PTY 与独立标签、Orca 端到端朗读、
  运行期授权审批均已在真实 KDE/KWin 会话验证；长跑与事件日志内存有界（见
  [docs/PERFORMANCE.md](docs/PERFORMANCE.md)）。
- 跨出 v1 范围额外完成：多标签页、Agent 独立 PTY 会话（`terminal.session.open`）、
  Orca 朗读，以及浅色主题/运行期重着色能力（保留供后期设置层）。后期项见下。

## 尚未实现

设置/配置层（含浅色主题/跟随系统开关，后期）、DSH/Node LAP 客户端（后期）等。

## 构建与运行

依赖（Arch）：`libghostty-vt`、`xkbcommon`、`nlohmann-json`、`ttf-jetbrains-mono-nerd`、
`noto-fonts-cjk`；libliui 可通过安装的 CMake 包或相邻 checkout 的
`../libliui/build-jing-release` 提供（默认后者）。litty 依赖 libliui 的 PNG 图像
模块：配置 libliui 时需开启 `-DLIBLIUI_BUILD_IMAGE=ON`（默认关闭）。

```sh
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++
cmake --build build
./build/litty                        # 普通运行
./build/litty --agency /path.sock    # 开启 LAP socket；每个连接需 Enter/Esc 审批
./build/litty --agency-auto-allow /path.sock  # 开发/测试：自动全授权
ctest --test-dir build               # 无窗口终端模型/输入编码测试
```

默认以 `-march=native -O3` 编译（`CMakeLists.txt` 直接设置，默认 Release）。
仓库根目录提供 `litty.desktop`：`Icon=utilities-terminal` 使用系统图标主题自带的
终端图标，`StartupWMClass=litty` 与窗口 `app_id`（`litty`）匹配；安装到用户菜单：

```sh
install -Dm644 litty.desktop ~/.local/share/applications/litty.desktop
update-desktop-database ~/.local/share/applications
kbuildsycoca6
```

### KDE Plasma 6.8+ 合成器外阴影（可选）

litty 的窗口内容铺满整个表面，外框投影由合成器负责。KDE Plasma 6.8 起，KWin
可以为 client-side decoration（CSD）窗口提供“只有阴影（无标题栏）”的装饰，但需要
一条窗口规则 opt-in（Breeze 装饰主题已声明支持 `shadow` 样式）。本机配置：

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

- `wmclass=litty` + `wmclassmatch=1`（精确匹配）只作用于 litty 的窗口；
  `decorationpolicy=3`（Shadow）+ `decorationpolicyrule=2`（Force）。
- KWin 6.8 的规则索引是 `[General] Order=<规则组名>`；已有其他规则时应把
  `litty-shadow` 追加到现有 `Order=` 末尾，不要新增旧的 `count=`/`rules=`。
- 验证：`qdbus6 org.kde.KWin /KWin getWindowInfo <uuid>` 输出 `decorationPolicy: 3`；
  只截取 litty 窗口（Spectacle 活动窗口截图）为 1500×960（内容 1440×900 + 四周
  柔和阴影），窗口本身无标题栏。LAP `render.snapshot` 只包含窗口表面（1440×900），
  不包含合成器绘制的外部阴影。
- 撤销：删除 `litty-shadow` 规则组并从 `Order=` 移除；若没有其他规则，直接
  `rm ~/.config/kwinrulesrc && qdbus6 org.kde.KWin /KWin reconfigure`。

用 LAP 调试/观察（建议在带 Wayland 会话环境变量的终端里执行）：
 （`--agency` 模式下每个新连接都要审批；脚本化调试请用 `--agency-auto-allow`。）

```sh
python3 ../libliui/scripts/lap probe --app ./build/litty --pretty
python3 ../libliui/scripts/lap call --socket /path.sock command \
  --params '{"name":"terminal.run","args":{"command":"echo hello"}}'
python3 ../libliui/scripts/lap capture --socket /path.sock --output /tmp/litty.png
```

文档：

- [产品理念设计](docs/DESIGN.md)
- [性能基线](docs/PERFORMANCE.md)
- [竞品格局与差异化分析](docs/LANDSCAPE.md)
- [libliui 缺口清单](docs/LIBLIUI-GAPS.md)

平台基线：Wayland only + Vulkan only（沿用 libliui），本机验证目标为 Arch Linux / KDE Plasma。

## 许可

MIT
