#!/bin/sh
# Distro-agnostic post-install hook for Teclast P30 (Debian / Arch / Fedora).
set -eu
ROOT=${1:-}

# 1. Mark chassis as tablet for GNOME / systemd / UPower
mkdir -p "$ROOT/etc"
touch "$ROOT/etc/machine-info"
if grep -q '^CHASSIS=' "$ROOT/etc/machine-info" 2>/dev/null; then
    sed -i 's/^CHASSIS=.*/CHASSIS=tablet/' "$ROOT/etc/machine-info"
else
    printf 'CHASSIS=tablet\n' >> "$ROOT/etc/machine-info"
fi

# 2. Set Bluetooth CoD (Computer / Tablet, major 1 minor 7) when BlueZ main.conf exists
bt_conf="$ROOT/etc/bluetooth/main.conf"
if [ -f "$bt_conf" ] && grep -qx '\[General\]' "$bt_conf"; then
    sed -i -e '/^Class[[:space:]]*=/d' -e '/^\[General\]$/a Class = 0x00011c' "$bt_conf"
fi

# 3. Clean up legacy /etc/systemd/system/p30-* files that would shadow /usr/lib/systemd/system/
if [ -z "$ROOT" ]; then
    bak=/var/backups/p30-legacy-units
    for unit in p30-bt.service p30-console.service p30-cpu7-guard.service                 p30-eight-core.service p30-fallback.service p30-fallback.timer                 p30-pmsys.service p30-screen.service p30-wlan.service; do
        if [ -f "/etc/systemd/system/$unit" ] && [ ! -L "/etc/systemd/system/$unit" ]; then
            mkdir -p "$bak"
            mv "/etc/systemd/system/$unit" "$bak/$unit"
        fi
    done
    for dropin in gdm.service.d/90-p30-start.conf                   p30-cpu7-guard.service.d/20-big-cap.conf                   p30-pmsys.service.d/20-cpu-affinity.conf; do
        if [ -f "/etc/systemd/system/$dropin" ] && [ ! -L "/etc/systemd/system/$dropin" ]; then
            mkdir -p "$bak/$(dirname "$dropin")"
            mv "/etc/systemd/system/$dropin" "$bak/$dropin"
            rmdir "/etc/systemd/system/$(dirname "$dropin")" 2>/dev/null || true
        fi
    done
    if [ -f /usr/local/share/wireplumber/scripts/p30-jack.lua ]; then
        mkdir -p "$bak"
        mv /usr/local/share/wireplumber/scripts/p30-jack.lua "$bak/p30-jack.lua"
    fi
fi
