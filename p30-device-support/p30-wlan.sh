#!/bin/sh
# Bring up WCN and use the per-device factory address before NetworkManager.
set -u
export PATH=/usr/sbin:/usr/bin:/sbin:/bin

rm -f /etc/NetworkManager/system-connections/p30-test.nmconnection

# Let RPMsg probe Bluetooth when BTWF creates its endpoint. Firmware is
# available here, unlike the initial probe before the rootfs was mounted.
if [ -w /sys/module/btsprdsipc/parameters/bdaddr ] && [ -r /etc/p30/btmac.txt ]; then
    btmac=$(tr -d '\r\n' < /etc/p30/btmac.txt)
    if [ "${#btmac}" = 17 ] &&
       printf '%s\n' "$btmac" | grep -Eiq '^[0-9a-f][048c](:[0-9a-f]{2}){5}$' &&
       [ "$btmac" != 00:00:00:00:00:00 ]; then
        printf '%s' "$btmac" > /sys/module/btsprdsipc/parameters/bdaddr || true
    else
        echo "Invalid factory BT address, using local fallback" >&2
    fi
fi
if [ -w /sys/module/btsprdsipc/parameters/p30_enable ] &&
   [ -s /lib/firmware/sprd/bt_config_pskey.bin ] &&
   [ -s /lib/firmware/sprd/bt_config_rf.bin ] &&
   [ "$(wc -c < /lib/firmware/sprd/bt_config_pskey.bin)" = 160 ] &&
   [ "$(wc -c < /lib/firmware/sprd/bt_config_rf.bin)" = 252 ]; then
    echo Y > /sys/module/btsprdsipc/parameters/p30_enable
fi

for i in $(seq 1 100); do
    for rp in /sys/class/remoteproc/remoteproc*; do
        [ -e "$rp/name" ] && grep -qx btwf "$rp/name" || continue
        if grep -qx offline "$rp/state"; then
            timeout 20 sh -c 'echo start > "$1/state"' sh "$rp" || true
        fi
        break 2
    done
    sleep 0.1
done

i=0
while [ ! -e /sys/class/net/wlan0 ] && [ "$i" -lt 150 ]; do sleep 0.1; i=$((i+1)); done
if [ ! -e /sys/class/net/wlan0 ]; then
    echo P30_WLAN_NO_DEV
    exit 1
fi
case "$(cat /sys/class/net/wlan0/address)" in
    00:00:00:00:00:00|02:50:33:30:00:01)
        mac=02:50:33:30:00:01
        if [ -r /etc/p30/wifimac.txt ]; then
            factory=$(tr -d '\r' < /etc/p30/wifimac.txt)
            if [ "${#factory}" = 17 ] &&
               printf '%s\n' "$factory" | grep -Eiq '^[0-9a-f][048c](:[0-9a-f]{2}){5}$' &&
               [ "$factory" != 00:00:00:00:00:00 ]; then
                mac=$factory
            else
                echo "Invalid factory WLAN address, using local fallback" >&2
            fi
        fi
        ip link set wlan0 address "$mac" || exit 1
        ;;
esac
ip link set wlan0 up || exit 1
echo "P30_WLAN_UP $(cat /sys/class/net/wlan0/address)" >/run/p30-wlan.log
