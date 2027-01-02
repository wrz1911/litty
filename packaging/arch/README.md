# Arch Linux 打包说明（litty · 源码滚动发布）

本目录提供 **litty 官方 `PKGBUILD`**。litty 当前**只以源码形式发布、滚动更新**，默认支持 **Arch Linux rolling**，版本号跟随 git `main` 提交（`0.1.0.r<提交数>.g<commit 短哈希>`）。

- 包名：`litty`，依赖系统已安装的 `libliui`、`libghostty-vt` 等运行库。
- 安装内容：由 litty 自身的 CMake `install()` 规则安装 `/usr/bin/litty` 与 `/usr/share/applications/litty.desktop`（以及许可证），干净规范。
- 打包来源：本地 git `main` 分支克隆——**未 commit 的工作区改动不会被打入包内**。

```sh
cd packaging/arch
makepkg -s --noconfirm
sudo pacman -U --noconfirm ./litty-*.pkg.tar.zst
```
