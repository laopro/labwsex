"""Run under dbus-run-session. Bluetooth with a stand-in for BlueZ (bluez.c): headphones that connect without sound, two devices at
once, a deliberate disconnection, and pairing that nobody asked for. Never touches the real Bluetooth. usage: bluetooth.py BINARIES"""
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
BUDS, MOUSE, SPEAKER, KEYBOARD, MUTE, NAMELESS, STUCK, PHONE = range(1, 9)
with tempfile.TemporaryDirectory() as tmp:
    home = Path(tmp)
    cfg, fake = home/'.config/labwc', home/'fake'
    cfg.mkdir(parents=True)
    fake.mkdir()
    (cfg/'autostart').write_text('')
    flags = subprocess.check_output(['pkg-config', '--cflags', '--libs', 'libsystemd'], text=True).split()
    subprocess.run(['cc', '-O1', here/'bluez.c', '-o', home/'bluez', *flags], check=True)
    # the sound server always has the output of the headphones; nothing here may reach the real one, nor the real radio
    (fake/'pactl').write_text(f'''#!/bin/sh
case $* in
  "list short cards") echo "1 bluez_card.AA_BB_CC_DD_EE_01 x";;
  "list cards") printf 'Card #1\\n\\tName: bluez_card.AA_BB_CC_DD_EE_01\\n\\tActive Profile: a2dp-sink\\n';;
  "list short sinks") echo "1 bluez_output.AA_BB_CC_DD_EE_01.1 x";;
  set-default-sink*) echo "$2" >> {tmp}/default;;
esac
''')
    for name in ('rfkill', 'bluetoothctl', 'wpctl', 'nmcli'):
        (fake/name).write_text('#!/bin/sh\n')
    for f in fake.iterdir():
        f.chmod(0o755)
    env = dict({k: v for k, v in os.environ.items() if k.endswith('SAN_OPTIONS')}, HOME=tmp, XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=str(cfg.parent),
               PATH=f"{fake}:{os.environ['PATH']}", LC_ALL='C.UTF-8', DBUS_SESSION_BUS_ADDRESS=os.environ['DBUS_SESSION_BUS_ADDRESS'],
               WLR_BACKENDS='headless', WLR_RENDERER='pixman')
    procs, log = [], []
    def start(*cmd, **kw):
        procs.append(subprocess.Popen(cmd, env=env, text=True, **kw))
        return procs[-1]
    def listen():
        for line in bluez.stdout:
            log.append(line.strip())
    def tell(line):
        bluez.stdin.write(line+'\n'); bluez.stdin.flush()
    def bt(what, dev=None):
        subprocess.run([bins/'labwc-msg', 'bt', what, *([f'/org/bluez/hci0/dev_AA_BB_CC_DD_EE_0{dev}'] if dev else [])], env=env, check=True)
    def of(dev):
        return [x.rsplit(' ', 1)[0] for x in log if x.endswith(f' {dev}')]
    def ask(what, dev):
        n = len(log)
        tell(f'agent {dev} {what}')
        wait(lambda: any(x.startswith('agent ') for x in log[n:]), f'an answer to {what}')
        return next(x for x in log[n:] if x.startswith('agent '))[6:]
    outputs = lambda: (home/'default').read_text().split() if (home/'default').exists() else []
    try:
        bus = start('dbus-daemon', '--session', '--nofork', '--print-address=1', stdout=subprocess.PIPE)
        env['DBUS_SYSTEM_BUS_ADDRESS'] = bus.stdout.readline().strip()
        bluez = start(home/'bluez', stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        threading.Thread(target=listen, daemon=True).start()
        wait(lambda: 'ready' in log, 'the stand-in')
        start('labwc', '-C', cfg, stderr=subprocess.DEVNULL)
        wait((home/'wayland-0').exists, 'labwc')
        env['WAYLAND_DISPLAY'] = 'wayland-0'
        shell = start(bins/'labwc-shell')
        wait((home/'labwc-shell.fifo').is_fifo, 'the shell')
        wait(lambda: 'agent registered' in log, 'the agent')
        time.sleep(.6)

        # nobody asked for these
        for what in ('RequestAuthorization', 'RequestConfirmation', 'RequestPinCode', 'AuthorizeService'):
            assert ask(what, BUDS) == 'no', f'{what} accepted from a device the user did not choose'
        assert ask('AuthorizeService', MOUSE) == 'yes', 'a paired device could not use its services'

        # everything at once: each device has its own work
        bt('add')
        wait(lambda: 'scan' in log, 'the search')
        bt('pair', BUDS)
        bt('connect', MOUSE)
        bt('connect', SPEAKER)
        bt('connect', MUTE)
        bt('pair', KEYBOARD)
        for dev in (NAMELESS, STUCK, PHONE):
            bt('pair', dev)
        wait(lambda: 'connect' in of(MOUSE) and 'connect' in of(KEYBOARD) and 'connect' in of(SPEAKER), 'the connections')
        assert 'scan stopped' in log, 'pairing did not stop the search'
        assert of(BUDS)[:3] == ['pair', 'trust', 'connect'], of(BUDS)
        wait(lambda: of(BUDS)[3:] == ['disconnect', 'connect'], 'the headphones without sound to reconnect', 16)
        wait(outputs, 'the sound to move to the headphones')

        rescued = ['pair', 'trust', 'disconnect', 'connect']
        wait(lambda: of(STUCK) == rescued, 'a headset whose pairing BlueZ never finishes', 16)
        tell('fail')
        wait(lambda: of(PHONE) == rescued, 'a pairing that fails with the key already saved', 8)
        assert of(NAMELESS) == ['pair'], 'a device that may just be slow was cut off too early'

        # switched off on purpose: it must not come back by itself, not even with work pending
        bt('disconnect', MUTE)
        wait(lambda: of(MUTE)[-1] == 'disconnect', 'the disconnection')
        quiet = len(of(MUTE))
        # opening the panel leaves the sound where it is
        for _ in range(2):
            subprocess.run([bins/'labwc-msg', 'pane', 'bt'], env=env, check=True)
            time.sleep(.3)
        assert len(outputs()) == 1, 'opening the panel changed the sound output'
        # out of the case again: the sound follows them
        tell(f'drop {BUDS}')
        time.sleep(.6)
        tell(f'back {BUDS}')
        wait(lambda: len(outputs()) == 2, 'the sound after coming back on their own')
        bt('connect', MUTE)
        wait(lambda: of(MUTE)[quiet:] == ['connect'], 'connecting again')
        wait(lambda: of(MUTE)[quiet:] == ['connect', 'disconnect', 'connect', 'disconnect', 'connect'], 'two more tries', 32)
        time.sleep(11)
        assert len(of(MUTE)) == quiet+5, 'it keeps reconnecting headphones that never get sound'
        assert of(SPEAKER) == ['connect'], 'it insists on a speaker that is not there'
        assert of(MOUSE) == ['connect'] and of(BUDS)[3:] == ['disconnect', 'connect'], 'a device that worked was touched again'
        assert of(NAMELESS) == rescued, 'a pairing that BlueZ never finishes'
        bt('forget', MOUSE)
        wait(lambda: 'remove' in of(MOUSE), 'removing the mouse')
        assert not [x for x in log if x.startswith('remove') and x != f'remove {MOUSE}'], 'it removed another device'

        # the buttons of the panel: unfold the first device and disconnect it
        n = len(log)
        for cmd in (['close'], ['pane', 'bt']):
            subprocess.run([bins/'labwc-msg', *cmd], env=env, check=True)
            time.sleep(.4)
        # the pause: the keyboard of wtype is new to the shell, which would miss the first key
        subprocess.run(['wtype', '-s', '300', '-k', 'Down', '-k', 'Down', '-k', 'Return', '-k', 'Down', '-k', 'Return'], env=env, check=True)
        wait(lambda: [x for x in log[n:] if x.startswith('disconnect ')], 'the Disconnect button')

        # BlueZ restarts
        stop(bluez)
        log.clear()
        bluez = start(home/'bluez', stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        threading.Thread(target=listen, daemon=True).start()
        wait(lambda: 'agent registered' in log, 'the agent after BlueZ restarts')
        assert shell.poll() is None, 'the shell died'
        print('Bluetooth pairs, connects with sound, disconnects for good and rejects what nobody asked for')
    except AssertionError:
        print('\n'.join(log))
        raise
    finally:
        stop(*reversed(procs))
