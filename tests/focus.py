"""With a panel or menu open the rest of the desktop keeps working: the wheel, Alt+Tab, Alt+F4,
Esc and a click outside do what they say, and the keyboard ends in the window that is seen.
Taskbar buttons can be dragged, and areas captured. usage: focus.py BINARIES SRC
The cases are shared out between several desktops at once (focus.py BINARIES SRC N is one of them)."""
from pathlib import Path
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time

from common import stop, wait

PARTS = 4
if len(sys.argv) < 4:
    parts = [subprocess.Popen(['dbus-run-session', '--', sys.executable, __file__, *sys.argv[1:3], str(n)]) for n in range(PARTS)]
    sys.exit(max([p.wait() for p in parts]))
signal.signal(signal.SIGTERM, lambda *a: sys.exit(1)) # close everything also when stopped halfway

bins, protocols = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()/'proto'
here = Path(__file__).resolve().parent
problems = []
with tempfile.TemporaryDirectory() as tmp:
    home = Path(tmp)
    cfg = home/'.config/labwc'
    (cfg/'bin').mkdir(parents=True)
    for f in filter(Path.is_file, (here.parent/'config/labwc').iterdir()):
        (cfg/f.name).write_text(f.read_text().replace('@CFG@', str(cfg)).replace('@HOME@', tmp))
        shutil.copymode(f, cfg/f.name)
    shutil.copytree(here.parent/'config/labwc/apply.d', cfg/'apply.d')
    for name in ('labwc-shell', 'labwc-msg', 'labwc-settings'):
        shutil.copy2(bins/name, cfg/'bin')
    (cfg/'autostart').write_text('')
    shutil.copytree(here.parent/'themes', home/'.local/share/themes')
    (cfg/'settings.ini').write_text('[bar]\nshow_volume=false\n')
    flags = subprocess.check_output(['pkg-config','--cflags','--libs','wayland-client'],text=True).split()
    subprocess.run(['cc','-O1','-w',f'-I{protocols}',here/'pointer.c',protocols/'wlr-virtual-pointer.c',protocols/'xdg-shell.c','-o',home/'pointer',*flags],check=True)
    flags = subprocess.check_output(['pkg-config', '--cflags', '--libs', 'libsystemd'], text=True).split()
    subprocess.run(['cc', '-O1', here/'network.c', '-o', home/'network', *flags], check=True)
    env = dict(HOME=tmp, XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=str(cfg.parent), PATH=tmp+':'+os.environ['PATH'], LC_ALL='C.UTF-8',
               DBUS_SESSION_BUS_ADDRESS=os.environ['DBUS_SESSION_BUS_ADDRESS'],
               WLR_BACKENDS='headless', WLR_RENDERER='pixman')
    # one secured network, and what it is asked to do
    (home/'nmcli').write_text(f"""#!/bin/sh
case "$*" in
  *'connection show') ;;
  *connect*) read key; echo "$* / $key" >> {home}/connect ;;
  *) echo ':80:WPA2:Home' ;;
esac
""")
    (home/'nmcli').chmod(0o755)
    procs = []
    def start(*cmd, **kw):
        procs.append(subprocess.Popen(cmd, env=env, **{'stderr': subprocess.DEVNULL, **kw}))
        return procs[-1]
    class Window:
        """a terminal that writes down everything it receives: keys, wheel and focus"""
        def __init__(self, name):
            self.log = home/f'{name}.log'
            self.name = name
            self.proc = start('foot', '-c', '/dev/null', '-m', '-a', name, 'sh', '-c',
                              f"stty raw -echo; printf '\\033[?1000h\\033[?1006h\\033[?1004h'; exec cat >> {self.log}")
            wait(lambda: keys('z') or self.log.exists() and b'z' in self.text(), name)
        def text(self):
            return self.log.read_bytes()
    def keys(*args):
        subprocess.run(['wtype', *args], env=env, check=True)
        time.sleep(.25)
    def mouse(x, y, what):
        pointer.stdin.write(f'{x} {y} {what}\n'); pointer.stdin.flush()
        assert pointer.stdout.readline().strip() == 'ok'
        time.sleep(.25)
    def send(cmd):
        subprocess.run([cfg/'bin/labwc-msg', cmd], env=env, check=True)
        time.sleep(.45)
    def screen(area):
        return subprocess.run(['grim', '-g', area, '-t', 'ppm', '-'], env=env, check=True, capture_output=True).stdout
    labwc = start('labwc', '-d', '-C', cfg, stderr=open(home/'labwc.log', 'w'))
    try:
        bus = start('dbus-daemon', '--session', '--nofork', '--print-address=1', stdout=subprocess.PIPE, text=True)
        env['DBUS_SYSTEM_BUS_ADDRESS'] = bus.stdout.readline().strip()
        network = start(home/'network', stdout=subprocess.PIPE, text=True)
        assert network.stdout.readline().strip() == 'ready'
        wait((home/'wayland-0').exists)
        env['WAYLAND_DISPLAY'] = 'wayland-0'
        subprocess.run(['wlr-randr','--output','HEADLESS-1','--custom-mode','1920x1080'],env=env,check=True)
        start(cfg/'bin/labwc-shell')
        wait((home/'labwc-shell.fifo').is_fifo)
        pointer = start(home/'pointer', 'mouse', stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        assert pointer.stdout.readline().strip() == 'ready'
        windows = [Window('one'), Window('two')]
        front = 1
        def typed():
            """the window that receives the keyboard"""
            before = [w.text() for w in windows]
            keys('z')
            got = [w.name for w, b in zip(windows, before) if b'z' in w.text()[len(b):]]
            return got[0] if len(got) == 1 else got
        def check(ok, what):
            if not ok:
                problems.append(what)
        def reset():
            """everything closed and window two in front with the keyboard, whatever happened before"""
            send('close')
            if typed() != 'two':
                keys('-M', 'alt', '-k', 'Tab', '-m', 'alt')
            assert typed() == 'two', 'the test could not start over'
        clean = [None]
        def opened(how):
            clean[-1] = screen('0,0 1920x1030')
            how()
            check(screen('0,0 1920x1030') != clean[-1], f'{name}: did not open')
        def closed(what):
            check(screen('0,0 1920x1030') == clean[-1], f'{name}: still open after {what}')
        cases = [(p, lambda p=p: send(p)) for p in ('pane vol','pane net','pane bat','pane notif','pane cal','pane lang','pane proj','pane tray','menu','clip')]
        cases.append(('right click menu', lambda: mouse(700, 1070, 'right')))
        assert typed() == 'two'
        for name, how in cases[int(sys.argv[3])::PARTS]:
            opened(how)
            before = windows[1].text()
            mouse(500, 300, 'scroll')
            check(b'\x1b[<65' in windows[1].text()[len(before):] or name == 'right click menu', f'{name}: the wheel does not reach the window behind')
            reset()
            opened(how)
            keys('-M', 'alt', '-k', 'Tab', '-m', 'alt')
            check(typed() == 'one', f'{name}: after Alt+Tab the keyboard is in {typed()}')
            reset()
            opened(how)
            keys('-M', 'logo', '-k', 'Tab', '-m', 'logo')
            check(typed() == 'one', f'{name}: after Win+Tab the keyboard is in {typed()}')
            reset()
            opened(how)
            send('task 1')
            check(typed() == 'one', f'{name}: after Win+1 the keyboard is in {typed()}')
            reset()
            opened(how)
            keys('-M', 'alt', '-k', 'F4', '-m', 'alt')
            check(all(w.proc.poll() is None for w in windows), f'{name}: Alt+F4 closed a window')
            if any(w.proc.poll() is not None for w in windows):
                break
            closed('Alt+F4')
            check(typed() == 'two', f'{name}: after Alt+F4 the keyboard is in {typed()}')
            reset()
            opened(how)
            keys('-k', 'Escape')
            closed('Esc')
            check(typed() == 'two', f'{name}: after Esc the keyboard is in {typed()}')
            reset()
            opened(how)
            mouse(500, 300, 'click')
            closed('a click outside')
            check(typed() == 'two', f'{name}: after a click outside the keyboard is in {typed()}')
            reset()
        send('showdesk')
        for name, how in cases[int(sys.argv[3])::PARTS]: # with no window in the way: the empty desktop
            opened(how)
            mouse(900, 500, 'click')
            closed('a click on the desktop')
            send('close')
        send('showdesk')
        if sys.argv[3] == '0':
            before = screen('0,0 1920x1030')
            keys('-P', 'Super_L', '-p', 'Super_L')
            check(screen('0,0 1920x1030') != before, 'the Super key alone does not open Start')
            send('close')
            # Settings: windows change with Alt+Tab, Super+Tab or both
            for mode, works in (('alt', ('alt',)), ('super', ('logo',)), ('both', ('alt', 'logo'))):
                (cfg/'settings.ini').write_text(f'[bar]\nshow_volume=false\n[windows]\nalt_drag=true\n[alttab]\nkeys={mode}\n')
                subprocess.run([cfg/'apply', '--stage'], env=env, check=True)
                labwc.send_signal(signal.SIGHUP)
                time.sleep(.6)
                for mod in ('alt', 'logo'):
                    for shift in ((), ('-M', 'shift')):
                        up = ('-m', 'shift') if shift else ()
                        front, seen = typed(), windows[0].text()+windows[1].text()
                        keys('-M', mod, *shift, '-k', 'Tab', *up, '-m', mod)
                        got = windows[0].text()+windows[1].text()
                        what = f"{mode}: {mod}{'+shift' if shift else ''}+Tab"
                        check((typed() != front) == (mod in works), f"{what} {'did not change' if mod in works else 'changed'} the window")
                        if mod == 'alt' and mod not in works:
                            check(len(got) > len(seen), f'{what} did not reach the window')
                drags = {'super': 'logo'}.get(mode, 'alt') # the same key drags windows and closes them
                for mod, sym in (('alt', 'Alt_L'), ('logo', 'Super_L')):
                    done = lambda what: (home/'labwc.log').read_text().count(f': {what}\n')
                    was = done('Move'), done('Resize') # what labwc did, not the picture: a window may take its time to redraw
                    held = start('wtype', '-M', mod, '-P', sym, '-s', '2500', '-p', sym, '-m', mod)
                    time.sleep(.2)
                    for step in ((500, 300, 'down'), (560, 360, 'move'), (560, 360, 'up'),
                                 (560, 360, 'rightdown'), (600, 380, 'move'), (600, 380, 'rightup')):
                        mouse(*step)
                    held.wait()
                    time.sleep(.4)
                    check((done('Move') > was[0]) == (mod == drags), f'{mode}: dragging with {mod}')
                    check((done('Resize') > was[1]) == (mod == drags), f'{mode}: resizing with {mod}')
                    after = screen('0,0 1920x1030')
                    send('close')
                    check(screen('0,0 1920x1030') == after, f'{mode}: Start opened after dragging with {mod}')
                    send('pane notif') # not the calendar: its clock moves
                    seen = screen('0,0 1920x1030')
                    keys('-M', mod, '-k', 'F4', '-m', mod)
                    check((screen('0,0 1920x1030') != seen) == (mod == drags), f'{mode}: {mod}+F4 with a panel open')
                    send('close')
        if sys.argv[3] == '1':
            send('pane net')
            keys('-k', 'Down', '-k', 'Down', '-k', 'Return', '-k', 'Down', '-k', 'Return')
            keys('secret-1', '-k', 'Return')
            wait((home/'connect').exists, 'the Wi-Fi password')
            assert (home/'connect').read_text() == '--ask device wifi connect Home / secret-1\n', (home/'connect').read_text()
        if sys.argv[3] == '2':
            before = screen('0,800 1920x230')[-1920*230*3:] # only next to the bar: the windows change above
            send('pane tray')
            after = screen('0,800 1920x230')[-1920*230*3:]
            first = next(i for i in range(len(after)) if before[i] != after[i])//3
            x, y = first % 1920, 800 + first//1920 # corner of the box: its place depends on the other icons
            mouse(x+24, y+24, 'down')
            mouse(x+32, y+40, 'move')
            mouse(x+60, 1060, 'up')
            wait(lambda: 'show_volume=true' in (cfg/'settings.ini').read_text().replace(' ', ''), 'the icon dragged out of the ^ box')
        if sys.argv[3] == '3': # buttons dragged along the bar
            def drag(x, to):
                mouse(x, 1060, 'down')
                for n in range(1, 5):
                    mouse(x+(to-x)*n//4, 1060, 'move')
                mouse(to, 1060, 'up')
            reset()
            send('task 1') # the other one in front: Win+1 on the window in front minimizes it
            def months(how): # three times on the "next month" arrow of the calendar
                send('pane cal')
                for _ in range(3):
                    mouse(1884, 661, how)
                seen = screen('1560,640 360x310')
                send('close')
                return seen
            assert months('scroll') == months('click'), 'each click of the wheel must be one month'
            drag(150, 340)
            send('task 1')
            assert typed() == 'two', 'the first window button did not move to the right'
            drag(340, 150)
            send('task 1')
            assert typed() == 'one', 'the second window button did not move to the left'
            apps, pins = home/'.local/share/applications', cfg/'taskbar-pins'
            apps.mkdir(parents=True)
            for a in 'abc':
                (apps/f'{a}.desktop').write_text(f'[Desktop Entry]\nType=Application\nName={a}\nExec=touch {home}/{a}\n')
            pins.write_text('a.desktop\nb.desktop\nc.desktop\n')
            send('reload-shell')
            time.sleep(1)
            drag(80, 180)
            assert pins.read_text().split() == ['b.desktop', 'c.desktop', 'a.desktop'], pins.read_text()
            mouse(80, 1060, 'click')
            wait((home/'b').exists, 'the pinned app under the pointer')
            assert not (home/'a').exists() and not (home/'c').exists(), 'dragging must not open the app'
        if sys.argv[3] == '1': # an area of the screen: held and dragged, or one click in each corner
            shots = home/'shots'
            (cfg/'screenshots-dir').write_text(str(shots))
            def snip(*steps):
                before = set(shots.glob('*.png'))
                send('snip')
                time.sleep(.5)
                for step in steps:
                    mouse(*step)
                wait(lambda: set(shots.glob('*.png')) - before, 'the screenshot')
                time.sleep(.1)
                size = (set(shots.glob('*.png')) - before).pop().read_bytes()[16:24]
                return int.from_bytes(size[:4], 'big'), int.from_bytes(size[4:], 'big')
            assert snip((300, 300, 'down'), (400, 350, 'move'), (500, 420, 'up')) == (200, 120), 'dragged area'
            assert snip((300, 300, 'click'), (400, 350, 'move'), (500, 420, 'click')) == (200, 120), 'area with two clicks'
            # a window that draws its own frame (GTK): without the see-through margin of its shadow
            shadow = start(home/'pointer', 'shadow', stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
            assert shadow.stdout.readline().strip() == 'ready'
            time.sleep(.5)
            assert snip((937, 20, 'click'), (960, 500, 'move'), (960, 500, 'rest'), (960, 500, 'click')) == (800, 500), 'window with a shadow'
            # another in front that never stops changing (and loses the keyboard): each one whole, with its frame, every time
            busy = start('foot', '-c', '/dev/null', '-a', 'busy', '-w', '600x400', 'sh', '-c', 'while :; do seq $((n+=1)) $((n+20)); sleep .1; done')
            time.sleep(1)
            sizes = {name: [snip((937, 20, 'click'), (x, y, 'move'), (x, y, 'click')) for _ in range(4)]
                     for name, x, y in (('busy', 960, 530), ('shadow', 580, 300), ('behind', 60, 900))}
            assert sizes == {'busy': [(602, 432)]*4, 'shadow': [(800, 500)]*4, 'behind': [(1920, 1040)]*4}, sizes
            stop(busy)
            mouse(530, 1060, 'move') # its button in the bar: the thumbnail, with its colors in the right order
            def thumbnail():
                px = screen('430,890 200x140')[-200*140*3:]
                return sum(abs(px[i]-0x40) < 8 and abs(px[i+1]-0x60) < 8 and 0x78 < px[i+2] < 0xc8 for i in range(0, len(px), 3)) > 14000 # without the margin of the shadow
            wait(thumbnail, 'the thumbnail of the window')
            stop(shadow)
            def rotate(how):
                subprocess.run(['wlr-randr', '--output', 'HEADLESS-1', '--transform', how], env=env, check=True)
                time.sleep(.5)
            def whole(): # Enter: the whole screen
                before = set(shots.glob('*.png'))
                send('snip')
                time.sleep(.5)
                wait(lambda: keys('-k', 'Return') or set(shots.glob('*.png')) - before, 'the screenshot of the screen')
                time.sleep(.1)
                return (set(shots.glob('*.png')) - before).pop()
            rotate('90')
            size = whole().read_bytes()[16:24]
            assert size == (1080).to_bytes(4, 'big') + (1920).to_bytes(4, 'big'), 'a rotated screen'
            rotate('normal')
        if sys.argv[3] == '0':
            keys('-M', 'alt', '-k', 'F4', '-m', 'alt')
            check(windows[1].proc.wait(timeout=3) is not None and windows[0].proc.poll() is None, 'Alt+F4 with nothing open must close the window in front')
        assert not problems, '\n'+'\n'.join(problems)
    except BaseException:
        time.sleep(.3)
        log = (home/'labwc.log').read_text(errors='replace').splitlines()
        print(f'labwc: {"still running" if labwc.poll() is None else f"ended with {labwc.returncode}"}', *log[-20:], sep='\n', flush=True)
        raise
    finally:
        stop(*reversed(procs))
