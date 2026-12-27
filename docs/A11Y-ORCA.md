# Orca 端到端朗读验收（2026-12-28）

验证对象：litty（`--agency-auto-allow`）+ Orca 51.2 + AT-SPI + speech-dispatcher 0.12.1。
结论：litty 的窗口标题、终端当前行、`terminal.announce`（polite/assertive）、
`terminal.run` 自动播报与后台 Agent 标签的公告都能被 Orca 接收并进入 TTS 层。
真正的语音合成/音频输出、Orca 键盘导航与逐字符朗读未验证（见"边界"）。

## 环境与本地运行方式

本机未安装 Orca / speech-dispatcher，且安装系统包需要密码。为了不改系统，采用
Arch 包本地解包：

```bash
pacman -Sp orca speech-dispatcher > urls.txt      # 15 个依赖包
# 逐个 curl -sL 下载 -> /tmp/orca-env/pkgs，bsdtar -xf 解包 -> /tmp/orca-env/root
R=/tmp/orca-env/root
glib-compile-schemas "$R/usr/share/glib-2.0/schemas"
export PYTHONPATH=$R/usr/lib/python3.14/site-packages
export LD_LIBRARY_PATH=$R/usr/lib:$R/usr/lib/speech-dispatcher
export PATH=$R/usr/bin:$PATH
export XDG_DATA_DIRS=$R/usr/share:/usr/share
export GSETTINGS_SCHEMA_DIR=$R/usr/share/glib-2.0/schemas
export GI_TYPELIB_PATH=$R/usr/lib/girepository-1.0:/usr/lib/girepository-1.0
export WAYLAND_DISPLAY=wayland-1 XDG_RUNTIME_DIR=/run/user/1000
export DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus
export XDG_SESSION_TYPE=wayland
```

版本：`orca --version` → `Orca 51.2 (rev 41ae4a543), AT-SPI2 version: 2.62.2, Session: wayland`。
Orca 使用可重定位 GSettings schema，无需桌面会话即可运行；`--debug --debug-file
/tmp/orca-debug.log` 打开调试日志。

litty 启动（bash 会话）：

```bash
SHELL=/bin/bash ./build/litty --agency-auto-allow /run/user/1000/litty-debug.sock
```

speech-dispatcher 用隔离配置提供真实客户端协议（TTS 用 dummy 模块，不播放声音）：

```bash
cp -r $R/etc/speech-dispatcher /tmp/speechd-config
touch /tmp/speechd-config/modules/dummy.conf
cat >> /tmp/speechd-config/speechd.conf <<'EOF'
AddModule "dummy" "sd_dummy" "dummy.conf"
DefaultModule dummy
EOF
speech-dispatcher -d -C /tmp/speechd-config \
  -m $R/usr/lib/speech-dispatcher/speech-dispatcher-modules -D
# socket: $XDG_RUNTIME_DIR/speech-dispatcher/speechd.sock
```

## 发现并修复：窗口节点缺少 AT-SPI active 状态

首轮运行时 Orca 能收到 `object:announcement` 事件（日志有
`object:announcement:announcement for [terminal: 'Terminal'] in litty (libliui 1)
(1, 0, LITTY-POLITE-ANNOUNCE-101)`），但不会朗读：事件被判定
`Not processing object:announcement:announcement due to lack of reason`。

原因：Orca 把 litty terminal 映射到 `orca.scripts.terminal.script`，但当时活动脚本是
`default`；而 litty 的 `window` 节点在 AT-SPI 中没有 `active` 状态，Orca 启动日志明确写
`[window: 'wrz@archlinux:~/jing/litty'] from [application: 'litty'] lacks active state`。
没有活动窗口，terminal 脚本就不会成为活动脚本，公告事件因此被 Orca 丢弃。

libliui 已有 `node.active` → AT-SPI `active` 状态 → `state-changed:active` 事件的完整链路；
缺口只在 litty 发布窗口节点时没有设置 flags。修复（`src/lap.cpp`）：

```cpp
window_node.flags =
    LIBLIUI_AGENCY_NODE_FOCUSABLE |
    (focused ? LIBLIUI_AGENCY_NODE_ACTIVE : 0u);
```

验证：通过 LAP `input.inject` 的 focus 事件切换焦点，AT-SPI window 的
`active` 状态随 `focus false/true` 消失/出现；Orca 日志处理 `state-changed:active`
并激活 terminal 脚本（之后公告进入朗读）。

## 验证结果（Orca debug 日志）

- 启动/聚焦时 Orca 读取 litty 窗口标题与终端当前行：
  `SPEECH OUTPUT: 'wrz@archlinux:~/jing/litty'`、
  `SPEECH OUTPUT: '[wrz@archlinux litty]$ '`。
- `terminal.announce {"message":"ORCA-POLITE-111","priority":"polite"}`：
  事件 `(1, 0, ORCA-POLITE-111)` → 优先级 `HIGH` →
  `SPEECH OUTPUT: 'ORCA-POLITE-111'`。
- `terminal.announce {"message":"ORCA-ASSERTIVE-222","priority":"assertive"}`：
  事件 `(2, 0, ORCA-ASSERTIVE-222)` → 优先级 `HIGHEST` →
  `SPEECH OUTPUT: 'ORCA-ASSERTIVE-222'`。
- `terminal.run {"command":"echo ORCA-RUN-333"}`：自动 polite 播报
  `SPEECH OUTPUT: 'Agent ran: echo ORCA-RUN-333'`。
- 后台 Agent 标签（`terminal.session.open {"activate":false}` 后对
  `litty.terminal.1` 执行 `terminal.run`）：同样播报
  `SPEECH OUTPUT: 'Agent ran: echo ORCA-AGENT-444'`。
- 连接本地 speech-dispatcher 后，Orca 实际把朗读文本发给 TTS 层：
  `SPEECH DISPATCHER: Speaking '<speak><mark name="0:12"/>ORCA-TTS-555</speak>'`。

## 边界

- 使用 `sd_dummy` 输出模块，它不合成语音；`dummy.log` 只显示占位 wav 播放命令
  （本机未安装 `play`/`aplay`，播放失败）。真实音素合成、音频输出与音量未验证。
- Orca 的键盘导航、Say All、逐字符朗读、选区朗读未验证；仅验证了窗口当前行读取、
  标题与公告/自动播报路径。
- 本地解包的 Orca/speech-dispatcher 位于 `/tmp/orca-env`，不属于系统安装；换机器
  复现需要按上面的步骤重新准备。
