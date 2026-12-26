"""Measure the quiet speaker-to-microphone response. Never save audio."""
from array import array
from argparse import ArgumentParser
from math import cos, pi, sin
from subprocess import PIPE, Popen, check_output, run
from threading import Thread
from time import sleep


def mixer(name):
    result = check_output(['amixer', '-c', 'P30', 'cget', f"name='{name}'"])
    return result.split(b': values=')[-1].splitlines()[0].strip()


def test(pipewire=False):
    if mixer('Headphone Volume') != b'2,2' or mixer('RX0 SEL') != b'1':
        raise SystemExit('Expected -18 dB hardware gain and IIS1 capture')
    user = ['runuser', '-u', 'p30', '--', 'env', 'XDG_RUNTIME_DIR=/run/user/1000']
    playback = ['aplay', '-q', '-D', 'hw:P30,0', '-f', 'S16_LE', '-c2',
                '-r48000', '-t', 'raw']
    if pipewire:
        # Avoid sending the tone to a paired headset or another default sink.
        playback = user + ['pw-play', '--raw', '--format', 's16', '--channels', '2',
                           '--rate', '48000', '--target',
                           'alsa_output.platform-sound.HiFi__Speaker__sink', '-']
    recorder = user + ['timeout', '2', 'pw-record', '--rate', '48000',
                       '--channels', '1', '--format', 's16', '--raw', '-']
    with Popen(recorder, stdout=PIPE) as p:
        data = bytearray()
        reader = Thread(target=lambda: data.extend(p.stdout.read()))
        reader.start()
        try:
            sleep(.65)
            if p.poll() is not None:
                raise SystemExit('Microphone unavailable')
            # 300 ms, -30 dBFS peak, 12.5 ms ramps.
            tone = array('h', (int(1000 * sin(pi * i / 24) *
                                    min(1, i / 600, (14400 - i) / 600))
                               for i in range(14400) for _ in range(2)))
            run(playback, input=tone.tobytes(), timeout=3, check=True)
            p.wait(timeout=3)
        finally:
            if p.poll() is None:
                p.kill()
            reader.join()
    samples = array('h', data)
    print('frames', len(samples))
    if len(samples) < 48000:
        raise SystemExit('Short recording')
    coeff = [complex(cos(pi*n/24), sin(pi*n/24)) for n in range(4800)]
    print('1 kHz amplitude per 100 ms (PCM units)')
    for i in range(0, len(samples) - 4799, 4800):
        z = sum(x*c for x, c in zip(samples[i:i+4800], coeff))
        print(round(abs(z) / 2400, 2), end=' ')
    print()


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--pipewire', action='store_true',
                        help='play via the internal PipeWire speaker instead of direct ALSA')
    test(parser.parse_args().pipewire)
