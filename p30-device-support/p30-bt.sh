#!/bin/sh
set -eu
for spec in pskey:160 rf:252; do
    file=/lib/firmware/sprd/bt_config_${spec%:*}.bin
    [ "$(wc -c < "$file")" -eq "${spec#*:}" ] || exit 1
done
for i in $(seq 1 60); do
    for dev in /sys/bus/rpmsg/devices/*.sbuf.wcn_bt.10.11; do
        [ -e "$dev" ] || continue
        driver=/sys/bus/rpmsg/drivers/btsprdsipc
        # Older boot images may have started BTWF before p30-wlan.service.
        if [ ! -L "$dev/driver" ]; then
            if [ -w /sys/module/btsprdsipc/parameters/bdaddr ] && [ -r /etc/p30/btmac.txt ]; then
                btmac=$(tr -d '\r\n' < /etc/p30/btmac.txt)
                if [ "${#btmac}" = 17 ] &&
                   printf '%s\n' "$btmac" | grep -Eiq '^[0-9a-f][048c](:[0-9a-f]{2}){5}$' &&
                   [ "$btmac" != 00:00:00:00:00:00 ]; then
                    printf '%s' "$btmac" > /sys/module/btsprdsipc/parameters/bdaddr || true
                fi
            fi
            echo Y > /sys/module/btsprdsipc/parameters/p30_enable
            echo "${dev##*/}" > /sys/bus/rpmsg/drivers_probe || [ "$dev/driver" -ef "$driver" ]
        fi
        [ "$dev/driver" -ef "$driver" ] || exit 1
        exit 0
    done
    sleep 0.5
done
exit 1
