"""Run under dbus-run-session. Open every menu many times, dismissing it from another app, and check that the shell
neither dies nor gets stuck. usage: menus.py BINARIES SRC (SRC: where make left the generated protocol files)"""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import time

from common import stop, wait

bins, protocols = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()/'proto'
assert os.environ.get("DBUS_SESSION_BUS_ADDRESS")
here = Path(__file__).resolve().parent
TICK = os.sysconf("SC_CLK_TCK")
with tempfile.TemporaryDirectory() as tmp:
    home = Path(tmp)
    cfg = home/'.config/labwc'
    cfg.mkdir(parents=True)
    (cfg/'autostart').write_text('')
    # a hidden volume icon, so the ^ box exists
    (cfg/'settings.ini').write_text('[bar]\nshow_volume=false\nmeter_ram=true\nmeter_cpu=true\n')
    flags = subprocess.check_output(['pkg-config','--cflags','--libs','wayland-client'],text=True).split()
    subprocess.run(['cc','-O1','-w',f'-I{protocols}',here/'pointer.c',protocols/'wlr-virtual-pointer.c',protocols/'xdg-shell.c','-o',home/'pointer',*flags],check=True)
    apps = home/'.local/share/applications'
    apps.mkdir(parents=True)
    for n in range(40): # enough for the list of Start to scroll, however few this computer has
        (apps/f'app{n}.desktop').write_text(f'[Desktop Entry]\nType=Application\nName=App {n}\nExec=true\n')
    env = dict(HOME=tmp, XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=str(cfg.parent), PATH=os.environ['PATH'],
               DBUS_SESSION_BUS_ADDRESS=os.environ['DBUS_SESSION_BUS_ADDRESS'],
               DBUS_SYSTEM_BUS_ADDRESS='unix:path='+tmp+'/disabled',
               WLR_BACKENDS='headless', WLR_RENDERER='pixman')
    labwc = subprocess.Popen(['labwc','-C',cfg], env=env)
    shell = mouse = None
    def child():
        return Path(f'/proc/{shell.pid}/task/{shell.pid}/children').read_text().split()
    def cpu(pid):
        fields = Path(f'/proc/{pid}/stat').read_text().rsplit(')',1)[1].split()
        return (int(fields[11])+int(fields[12]))/TICK
    def send(cmd):
        subprocess.run([bins/'labwc-msg',cmd],env=env,check=True)
    def click(x, y):
        mouse.stdin.write(f'{x} {y}\n'); mouse.stdin.flush()
        assert mouse.stdout.readline().strip() == 'ok', 'compositor or test window died'
    try:
        wait(lambda:(home/'wayland-0').exists())
        env['WAYLAND_DISPLAY']='wayland-0'
        subprocess.run(['wlr-randr','--output','HEADLESS-1','--custom-mode','1920x1080'],env=env,check=True)
        shell = subprocess.Popen([bins/'labwc-shell'],env=env)
        wait((home/'labwc-shell.fifo').is_fifo)
        mouse = subprocess.Popen([home/'pointer'],env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
        assert mouse.stdout.readline().strip() == 'ready'
        time.sleep(.5)
        pid = child()[0]
        def healthy(what):
            used = cpu(pid)
            time.sleep(.5)
            assert child() == [pid], f'{what}: the shell died'
            assert cpu(pid)-used < .25, f'{what}: the shell is stuck'
        # the window title has letters of other fonts: the system font cache (megabytes) must not stay loaded
        assert '/fontconfig/' not in Path(f'/proc/{pid}/maps').read_text(), 'fontconfig cache still loaded'
        menus = ['pane tray','pane cal','pane notif','pane vol','pane net','pane bat','pane lang','pane proj','menu','clip','shutdown']
        for menu in menus:
            for how in ('outside','toggle','close'):
                for _ in range(4):
                    send(menu)
                    time.sleep(.06)
                    if how == 'outside':
                        click(960, 540)          # another app: the compositor dismisses the menu
                    elif how == 'close':
                        send('close')
                    time.sleep(.04)
            click(960, 540)
            send('close')
            healthy(menu)
        for a in menus:                          # one on top of another
            for b in menus:
                send(a); send(b)
                time.sleep(.01)
        click(960, 540)
        send('close')
        time.sleep(.5)
        healthy('all menus')
        for _ in range(3):                       # real clicks along the taskbar
            for x in range(10, 1920, 60):
                click(x, 1070)
            click(960, 540)
        send('close')
        time.sleep(.5)
        healthy('taskbar clicks')
        def fingers(how):                        # two fingers on the touchpad, over the list of Start
            mouse.stdin.write(f'150 800 {how}\n'); mouse.stdin.flush(); mouse.stdout.readline()
        def picture():
            return subprocess.run(['grim','-g','60,600 240x400','-t','ppm','-'],env=env,check=True,capture_output=True).stdout
        send('menu')
        fingers('move')
        time.sleep(.5)
        before = picture()
        fingers('slow')
        wait(lambda: picture() != before, 'Start to follow a slow finger')
        fingers('rest')
        time.sleep(.1)
        before = picture()
        time.sleep(.3)
        assert picture() == before, 'the list moved by itself after the finger had stopped'
        fingers('fling')
        before = picture()
        time.sleep(.3)
        assert picture() != before, 'the list did not glide after letting go in motion'
        send('close')
        for n in range(12):                      # Win+V with long texts: every frame has to be quick to draw
            subprocess.run(['cliphist','store'],input=f'{n} '+'some long text '*20,text=True,env=env,check=True)
        send('clip')
        time.sleep(.5)
        used = cpu(pid)
        for _ in range(3):
            mouse.stdin.write('1700 800 fling\n'); mouse.stdin.flush(); mouse.stdout.readline()
        time.sleep(1)
        assert cpu(pid)-used < .5, f'scrolling the clipboard took {cpu(pid)-used:.2f} s of processor'
        send('close')
        for menu in menus:                       # the monitor goes away while a menu is open (lid, unplugged cable)
            send(menu)
            time.sleep(.15)
            for state in ('--off','--on'):
                subprocess.run(['wlr-randr','--output','HEADLESS-1',state],env=env,check=True)
                time.sleep(.15)
            send('close')
            healthy(menu+' without a monitor')
        send('clip')                             # and it still opens afterwards
        time.sleep(.3)
        click(960, 540)
        healthy('clipboard after the monitor came back')
        print('Menus open, close and dismiss safely')
    finally:
        stop(mouse, shell, labwc)
