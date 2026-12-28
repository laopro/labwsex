"""Win+arrows, Win+M and Win+Home do in every position what a real Windows 10 (22H2, one screen) did, key by key.
The rows are shared out between several desktops at once. usage: snap.py BINARIES"""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import time

from common import stop, wait

# where the window ends: N normal, MAX, halves and quarters, V full height, MIN minimized
TABLE = """
N     Left=L   Right=R  Up=MAX   Down=MIN  S-Up=V    S-Down=MIN
MAX   Left=L   Right=R  Up=MAX   Down=N    S-Up=MAX  S-Down=N
L     Left=R   Right=N  Up=UL    Down=DL   S-Up=L    S-Down=DL
R     Left=N   Right=L  Up=UR    Down=DR   S-Up=R    S-Down=DR
UL    Left=UR  Right=UR Up=MAX   Down=L    S-Up=UL
DL    Left=DR  Right=DR Up=L     Down=MIN  S-Up=DL
UR    Left=UL  Right=UL Up=MAX   Down=R    S-Up=UR
DR    Left=DL  Right=DL Up=R     Down=MIN  S-Up=DR
V     Left=L   Right=R  Up=MAX   Down=MIN  S-Up=V    S-Down=MIN
"""
PATHS = dict(N='', MAX='Up', L='Left', R='Right', UL='Left Up', DL='Left Down', UR='Right Up', DR='Right Down', V='S-Up')

rows = TABLE.split('\n')[1:-1]
PARTS = 3
if len(sys.argv) < 3:
    parts = [subprocess.Popen([sys.executable, __file__, sys.argv[1], str(n)]) for n in range(PARTS)]
    sys.exit(max([p.wait() for p in parts]))
part = int(sys.argv[2])
bins = Path(sys.argv[1]).resolve()
source = Path(__file__).resolve().parent.parent
with tempfile.TemporaryDirectory() as tmp:
    home = Path(tmp)
    cfg = home/'.config/labwc'
    (cfg/'bin').mkdir(parents=True)
    (cfg/'rc.xml').write_text((source/'config/labwc/rc.xml').read_text().replace('@CFG@', str(cfg)).replace('@HOME@', tmp))
    for name in ('labwc-shell', 'labwc-msg'):
        shutil.copy2(bins/name, cfg/'bin')
    shutil.copytree(source/'themes', home/'.local/share/themes')
    (cfg/'autostart').write_text('')
    (cfg/'settings.ini').write_text('')
    env = dict(HOME=tmp, XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=str(cfg.parent), PATH=os.environ['PATH'], LC_ALL='C.UTF-8',
               DBUS_SESSION_BUS_ADDRESS='disabled:', WLR_BACKENDS='headless', WLR_RENDERER='pixman')
    procs = []
    def start(*cmd):
        procs.append(subprocess.Popen(cmd, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
        return procs[-1]
    def rect(color):
        """the box of that color on the screen; None: not to be seen"""
        d = subprocess.run(['grim', '-t', 'ppm', '-'], env=env, check=True, capture_output=True).stdout
        d = d[len(d)-1920*1080*3:]
        xs = [x for x in range(0, 1920, 4) if any(d[(y*1920+x)*3:(y*1920+x)*3+3] == color for y in range(60, 1040, 40))]
        ys = [y for y in range(0, 1040, 4) if any(d[(y*1920+x)*3:(y*1920+x)*3+3] == color for x in range(20, 1920, 40))]
        return (xs[0], ys[0], xs[-1], ys[-1]) if xs and ys else None
    def state():
        r = rect(RED)
        if not r:
            return 'MIN'
        if r == normal:
            return 'N'
        left, top, right, bottom = r[0] < 20, r[1] < 50, r[2] > 1880, r[3] > 990
        if top and bottom and (r[0], r[2]) == (normal[0], normal[2]):
            return 'V'
        side = '' if left and right else 'L' if left and 900 < r[2] < 965 else 'R' if right and 955 < r[0] < 1000 else '?'
        half = '' if top and bottom else 'U' if top else 'D' if bottom else '?'
        return half + side or 'MAX' if '?' not in half + side else str(r)
    def key(k):
        """and waits until the window stays still"""
        mods = ['logo'] + (['shift'] if k.startswith('S-') else [])
        subprocess.run(['wtype', *[a for m in mods for a in ('-M', m)], '-k', k.split('-')[-1], *[a for m in mods for a in ('-m', m)]], env=env, check=True)
        time.sleep(.2)
    RED, BLUE = b'\xff\0\0', b'\0\0\xff'
    def window(color):
        p = start('foot', '-c', '/dev/null', '-o', f'colors-dark.background={color.hex()}', '-W', '80x20', 'sleep', '600')
        wait(lambda: rect(color), 'the window')
        time.sleep(.3)
        return p
    labwc = start('labwc', '-C', str(cfg))
    try:
        wait((home/'wayland-0').exists, 'labwc')
        env['WAYLAND_DISPLAY'] = 'wayland-0'
        subprocess.run(['wlr-randr', '--output', 'HEADLESS-1', '--custom-mode', '1920x1080'], env=env, check=True)
        shell = start(str(cfg/'bin/labwc-shell'))
        wait((home/'labwc-shell.fifo').is_fifo, 'the shell')
        problems = []
        for line in rows[part::PARTS]:
            at, *cases = line.split()
            for case in cases:
                k, want = case.split('=')
                w = window(RED)
                normal = rect(RED)
                for step in PATHS[at].split():
                    key(step)
                got = state()
                if got == at:
                    key(k)
                    got = state()
                    if got != want:
                        problems.append(f'{at}: Win+{k} gave {got}, not {want}')
                else:
                    problems.append(f'could not reach {at}: {got}')
                stop(w)
        both = lambda: (rect(RED) is not None, rect(BLUE) is not None)
        if not part:
            window(RED)
            window(BLUE)
            key('Right')   # so that both can be seen
        for k, want in () if part else (('Home', 1), ('Home', 2), ('m', 0), ('m', 0), ('S-m', 2), ('d', 0), ('d', 2)):
            key(k)
            time.sleep(.2)
            if sum(both()) != want:
                problems.append(f'Win+{k}: {both()} to be seen, not {want}')
        if not part:
            # minimized with another window open: Win+Up brings that one back, with Win released in between or held
            def held(*keys):
                subprocess.run(['wtype', '-M', 'logo', *[a for k in keys for a in ('-k', k, '-s', '300')], '-m', 'logo'], env=env, check=True)
                time.sleep(.3)
            key('Down')   # the blue one: from the half to the quarter
            for how, up in (('released', lambda: (key('Down'), time.sleep(.7), key('Up'))), ('held', lambda: held('Down', 'Up'))):
                before = rect(BLUE)
                up()
                time.sleep(.2)
                if rect(BLUE) != before or not rect(RED):
                    problems.append(f'Win+Down, Win+Up ({how}): {before} came back as {rect(BLUE)}')
            key('Down')
            if rect(BLUE):
                problems.append('Win+Down did not minimize the quarter')
        assert not problems, '\n'.join(problems)
        assert shell.poll() is None
        print('Win+arrows passed')
    finally:
        stop(*procs)
