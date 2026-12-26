# P30 Packages

Arch Linux ARM userspace packages for the Teclast P30 (P5Y6, UMS9230), intended for tablets running the P30 mainline kernel. See [p30-mainline](https://github.com/xb-557/p30-mainline) for system installation and firmware preparation, and [p30-libva-sprd-vsp](https://github.com/xb-557/p30-libva-sprd-vsp) for the video decoding backend.

## Packages

| Directory | Purpose | Notes |
|---|---|---|
| [p30-device-support](p30-device-support/) | Board-level services, audio, networking, charging, suspend | Install script configures the system and enables services. For P5Y6 only; review the install script and back up system configuration first |
| [p30-boot-android](p30-boot-android/) | Switch from Linux slot B back to Android slot A | Run `sudo p30-boot-android --dry-run` first. Confirming reboot writes the boot control record to misc |
| [p30-libcamera](p30-libcamera/) | Front/rear camera orientation and preview size | Limits PipeWire output to 960×540 by default, affecting photo capture and video calls |
| [p30-snapshot](p30-snapshot/) | GTK rendering settings specific to Snapshot | Takes effect when launched from the desktop; running snapshot directly will not apply them |
| [p30-control-center](p30-control-center/) | Charging, brightness, CPU, camera, switch to Android | Privileged operations rely on existing sudo permissions. Switching camera mode restarts WirePlumber |
| [p30-denial-profile](p30-denial-profile/) | Denial desktop and power-key policy | Depends on the Denial package |
| [p30-mesa](p30-mesa/) | Experimental PanVK graphics stack | Replaces Mesa and other system components; optional. Prepare rollback packages first |
| [p30-chrome](p30-chrome/) | Local packaging recipe for official ARM64 Chrome | Requires separately installed VA-API drivers and proprietary runtime libraries; hardware encoding is not yet implemented |

## Build and Install

Install base-devel on Arch Linux ARM. Enter the desired directory and run makepkg as a regular user. Review the PKGBUILD and install hooks first, and install dependencies as needed. Example:

```sh
cd p30-control-center
makepkg -si
```

The control center requires p30-device-support, p30-boot-android, and p30-libcamera to be installed first. For the camera, p30-snapshot is recommended; after installation, close audio/video applications, run the following commands, then log in to the desktop again.

```sh
systemctl --user daemon-reload
systemctl --user restart wireplumber
```

Board-level packages are based on the device/root of p30-mainline and are packaged with the original install paths and permissions. 0.158-2 excludes the old Firefox ESR launcher and policies that weaken sandbox protection. Do not install two differently named board-level packages at the same time. Vendor firmware, proprietary decoding libraries, and device keys are not included. Download URLs for Chrome and Mesa change with upstream updates; if a checksum does not match, verify the new version rather than skipping verification.

## Releases

No pacman repository is provided. Source code and recipes are released via Git, and installation packages are attached separately to Releases. Licenses are governed by each PKGBUILD and upstream notices.
