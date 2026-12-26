"""Enable both big cores after guarded boot. A stale lease inhibits the next start."""
import os
from pathlib import Path
import signal
import threading

cpu = Path('/sys/devices/system/cpu')
policy = cpu / 'cpufreq/policy6'
online = cpu / 'cpu7/online'
limit = policy / 'scaling_max_freq'
deep = cpu / 'cpu7/cpuidle/state1'
lease = Path('/var/lib/p30-eight-core/active')
stop = threading.Event()


def require(ok, reason):
    if not ok:
        raise RuntimeError(reason)


def health():
    require(not int(Path('/proc/sys/kernel/tainted').read_text()), 'kernel tainted')
    temps = [int(p.read_text()) for p in Path('/sys/class/thermal').glob('thermal_zone*/temp')]
    battery = int(Path('/sys/class/power_supply/sc27xx-fgu/temp').read_text())
    require(len(temps) >= 11 and 0 < max(temps) < 70000 and 0 < battery < 430,
            f'thermal fallback: {max(temps, default=0)} mC, battery {battery} dC')


def main():
    signal.signal(signal.SIGTERM, lambda *_: stop.set())
    require(b'teclast,p30' in Path('/proc/device-tree/compatible').read_bytes().split(b'\0'), 'board')
    require((policy/'related_cpus').read_text().split() == ['6', '7'], 'cluster')
    require(int(online.read_text()) == 0 and int(limit.read_text()) == 1228800, 'boot guard')
    require(int((policy/'cpuinfo_max_freq').read_text()) == 1612000, 'OPP')
    gpu = Path('/sys/class/devfreq/23100000.gpu/available_frequencies')
    require(max(map(int, gpu.read_text().split())) in (768000000, 850000000), 'unverified GPU table')
    health()
    with lease.open('x') as f:
        f.write(Path('/proc/sys/kernel/random/boot_id').read_text())
        f.flush()
        os.fsync(f.fileno())
    os.sync()
    try:
        online.write_text('1')
        require((deep/'name').read_text().strip() == 'cpu-pd-big' and
                int((deep/'disable').read_text()) == 1, 'CPU7 deep idle guard')
        limit.write_text('1612000')
        print('CPU7 online, policy6 ceiling requested 1612000 kHz')
        while not stop.wait(2):
            health()
            require(int(online.read_text()) == 1 and int((deep/'disable').read_text()) == 1,
                    'CPU7 state changed')
    finally:
        try:
            limit.write_text('1228800')
        finally:
            online.write_text('0')
    # Only a clean service stop re-arms automatic promotion on next boot.
    lease.unlink()
    os.sync()


if __name__ == '__main__':
    main()
