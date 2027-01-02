# 实现细节与验证记录

> 面向开发与验收的技术记录；产品展示和快速开始见 [README](../README.md)。

## 实现细节

- Wayland + Vulkan 窗口（libliui core），默认字体 JetBrainsMono Nerd Font Mono（与
  JetBrains Mono 同度量）+ Noto Sans Mono CJK SC。
- 持久 PTY 会话（libliui_unix `PtySession`）：启动 `$SHELL`、双向读写、resize、信号/退出回收。
- VT 内核：libghostty-vt 1.1.0（UTF-8/宽字符/组合字符、SGR、光标、标题、键盘编码）。
- 固定网格渲染：ANSI 16 色 + 256 色、真彩色、粗体/斜体（缺面时合成）、五种下划线、
  faint/inverse/invisible、strikethrough/overline、四种光标样式、盒线/块字符过程绘制。
- 键盘：经 libghostty-vt KeyEncoder（含 Kitty 键盘协议 flags、app cursor keys、
  modifyOtherKeys）；Tab 补全、方向键/Home/End/F 键、Ctrl/Alt 组合。
- 鼠标上报（TUI 兼容）：DECSET 1000/1002/1003，输出格式 X10/UTF-8/SGR/Urxvt/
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
- 窗口外观：客户端自绘（CSD）顶栏 38px——左侧标题 tab 区、右侧
  自绘最小化/最大化或还原/关闭按钮；顶栏拖动移动、双击最大化、窗口边缘拖动调整大小；
  底栏 24px 默认隐藏，仅在 Agent 正在操作/演示或等待用户输入（访问请求）时自动出现；
  出现时终端网格自动缩短行数（25↔24 行）顶起内容到栏上方，不遮挡/不越界；2 秒无活动
  后自动隐藏并恢复 25 行，不参与滚屏与选区。
- 运行期授权审批：`--agency SOCKET` 开启 LAP 时每个连接在 `session.hello` 前由用户
  审批——底栏提示 + Enter 允许 / Esc 拒绝；同一请求在 AT-SPI 暴露 host-only
  `Agent access request` dialog（`allow`/`deny` 动作，Agent 快照不可见）；pending 期间
  连接收到 `session.authorization_pending` 通知，非 hello 请求返回 `authorization_pending`
  错误且不断连；未决审批 **60 秒超时自动回收槽位**并向客户端回 `authorization_expired`
  （`pending_auth_timeout_ms`）；客户端断开自动清理；审批期间终端键盘/指针/粘贴输入被
  拦截（顶栏窗口控制仍可用）；开发/测试可用 `--agency-auto-allow SOCKET` 自动全授权。
- **LAP 0.3 传输与自纠错**：`hello` 只接受 `libliui-agency/0.3`（0.1/0.2 回 `-32602`）；
  `act`/`command` 在 handler 前按 `action_details` / `arguments_json` 做 JSON Schema 预检
  （非法参数回 `-32602`）；命令与动作失败时把具体原因原文放进 `error.message`（命令经
  `out_error_message` 出参、动作经 `libliui_agency_world_set_error_message`）；`command`
  响应为 `{result, seq, time, semantic_changed, ...}` envelope；`fd_listener` 将 server
  socket fd 挂到应用 `watch_fd`（sd_event）即时驱动 `host_tick`（回调只 `post` 合并，
  不内联重入 `server_poll`），订阅推送 `observe.event` 零轮询到达；fd 驱动与 64ms/16ms
  状态/AT-SPI 定时器并存。
- 多标签页：Firefox 风格标签栏（悬停动画浮现 `+`、标签右侧 `×` 关闭、中键关闭标签、溢出时左右 `<`/`>` 按钮平滑滚动并严格裁剪避让 CSD 按钮）；Ctrl+Shift+T 新建、Ctrl+Shift+W 关闭、Ctrl+Tab / Ctrl+PageDown 下一个、Ctrl+Shift+Tab / Ctrl+PageUp 上一个、Alt+1..9 切换、点击 tab 切换；新增 `litty.ui_chrome`（私有 `VirtualKWinSandbox` 内 LAP 注入 + GPU 帧像素验证 `+` 多帧淡入淡出曲线、`×` 关闭、`<`/`>` 滚动往返像素一致与 CSD 像素不变、右键「全选→复制→粘贴」真实剪贴板闭环、右键底部「设置」打开设置面板并持久化深/浅色主题与字号/开关）与 `litty.settings`（设置解析/校验/原子保存单测）。标签的 shell 退出自动关闭该标签，
  最后一个标签退出即退出应用；LAP `terminal.session.open` 可由 Agent 创建独立 PTY
  标签（可选 title/activate，返回 `litty.terminal.N` 节点 id），World 同时投影所有
  标签的 terminal 节点。
- LAP（`--agency SOCKET`）：`litty.window` + `litty.terminal`（以及 Agent 创建的
  `litty.terminal.N`；role=terminal，value/text.rects/caret/anchor）、`scroll` 动作
  （`delta`/`to`/`row` 以及 AT-SPI 的 `type`/`start`/`end`/`to_point`）、
  `set_text_selection` 动作（caret/anchor 为 UTF-8 字节偏移；两个动作均带
  `action_details`：说明、JSON Schema 参数与示例，可从 `observe.snapshot` 直接发现
  参数约定）、`input.inject` 键/指针/文本/IME/焦点注入、`terminal.session.open`
  （title/activate → 新标签与节点 id）、`terminal.run`/`terminal.write` 直接 PTY
  命令与 `terminal.status`（均可选 `node` 参数，默认活动标签）、`terminal.announce`
  （polite/assertive 屏幕阅读器公告，Agent 执行 `terminal.run` 时自动 polite 播报）、
  `render.snapshot`（仅 litty 自己窗口帧；bgra8 或 PNG（`format:"png"`，经
  libliui_image 服务端编码），支持 inline/artifact）。
- AT-SPI：同一 World 自动投影（host `atspi_application_name = litty`），终端角色、
  文本、caret/anchor 选区、逐字符几何、Text 滚动（`ScrollSubstringTo`）经真实
  AT-SPI 总线验证（只读终端不经 AT-SPI 修改选区）；`Announcement` 信号经真实
  AT-SPI 监听器验证（polite/assertive 与合并，公告不改变 World seq）；窗口节点在
  聚焦时带 AT-SPI `active` 状态（供 Orca 识别活动窗口），已被 Orca 51.2 端到端
  验证（见 [A11Y-ORCA.md](A11Y-ORCA.md)）。

## 兼容性验证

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
- 性能基线（2026-12-28，详见 [PERFORMANCE.md](PERFORMANCE.md)）：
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
- Orca 端到端朗读（2026-12-28，Orca 51.2，详见 [A11Y-ORCA.md](A11Y-ORCA.md)）：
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
  用现有 Canvas 自绘满足（详见 [LIBLIUI-GAPS.md](LIBLIUI-GAPS.md)）。
- 终端 v1（DESIGN）：Wayland/Vulkan 窗口、默认字体与深色主题、持久 PTY、格子渲染、
  选区/复制粘贴、滚轮回滚、IME、resize/标题/光标、CSD 自绘顶栏（内容即窗口、无自绘阴影边距）、默认背景
  模糊与圆角、窗口尺寸记忆、LAP + AT-SPI 同源 World、Agent 直接 PTY 与独立标签、Orca 端到端朗读、
  运行期授权审批均已在真实 KDE/KWin 会话验证；长跑与事件日志内存有界（见
  [PERFORMANCE.md](PERFORMANCE.md)）。
- 跨出 v1 范围额外完成：多标签页、Agent 独立 PTY 会话（`terminal.session.open`）、
  Orca 朗读，以及浅色主题/运行期重着色能力（保留供后期设置层）。后期项见 README。

## KWin 6.8 合成器外阴影验证（可选）

- 规则：`~/.config/kwinrulesrc` 中
  `[General] Order=litty-shadow` + `[litty-shadow]`：
  `wmclass=litty`、`wmclassmatch=1`、`wmclasscomplete=false`、
  `decorationpolicy=3`（Shadow）、`decorationpolicyrule=2`（Force）。
- `qdbus6 org.kde.KWin /KWin getWindowInfo <uuid>` 输出 `decorationPolicy: 3`；
  KWin 在 reconfigure 后对已打开的 litty 窗口即时生效，无需重启。
- 只截取 litty 窗口（Spectacle 活动窗口截图）：内容 1440×900 + 四周柔和阴影 =
  1500×960（960×600 逻辑 @1.5× 时），窗口本身无标题栏；LAP `render.snapshot`
  只包含窗口表面（1440×900），不包含合成器绘制的外部阴影。
- 撤销：删除 `litty-shadow` 规则组并从 `Order=` 移除；若没有其他规则，直接
  `rm ~/.config/kwinrulesrc && qdbus6 org.kde.KWin /KWin reconfigure`。

## 上游 libliui 大版本适配记录（2027-01-02，LAP 0.3 / SOVERSION 3）

上游自 2026-12-28 起的关键变化（litty 适配基线 `3bddd8aa`）：

- **LAP 与授权 ABI**：`ac9516a6`（LAP 0.2：真推送、内核背压、写租约、server fd listener）；
  `176d759c` 一次升到 LAP **0.3**（线协议 `libliui-agency/0.3` 强校验、`command_result_fn` 尾部新增
  `char **out_error_message` 出参、schema 预检、16 个结构化 `describe` methods、`command` envelope、
  diff 订阅与幂等）；`eb9ba9ea` 加 AT_HELLO 60 秒超时泄压与 `pending_auth_timeout_ms`
  （`libliui_agency` SOVERSION 2→3，`libliui_agency_host` SOVERSION 1，`libliui_unix` SOVERSION 1）。
- **构建与测试体系**：统一测试注册与 `IMAGE` 正分支 preset（`jing-image` → `build-jing-image`），
  `scripts/lap` 重构为 0.3 Agent First 客户端，GUI 测试默认隔离虚拟 KWin。
- **纯新增公共能力（litty 保留现有路径，未强制切换）**：layer-shell 窗口角色
  `libliui_core_window_create_layer`（`471e6c5b`）、输出逻辑几何查询 `output_geometry`（`99f07238`）、
  公共后台剪贴板模块 `ext-data-control-v1`（`3bddd8aa`）；上游 libliui 包构建已
  开启 IMAGE/ICONS/文件选择模块。

litty 适配内容：

1. 适配 LAP 0.3 回调签名：`handle_command` 补第 5 个参数
   `char **out_error_message`，与 `handle_action` 一起写入具体错误原因原文。
2. `server.pending_auth_timeout_ms` 显式 60000ms；接入 `libliui_agency_server_set_fd_listener` +
   `Application::watch_fd` + `post` 合并唤醒驱动 `tick_impl()`；析构时先注销 fd listener 再销毁 host。
3. CMake 默认构建树改为 `../libliui/build-jing-image`，并在 configure 时校验 `LIBLIUI_BUILD_IMAGE=ON`
   与 `liblibliui_image.so` 存在，杜绝链到 `build-jing-release` 关闭 IMAGE 后残留的旧 `.so`。
4. `tools/bench_lap.py`、`tools/longrun_check.py` 的 hello 协议改为 `0.3`（`command` 结果 `["result"]` 原本就
   对应 0.3 envelope 中的内层 `result`，无需多解一层）。

验证（均在 `VirtualKWinSandbox` 隔离虚拟 KWin 中运行，不碰用户桌面，结束后零残留进程）：

- litty `ctest` 2/2 通过；`git diff --check` 干净。
- LAP 0.3 集成测试 **20/20 通过**：0.1 拒绝 `-32602`、0.3 握手、16 项 `describe`、0.3 `command` envelope、
  终端输出、底栏自动显示与「Agent 正在操作…」（`input.inject` 平均 RTT **0.26ms**）、订阅后无轮询收到
  `observe.event` 被动推送、命令/动作错误原因原文透传、schema `-32602` 预检、合法选区与滚动、
  PNG inline 与官方 `scripts/lap capture`；`--agency` 下收到 `session.authorization_pending`
  （`timeout_ms=60000`）与 pending 期非 hello 错误不断连、KWin fake_input 真实键盘 Enter 批准并授予能力、Esc 拒绝返回 `authorization denied`。
- `tools/bench_lap.py` 与 `tools/longrun_check.py` 短时冒烟均 `rc=0`（50 万行 `seq` 约 0.14s，churn 后 fd 41→41、线程 7→7；虚拟 KWin 下环境数值仅作回归对照，不替代桌面基线）。

## 用 LAP 调试/观察

（建议在带 Wayland 会话环境变量的终端里执行；`--agency` 模式下每个新连接都要审批，
脚本化调试请用 `--agency-auto-allow`。）

```sh
python3 ../libliui/scripts/lap probe --app ./build/litty --pretty
python3 ../libliui/scripts/lap call --socket /path.sock command \
  --params '{"name":"terminal.run","args":{"command":"echo hello"}}'
python3 ../libliui/scripts/lap capture --socket /path.sock --output /tmp/litty.png
```

## 长期目标打磨验证记录（2027-01-02）

本轮落地并验证：新标签继承当前工作目录、LAP 标签管理与浮层控件坐标命令（`terminal.session.close` / `terminal.session.activate` / `terminal.tabs` / `terminal.overlay`）、设置面板 4 项新设置（`auto_primary` / `paste_confirm` / `shell` / `scrollback_mb`）。

- **C++ 单元测试（`ctest --test-dir build -R '^litty\.'`）**：4/4 通过（`litty.terminal`、`litty.ui_chrome`、`litty.settings`、`litty.window_config`）。
  - `settings_test.cpp`：新增 4 键默认值、显式解析、非法布尔/越界 `scrollback_mb`（5、999）/含空白或非绝对路径 `shell` 回退、`format_settings`/`parse_settings` 往返一致、原子保存读取一致、`shell_choices()` 首项为「自动」且 canonical 路径无重复（Arch `/bin` → `/usr/bin` 软链不产生重复 bash）、`shell_choice_label` 映射正确。
  - `terminal_test.cpp`：`test_scrollback_budget` 新增运行时 `set_scrollback_bytes(64 KiB)` 调小预算后继续写入 600 行，`scrollback_rows` 从历史 2900+ 收敛到 `< 2000` 且最新行 `fresh row 3599` 完整保留。
- **私有 KWin 沙箱端到端（`tests/test_ui_chrome.py`）**：
  - 全部浮层控件（含右键菜单与设置面板）改由 `terminal.overlay` 返回的 `id` 与窗口逻辑坐标矩形定位点击；设置面板 13 个交互控件 id 全部出现且与预期集合完全一致。
  - 设置面板开关与步进实时写入隔离的 `settings.conf`：`auto_primary` 0→1 往返、`scrollback_mb` 10→30→10、`shell` 循环切到 `/usr/bin/bash` 后通过 `terminal.session.open` 新建标签实测 `$0` 为 `/usr/bin/bash`（再用 `terminal.session.close` 关闭恢复现场），随后循环切回「自动」。
  - cwd 继承两条路径均通过：`Ctrl+Shift+T` 与右键菜单「新建标签页」在源标签 `cd` 到独立临时目录后，新标签 `pwd > 文件` 读回路径与目标目录完全一致。
  - LAP 三命令：`terminal.tabs` 的节点集合与 World `role=terminal` 节点集合完全一致；`activate` 后 `terminal.tabs` 的 `active_node` 与无参 `terminal.status` 立即指向新激活节点；`close` 省略 `node` 关闭活动标签、显式 `node` 关闭指定标签均生效；不存在节点与缺必填 `node` 参数均按预期返回 `JsonRpcError`（`-32001` / `-32602`）且进程保持健康。
  - 多行粘贴确认开关：关闭后多行粘贴不弹浮层（`terminal.overlay` `open=false`）且文本立即进入终端（标记计数 2→4）；重新开启后恢复确认拦截。
  - 通过 LAP `terminal.session.close` 连续关闭所有标签，最后一个标签关闭返回 `remaining=0` 且 litty 进程以退出码 `0` 干净退出。

## 背景不透明度自由调节验证（2027-01-02）

- 新增 `settings.background_opacity`（默认 `88`，范围 `30–100`），窗口底色 alpha 直接由该值决定，模糊开关（`set_background_blur`）独立叠加；顶/底栏底色 alpha 按同比例绘制；不透明度 `< 100%` 时保留窗口圆角（最大化/全屏/平铺时仍为直角）。
- 设置面板新增「背景不透明度」行（紧随「窗口背景模糊」下方）：`op:dec`（−5%）+ `op:slider` 自绘滑条（拖动 1% 精度实时预览、点击轨道跳转、`release` 或关闭面板时原子落盘）+ `op:inc`（+5%）。设置面板交互控件总数由 13 增至 16，`terminal.overlay` 全部精确返回。
- **像素级 BGRA alpha 实测（私有 KWin 沙箱，关闭模糊状态）**：
  - 默认 88% → 背景像素 alpha `224`（`0.88×255=224.4`）；
  - 滑条点击 50% 位置 → 配置 `background_opacity=50`，像素 alpha `128`（预乘 RGB 同步从 `(24,26,32)` 变为 `(13,15,18)`，证明预乘 alpha 合成输出正常）；
  - 拖动 50%→70% 过程中像素 alpha 实时变为 `178`（未松手时配置仍为 `50`），松手后配置写入 `70` 且 alpha 保持 `178`；
  - 滑条点最左端 → 配置 `30`、像素 alpha `< 90`（实测约 `76`）；点最右端 → 配置 `100`、alpha `255`；在 100% 继续点 `op:inc` 保持 `100` 不变；
  - `settings_test.cpp` 覆盖 `background_opacity` 默认 88、合法值 45/65 往返、越界 20/101 与非数字回退 88。
- 4/4 CTest 全部通过（`litty.terminal`、`litty.ui_chrome`、`litty.settings`、`litty.window_config`）。

## 透明渲染架构修正：背景层统一合成与固定圆角装饰（2027-01-02 晚间）

用户反馈拖动不透明度滑条时影响 4 个角装饰、且透明不够彻底。像素 alpha 剖面定位到两个真实根因：
1. `window_corner_radius()` 原先依赖 `background_opacity < 100`（更早版本依赖 `background_blur_active()`），导致滑条跨过 100%（或关模糊）时圆角半径在 `0` 与 `12` 之间突变，`set_background_blur_radius` 与 KWin 外轮廓随之跳变；
2. `on_frame` 先画一层 alpha=`a` 的全窗口底色，`draw_chrome` 又在其上叠一层 alpha=`a` 的顶/底栏 `bar` 底色，src-over 使顶栏实际 alpha 变为 `2a - a²`（50% 时实测 alpha `191` = 75%）；激活标签胶囊画 alpha=`1.0`，实测 `(12,12)` alpha `255`（完全不透明色块盖住透明背景）。

修复：
- `window_corner_radius()` 只取决于 `maximized_` / `fullscreen_` / `tiled_`（浮动恒 `theme_.corner_radius`），圆角造型与模糊区域半径固定不变；
- 新增持久离屏 `libliui::core::Layer`（`bg_layer_`，`ColorSpace::srgb`、`LayerBlend::normal`，惰性创建并跨帧复用，`begin_layer`/`end_layer` 严格配对，失败时回退单次主画布底色绘制）：窗口圆角底、非默认 cell 底色（抽出为 `render_cell_backgrounds`）、顶/底栏底与标签胶囊底（抽出为 `draw_chrome_backgrounds`）统一在 Layer 内按原不透明视觉层次绘制，`set_alpha(a)` 后一次性合成到主画布；文字、光标、图标与浮层在主画布直接绘制保持高 alpha 清晰。

像素实测结果（设置面板关闭、指针移出窗口后抓 BGRA 帧）：
- **50% 不透明度**：顶栏裸区 `(700,19)`、活动标签胶囊内 `(100,14)`、非激活标签 `(300,14)`、正文 `(200,480)`、左上 `(12,8)`、右上 `(952,14)`、左下 `(8,592)`、右下 `(952,592)` alpha **全部精确为 `128`**；圆角外 `(0,0)`/`(1,1)`/`(3,2)` alpha **全部为 `0`**。
- **100% 不透明度**：所有内部区域 alpha 为 `255`，圆角外 alpha **依然为 `0`**（圆角造型不变）。
- `test_ui_chrome.py` 新增回归断言锁定上述「顶栏/胶囊/正文/四角同 alpha」与「50% 和 100% 下圆角外均为 0」，全量 4/4 CTest 通过。
