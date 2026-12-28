"""The tray icons and the ^ box behave like those of Windows 10 (looked at in a real one): dragging between the box and the bar,
the place where they fall, the menu over the box, and what closes it. usage: tray.py BINARIES SRC (inside dbus-run-session)"""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import time

from common import stop, wait

bins, protocols = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()/'proto'
here = Path(__file__).resolve().parent
COLORS = dict(a='ff0000', b='00ff00', c='0000ff')
problems = []
with tempfile.TemporaryDirectory() as tmp:
    home = Path(tmp)
    cfg = home/'.config/labwc'
    (cfg/'bin').mkdir(parents=True)
    (cfg/'rc.xml').write_text((here.parent/'config/labwc/rc.xml').read_text().replace('@CFG@', str(cfg)).replace('@HOME@', tmp))
    for name in ('labwc-shell', 'labwc-msg'):
        shutil.copy2(bins/name, cfg/'bin')
    shutil.copytree(here.parent/'themes', home/'.local/share/themes')
    (cfg/'autostart').write_text('')
    (cfg/'settings.ini').write_text('[bar]\nshow_bluetooth=true\nshow_battery=true\n')
    def cc(name, libs, *src):
        flags = subprocess.check_output(['pkg-config', '--cflags', '--libs', libs], text=True).split()
        subprocess.run(['cc', '-O1', '-w', f'-I{protocols}', here/f'{name}.c', *src, '-o', home/name, *flags], check=True)
    cc('pointer', 'wayland-client', protocols/'wlr-virtual-pointer.c', protocols/'xdg-shell.c')
    cc('tray', 'libsystemd')
    env = dict(HOME=tmp, XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=str(cfg.parent), PATH=os.environ['PATH'], LC_ALL='C.UTF-8',
               DBUS_SESSION_BUS_ADDRESS=os.environ['DBUS_SESSION_BUS_ADDRESS'], DBUS_SYSTEM_BUS_ADDRESS='disabled:',
               WLR_BACKENDS='headless', WLR_RENDERER='pixman')
    procs = []
    def start(*cmd, **kw):
        procs.append(subprocess.Popen(cmd, env=env, **{'stderr': subprocess.DEVNULL, 'stdout': subprocess.DEVNULL, **kw}))
        return procs[-1]
    def shot():
        d = subprocess.run(['grim', '-t', 'ppm', '-'], env=env, check=True, capture_output=True).stdout
        return d[len(d)-1920*1080*3:]
    def pixel(d, x, y):
        return d[(y*1920+x)*3:(y*1920+x)*3+3].hex()
    def icons():
        """{name: (x, y) of its middle} and the picture"""
        d, found = shot(), {}
        for n, c in COLORS.items():
            at = [(x, y) for y in range(900, 1080, 3) for x in range(1300, 1920, 3) if pixel(d, x, y) == c]
            if at:
                found[n] = (sum(p[0] for p in at)//len(at), sum(p[1] for p in at)//len(at))
        return found, d
    def where():
        """the names on the bar, and those in the open box, from left to right and from top to bottom"""
        f = icons()[0]
        on = lambda bar: ''.join(sorted((n for n in f if (f[n][1] > 1040) == bar), key=lambda n: (f[n][1], f[n][0])))
        return on(True), on(False)
    def mouse(x, y, what):
        pointer.stdin.write(f'{x} {y} {what}\n'); pointer.stdin.flush()
        assert pointer.stdout.readline().strip() == 'ok'
        time.sleep(.04)
    def click(x, y, button='click'):
        mouse(x, y, button)
        time.sleep(.35)
    def drag(name, to, look=None):
        x, y = icons()[0][name]
        mouse(x, y, 'move'); mouse(x, y, 'down')
        for i in range(1, 9):
            mouse(x+(to[0]-x)*i//8, y+(to[1]-y)*i//8, 'move')
        time.sleep(.3)
        if look:
            look()
        mouse(*to, 'up')
        time.sleep(.35)
    def check(what, bar, box):
        got = where()
        if got != (bar, box):
            problems.append(f'{what}: bar and box are {got}, not {(bar, box)}')
    def send(cmd):
        subprocess.run([cfg/'bin/labwc-msg', *cmd.split()], env=env, check=True)
        time.sleep(.35)
    def key(k):
        subprocess.run(['wtype', '-k', k], env=env, check=True)
        time.sleep(.35)
    start('labwc', '-C', str(cfg))
    try:
        wait((home/'wayland-0').exists, 'labwc')
        env['WAYLAND_DISPLAY'] = 'wayland-0'
        subprocess.run(['wlr-randr', '--output', 'HEADLESS-1', '--custom-mode', '1920x1080'], env=env, check=True)
        shell = start(str(cfg/'bin/labwc-shell'))
        wait((home/'labwc-shell.fifo').is_fifo, 'the shell')
        pointer = start(home/'pointer', 'mouse', stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        assert pointer.stdout.readline().strip() == 'ready'
        start('wtype', '-s', '200000')   # a keyboard that is always there
        apps = {}
        def app(n):
            apps[n] = start(home/'tray', n, COLORS[n], stdout=open(home/f'{n}.log', 'a'))
            wait(lambda: n in icons()[0], f'the icon {n}')
        for n in 'abc':
            app(n)
        time.sleep(.3)
        check('at first', 'abc', '')
        at = icons()[0]
        drag('a', (at['b'][0]+9, at['b'][1]))
        check('a dragged past b', 'bac', '')
        # out of the bar: the box opens by itself, also when it was empty, and stays open
        def ghost():
            if 'a' not in where()[0]:
                problems.append('the icon left its place while it was dragged')
        drag('a', (1500, 700), ghost)
        check('a dropped on the desktop', 'bc', 'a')
        drag('b', icons()[0]['a'])
        check('b dropped on a in the box', 'c', 'ab' if where()[1] == 'ab' else 'ba')
        two = where()[1]
        at, d = icons()
        middle = (at['a'][0]+at['b'][0])//2
        if abs(middle-(at['c'][0]-28)) > 14:
            problems.append(f'the box is not centered on its arrow: {middle}, {at}')
        first, last = two
        drag(first, (at[last][0]+14, at[last][1]))
        check('the first one of the box to the end', 'c', last+first)
        drag(first, (1000, 500))
        check('from the box to the desktop: nothing', 'c', last+first)
        # a click with the box open: the menu goes over it, Esc closes one and then the other
        x, y = icons()[0]['a']
        closed = d
        click(x, y, 'right')
        before = where()
        menu = shot()
        key('Escape')
        check('Esc with the menu of an icon', 'c', last+first)
        if shot() == menu:
            problems.append('the right button did not open a menu')
        key('Escape')
        check('Esc with only the box', 'c', '')
        send('pane tray')
        check('opened again', 'c', last+first)
        click(*icons()[0]['a'])
        if 'Activate' not in (home/'a.log').read_text():
            problems.append('the click did not reach the app')
        check('after a click on an icon', 'c', last+first)
        mouse(1000, 500, 'move'); click(1000, 500)
        check('a click on the desktop', 'c', '')
        # to the bar, where it is dropped
        send('pane tray')
        at = icons()[0]
        drag('b', (at['c'][0]-9, at['c'][1]))
        check('b to the left of c', 'bc', 'a')
        at = icons()[0]
        drag('a', (at['b'][0]+9, at['b'][1]))
        check('the last one out: the box closes', 'bac', '')
        send('pane tray')
        check('nothing to show', 'bac', '')
        # the order outlives the app and the shell
        stop(apps['a']); time.sleep(.3)
        check('a closed', 'bc', '')
        app('a'); time.sleep(.3)
        check('a opened again', 'bac', '')
        drag('c', (1500, 700))
        send('close')
        stop(apps['c']); app_c = home/'tray'
        apps['c'] = start(app_c, 'c', COLORS['c']); time.sleep(.5)
        check('c remembers the box', 'ba', '')
        send('pane tray')
        check('c in the box', 'ba', 'c')
        stop(apps['c']); time.sleep(.5)
        check('the box goes with its last icon', 'ba', '')
        assert shell.poll() is None, 'the shell died'
        assert not problems, '\n'.join(problems)
        print('Tray passed')
    finally:
        stop(*procs)
