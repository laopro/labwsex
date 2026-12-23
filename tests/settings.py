"""A settings.ini that cannot be read: Settings asks, then uses the backup, starts from zero or leaves everything alone.
The question is answered by a stand-in for gtk_dialog_run. usage: settings.py BINARY"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import time

binary = Path(sys.argv[1]).resolve()
OK, CANCEL = -5, -6
BAD = 'this is not [an ini\n=\n'
CASES = [('[bar]\nheight=44\n', OK, 'height=44'), (None, OK, 'accent=#0078d4'), ('[bar]\nheight=44\n', CANCEL, None)]
with tempfile.TemporaryDirectory() as tmp:
    home = Path(tmp)
    (home/'answer.c').write_text('#include <stdlib.h>\nint gtk_dialog_run(void *d) { return atoi(getenv("ANSWER")); }\n')
    subprocess.run(['cc', '-shared', '-fPIC', home/'answer.c', '-o', home/'answer.so'], check=True)
    env = dict(HOME=tmp, XDG_RUNTIME_DIR=tmp, PATH=os.environ['PATH'], WLR_BACKENDS='headless', WLR_RENDERER='pixman',
               GSETTINGS_BACKEND='memory', GIO_USE_VFS='local', NO_AT_BRIDGE='1', DBUS_SESSION_BUS_ADDRESS=f'unix:path={tmp}/disabled')
    (home/'labwc').mkdir()
    labwc = subprocess.Popen(['labwc', '-C', home/'labwc'], env=env, stderr=subprocess.DEVNULL)

    def wait(test, what):
        for _ in range(100):
            if test():
                return
            time.sleep(.05)
        raise AssertionError(f'Timed out waiting for {what}')

    def case(n):
        backup, answer, expected = CASES[n]
        cfg = home/str(n)/'labwc'
        cfg.mkdir(parents=True)
        ini = cfg/'settings.ini'
        ini.write_text(BAD)
        if backup:
            (cfg/'settings.ini.bak').write_text(backup)
        win = subprocess.Popen([binary, 'About'], stderr=subprocess.DEVNULL,
                               env=env | dict(XDG_CONFIG_HOME=str(cfg.parent), WAYLAND_DISPLAY='wayland-0', LD_PRELOAD=str(home/'answer.so'), ANSWER=str(answer)))
        try:
            if expected:
                wait(lambda: ini.exists() and expected in ini.read_text(), f'{expected} in settings.ini')
                assert [p.read_text() for p in cfg.glob('settings.ini.damaged-*')] == [BAD], 'the damaged file was not kept'
                time.sleep(.3)
                assert win.poll() is None, 'Settings did not open after the repair'
            else:
                assert win.wait(timeout=5) == 1 and ini.read_text() == BAD and not list(cfg.glob('*.damaged-*')), 'Cancel must change nothing'
        finally:
            if win.poll() is None:
                win.terminate()
                win.wait(timeout=5)
    try:
        wait((home/'wayland-0').exists, 'the compositor')
        with ThreadPoolExecutor() as pool:
            list(pool.map(case, range(len(CASES))))
    finally:
        labwc.terminate()
        labwc.wait(timeout=5)
print('A damaged settings.ini is repaired, reset or left alone')
