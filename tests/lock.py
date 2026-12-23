"""Run under dbus-run-session. The lock screen around sleep, with a stand-in for logind: the computer only sleeps once
it is locked and the screens are off, they come back with the time already drawn, and typing works at once. usage: lock.py BINARIES"""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import time

bins = Path(sys.argv[1]).resolve()
here = Path(__file__).resolve().parent
with tempfile.TemporaryDirectory() as tmp:
    home = Path(tmp)
    cfg = home/'.config/labwc'
    cfg.mkdir(parents=True)
    (cfg/'autostart').write_text('')
    (cfg/'lockscreen').write_text('#204060') # one plain colour: anything else on screen is the time or the password box
    flags = subprocess.check_output(['pkg-config', '--cflags', '--libs', 'libsystemd'], text=True).split()
    subprocess.run(['cc', '-O1', here/'logind.c', '-o', home/'logind', *flags], check=True)
    env = dict({k: v for k, v in os.environ.items() if k.endswith('SAN_OPTIONS')}, HOME=tmp, XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=str(cfg.parent), PATH=os.environ['PATH'], LC_ALL='C.UTF-8',
               DBUS_SESSION_BUS_ADDRESS=os.environ['DBUS_SESSION_BUS_ADDRESS'], WLR_BACKENDS='headless', WLR_RENDERER='pixman')
    procs = []
    def start(*cmd, **kw):
        procs.append(subprocess.Popen(cmd, env=env, text=True, **kw))
        return procs[-1]
    def wait(test, what):
        for _ in range(200):
            if test():
                return
            time.sleep(.02)
        raise AssertionError(f'Timed out waiting for {what}')
    def colours(area):
        """how many there are; 0 with the screen off (no picture) or still black, as labwc turns it on"""
        try:
            raw = subprocess.run(['grim', '-g', area, '-t', 'ppm', '-'], env=env, capture_output=True, timeout=.5).stdout
        except subprocess.TimeoutExpired:
            return 0
        px = raw.split(b'\n', 3)[3] if raw else b''
        if not any(px):
            return 0
        return len({px[i:i+3] for i in range(0, len(px), 3)})
    clock = lambda: colours('0,360 640x360') > 1
    box = lambda: colours('480,100 320x500') > 1
    def logind_says(what):
        got = logind.stdout.readline().strip()
        assert got == what, f'logind: expected {what}, got {got}'
    def tell(what):
        logind.stdin.write(what+'\n'); logind.stdin.flush()
    def sleep():
        began = time.monotonic()
        tell('sleep')
        logind_says('released')
        took = time.monotonic()-began
        assert not colours('0,0 1280x720'), 'it went to sleep with the screen on'
        assert took < 1, f'going to sleep took {took:.1f} s'
    try:
        bus = start('dbus-daemon', '--session', '--nofork', '--print-address=1', stdout=subprocess.PIPE)
        env['DBUS_SYSTEM_BUS_ADDRESS'] = bus.stdout.readline().strip()
        logind = start(home/'logind', stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        logind_says('ready')
        start('labwc', '-C', cfg, stderr=subprocess.DEVNULL)
        wait((home/'wayland-0').exists, 'labwc')
        env['WAYLAND_DISPLAY'] = 'wayland-0'
        subprocess.run(['wlr-randr', '--output', 'HEADLESS-1', '--custom-mode', '1280x720'], env=env, check=True)
        start(bins/'labwc-shell')
        logind_says('held')
        wait((home/'labwc-shell.fifo').is_fifo, 'the shell')
        for case in ('from the desktop', 'already locked, on the password box'):
            sleep()
            subprocess.run(['wtype', 'x'], env=env, check=True) # before the shell knows it woke up
            time.sleep(.1)
            tell('wake')
            logind_says('held')
            seen = []
            wait(lambda: seen.append(colours('0,360 640x360')) or seen[-1], 'the screen after waking')
            assert seen[-1] > 1, f'{case}: the screen came back without the time'
            assert not box(), f'{case}: a key from the lid opened the password box'
            subprocess.run(['wtype', 'a'], env=env, check=True)
            wait(box, f'the password box after typing right away ({case})')
        print('Lock screen around sleep passed')
    finally:
        for p in reversed(procs):
            p.terminate()
        for p in procs:
            p.wait(timeout=4)
