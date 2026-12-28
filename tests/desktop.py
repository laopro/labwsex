"""The menu of a desktop icon: right click real files with a virtual mouse and check what each option does. DESK_SHOTS=folder keeps pictures of every menu."""
import os
from pathlib import Path
from urllib.parse import quote
import shutil
import subprocess
import sys
import tarfile
import tempfile
import time
import zipfile

from common import stop, wait

bins, build = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
archive = Path('config/labwc/archive').resolve()
shots = os.environ.get('DESK_SHOTS')
quiet = dict(stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def archives(d):
    """Extracting and compressing never replace anything, and leave nothing behind."""
    def run(*args):
        out = subprocess.run([archive, *args], capture_output=True, text=True, check=False).stdout
        assert not list(d.glob('.labwsex-*')), 'a temporary folder was left'
        return out
    with zipfile.ZipFile(d/"it's a $(zip).zip", 'w') as z:
        z.writestr('notes.txt', 'new')
        z.writestr('inside/a.txt', 'a')
        z.writestr('../escaped.txt', 'bad')
    (d/'notes.txt').write_text('mine')
    run('here', d/"it's a $(zip).zip")
    assert (d/'notes.txt').read_text() == 'mine' and (d/'notes (2).txt').read_text() == 'new' and (d/'inside/a.txt').exists()
    assert not (d.parent/'escaped.txt').exists()
    run('folder', d/"it's a $(zip).zip")
    run('folder', d/"it's a $(zip).zip")
    assert (d/"it's a $(zip)/notes.txt").exists() and (d/"it's a $(zip) (2)/notes.txt").exists()
    with tarfile.open(d/'-b.tar.gz', 'w:gz') as t:
        t.add(d/'inside', 'inside')
    run('folder', d/'-b.tar.gz')
    assert (d/'-b/inside/a.txt').exists()
    (d/'broken.zip').write_text('nothing')
    assert run('here', d/'broken.zip').startswith('broken.zip: ')
    if not run('zip', d/'inside', d/'-b.tar.gz').strip():
        assert sorted(zipfile.ZipFile(d/'inside.zip').namelist()) == ['-b.tar.gz', 'inside/', 'inside/a.txt']
        run('zip', d/'inside')
        assert (d/'inside (2).zip').exists()
    fake = d/'fake'
    fake.mkdir()
    (fake/'mv').write_text('#!/bin/sh\nexit 1\n')
    (fake/'mv').chmod(0o755)
    env = os.environ | dict(PATH=f'{fake}:{os.environ["PATH"]}')
    out = subprocess.run([archive, 'folder', d/'-b.tar.gz'], capture_output=True, text=True, check=False, env=env)
    assert out.returncode and 'could not be saved' in out.stdout, 'a result that could not be moved must be reported'
    if shutil.which('7z'):
        subprocess.run(['7z', 'a', '-psecret', d/'locked.7z', d/'notes.txt'], check=True, **quiet)
        assert 'password' in run('here', d/'locked.7z')


with tempfile.TemporaryDirectory() as tmp:
    (Path(tmp)/'d').mkdir()
    archives(Path(tmp)/'d')

with tempfile.TemporaryDirectory() as tmp:
    home = Path(tmp)
    cfg, desk, apps = home/'.config/labwc', home/'Desktop', home/'.local/share/applications'
    for d in (cfg, desk, apps, home/'.config/Thunar'):
        d.mkdir(parents=True)
    (cfg/'autostart').write_text('')
    shutil.copy(archive, cfg/'archive')
    (cfg/'bin').symlink_to(bins)
    (cfg/'settings.ini').write_text('[desktop]\nshow_recycle_bin=false\n')
    (cfg/'terminal').write_text(f'#!/bin/sh\npwd > {home}/terminal\n')
    (cfg/'terminal').chmod(0o755)
    for name, how in (('one', '%f'), ('all', '%F')):
        (apps/f'{name}.desktop').write_text(f'[Desktop Entry]\nType=Application\nName={name}\nExec=sh -c "echo \\$# >> {home}/{name}" sh {how}\n'
                                            'MimeType=text/plain;\n')
    (home/'.config/labwc-mimeapps.list').write_text('[Default Applications]\ntext/plain=all.desktop;\n')
    (home/'.config/Thunar/uca.xml').write_text(
        '<?xml version="1.0"?><actions><action><icon>gtk-ok</icon><name>Mine &amp; only</name>'
        f'<command>printf %%s %n &gt; {home}/uca</command><patterns>*.md;*.txt</patterns><range>1</range><text-files/></action></actions>')
    (desk/'a').mkdir()
    (desk/'b.txt').write_text('b')
    (desk/'c.txt').write_text('c')
    with zipfile.ZipFile(desk/'d.zip', 'w') as z:
        z.writestr('from-zip.txt', 'z')
    (desk/'e.sh').write_text('#!/bin/sh\n')
    (desk/'f').write_text('no extension')
    (desk/'g.desktop').write_text('[Desktop Entry]\nType=Application\nName=g\nExec=true\nActions=n;\n[Desktop Action n]\nName=New\n'
                                  f'Exec=touch {home}/app-action\n')
    (desk/'g.desktop').chmod(0o755)
    env = dict({k: v for k, v in os.environ.items() if k.endswith('SAN_OPTIONS')}, HOME=tmp, XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=str(cfg.parent),
               XDG_DATA_HOME=str(apps.parent), XDG_CACHE_HOME=tmp+'/cache', XDG_DATA_DIRS='/usr/share',
               PATH=os.environ['PATH'], DBUS_SESSION_BUS_ADDRESS=os.environ['DBUS_SESSION_BUS_ADDRESS'],
               DBUS_SYSTEM_BUS_ADDRESS='unix:path='+tmp+'/disabled', WLR_BACKENDS='headless', WLR_RENDERER='pixman')
    proto = build/'proto'
    flags = subprocess.check_output(['pkg-config', '--cflags', '--libs', 'wayland-client'], text=True).split()
    subprocess.run(['cc', '-O1', '-w', f'-I{proto}', 'tests/pointer.c', proto/'wlr-virtual-pointer.c', proto/'xdg-shell.c', '-o', home/'pointer', *flags], check=True)
    labwc = subprocess.Popen(['labwc', '-C', cfg], env=env, **quiet)
    shell = mouse = None
    try:
        wait((home/'wayland-0').exists)
        env['WAYLAND_DISPLAY'] = 'wayland-0'
        subprocess.run(['wlr-randr', '--output', 'HEADLESS-1', '--custom-mode', '1280x960'], env=env, check=True)
        shell = subprocess.Popen([bins/'labwc-shell'], env=env)
        wait((home/'labwc-shell.fifo').is_fifo)
        mouse = subprocess.Popen([home/'pointer', 'mouse'], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        mouse.stdout.readline()
        order = ['a', 'b.txt', 'c.txt', 'd.zip', 'e.sh', 'f', 'g.desktop']

        def do(x, y, what):
            mouse.stdin.write(f'{round(x*1920/1280)} {round(y*1080/960)} {what}\n')
            mouse.stdin.flush()
            mouse.stdout.readline()
            time.sleep(.12)

        def key(*args):
            subprocess.run(['wtype', *args], env=env, check=True)
            time.sleep(.12)

        def pick(name, *keys):
            """Right click an icon and move through its menu with the keyboard."""
            for what in ('move', 'rightdown', 'rightup'):
                do(40, 40+102*order.index(name), what)
            time.sleep(.2)
            for k in keys[:-1]:
                key('-k', k)
            if shots:
                subprocess.run(['grim', f'{shots}/{len(list(Path(shots).glob("*.png")))}-{name}.png'], env=env, check=True)
            key('-k', keys[-1])

        # Open, Open in terminal
        for _ in range(8): # until the icons are there
            pick('a', 'Down', 'Down', 'Return')
            time.sleep(.3)
            if (home/'terminal').exists():
                break
        assert (home/'terminal').read_text().strip() == str(desk/'a')
        # Open, Open with > all (the default goes first)
        pick('b.txt', 'Down', 'Down', 'Right', 'Return')
        wait((home/'all').exists, 'the default app')
        # a file without extension is text: the same apps
        pick('f', 'Down', 'Down', 'Right', 'Return')
        wait(lambda: (home/'all').read_text() == '1\n1\n', 'the app for a file without extension')
        # Open, Extract here
        pick('d.zip', 'Down', 'Down', 'Return')
        wait((desk/'from-zip.txt').exists, 'the extracted file')
        time.sleep(.4)
        (desk/'from-zip.txt').unlink()
        time.sleep(.4)
        # Open, Run: gives it permission
        pick('e.sh', 'Down', 'Down', 'Return')
        wait(lambda: os.access(desk/'e.sh', os.X_OK), 'the permission to run')
        # Open, New: the actions of the app
        pick('g.desktop', 'Down', 'Down', 'Return')
        wait((home/'app-action').exists, 'the action of the app')
        # Open, Open with, Cut, Copy, Compress, Copy path, and the user's own action from Thunar
        pick('b.txt', *['Down']*7, 'Return')
        wait((home/'uca').exists, 'the custom action of Thunar')
        assert (home/'uca').read_text() == 'b.txt'
        # several files: one window for an app that takes them all, and one ZIP file
        def everything():
            for what in ('move', 'down', 'up'):
                do(40, 40+102, what)
            time.sleep(.2)
            key('-M', 'ctrl', '-k', 'a', '-m', 'ctrl')
        (desk/'d.zip').unlink()
        (desk/'g.desktop').unlink()
        shutil.rmtree(desk/'a')
        time.sleep(.4)
        order[:] = ['', 'b.txt'] # the icons keep their places
        everything()
        pick('b.txt', 'Down', 'Down', 'Right', 'Return')
        wait(lambda: (home/'all').read_text().split()[-1] == '4', 'several files in one app')
        everything()
        pick('b.txt', *['Down']*5, 'Return')
        wait((desk/'b.zip').exists, 'the ZIP file')
        assert len(zipfile.ZipFile(desk/'b.zip').namelist()) == 4
        # a list of files bigger than a pipe: the desktop pastes its own copy whole
        long = 'ñ ' * 75   # 675 letters once in the list: the files in sight fill the pipe
        for i in range(700):
            (desk/f'{long}{i}').write_text('x')
        time.sleep(1)
        everything()
        key('-M', 'ctrl', '-k', 'c', '-m', 'ctrl')
        paste = lambda: subprocess.run(['wl-paste', '-n', '-t', 'text/uri-list'], env=env, capture_output=True, text=True, timeout=5).stdout
        wait(lambda: quote(long) in paste(), 'the copied list')   # 700 files take a while under asan
        listed = paste()
        seen = listed.count(quote(long))
        assert 0 < seen < 700, 'Ctrl+A takes only the files in sight'
        assert len(listed) > 65536 and listed.count('file://') == len(listed.split()), 'the list was cut'
        key('-M', 'ctrl', '-k', 'v', '-m', 'ctrl')
        wait(lambda: len(list(desk.glob(long+'*'))) == 700 + seen, 'every copy')
        assert shell.poll() is None
        print('Desktop menu passed')
    finally:
        stop(mouse, shell, labwc)
