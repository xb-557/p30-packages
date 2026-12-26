#!/bin/sh
# Run from a detached systemd unit. The console must not own this process.
set -eu
g=/sys/kernel/config/usb_gadget/p30
udc=$(cat "$g/UDC")
case "$udc" in musb-hdrc.*) ;; *) exit 1 ;; esac
wake=/sys/bus/platform/devices/$udc/power/wakeup
original=$(cat "$wake")
case "$original" in enabled|disabled) ;; *) exit 1 ;; esac
rtc=/sys/class/rtc/rtc0
test -z "$(cat "$rtc/wakealarm")"
test "$(cat "$rtc/device/power/wakeup")" = enabled
systemctl is-active --quiet p30-console.service
restore() {
    trap - EXIT HUP INT TERM
    rc=0
    echo "$original" > "$wake" || rc=1
    # p30-console binds the existing gadget on an empty UDC.
    systemctl start p30-console.service || rc=1
    sleep 1
    test "$(cat "$g/UDC")" = "$udc" || rc=1
    echo "ACM restore status=$rc"
    return "$rc"
}
trap restore EXIT
trap 'exit 1' HUP INT TERM
systemctl stop p30-console.service
echo '' > "$g/UDC"
echo disabled > "$wake"
sleep 1
test -z "$(cat "$rtc/wakealarm")"
start=$(cat "$rtc/since_epoch")
before=$(cat /sys/power/suspend_stats/success)
sync
rtcwake -m freeze -s 6
end=$(cat "$rtc/since_epoch")
irq=$(cat /sys/power/pm_wakeup_irq)
after=$(cat /sys/power/suspend_stats/success)
echo "elapsed=$((end-start))s wake_irq=$irq suspend_success=$before->$after"
grep -E 'spi0.0|sc2730-rtc' /proc/interrupts
restore
test "$after" -gt "$before"
test "$((end-start))" -ge 5
