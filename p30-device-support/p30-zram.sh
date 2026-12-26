#!/bin/sh
# Distro-agnostic ZSTD ZRAM swap setup for Teclast P30 (works on Debian & Arch).
set -eu

# Do not conflict if zram0 is already active as swap (e.g. zram-generator on Arch).
if grep -q '^/dev/zram0[[:space:]]' /proc/swaps 2>/dev/null; then
    exit 0
fi

if [ ! -e /sys/block/zram0 ]; then
    modprobe zram num_devices=1 2>/dev/null || exit 0
fi

[ -w /sys/block/zram0/disksize ] || exit 0

# Size ZRAM to ~100% of available MemTotal (rounded to 64 MiB), ZSTD compressed.
mem_kb=$(awk '/^MemTotal:/ {print $2}' /proc/meminfo)
[ -n "$mem_kb" ] && [ "$mem_kb" -gt 0 ] || exit 1
size_mb=$(( (mem_kb / 1024 + 63) / 64 * 64 ))
size_bytes=$(( size_mb * 1024 * 1024 ))

echo 1 > /sys/block/zram0/reset 2>/dev/null || true
if grep -qw zstd /sys/block/zram0/comp_algorithm 2>/dev/null; then
    echo zstd > /sys/block/zram0/comp_algorithm
fi
echo "$size_bytes" > /sys/block/zram0/disksize
mkswap -L p30-zram /dev/zram0 >/dev/null
swapon -p 100 /dev/zram0
