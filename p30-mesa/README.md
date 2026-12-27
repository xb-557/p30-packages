# PanVK on the P30

Package release 3 fixes GTK 4 Vulkan textures on the P30. PanVK v9
reserves 32 vertex attribute slots. The descriptor compiler used a fixed
offset of 16 for the dummy sampler, so dynamic uniform reads fetched the
wrong descriptor. Both sides now use MAX_VS_ATTRIBS. Other architectures
retain their existing layout.

The experimental JM timeline path is opt-in on Valhall v9. Leave
`P30_JM_TIMELINE` unset for Mesa's original emulated timelines.
Do not set it globally. Keep rollback packages before changing system Mesa.

Build this recipe against the pinned archive. To test without replacing the
system ICD, use the generated development ICD from the build directory
while that directory still exists. Run in an active Wayland session.

```sh
icd="$PWD/src/build-rel/src/panfrost/vulkan/panfrost_devenv_icd.aarch64.json"
test -r "$icd" || exit 1
VK_DRIVER_FILES="$icd" P30_JM_TIMELINE=1 WAYLAND_DEBUG=client \
  vkcube --wsi wayland --c 100 2>cube.log
grep -c set_acquire_point cube.log
grep -c set_release_point cube.log
```

Both counts should be 100. The patch uses Mesa assisted submission and
transfers available DRM timeline points to binary wait objects for JM.
The queue output fence is transferred to the requested signal point.
This requires kernel timeline support and a Wayland compositor supporting
linux-drm-syncobj. P30 tests covered 1,200 vkcube frames and GTK Vulkan
protocol requests. Snapshot 51.0 displayed live 960x540 video and controls with timelines
both enabled and disabled. The p30-snapshot launcher still defaults to GL.

## GTK texture regression test

Use a visible, unobstructed Wayland desktop with Python GObject bindings,
libadwaita, GTK 4 and grim. The test displays a pink texture followed by
a green one. It counts both colours across the desktop in memory. It
does not open a camera or save screenshots. A nonzero exit indicates
that the renderer changed or the expected colour transition was missing.

```sh
GSK_RENDERER=cairo python tests/gtk-texture.py
VK_DRIVER_FILES="$icd" GSK_RENDERER=vulkan python tests/gtk-texture.py
# With p30-snapshot 1-4 installed
LD_PRELOAD=/usr/lib/p30-snapshot/egl-config.so EGL_PLATFORM=wayland \
  GDK_DISABLE=vulkan,offload GSK_RENDERER=gl python tests/gtk-texture.py
```

On P30 with GTK 4.24.2 both Cairo and GL showed 202124 pixels of each
colour in turn. Vulkan showed neither colour on release 2. Release 3
matched Cairo and GL with both timeline settings.
