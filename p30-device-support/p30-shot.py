#!/usr/bin/env python3
"""Take a GNOME Wayland screenshot through the portal and save a small JPEG."""
import os
import shutil
import sys
import urllib.parse

import gi

gi.require_version("Gio", "2.0")
gi.require_version("GdkPixbuf", "2.0")
from gi.repository import GdkPixbuf, Gio, GLib

out = sys.argv[1] if len(sys.argv) > 1 else "/run/p30-shot.png"
bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
token = "p30shot%d" % os.getpid()
opts = {
    "handle_token": GLib.Variant("s", token),
    "interactive": GLib.Variant("b", False),
}
state = {}
loop = GLib.MainLoop()


def on_response(conn, sender, path, iface, signal, params):
    code, results = params.unpack()
    state["code"] = code
    state["path"] = path
    if code == 0:
        state["uri"] = results.get("uri")
    loop.quit()


bus.signal_subscribe(
    None,
    "org.freedesktop.portal.Request",
    "Response",
    None,
    None,
    Gio.DBusSignalFlags.NONE,
    on_response,
)
try:
    res = bus.call_sync(
        "org.freedesktop.portal.Desktop",
        "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.Screenshot",
        "Screenshot",
        GLib.Variant("(sa{sv})", ("", opts)),
        GLib.VariantType("(o)"),
        Gio.DBusCallFlags.NONE,
        10000,
        None,
    )
    state["request"] = res.unpack()[0]
except Exception as exc:  # noqa: BLE001
    print("PORTAL_CALL_FAILED", exc, file=sys.stderr)
    sys.exit(1)


def timeout():
    state.setdefault("code", -2)
    loop.quit()
    return False


if "code" not in state:
    GLib.timeout_add_seconds(20, timeout)
    loop.run()
if state.get("code") != 0 or not state.get("uri"):
    print("PORTAL_FAILED", state, file=sys.stderr)
    sys.exit(1)
path = urllib.parse.unquote(urllib.parse.urlparse(state["uri"]).path)
if out.lower().endswith((".jpg", ".jpeg")):
    pix = GdkPixbuf.Pixbuf.new_from_file(path)
    pix = pix.scale_simple(400, 640, GdkPixbuf.InterpType.BILINEAR)
    pix.savev(out, "jpeg", ["quality"], ["85"])
else:
    shutil.copyfile(path, out)
print("PORTAL_OK", path, os.path.getsize(out))
