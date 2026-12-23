"""Run under dbus-run-session. A helper program that hangs must not freeze the shell. usage: stuck.py BINARIES SRC"""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import time

bins, protocols = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()/'proto'
here = Path(__file__).resolve().parent
with tempfile.TemporaryDirectory() as tmp:
    home = Path(tmp)
    cfg = home/'.config/labwc'
    cfg.mkdir(parents=True)
    (cfg/'autostart').write_text('')
    fake = home/'fake'
    fake.mkdir()
    (fake/'cliphist').write_text(f'#!/bin/sh\n[ "$1" = list ] && {{ printf "1\\thello\\n2\\tbye\\n"; exit; }}\necho "$1" >> {home}/called; exec {home}/hung 20\n')
    (fake/'cliphist').chmod(0o755)
    (home/'hung').symlink_to('/usr/bin/sleep')
    flags = subprocess.check_output(['pkg-config','--cflags','--libs','wayland-client'],text=True).split()
    subprocess.run(['cc','-O1','-w',f'-I{protocols}',here/'pointer.c',protocols/'wlr-virtual-pointer.c',protocols/'xdg-shell.c','-o',home/'pointer',*flags],check=True)
    env = dict(HOME=tmp, XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=str(cfg.parent), PATH=f"{fake}:{os.environ['PATH']}",
               DBUS_SESSION_BUS_ADDRESS=os.environ['DBUS_SESSION_BUS_ADDRESS'], DBUS_SYSTEM_BUS_ADDRESS='unix:path='+tmp+'/disabled',
               WLR_BACKENDS='headless', WLR_RENDERER='pixman')
    def wait(test, seconds=5):
        end = time.monotonic()+seconds
        while time.monotonic() < end:
            if test():
                return
            time.sleep(.02)
        raise AssertionError('Timed out waiting for desktop')
    labwc = subprocess.Popen(['labwc','-C',cfg], env=env)
    shell = mouse = None
    try:
        wait(lambda:(home/'wayland-0').exists())
        env['WAYLAND_DISPLAY'] = 'wayland-0'
        subprocess.run(['wlr-randr','--output','HEADLESS-1','--custom-mode','1920x1080'],env=env,check=True)
        shell = subprocess.Popen([bins/'labwc-shell'],env=env)
        wait((home/'labwc-shell.fifo').is_fifo)
        mouse = subprocess.Popen([home/'pointer'],env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
        assert mouse.stdout.readline().strip() == 'ready'
        time.sleep(.5)
        subprocess.run([bins/'labwc-msg','clip'],env=env,check=True)
        time.sleep(.6)
        top = 1080-40-(44+5*76+10)               # "Clear all", at the top right of Win+V
        mouse.stdin.write(f'1880 {top+20}\n'); mouse.stdin.flush()
        assert mouse.stdout.readline().strip() == 'ok'
        wait((home/'called').exists)
        subprocess.run([bins/'labwc-msg','lock'],env=env,check=True)
        wait((home/'labwc-locked').exists, 1)    # it still answers right away
        print('A hung helper does not freeze the shell')
    finally:
        for p in (mouse, shell, labwc):
            if p and p.poll() is None:
                p.terminate()
                try:
                    p.wait(timeout=4)
                except subprocess.TimeoutExpired:
                    p.kill()
        subprocess.run(['pkill','-f',f'^{home}/hung'],check=False)
