#!/bin/sh
# P30 USB CDC ACM control console for the systemd/GNOME root.
# Line commands, each response terminated by P30_USB1_END.
set -u
export PATH=/usr/sbin:/usr/bin:/sbin:/bin
log() { echo "P30_CONSOLE_$*" | tee /dev/kmsg; }

i=0
while [ "$i" -lt 300 ]; do
    set -- /sys/class/udc/musb*
    [ -e "$1" ] && break
    sleep 0.1
    i=$((i+1))
done
set -- /sys/class/udc/musb*
[ -e "$1" ] || { log NO_UDC; exit 1; }
udc=${1##*/}
u=/sys/class/udc/$udc

mountpoint -q /sys/kernel/config 2>/dev/null || mount -t configfs configfs /sys/kernel/config || exit 1
g=/sys/kernel/config/usb_gadget/p30
if [ ! -d "$g" ]; then
    (
        set -e
        mkdir "$g"
        cd "$g"
        echo 0x1d6b > idVendor
        echo 0x0104 > idProduct
        mkdir strings/0x409 configs/c.1 functions/acm.usb0
        echo P30USB1 > strings/0x409/serialnumber
        echo Teclast > strings/0x409/manufacturer
        echo P30-GNOME > strings/0x409/product
        echo 100 > configs/c.1/MaxPower
        ln -s functions/acm.usb0 configs/c.1/acm.usb0
    ) || exit 1
fi
# The gadget outlives the service. Rebinding a live UDC fails with EBUSY.
bound=$(cat "$g/UDC") || exit 1
case "$bound" in
    "$udc") ;;
    '') echo "$udc" > "$g/UDC" || exit 1 ;;
    *) log "UNEXPECTED_UDC $bound"; exit 1 ;;
esac
log "BOUND $udc"

# Hangup invalidates the open tty. Keep descriptors and partial paired
# commands inside one session so a reconnect always starts at a command.
console_session() (
exec 3<>/dev/ttyGS0
stty raw -echo <&3 || exit 1
exec <&3 >&3
echo P30_USB1_READY
while IFS= read -r cmd; do
    case "$cmd" in
        input)
            cat /proc/bus/input/devices
            ls -l /dev/input/ 2>&1
            udevadm info -q property /dev/input/event0 2>&1 | head -30
            ;;
        gfx)
            journalctl -b --no-pager 2>/dev/null | grep -iE 'gdm|gnome-shell|gnome-session|mutter|panfrost|drm|dpu|dsi|panel|vblank|egl|gl renderer|seatd|libinput|silead|touch' | tail -80
            ls -l /dev/dri /dev/input 2>&1
            ;;
        gpu)
            ls -l /dev/dri 2>&1
            cat /sys/class/drm/renderD*/device/uevent 2>/dev/null
            journalctl -b --no-pager 2>/dev/null | grep -iE 'panfrost|23100000|mali' | tail -20
            for d in /sys/class/devfreq/*; do
                [ -d "$d" ] || continue
                echo "DEVFREQ ${d##*/} cur=$(cat "$d/cur_freq" 2>/dev/null) gov=$(cat "$d/governor" 2>/dev/null)"
                cat "$d/available_frequencies" 2>/dev/null
                cat "$d/trans_stat" 2>/dev/null
            done
            for c in gpu-core-clk gpu-mem-clk gpu-sys-clk gpll twpll-768m twpll-512m twpll-384m lpll-614m4; do
                [ -r "/sys/kernel/debug/clk/$c/clk_rate" ] && echo "CLK $c=$(cat "/sys/kernel/debug/clk/$c/clk_rate")"
            done
            ;;
        gputest)
            ( runuser -u p30 -- env XDG_RUNTIME_DIR=/run/user/1000 \
                DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus \
                WAYLAND_DISPLAY=wayland-0 timeout 26 glmark2-es2-wayland --size 400x400 \
                >/run/p30-bench.log 2>&1 ) &
            for i in 1 2 3 4 5 6 7 8 9 10 11 12; do
                sleep 2
                echo "t=$i core=$(cat /sys/kernel/debug/clk/gpu-core-clk/clk_rate 2>/dev/null) mem=$(cat /sys/kernel/debug/clk/gpu-mem-clk/clk_rate 2>/dev/null) req=$(cat /sys/class/devfreq/23100000.gpu/cur_freq 2>/dev/null)"
            done
            tail -4 /run/p30-bench.log
            cat /sys/class/devfreq/23100000.gpu/trans_stat 2>/dev/null
            ;;
        time)
            date
            timedatectl show 2>&1 | head -12
            ls -l /dev/rtc* 2>&1
            journalctl -b -u systemd-timesyncd --no-pager 2>/dev/null | tail -8
            ;;
        batt)
            ls -l /sys/class/power_supply 2>&1
            for p in /sys/class/power_supply/*; do
                [ -d "$p" ] || continue
                echo "== ${p##*/}"
                cat "$p/uevent" 2>/dev/null
            done
            upower -d 2>/dev/null | head -25
            journalctl -b --no-pager 2>/dev/null | grep -iE 'fgu|fuel|battery|power_supply|sc27xx' | tail -20
            ;;
        bench)
            runuser -u p30 -- env XDG_RUNTIME_DIR=/run/user/1000 \
                DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus \
                WAYLAND_DISPLAY=wayland-0 timeout 75 glmark2-es2-wayland --size 400x400 2>&1 | tail -30
            ;;
        vulkan)
            runuser -u p30 -- env XDG_RUNTIME_DIR=/run/user/1000 \
                DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus \
                vulkaninfo --summary 2>&1 | head -35
            ;;
        ime)
            runuser -u p30 -- env XDG_RUNTIME_DIR=/run/user/1000 \
                DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus \
                gsettings get org.gnome.desktop.input-sources sources 2>&1
            pgrep -a ibus 2>/dev/null | head -5
            runuser -u p30 -- env XDG_RUNTIME_DIR=/run/user/1000 \
                DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus \
                ibus engine 2>&1
            runuser -u p30 -- env XDG_RUNTIME_DIR=/run/user/1000 \
                DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus \
                ibus list-engine 2>&1 | grep -iE 'pinyin|libpinyin' | head -10
            ;;
        delconn)
            nmcli connection delete p30-test >/dev/null 2>&1 || true
            rm -f /etc/NetworkManager/system-connections/p30-test.nmconnection
            echo DELETED
            ;;
        audio)
            cat /proc/asound/cards 2>&1
            aplay -l 2>&1
            amixer -c 0 scontrols 2>&1 | head -30
            amixer -c 0 contents 2>&1 | head -80
            pgrep -a -E 'pipewire|wireplumber|pipewire-pulse' 2>/dev/null | head -5
            ;;
        sh)
            IFS= read -r token || exit 1
            IFS= read -r line || exit 1
            if [ -s /opt/p30-net/host.key ] && [ "$token" = "$(cat /opt/p30-net/host.key)" ]; then
                unset token
                timeout -k 5 150 sh -c "$line" </dev/null 2>&1
                rc=$?
                [ "$rc" -ne 124 ] || echo P30_COMMAND_TIMEOUT
            else
                echo DENIED
            fi
            unset token line
            ;;
        cpu)
            for p in /sys/devices/system/cpu/cpufreq/policy*; do
                [ -d "$p" ] || continue
                echo "POLICY ${p##*/} cur=$(cat "$p/scaling_cur_freq" 2>/dev/null) gov=$(cat "$p/scaling_governor" 2>/dev/null)"
                cat "$p/scaling_available_frequencies" 2>/dev/null
            done
            for z in /sys/class/thermal/thermal_zone*; do
                [ -d "$z" ] || continue
                echo "TZ ${z##*/} $(cat "$z/type" 2>/dev/null) $(cat "$z/temp" 2>/dev/null)"
            done
            journalctl -b --no-pager 2>/dev/null | grep -iE 'cpufreq|thermal|sprd.*thm|dvfs' | tail -15
            ;;
        bt)
            echo "bluez=$(systemctl is-active bluetooth 2>/dev/null)"
            timeout 5 hciconfig -a 2>&1 | head -25
            timeout 5 bluetoothctl show 2>&1 | head -28
            journalctl -b -u bluetooth --no-pager 2>/dev/null | tail -10
            journalctl -b --no-pager 2>/dev/null | grep -iE 'bluetooth|btsprd|hci|bt_config' | tail -15
            ;;
        gnss)
            ls -l /dev/gnss* 2>&1
            ls /sys/class/gnss 2>&1
            journalctl -b --no-pager 2>/dev/null | grep -iE 'gnss' | tail -15
            ;;
        display)
            ls -l /sys/class/backlight 2>&1
            for b in /sys/class/backlight/*; do
                [ -d "$b" ] || continue
                echo "BL ${b##*/} brightness=$(cat "$b/brightness" 2>/dev/null) max=$(cat "$b/max_brightness" 2>/dev/null)"
            done
            for d in /sys/class/drm/card0-DSI-*/dpms /sys/class/drm/card0-DSI-*/status; do
                [ -r "$d" ] && echo "$d=$(cat "$d")"
            done
            ;;
        blankoff)
            for d in /sys/class/drm/card0-DSI-*/dpms; do echo Off >"$d"; done
            sleep 1
            for d in /sys/class/drm/card0-DSI-*/dpms; do echo "dpms=$(cat "$d")"; done
            ;;
        blankon)
            for d in /sys/class/drm/card0-DSI-*/dpms; do echo On >"$d"; done
            sleep 1
            for d in /sys/class/drm/card0-DSI-*/dpms; do echo "dpms=$(cat "$d")"; done
            ;;
        blmax)
            for b in /sys/class/backlight/*; do [ -d "$b" ] && echo "$(cat "$b/max_brightness")" >"$b/brightness"; done
            for b in /sys/class/backlight/*; do [ -d "$b" ] && echo "brightness=$(cat "$b/brightness")"; done
            ;;
        blmid)
            for b in /sys/class/backlight/*; do [ -d "$b" ] && echo 128 >"$b/brightness"; done
            for b in /sys/class/backlight/*; do [ -d "$b" ] && echo "brightness=$(cat "$b/brightness")"; done
            ;;
        net)
            echo "NM=$(systemctl is-active NetworkManager 2>/dev/null)"
            nmcli -t -f DEVICE,TYPE,STATE,CONNECTION dev status 2>&1
            iw dev wlan0 link 2>&1 | head -8
            ip -4 addr show wlan0 2>&1 | sed -E 's/([[:xdigit:]]{2}:){5}[[:xdigit:]]{2}/MAC/g;s/([0-9]+[.]){3}[0-9]+/IP/g'
            ip route 2>&1 | sed -E 's/([0-9]+[.]){3}[0-9]+/IP/g'
            sed -E 's/([0-9]+[.]){3}[0-9]+/IP/g' /etc/resolv.conf 2>/dev/null
            journalctl -b -u NetworkManager --no-pager 2>/dev/null | tail -20 | sed -E 's/([[:xdigit:]]{2}:){5}[[:xdigit:]]{2}/MAC/g;s/([0-9]+[.]){3}[0-9]+/IP/g'
            tail -12 /run/p30-net.log 2>/dev/null | sed -E 's/([[:xdigit:]]{2}:){5}[[:xdigit:]]{2}/MAC/g;s/([0-9]+[.]){3}[0-9]+/IP/g'
            for k in rx_packets tx_packets rx_dropped; do
                [ -e /sys/class/net/wlan0/statistics/$k ] && echo "$k $(cat /sys/class/net/wlan0/statistics/$k)"
            done
            python3 -c 'import socket,urllib.request
try:
 socket.gethostbyname("deb.debian.org"); print("DNS_OK")
except Exception: print("DNS_FAIL")
try:
 urllib.request.urlopen("http://deb.debian.org/debian/README",timeout=8).read(8); print("HTTP_OK")
except Exception as e: print("HTTP_FAIL", type(e).__name__)' 2>/dev/null
            ;;
        status)
            systemctl --no-pager --lines=0 status display-manager NetworkManager systemd-logind 2>&1 | head -45
            journalctl -b -p warning --no-pager 2>/dev/null | tail -25
            cat /proc/fb 2>/dev/null
            cat /sys/class/drm/card*-DSI-*/status 2>/dev/null
            grep -i dpu /proc/interrupts 2>/dev/null
            /usr/bin/ps -eo pid,user,comm 2>/dev/null | grep -E 'gdm|gnome|mutter|Xwayland|weston' | head -20
            ;;
        desk)
            echo "GDM=$(systemctl is-active display-manager 2>/dev/null)"
            pgrep -a -u p30 'gnome-shell|gnome-session|Xwayland|gnome-settings' 2>/dev/null
            loginctl list-sessions --no-legend 2>/dev/null
            loginctl show-user p30 -p State -p Sessions -p Linger 2>/dev/null
            cat /run/p30-wlan.log 2>/dev/null
            ;;
        shot)
            if [ -x /usr/lib/p30/p30-shot.sh ]; then
                /usr/lib/p30/p30-shot.sh
            else
                echo SHOT_FAILED no-helper
            fi
            ;;
        portal)
            journalctl -b --no-pager 2>/dev/null | grep -iE 'portal|screenshot' | tail -30
            cat /run/p30-shot.log 2>/dev/null
            ;;
        pstore)
            ls -l /sys/fs/pstore 2>&1
            for f in /sys/fs/pstore/*; do
                [ -f "$f" ] || continue
                echo "== $f"
                cat "$f" 2>/dev/null | tail -120
            done
            ;;
        prev)
            journalctl --list-boots --no-pager 2>&1 | tail -5
            journalctl -b -1 --no-pager 2>/dev/null | tail -80
            cat /var/log/p30-fallback.log 2>/dev/null
            ;;
        keep|finish|quiettest)
            IFS= read -r token || exit 1
            if [ -s /opt/p30-net/host.key ] && [ "$token" = "$(cat /opt/p30-net/host.key)" ]; then
                if [ "$cmd" = quiettest ]; then
                    timeout 8 python3 /usr/lib/p30/p30-audiotest.py 2>&1
                elif [ "$cmd" = keep ]; then
                    touch /run/keep
                    echo ACCEPTED
                else
                    echo ACCEPTED
                    rm -f /etc/NetworkManager/system-connections/p30-test.nmconnection
                    sync
                    systemctl --no-block reboot
                fi
            fi
            unset token
            ;;
        join)
            # Raw ACM, no echo. Credentials stay in /run and the NM test
            # profile is removed on reboot by p30-wlan.sh.
            IFS= read -r token && IFS= read -r ssid && IFS= read -r psk || exit 1
            if [ -s /opt/p30-net/host.key ] && [ "$token" = "$(cat /opt/p30-net/host.key)" ] &&
               printf '%s\n' "$ssid" | grep -Eq '^([0-9a-f]{2}){1,32}$' &&
               printf '%s\n' "$psk" | grep -Eq '^[0-9a-f]{64}$'; then
                rm -f /etc/NetworkManager/system-connections/p30-test.nmconnection
                nmcli connection delete p30-test >/dev/null 2>&1 || true
                name=$(python3 -c 'import sys;sys.stdout.write(bytes.fromhex(sys.argv[1]).decode("utf-8","replace"))' "$ssid" 2>/dev/null || true)
                if [ -n "$name" ]; then
                    (
                        nmcli connection add type wifi con-name p30-test ifname wlan0 ssid "$name" \
                            wifi-sec.key-mgmt wpa-psk wifi-sec.psk "$psk" connection.autoconnect no &&
                        nmcli connection up p30-test
                    ) >/run/p30-net.log 2>&1 &
                    echo JOIN_STARTED
                fi
            fi
            unset psk token ssid name
            ;;
        log)
            dmesg 2>/dev/null || journalctl -k -b --no-pager 2>/dev/null
            ;;
        info)
            uname -a
            date
            cat /sys/firmware/devicetree/base/model; echo
            echo "gdm=$(systemctl is-active display-manager 2>/dev/null)"
            echo "gnome=$(pgrep -u p30 -x gnome-shell >/dev/null 2>&1 && echo running || echo down)"
            cat "$u/state"
            cat /sys/devices/system/cpu/online
            grep MemTotal /proc/meminfo
            ;;
        *)
            echo 'info status desk gfx gpu net input log shot keep finish join'
            ;;
    esac
    echo P30_USB1_END
done
)

while :; do
    while [ ! -c /dev/ttyGS0 ] || [ "$(cat "$u/state" 2>/dev/null)" != configured ]; do
        sleep 1
    done
    console_session
    log "SESSION_END rc=$?"
    sleep 1
done
