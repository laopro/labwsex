"""Take a picture of every Settings page, panel and taskbar style with two builds and report the ones that look different.
No stored pictures: fonts and GTK change between computers. usage: looks.py OLD_BINARIES NEW_BINARIES OUT"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zlib

old, new, out = (Path(p).resolve() for p in sys.argv[1:4])
root = Path(__file__).resolve().parent.parent
pages = re.findall(r'^  \{"[^"]+", "([^"]+)"', (root/'src/settings/window.c').read_text().split('PAGES[] = {')[1].split('};')[0], re.M)
panels = ['menu', 'clip', 'shutdown', 'power', 'pane vol', 'pane net', 'pane bat', 'pane notif', 'pane lang', 'pane proj']
assert len(pages) > 15
W, H, BAR = 1100, 1400, 40
bars = {'bar': '', 'bar labels': 'labels=true', 'bar single': 'combine=false', 'bar single labels': 'combine=false\nlabels=true',
        'bar compact': 'small=true\nshow_power=true\nshow_network=false\nbattery_percent=true', 'bar logo': 'start_icon=firefox',
        'bar short': 'show_date=false\nshow_desktop_button=false\ntray_all=true'}


def shoot(bins):
    """{name: rgb pixels}; without the taskbar, whose clock changes, except in the pictures of the bar itself"""
    shots = {}
    with tempfile.TemporaryDirectory() as tmp:
        home = Path(tmp)
        cfg = home/'.config/labwc'
        (cfg/'bin').mkdir(parents=True)
        for f in filter(Path.is_file, (root/'config/labwc').iterdir()):
            (cfg/f.name).write_text(f.read_text().replace('@CFG@', str(cfg)).replace('@HOME@', tmp))
            shutil.copymode(f, cfg/f.name)
        shutil.copytree(root/'config/labwc/icons', cfg/'icons')
        shutil.copytree(root/'fonts', home/'.local/share/fonts/labwsex')
        for name in ('labwc-shell', 'labwc-settings', 'labwc-msg'):
            shutil.copy2(bins/name, cfg/'bin')
        (cfg/'autostart').write_text('')
        (cfg/'taskbar-pins').write_text('firefox.desktop\nbtop.desktop\n')
        (cfg/'settings-size').write_text(f'{W-40} {H-100}')
        (cfg/'rc.xml').write_text((cfg/'rc.xml').read_text().replace('</labwc_config>',
            '<windowRules><windowRule identifier="*"><action name="Maximize"/></windowRule></windowRules></labwc_config>'))
        gtk = home/'.config/gtk-3.0'
        gtk.mkdir()
        (gtk/'settings.ini').write_text('[Settings]\ngtk-cursor-blink=0\ngtk-enable-animations=0\n')
        env = dict(HOME=tmp, XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=str(home/'.config'), PATH=os.environ['PATH'], LC_ALL='C.UTF-8',
                   DBUS_SYSTEM_BUS_ADDRESS=f'unix:path={tmp}/disabled', GSETTINGS_BACKEND='memory', GIO_USE_VFS='local', NO_AT_BRIDGE='1',
                   XDG_CURRENT_DESKTOP='labwc:wlroots', WLR_BACKENDS='headless', WLR_RENDERER='pixman')
        def start(*cmd):
            return subprocess.Popen(cmd, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        def grim(bar=False):
            raw = subprocess.run(['grim', '-t', 'ppm', '-'], env=env, check=True, capture_output=True).stdout
            return raw[-W*(H-BAR)*3:] if bar else raw[-W*H*3:][:W*(H-BAR)*3]
        def settled(before=None, bar=False):
            """the picture once it stops changing (and differs from before)"""
            last = None
            for _ in range(25):
                time.sleep(.12)
                now = grim(bar)
                if now == last and now != before:
                    break
                last = now
            return now
        bus = subprocess.Popen(['dbus-daemon', '--session', '--nofork', '--print-address'], env=env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        env['DBUS_SESSION_BUS_ADDRESS'] = bus.stdout.readline().strip()
        labwc = start('labwc', '-C', str(cfg))
        shell = None
        try:
            while not (home/'wayland-0').exists():
                assert labwc.poll() is None
                time.sleep(.05)
            env['WAYLAND_DISPLAY'] = 'wayland-0'
            subprocess.run(['wlr-randr', '--output', 'HEADLESS-1', '--custom-mode', f'{W}x{H}'], env=env, check=True)
            shell = start(str(cfg/'bin/labwc-shell'))
            empty = settled()
            for name in panels:
                subprocess.run([cfg/'bin/labwc-msg', name], env=env, check=True)
                shots[name] = settled(empty)
                subprocess.run([cfg/'bin/labwc-msg', 'close'], env=env, check=True)
                time.sleep(.1)
            for name in pages:
                win = start(str(cfg/'bin/labwc-settings'), name)
                shots[name] = settled(empty)
                win.terminate()
                win.wait()
                time.sleep(.1)
            for n in range(3):
                start('foot', '-c', '/dev/null', '-a', 'ab'[n//2], '-T', f'window {n}', 'sleep', '60')
                time.sleep(.3)
            time.sleep(max(0, time.time() % 60 - 50) and 61-time.time() % 60) # both builds within the same minute of the clock
            for name, ini in bars.items():
                (cfg/'settings.ini').write_text('[bar]\n'+ini+'\n')
                time.sleep(.3)
                shots[name] = settled(bar=True)
        finally:
            for p in (shell, labwc, bus):
                if p and p.poll() is None:
                    p.terminate()
                    p.wait(timeout=5)
    return shots


def save(path, a, b):
    row = W*3
    data = b''.join(b'\0'+a[i:i+row]+b[i:i+row] for i in range(0, len(a), row))
    chunk = lambda kind, body: struct.pack('>I', len(body))+kind+body+struct.pack('>I', zlib.crc32(kind+body))
    path.write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR', struct.pack('>IIBBBBB', 2*W, H-BAR, 8, 2, 0, 0, 0))+chunk(b'IDAT', zlib.compress(data, 6))+chunk(b'IEND', b''))


shutil.rmtree(out, ignore_errors=True)
out.mkdir(parents=True)
with ThreadPoolExecutor(2) as pool:
    before, after = pool.map(shoot, (old, new))
changed = [name for name in after if before[name] != after[name]]
for name in changed:
    save(out/f'{name}.png', before[name], after[name])
assert len(set(after.values())) == len(after), 'two pictures are the same: something did not open'
print(f'{len(after)} pictures, {len(changed)} different' + (f' (before | after in {out}): '+', '.join(changed) if changed else ''))
