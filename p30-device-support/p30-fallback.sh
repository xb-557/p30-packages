#!/bin/sh
# Return to Android when the GNOME session failed to come up.
set -u
export PATH=/usr/sbin:/usr/bin:/sbin:/bin

log=/var/log/p30-fallback.log
echo "$(date -u +%FT%TZ) check keep=$([ -e /run/keep ] && echo yes || echo no) gdm=$(systemctl is-active display-manager 2>/dev/null) gnome=$(pgrep -u p30 -x gnome-shell >/dev/null 2>&1 && echo running || echo down)" >>"$log" 2>/dev/null || true
if [ -e /run/keep ]; then
    exit 0
fi
if systemctl is-active --quiet display-manager && pgrep -u p30 -x gnome-shell >/dev/null 2>&1; then
    echo P30_FALLBACK_GNOME_OK
    exit 0
fi
echo P30_FALLBACK_REBOOT
echo "$(date -u +%FT%TZ) reboot" >>"$log" 2>/dev/null || true
rm -f /etc/NetworkManager/system-connections/p30-test.nmconnection
sync
systemctl --no-block reboot
