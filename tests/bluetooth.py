"""Bluetooth stays as the person left it, although BlueZ turns every new adapter on. BlueZ is a stand-in on a private bus. usage: bluetooth.py BIN"""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import time

bins = Path(sys.argv[1]).resolve()
# reads one letter at a time: 1/0 power, r/a adapter removed/added, s shutting down, ? prints the power
BLUEZ = r'''
#include <stdio.h>
#include <string.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>
#include <unistd.h>
#define HCI "/org/bluez/hci0"
#define OM "org.freedesktop.DBus.ObjectManager"
#define PROPS "org.freedesktop.DBus.Properties"
static int on, have = 1;
static sd_bus *bus;
static void power(int v) {
  on = v;
  sd_bus_emit_signal(bus, HCI, PROPS, "PropertiesChanged", "sa{sv}as", "org.bluez.Adapter1", 1, "Powered", "b", on, 0);
}
static int call(sd_bus_message *m, void *u, sd_bus_error *e) {
  if (sd_bus_message_is_method_call(m, OM, "GetManagedObjects"))
    return have ? sd_bus_reply_method_return(m, "a{oa{sa{sv}}}", 1, HCI, 1, "org.bluez.Adapter1", 1, "Powered", "b", on)
                : sd_bus_reply_method_return(m, "a{oa{sa{sv}}}", 0);
  if (!sd_bus_message_is_method_call(m, PROPS, "Set")) return 0;
  const char *i, *p;
  int v;
  sd_bus_message_read(m, "ssv", &i, &p, "b", &v);
  sd_bus_reply_method_return(m, "");
  power(v);
  return 1;
}
static int letter(sd_event_source *s, int fd, uint32_t ev, void *u) {
  char c;
  if (read(fd, &c, 1) != 1) return sd_event_exit(sd_event_source_get_event(s), 0);
  if (c == '1' || c == '0') power(c == '1');
  if (c == 'r') { have = 0; sd_bus_emit_signal(bus, "/", OM, "InterfacesRemoved", "oas", HCI, 1, "org.bluez.Adapter1"); }
  if (c == 'a') { have = 1; on = 0; sd_bus_emit_signal(bus, "/", OM, "InterfacesAdded", "oa{sa{sv}}", HCI, 1, "org.bluez.Adapter1", 1, "Powered", "b", 0); }
  if (c == 's') sd_bus_emit_signal(bus, "/org/freedesktop/login1", "org.freedesktop.login1.Manager", "PrepareForShutdown", "b", 1);
  if (c == '?') { printf("%d\n", on); fflush(stdout); }
  return 0;
}
int main(void) {
  sd_event *e;
  sd_event_default(&e);
  sd_bus_open_system(&bus);
  sd_bus_add_filter(bus, NULL, call, NULL);
  sd_bus_request_name(bus, "org.bluez", 0);
  sd_bus_request_name(bus, "org.freedesktop.login1", 0);
  sd_bus_attach_event(bus, e, 0);
  sd_event_add_io(e, NULL, 0, 1, letter, NULL);
  puts("ready");
  fflush(stdout);
  return sd_event_loop(e);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    home = Path(tmp)
    cfg = home/'.config/labwc'
    cfg.mkdir(parents=True)
    (cfg/'autostart').write_text('')
    state = cfg/'state'
    state.write_text('bluetooth=off\n')
    (home/'bluez.c').write_text(BLUEZ)
    flags = subprocess.check_output(['pkg-config', '--cflags', '--libs', 'libsystemd'], text=True).split()
    subprocess.run(['cc', home/'bluez.c', '-o', home/'bluez', *flags], check=True)
    (home/'bin').mkdir()
    (home/'bin/rfkill').write_text('#!/bin/sh\n')  # never the real one
    (home/'bin/rfkill').chmod(0o755)
    bus = subprocess.Popen(['dbus-daemon', '--session', '--nofork', '--print-address=1'], stdout=subprocess.PIPE, text=True)
    env = dict({k: v for k, v in os.environ.items() if k.endswith('SAN_OPTIONS')}, HOME=tmp, XDG_RUNTIME_DIR=tmp,
               PATH=f"{home/'bin'}:{os.environ['PATH']}", DBUS_SESSION_BUS_ADDRESS=f'unix:path={tmp}/disabled',
               DBUS_SYSTEM_BUS_ADDRESS=bus.stdout.readline().strip(), WLR_BACKENDS='headless', WLR_RENDERER='pixman', WAYLAND_DISPLAY='wayland-0')
    bluez = subprocess.Popen([home/'bluez'], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    bluez.stdout.readline()
    labwc = subprocess.Popen(['labwc', '-C', cfg], env={k: v for k, v in env.items() if k != 'WAYLAND_DISPLAY'}, stderr=subprocess.DEVNULL)
    shell = None

    def do(letters, seconds=.5):
        bluez.stdin.write(letters)
        bluez.stdin.flush()
        time.sleep(seconds)

    def expect(on, saved, what):
        do('?', 0)
        now = bluez.stdout.readline().strip() == '1', state.read_text().strip()
        assert now == (on, f'bluetooth={saved}'), f'{what}: {now}'

    def decide(word):  # what the switch in Settings runs before bluetoothctl
        subprocess.run([bins/'labwc-msg', f'bluetooth {word}'], env=env, check=True)
        do('1' if word == 'on' else '0')
    try:
        while not (home/'wayland-0').exists():
            time.sleep(.05)
        shell = subprocess.Popen([bins/'labwc-shell'], env=env)
        time.sleep(3)
        do('1')
        expect(False, 'off', 'BlueZ turns it on late at startup')
        do('ra1')
        expect(False, 'off', 'back from hibernation')
        decide('on')
        expect(True, 'on', 'turned on in Settings right after waking up')
        do('ra')
        expect(True, 'on', 'left on, back from hibernation')
        decide('off')
        expect(False, 'off', 'turned off in Settings right after waking up')
        time.sleep(5)
        do('1')
        expect(True, 'on', 'turned on by another program')
        do('s0')
        expect(False, 'on', 'BlueZ turns it off while the computer shuts down')
    finally:
        for p in (shell, labwc, bluez, bus):
            if p:
                p.terminate()
                p.wait(timeout=5)
print('Bluetooth stays as it was left')
