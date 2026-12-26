# P30 Chromium build candidate

This is an unbuilt native aarch64 Arch Linux ARM recipe for Chromium
159.0.8154.112-1.1. The package name stays `chromium`. Installing it replaces
the distribution build. It does not replace Google Chrome.

Based on [Arch Linux ARM extra/chromium](https://github.com/archlinuxarm/PKGBUILDs/tree/80b68e868d35a188fc4c053abee514bad0b90be0/extra/chromium).
The 20 patches use pinned upstream URLs and checksums. Crubit uses a pinned
source archive. The Arch API key is omitted. Cargo still needs registry access.
The P30 build enables VA-API, disables V4L2 codec selection and ThinLTO, and
limits parallelism. Its desktop entry selects the P30 GBM fallback and enables
hardware encode and decode. These settings do not affect other applications.

## Build

Use an aarch64 Arch Linux ARM build host with base-devel and adequate disk,
RAM and swap. The x86_64 Arch VM cannot build this native recipe directly.
Run as a regular user from the directory containing PKGBUILD and p30-gbm.c.

```sh
makepkg --verifysource
P30_JOBS=2 makepkg -s
```

## Tablet checks

Keep the original Arch package in the pacman cache. The tablet needs
libva-sprd-vsp 0.1.0-2 or later, libp30.so, the prepared vendor decoders and
the separate AVC encoder. Check `vainfo --display drm --device /dev/dri/renderD128`
for both VLD and EncSlice. After installing the candidate, close existing
Chromium processes and launch the desktop entry. For isolated profiles run
this from the p30-libva-sprd-vsp repository.

```sh
GBM_BACKEND=p30 GBM_BACKENDS_PATH=/usr/lib/chromium/p30-gbm \
  python tests/p30_browser_vaapi_test.py --only chrome --chrome /usr/bin/chromium
```

Check the accelerated test mode for VaapiVideoDecoder, correct pixels and
VSP interrupts. For H.264 CBR encoding require 12 chunks, 12 checked frames
and 12 VSP interrupts with no other media activity. This has only passed on
Google Chrome so far. To roll back on the original P30 installation use
`sudo pacman -U /var/cache/pacman/pkg/chromium-159.0.8154.112-1-aarch64.pkg.tar.xz`.
