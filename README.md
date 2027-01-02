# P30 Packages

Arch Linux ARM userspace packages for the Teclast P30 (P5Y6, UMS9230), intended for tablets running the P30 mainline kernel. See [p30-mainline](https://github.com/xb-557/p30-mainline) for system installation and firmware preparation, and [p30-libva-sprd-vsp](https://github.com/xb-557/p30-libva-sprd-vsp) for the video decoding backend.

## Packages

| Directory | Purpose | Notes |
|---|---|---|
| [p30-device-support](p30-device-support/) | Board-level services, audio, networking, charging, suspend | Install script configures the system and enables services. For P5Y6 only; review the install script and back up system configuration first |
| [p30-boot-android](p30-boot-android/) | Switch from Linux slot B back to Android slot A | Run `sudo p30-boot-android --dry-run` first. Confirming reboot writes the boot control record to misc |
| [p30-libcamera](p30-libcamera/) | Front/rear camera orientation and preview size | Limits PipeWire output to 960×540 by default, affecting photo capture and video calls |
| [p30-snapshot](p30-snapshot/) | Snapshot 1-4 GL rendering without GST_DEBUG with an app-local EGL configuration override (1-2 uses Cairo) | Takes effect when launched from the desktop or D-Bus; running snapshot directly will not apply them |
| [p30-control-center](p30-control-center/) | Charging, brightness, CPU, camera, switch to Android | Privileged operations rely on existing sudo permissions. Switching camera mode restarts WirePlumber |
| [p30-denial-profile](p30-denial-profile/) | Denial desktop, scheduling, proxy and power-key policy | Depends on the Denial package |
| [p30-mesa](p30-mesa/) | Experimental PanVK with opt-in JM timelines | Replaces Mesa and other system components; optional. Prepare rollback packages first |
| [p30-camera](p30-camera/) | Fast GTK3/PipeWire preview, JPEG and H.264 MP4 with optional AAC | 960×540, front and rear, live frame counter |
| [p30-vsp-encode](p30-vsp-encode/) | NV12 to Annex B H.264 | Needs the locally prepared AVC encoder |
| [p30-gbm](p30-gbm/) | Shared NV12 GBM backend | Works independently of Chrome |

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

Board-level packages are based on the device/root of p30-mainline and are packaged with the original install paths and permissions. 0.158-2 excludes the old Firefox ESR launcher and policies that weaken sandbox protection. Do not install two differently named board-level packages at the same time. Vendor firmware, proprietary decoding libraries, and device keys are not included. Download URLs for Mesa change with upstream updates; if a checksum does not match, verify the new version rather than skipping verification.

## Releases

No pacman repository is provided. Source code and recipes are released via Git, and installation packages are attached separately to Releases. Licenses are governed by each PKGBUILD and upstream notices.

## P30 camera and hardware encoding

Launch **P30 Fast Camera** (P30 流畅相机) or run `p30-camera --front`. The
960×540 preview samples the newest PipeWire frame on each GTK frame clock tick.
The counter measures newly drawn frames. Photos use the preview resolution and
are saved as JPEG in Pictures, falling back to HOME. Version 1-5 saves JPEG images in the background and waits for pending writes on close. It records 960×540 H.264 MP4 files in Videos (HOME fallback).
Enable 保高光 to lift shadows without hard clipping when increasing brightness.
This optional tone curve affects preview, JPEG and video. Reset turns it off.
Microphone capture is off by default. Enable 收音 before recording to add
48 kHz mono AAC from the default PipeWire Pulse input. Install pipewire-pulse
for this option. Stop recording before changing the audio setting.
It uses FFmpeg h264_vaapi and requires libva-sprd-vsp 0.1.0-2 or later plus
the prepared AVC encoder described below. Stop recording before switching
cameras. Closing the window also finalizes the video. Brightness and warmth
apply to preview, JPEG and MP4 after libcamera's automatic gain and white
balance. Reset restores the original pixels. These adjustments do not change
the sensor exposure time. Use Snapshot for alternative capture modes.
Close one camera client before starting another.

`p30-vsp-encode` needs p30-vsp-vendor, access to the system DMA heap and
/dev/sprd_vsp, and the separately prepared P5Y6 AVC encoder. From p30-mainline,
use your own copy of the stock vendor library on a machine with llvm-readelf.

```sh
python3 vsp/prepare_decoder.py prepared /path/to/libomx_avcenc_hw_sprd.so
# On the tablet after copying the prepared file
sudo install -m644 prepared/libomx_avcenc_hw_sprd.so /usr/lib/p30/vsp/
ffmpeg -v error -f lavfi -i testsrc2=size=1280x720:rate=30 -frames:v 60 -pix_fmt nv12 -f rawvideo - | p30-vsp-encode 1280x720 sample.h264
ffprobe -v error -count_frames -show_entries stream=width,height,nb_read_frames sample.h264
```

Supported raw NV12 sizes are 640x480, 960x544 and 1280x720 at 30 fps.
The output path must be new. The elementary stream contains no audio.
The command uses the VSP directly. Browser support requires a separate VA-API path.
No proprietary codecs are included.

## P30 H.264 hardware encoding

Use your own P5Y6 vendor encoder. Prepare it with the updated
`vsp/prepare_decoder.py` from p30-mainline, then install the converted
`libomx_avcenc_hw_sprd.so` next to `libp30.so` in `/usr/lib/p30/vsp`.
The encoder is optional and is not included in the public packages.
Driver 0.1.0-3 accepts linear NV12 up to 1280×720 with CBR or VBR.
Constrained Baseline and Main use the same progressive I/P CAVLC subset.
The driver adapts the vendor SPS for Main compatibility. CABAC and B frames
are unavailable. For VBR the driver tracks spent bits and updates the VSP
target every 15 frames. Peak bitrate is a control target, not a hard cap.
Use raw Annex B output. The encoder generates its own headers. The FFmpeg
packed-header warning is expected.

```sh
ffmpeg -vaapi_device /dev/dri/renderD128 -f lavfi -i testsrc2=s=640x360:r=30 \
  -vf format=nv12,hwupload -frames:v 45 -c:v h264_vaapi \
  -profile:v constrained_baseline -b:v 800k -bf 0 sample.h264
ffprobe -v error -count_frames -show_entries stream=width,height,nb_read_frames sample.h264
```

Install `p30-gbm` from `p30-packages` for the shared NV12 backend. It requires
Mesa, `libva-sprd-vsp >= 0.1.0-3` and your locally prepared `p30-vsp-vendor`.
For portable Thorium, set `GBM_BACKENDS_PATH=/usr/lib/p30/gbm GBM_BACKEND=p30`
in its launcher. Chrome is optional.

When migrating from `p30-chrome-vsp` 1-3 or earlier, first remove that package
with `sudo pacman -R p30-chrome-vsp` to release the shared library path.
Build and install `p30-gbm` with `makepkg -si` in its recipe directory.

Install your preferred browser separately. For example, to select the backend
for one Chromium desktop launcher, keep its existing arguments and prefix
the executable with the two GBM variables:

```ini
Exec=/usr/bin/env GBM_BACKENDS_PATH=/usr/lib/p30/gbm GBM_BACKEND=p30 /usr/bin/chromium %U
```

For Chrome or Thorium, use the executable and arguments from its own launcher.
Chrome 159 encoding tests also used
`--enable-features=AcceleratedVideoEncoder,ChromeOSHWVBREncoding`.
Available codecs depend on the browser build. Restart the browser fully.

For direct testing from the driver repository use

```sh
GBM_BACKEND=p30 GBM_BACKENDS_PATH=/usr/lib/p30/gbm python tests/p30_browser_vaapi_test.py --only chrome
```

Use WebCodecs with `avc1.42001f` or `avc1.4d001f`, constant or variable bitrate and
`hardwareAcceleration: 'prefer-hardware'`. At 640×360 and 800 kbit/s the
test checks 12 decoded black/white frames and counts VSP interrupts.
All four H.264 cases passed on Chrome 159. VP8 and VP9 remain decode-only.
Arch Linux ARM Chromium 159.0.8154.112 returned unsupported for the same
CBR test with zero VSP interrupts. The working result applies to Google Chrome
159.0.8154.112. Local Chrome WebRTC H.264 loopback passed with driver 0.1.0-4 at 360p, 540p and 720p. Individual sites remain untested.

On existing P30 installations with /usr/lib/dri aliases pointing into
/usr/lib/aarch64-linux-gnu/dri, build the driver package from packaging/arch
with `P30_DRIVER_DIR=/usr/lib/aarch64-linux-gnu/dri makepkg`. On a stock Arch
layout, use the default directory. Keep your previous package for rollback.

## P30 scheduling and proxy settings

p30-denial-profile 1-4 uses the kernel scheduler by default. Aleph2 was
detached by the watchdog 12 times on this P30. After upgrading, run
`sudo systemctl daemon-reload` and stop aleph2.service if it is active.
For an explicit retest, create /etc/p30/enable-aleph2 and start aleph2.service.
Remove that marker and stop the service to restore the default.

Add the following line once to the root-owned /etc/denial/session.conf:

```sh
if [ -r /usr/lib/p30/denial-desktop.conf ]; then . /usr/lib/p30/denial-desktop.conf; fi
```

Sign out and sign back in. Denial stays first in XDG_CURRENT_DESKTOP.
GIO and libproxy can now read the GNOME proxy settings managed by v2rayN.
This does not set shell proxy variables or route all network traffic.
Remove the line and sign in again to undo the session change.

p30-control-center 1-4 adds GPU settings under 显示与性能. The ranges
in MHz are 384–512 (节能), 384–850 (均衡), 614.4–850 (性能), 850 (极致)
or a custom pair of supported steps. The kernel governor and thermal
limits remain active. The load estimate samples the busier Panfrost
engine using DRM client counters while this page is visible.
Check 开机恢复此范围 and apply to save the range in /etc/p30/gpu-range.
Apply 均衡 with the checkbox cleared to restore the default and remove
the saved setting. The systemd service only runs if this file exists.
In 电源, select 区间旁路 to resume charging at or below the lower percentage
and pause at or above the upper percentage. The limits must differ by at
least five points. 常驻旁路 only tops up at the emergency threshold. 允许充满
allows normal charging. All three modes retain thermal protection. Select
应用充电策略 to save. 状态 displays the scheduler and proxy mode. The proxy
label reports the configured mode, not network reachability. Install
p30-camera to enable the fast camera shortcut.

## Denial browser proxy settings

On Denial, Chromium 159 can connect directly even when v2rayN has set
`org.gnome.system.proxy` to manual. Setting `XDG_CURRENT_DESKTOP=Denial:GNOME`
for the browser lets it read those settings without a fixed proxy address.
Run the following as the desktop user for an installed Chromium or Chrome.
It keeps existing launch arguments and skips user overrides.

```bash
dest="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
mkdir -p "$dest"
for app in chromium google-chrome; do
    src="/usr/local/share/applications/$app.desktop"
    [[ -f "$src" ]] || src="/usr/share/applications/$app.desktop"
    dst="$dest/$app.desktop"
    [[ -f "$src" && ! -e "$dst" ]] || continue
    grep -q '^Exec=.*XDG_CURRENT_DESKTOP=Denial:GNOME' "$src" && continue
    sed -E 's@^Exec=(/usr/bin/env )?@Exec=/usr/bin/env XDG_CURRENT_DESKTOP=Denial:GNOME @' "$src" > "$dst"
done
update-desktop-database "$dest"
```

Fully exit the browser and reopen it from the desktop. Terminal launches
do not use desktop entries. User overrides take precedence over package
updates. Remove only the files created above to return to packaged entries.

## Camera 1-6 and Control Center 1-10

- The optional 提暗部 toggle lifts shadows in preview, JPEG and MP4. It starts off. The curve preserves black and highlights and does not change sensor exposure.
- The GPU panel shows 休眠 when runtime suspended, even if devfreq retains a clock reading.
- The sleep.target hook records suspended time. On resume, p30-hid-resume.service checks previously connected, paired and trusted keyboards and mice in the background for about 150 seconds plus connection attempts (210 second limit). It rechecks trust and power before each request and waits at least 30 seconds between requests per device. A new sleep stops the worker. Press Shift or move the mouse to wake a sleeping peripheral. Check journalctl -b -u p30-hid-resume for results.
- The status page estimates charge loss and average current after at least five minutes with a positive charge drop and USB offline at both samples. Keep USB disconnected throughout for a meaningful reading. The last result is in /run/p30-sleep/last. The latest valid offline estimate remains in /run/p30-sleep/offline until reboot, even after a short or plugged-in sleep.

### P30 wireless suspend limitation

Keep the board default of `enabled` for `/sys/devices/platform/wcn/power/wakeup` on kernel 2541b59de. Disabling wakeup here resets the shared Wi-Fi and Bluetooth firmware during suspend. A 24-second RTC test resumed the CPUs but left WLAN commands 11, 5 and 25 and Bluetooth HCI 0x2042 timing out. The remote processor still reported running. Restoring the flag alone did not recover communication. Verify network traffic and Bluetooth input after resume even when the kernel suspend counter reports success.

### Optional wireless shutdown during sleep (Control Center 1-7)

Use 电源 → 休眠时关闭无线模块 or run `sudo systemctl enable p30-wcn-sleep.service`. Disable with `sudo systemctl disable p30-wcn-sleep.service`. The package leaves this experimental feature disabled by default. Do not start the service manually. Enabling takes effect at the next sleep.

The hook runs after the input snapshot and checks for an idle WLAN interface, powered Bluetooth, offline GNSS and the expected BTWF firmware. It stops the shared remote processor through remoteproc, removing SIPC channels. On resume it reloads firmware and waits for WLAN and HCI enumeration before HID recovery. NetworkManager handles reconnection. This leaves the WCN wakeup attribute enabled. Bluetooth cannot wake the tablet while the radio is off. Sleeping peripherals can require a key press or mouse movement.

Check `journalctl -b -u p30-wcn-sleep -u p30-hid-resume`. A skipped shutdown preserves the normal sleep path. Confirm actual network traffic and keyboard input separately.

In one battery-only RTC test per mode, the default measured 69.7 mA over 364 seconds and wireless shutdown measured 76.9 mA over 363 seconds. These short estimates include transition costs and were taken on different boots. No savings have been demonstrated. Keep the default for daily use. In the shutdown test the WLAN interface associated but the gateway did not respond until the existing client profile was reactivated. Both HID devices missed the background recovery window and were connected after a later retry. Verify traffic and input before relying on this mode.

### Accelerometer during suspend (Control Center 1-8)

The sleep service pauses the active sprd-shub-accel IIO buffer and restores it on service teardown. It leaves an already disabled buffer alone. The wireless shutdown option remains independent. On the P30, a 25 Hz feed coincided with 598 CPU0 s2idle entries over 24.1 seconds. With this package, CPU0 through CPU6 each entered once in 23.8 seconds and the orientation reading returned after resume. These counters measure CPU idle entries, not full system resumes or energy consumption.

Battery-only retest with wireless shutdown disabled: 364 seconds, one s2idle entry per online core, 7.1 mAh and an estimated 69.9 mA. The earlier 69.7 mA sample did not track accelerometer activity. These samples do not establish a battery saving.

### Panel power during screen blanking (Control Center 1-10)

With the built-in display lit, select 显示与性能 → 熄屏时关闭面板供电 → 启用. This experimental option applies to every screen blank until disabled. The ER88577 panel runs cold initialization on wake, which may take longer. The stock kernel parameter defaults to off on the P30 build. Version 1-10 remembers this choice with p30-panel-power.service. To recover from a dark panel over USB, run systemctl disable p30-panel-power.service and reboot normally. Never force the parameter off while the panel rails are down.

Control Center 1-17 waits up to 30 seconds for a lit DSI panel at boot
when restoring an enabled setting. A timeout leaves the kernel setting
unchanged. Offline sleep estimates include the panel policy sampled before
suspend. This label records the setting, not a measurement of the rails.
The P30 uses systemd freeze (s2idle). Keep the wireless shutdown option
disabled while investigating panel savings to avoid mixing the two changes.

On kernel 2541b59de, one unplugged 364-second sleep with the option enabled measured 2.9 mAh (28.7 mA estimated). An earlier 364-second run with it disabled measured 69.9 mA. Both used accelerometer pause and normal wireless sleep. Different boots and battery levels limit the comparison. These short samples do not predict overnight battery life.


### Startup input recovery and hardware ISP

Control Center 1-10 tries to reconnect paired, trusted, unblocked Bluetooth keyboards and mice on boot. Wake the peripheral if it is asleep. Resume only retries devices connected before suspend. Both jobs stop after a bounded retry window. Check the logs with `journalctl -b -u p30-hid-boot -u p30-hid-resume`.

The private p30-libcamera 0.7.2-5 pipeline can process aligned CSI-2 RAW10 crops through sprd-isp context 1. It keeps CPU statistics, exposure and white balance control, and converts NV12 back to the requested RGB layout. Unsupported formats, busy nodes and failed frames fall back to CPU debayering. To force CPU mode, add `Environment=P30_HARDWARE_ISP=0` under `[Service]` in a user WirePlumber drop-in after 70-p30-camera.conf. Close media apps before running `systemctl --user daemon-reload && systemctl --user restart wireplumber`.

The ISP waits for runtime suspend between sessions. The driver can leave a context stalled after a hardware timeout. If this happens, switch to CPU processing until the next reboot.

To test the ISP without a sensor, stop camera clients and run `g++ -O2 isp-test.cpp -o /tmp/p30-isp-test && /tmp/p30-isp-test` inside p30-libcamera. This checks synthetic color blocks, not real-scene tuning.

### Control Center 1-11 rendering

Install p30-snapshot 1-4 or newer before upgrading. The desktop entry
uses its EGL configuration helper to request GTK4 GL on Wayland. It does
not change the desktop-wide renderer. For a diagnostic CPU fallback, exit
the existing instance and run `GSK_RENDERER=cairo p30-control-center`.

### SC23xx TX stall recovery (Control Center 1-15)

On the P30, p30-wifi-recovery checks the IPv4 gateway after a kernel timeout
with all 200 TX buffers blocked or three special CMD_TX_DATA errors (-121)
on the wlan0 radio within two seconds. Both ARP probes must fail on the same
active managed WLAN profile and gateway. Probes are separated by two seconds.
For repeated control errors with two failed probes, version 1-15 first
requests a 15 ms LE interval for a connected, paired, trusted inphicMouse
on hci0 with resolved HID services. It keeps peripheral latency 44 and the
2.16 s supervision timeout. If the gateway responds after this request,
the service skips reactivation and waits 60 seconds before checking again.
Full TX queue timeouts bypass the mouse adjustment. The request affects
only the current Bluetooth link and may increase pointer latency.
Create `/etc/p30/disable-mouse-coex` to skip future requests. Reconnecting
the mouse restores its negotiated defaults. This experimental recovery
path requires bluez-libs and the aarch64 package. Automatic triggering on
a live stalled link remains to be verified.

If recovery is still needed, the service reactivates the profile once and waits five minutes before
another attempt. This may interrupt existing connections. It skips hotspots,
disconnected devices and routes without a unique IPv4 gateway. It does not
restart Bluetooth or the wireless firmware. To opt out, run
`sudo systemctl mask --now p30-wifi-recovery.service`. To restore, run
`sudo systemctl unmask p30-wifi-recovery.service` then
`sudo systemctl start p30-wifi-recovery.service`.

### Bluetooth input link recovery (Control Center 1-13)

The p30-hid-link service listens for BlueZ Device1.Disconnected during
desktop use. Remote disconnects and timeouts schedule up to three attempts
after 4 seconds and then at 35-second intervals. Each attempt checks that
the adapter is on and the keyboard or mouse is still paired, trusted,
unblocked and disconnected. Local disconnects and authentication failures
do not trigger retries. System sleep clears pending timers. Boot and
resume recovery remain separate. A sleeping peripheral may need a button
press to advertise again. Check `journalctl -b -u p30-hid-link`.
To disable only this feature, use `sudo systemctl mask --now p30-hid-link.service`.
