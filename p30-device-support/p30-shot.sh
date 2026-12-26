#!/bin/sh
# Capture the GNOME desktop through the screenshot portal and print gzip+base64.
set -u
export PATH=/usr/sbin:/usr/bin:/sbin:/bin
uid=$(id -u p30 2>/dev/null || echo 1000)
export XDG_RUNTIME_DIR=/run/user/$uid
export DBUS_SESSION_BUS_ADDRESS=unix:path=$XDG_RUNTIME_DIR/bus
out=/run/p30-shot.jpg
log=/run/p30-shot.log
rm -f "$out" "$log" "$XDG_RUNTIME_DIR/p30-shot.jpg"
runuser -u p30 -- env XDG_RUNTIME_DIR="$XDG_RUNTIME_DIR" \
    DBUS_SESSION_BUS_ADDRESS="$DBUS_SESSION_BUS_ADDRESS" \
    python3 /usr/lib/p30/p30-shot.py "$XDG_RUNTIME_DIR/p30-shot.jpg" >"$log" 2>&1 || true
if [ -s "$XDG_RUNTIME_DIR/p30-shot.jpg" ]; then
    cp "$XDG_RUNTIME_DIR/p30-shot.jpg" "$out"
fi
if [ ! -s "$out" ]; then
    echo SHOT_FAILED
    tail -5 "$log" 2>/dev/null
    exit 0
fi
echo "SHOT_OK $(stat -c %s "$out" 2>/dev/null || echo 0)"
gzip -c "$out" | base64 -w 76
