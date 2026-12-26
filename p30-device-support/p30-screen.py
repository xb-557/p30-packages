"""P5Y6 screen switch. Leave volume keys and the running DRM scanout alone."""
import fcntl
import os
from pathlib import Path
import selectors
import signal
import struct

POWER = Path('/sys/class/backlight/backlight/bl_power')
EVENT = struct.Struct('@llHHi')
EVIOCGRAB = 0x40044590


def device(name):
    for path in Path('/sys/class/input').glob('event*'):
        if (path / 'device/name').read_text().strip() == name:
            return os.open('/dev/input/' + path.name, os.O_RDONLY | os.O_NONBLOCK)
    raise RuntimeError('Missing ' + name)


def run():
    keys = device('gpio-keys')
    touch = device('silead_ts')
    rx, tx = os.pipe2(os.O_NONBLOCK)
    signal.set_wakeup_fd(tx)
    for sig in (signal.SIGTERM, signal.SIGUSR1, signal.SIGUSR2):
        signal.signal(sig, lambda *_: None)
    poll = selectors.DefaultSelector()
    poll.register(keys, selectors.EVENT_READ)
    poll.register(rx, selectors.EVENT_READ)
    off = False

    def switch(blank):
        nonlocal off
        if blank == off:
            return
        if blank:
            fcntl.ioctl(touch, EVIOCGRAB, 1)
            poll.register(touch, selectors.EVENT_READ)
            POWER.write_text('4')
        else:
            POWER.write_text('0')
            poll.unregister(touch)
            fcntl.ioctl(touch, EVIOCGRAB, 0)
        off = blank
        print('screen', 'off' if off else 'on', flush=True)

    POWER.write_text('0')
    try:
        while True:
            for key, _ in poll.select():
                data = os.read(key.fd, 64 * EVENT.size)
                if not data:
                    raise RuntimeError('input disconnected')
                if key.fd == rx:
                    for sig in data:
                        if sig == signal.SIGTERM:
                            return
                        switch(sig == signal.SIGUSR1)
                elif key.fd == keys:
                    for _, _, kind, code, value in EVENT.iter_unpack(data):
                        if (kind, code, value) == (1, 116, 0):
                            switch(not off)
    finally:
        POWER.write_text('0')


if __name__ == '__main__':
    run()
