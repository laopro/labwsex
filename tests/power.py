"""Run under dbus-run-session. Power with a battery, lid and screen brightness that do not exist: folders mounted over /sys, seen only from here,
and a stand-in for the system services (power.c). Two computers at once, because the shortest wait there is takes a minute. usage: power.py BINARIES"""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import threading
import time

from common import stop, wait

bins = Path(sys.argv[1]).resolve()
here = Path(__file__).resolve().parent
if 'POWER_CASE' not in os.environ:
    if subprocess.run(['unshare', '-rm', 'sh', '-c', 'mount -t tmpfs none /sys/class/backlight'], capture_output=True, check=False).returncode:
        print('Skipped: this system does not let a test have its own /sys')
        sys.exit(0)
    runs = [subprocess.Popen(['unshare', '-rm', 'dbus-run-session', '--', sys.executable, __file__, str(bins)], env=dict(os.environ, POWER_CASE=c))
            for c in ('locked', 'awake')]
    sys.exit(max(r.wait() for r in runs))
case = os.environ['POWER_CASE']
with tempfile.TemporaryDirectory() as tmp:
    home = Path(tmp)
    cfg = home/'.config/labwc'
    cfg.mkdir(parents=True)
    (cfg/'autostart').write_text('')
    ini = cfg/'settings.ini'
    ini.write_text('[power]\nlock_minutes=0\nsuspend_minutes_battery=0\nsuspend_minutes=0\nscreen_off_minutes=0\n'
                   f'screen_off_minutes_battery={int(case == "awake")}\nmode_battery=power-saver\nmode_plugged=balanced\nlid_battery=poweroff\n')
    for d in ('backlight', 'power_supply'):
        subprocess.run(['mount', '-t', 'tmpfs', 'none', f'/sys/class/{d}'], check=True)
    light, bat = Path('/sys/class/backlight/test'), Path('/sys/class/power_supply/BAT0')
    light.mkdir()
    bat.mkdir()
    (light/'max_brightness').write_text('1000\n')
    (light/'brightness').write_text('400\n')
    (cfg/'dim').write_text('test 800 400\n') # the bar was restarted with the screen dimmed
    (bat/'type').write_text('Battery\n')
    (bat/'capacity').write_text('80\n')
    (bat/'status').write_text('Discharging\n')
    flags = subprocess.check_output(['pkg-config', '--cflags', '--libs', 'libsystemd'], text=True).split()
    subprocess.run(['cc', '-O1', here/'power.c', '-o', home/'services', *flags], check=True)
    env = dict({k: v for k, v in os.environ.items() if k.endswith('SAN_OPTIONS')}, HOME=tmp, XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=str(cfg.parent),
               PATH=os.environ['PATH'], LC_ALL='C.UTF-8', DBUS_SESSION_BUS_ADDRESS=os.environ['DBUS_SESSION_BUS_ADDRESS'],
               WLR_BACKENDS='headless', WLR_RENDERER='pixman')
    procs, said = [], []
    def start(*cmd, **kw):
        procs.append(subprocess.Popen(cmd, env=env, text=True, **kw))
        return procs[-1]
    def tell(line):
        services.stdin.write(line+'\n')
        services.stdin.flush()
    def expect(what, seconds=5):
        wait(lambda: what in said, f'"{what}" ({case}); heard: {said}', seconds)
        said.clear()
    def send(cmd):
        wait(lambda: subprocess.run([bins/'labwc-msg', cmd], env=env, check=False).returncode == 0, 'the shell')
    def reread(): # the real one is told by the kernel; here, by a change of settings
        ini.write_text(ini.read_text()+'\n')
        send('reload-shell')
    def bright():
        return int((light/'brightness').read_text() or 0)
    def screen_on():
        try:
            return subprocess.run(['grim', '-t', 'ppm', '-'], env=env, capture_output=True, timeout=1, check=False).returncode == 0
        except subprocess.TimeoutExpired:
            return False
    try:
        bus = start('dbus-daemon', '--session', '--nofork', '--print-address=1', stdout=subprocess.PIPE)
        env['DBUS_SYSTEM_BUS_ADDRESS'] = bus.stdout.readline().strip()
        services = start(home/'services', stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        assert services.stdout.readline().strip() == 'ready'
        threading.Thread(target=lambda: said.extend(iter(lambda: services.stdout.readline().strip(), '')), daemon=True).start()
        start('labwc', '-C', cfg, stderr=subprocess.DEVNULL)
        wait((home/'wayland-0').exists, 'labwc')
        env['WAYLAND_DISPLAY'] = 'wayland-0'
        start(bins/'labwc-shell')
        wait((home/'labwc-shell.fifo').is_fifo, 'the shell')
        wait(lambda: bright() == 800, 'the brightness from before the restart')
        assert not (cfg/'dim').exists()
        wait(lambda: 'mode power-saver' in said, f'the mode for battery; heard: {said}')
        assert 'inhibit handle-lid-switch' in said
        said.clear()
        if case == 'locked':
            send('lock')
            began = time.monotonic()
            wait((home/'labwc-locked').exists, 'the lock screen')
            time.sleep(50)
            assert screen_on(), 'the screen went off too soon'
            wait(lambda: not screen_on(), 'the locked screen to turn off', 25)
            assert time.monotonic()-began > 58
            subprocess.run(['wtype', 'x'], env=env, check=True)
            wait(screen_on, 'the screen to come back')
        else:
            tell('hold video-playing')
            expect('holding')
            began = time.monotonic()
            # the lid does what was chosen
            tell('lid 1')
            expect('do PowerOff')
            tell('lid 0')
            # plugged in: the other mode, and the lid only sleeps
            (bat/'status').write_text('Charging\n')
            reread()
            expect('mode balanced')
            tell('lid 1')
            expect('do Suspend')
            tell('lid 0')
            # always saving on battery: below the usual brightness, and back when plugged in
            ini.write_text(ini.read_text()+'[battery]\nsaver=100\n')
            (bat/'status').write_text('Discharging\n')
            reread()
            expect('saver on')
            wait(lambda: bright() == 560, 'the brightness of battery saver')
            (bat/'status').write_text('Charging\n')
            reread()
            wait(lambda: bright() == 800, 'the brightness when plugged in')
            # a video keeps the screen on; music only does not
            (bat/'status').write_text('Discharging\n')
            ini.write_text(ini.read_text().replace('saver=100', 'saver=0'))
            reread()
            time.sleep(1)
            tell('hold video-playing')
            time.sleep(63)
            assert screen_on() and bright() == 800, 'the screen went off during a video'
        print(f'Power passed ({case})')
    finally:
        stop(*reversed(procs))
