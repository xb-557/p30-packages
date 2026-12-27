# SPDX-License-Identifier: MIT
"""Check GTK texture presentation on a visible, unobstructed Wayland desktop."""
import os
import subprocess
import sys

import gi

gi.require_version("Gtk", "4.0")
gi.require_version("Adw", "1")
from gi.repository import Adw, Gdk, GLib, Gtk

Adw.init()
window = Adw.Window()
window.set_default_size(600, 480)
box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
picture = Gtk.Picture(vexpand=True)
box.append(picture)
box.append(Gtk.Button(label="GTK texture test", height_request=60))
window.set_content(box)
loop = GLib.MainLoop()
colors = [(234, 35, 161), (39, 211, 107)]
samples = []


def draw():
    r, g, b = colors[len(samples)]
    data = GLib.Bytes.new(bytes([b, g, r, 255]) * (960 * 540))
    picture.set_paintable(Gdk.MemoryTexture.new(
        960, 540, Gdk.MemoryFormat.B8G8R8A8_PREMULTIPLIED, data, 3840))
    return True


def measure():
    # Count colours in memory. Never write a screen capture to disk.
    try:
        ppm = subprocess.check_output(["grim", "-t", "ppm", "-"], timeout=3)
        rgb = ppm.split(b"\n", 3)[3]
    except (OSError, subprocess.SubprocessError, IndexError) as err:
        print(err, file=sys.stderr)
        loop.quit()
        return False
    samples.append([rgb.count(bytes(c)) for c in colors])
    if len(samples) == 2:
        loop.quit()
        return False
    draw()
    return True


draw()
window.present()
renderer = window.get_renderer().__gtype__.name
print(renderer, flush=True)
GLib.timeout_add(80, draw)
GLib.timeout_add(2500, measure)
loop.run()
window.destroy()
print("pink, green:", samples)
expected = os.environ.get("GSK_RENDERER", "").lower()
if expected and expected not in renderer.lower():
    sys.exit("unexpected renderer")
if len(samples) != 2 or any(samples[i][i] - samples[1-i][i] < 20000 for i in range(2)):
    sys.exit("texture change not visible")
