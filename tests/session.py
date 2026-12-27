"""Run under dbus-run-session. Test the update and lock guards on virtual outputs."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import time

from common import stop, wait

bins = Path(sys.argv[1]).resolve()
assert os.environ.get("DBUS_SESSION_BUS_ADDRESS")
with tempfile.TemporaryDirectory() as tmp:
    home = Path(tmp)
    cfg = home/'.config/labwc'
    cfg.mkdir(parents=True)
    (cfg/'autostart').write_text('')
    (cfg/'settings.ini').write_text('[bar]\nheight=garbage\nwindow_thumbnails=false\n')
    env = dict({k: v for k, v in os.environ.items() if k.endswith('SAN_OPTIONS')}, HOME=tmp, XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=str(cfg.parent),
               PATH=os.environ['PATH'], DBUS_SESSION_BUS_ADDRESS=os.environ['DBUS_SESSION_BUS_ADDRESS'],
               DBUS_SYSTEM_BUS_ADDRESS='unix:path='+tmp+'/disabled',
               WLR_BACKENDS='headless', WLR_RENDERER='pixman', WLR_HEADLESS_OUTPUTS='2')
    labwc = subprocess.Popen(['labwc','-d','-C',cfg], env=env, stderr=open(home/'labwc.log','w'))
    shell = None
    def send(cmd):
        # after a reload the old pipe is still there for a moment, with nobody reading it
        wait(lambda:subprocess.run([bins/'labwc-msg',cmd],env=env).returncode == 0)
    def child():
        return Path(f'/proc/{shell.pid}/task/{shell.pid}/children').read_text().strip()
    try:
        wait(lambda:(home/'wayland-0').exists())
        env['WAYLAND_DISPLAY']='wayland-0'
        shell = subprocess.Popen([bins/'labwc-shell'],env=env)
        fifo = home/'labwc-shell.fifo'
        wait(fifo.is_fifo)
        first = child()
        assert first
        send('reload-shell')
        wait(lambda:child() and child()!=first and fifo.is_fifo())
        second = child()
        assert subprocess.run([bins/'labwc-msg', 'a'*1024],env=env).returncode == 2
        for mode in ('1366x768','3840x2160','1024x600'):
            subprocess.run(['wlr-randr','--output','HEADLESS-1','--custom-mode',mode],env=env,check=True)
            send('pane cal')
            time.sleep(.25)
            send('close')
        # the desktop: a pipe that looks like an app must not freeze it, nor a file deleted while its name is being written
        desk = home/'Desktop'
        os.mkfifo(desk/'pipe.desktop')
        time.sleep(.4)
        send('desk new-text')
        wait((desk/'New Text Document.txt').exists, 'the desktop with a pipe in it')
        time.sleep(.3)
        (desk/'New Text Document.txt').unlink()
        time.sleep(.5)
        send('desk new-folder')
        wait((desk/'New folder').exists, 'the desktop after losing the file being renamed')
        assert child() == second
        send('lock')
        wait(lambda:(home/'labwc-locked').exists())
        send('reload-shell')
        time.sleep(.6)
        assert child()==second and (home/'labwc-locked').exists()
        print("Hot reload, display modes and lock guard passed")
    except BaseException:
        time.sleep(.3)
        log = (home/'labwc.log').read_text(errors='replace').splitlines()
        print(f'labwc: {"still running" if labwc.poll() is None else f"ended with {labwc.returncode}"}, bar: {"not started" if not shell else "still running" if shell.poll() is None else f"ended with {shell.returncode}"}', *log[-20:], sep='\n', flush=True)
        raise
    finally:
        stop(shell, labwc)
