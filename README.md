# P30 Packages

台电 P30（P5Y6，UMS9230）Arch Linux ARM 用户态软件包。适用于装有 P30 主线内核的平板。系统安装与固件准备见 [p30-mainline](https://github.com/xb-557/p30-mainline)，视频解码后端见 [p30-libva-sprd-vsp](https://github.com/xb-557/p30-libva-sprd-vsp)。

## 软件包

| 目录 | 用途 | 注意事项 |
|---|---|---|
| [p30-device-support](p30-device-support/) | 板级服务、音频、联网、充电、休眠 | 安装脚本会配置系统、启用服务。仅用于 P5Y6，先检查安装脚本和备份系统配置 |
| [p30-boot-android](p30-boot-android/) | Linux B 切回 Android A | 先执行 `sudo p30-boot-android --dry-run`。确认重启会写入 misc 中的启动控制记录 |
| [p30-libcamera](p30-libcamera/) | 前后摄方向和预览尺寸 | 默认限制 PipeWire 输出为 960×540，影响拍照和视频通话 |
| [p30-snapshot](p30-snapshot/) | Snapshot 专用 GTK 渲染设置 | 从桌面启动生效，直接运行 snapshot 不会应用 |
| [p30-control-center](p30-control-center/) | 充电、亮度、CPU、相机、切换安卓 | 特权操作依赖现有 sudo 权限。相机模式切换会重启 WirePlumber |
| [p30-denial-profile](p30-denial-profile/) | Denial 桌面与电源键策略 | 依赖 Denial 软件包 |
| [p30-mesa](p30-mesa/) | 实验性 PanVK 图形栈 | 替换 Mesa 等系统组件，非必装。先准备回退包 |
| [p30-chrome](p30-chrome/) | 官方 ARM64 Chrome 的本地打包配方 | 需另装 VA-API 驱动与原厂运行库，硬件编码尚未实现 |

## 构建与安装

在 Arch Linux ARM 安装 base-devel。进入所需目录，用普通用户执行 makepkg。先检查 PKGBUILD 和安装钩子，按需安装依赖。示例：

```sh
cd p30-control-center
makepkg -si
```

控制中心需要先安装 p30-device-support、p30-boot-android 和 p30-libcamera。相机建议搭配 p30-snapshot，安装后关闭音视频应用，执行以下命令，再重新登录桌面。

```sh
systemctl --user daemon-reload
systemctl --user restart wireplumber
```

板级包基于 p30-mainline 的 device/root，按原安装路径和权限打包。0.158-2 排除了旧 Firefox ESR 启动器及降低沙箱保护的策略。请勿同时安装两份同名板级包。未提供厂商固件、私有解码库或设备密钥。Chrome 和 Mesa 的下载地址随上游更新，摘要不符时应核对新版本，勿跳过校验。

## 发布

[SHA256SUMS](SHA256SUMS) 记录已有安装包，包含 Snapshot 历史版本。下载后在产物目录执行 `sha256sum --ignore-missing -c SHA256SUMS`。仅核对列出的本地产物，未提供 pacman 软件源。源码和配方随 Git 发布，安装包另附于 Releases。许可证以各 PKGBUILD 和上游声明为准。
