"""A settings.ini that cannot be read: Settings asks, then uses the backup, starts from zero or leaves everything alone.
Saving writes only what changed in Settings, on top of what the bar wrote meanwhile.
The question is answered by a stand-in for gtk_dialog_run. usage: settings.py BINARY"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import time

from common import wait

binary = Path(sys.argv[1]).resolve()
OK, CANCEL = -5, -6
BAD = 'this is not [an ini\n=\n'
CASES = [('[bar]\nposition=top\n', OK, 'position=top'), (None, OK, 'accent=#0078d4'), ('[bar]\nposition=top\n', CANCEL, None)]
with tempfile.TemporaryDirectory() as tmp:
    home = Path(tmp)
    (home/'answer.c').write_text('#include <stdlib.h>\nint gtk_dialog_run(void *d) { return atoi(getenv("ANSWER")); }\n')
    subprocess.run(['cc', '-shared', '-fPIC', home/'answer.c', '-o', home/'answer.so'], check=True)
    (home/'flip.c').write_text("""#include <gtk/gtk.h>
#include <glib/gstdio.h>
static void flip(GtkWidget *w, gpointer done) {
  if (*(int *)done) return;
  if (GTK_IS_SWITCH(w)) { *(int *)done = 1; gtk_switch_set_active(GTK_SWITCH(w), !gtk_switch_get_active(GTK_SWITCH(w))); }
  else if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), flip, done);
}
static void wheel(GtkWidget *w, gpointer u) {
  if (GTK_IS_COMBO_BOX(w) || GTK_IS_SCALE(w) || GTK_IS_SPIN_BUTTON(w)) {
    GdkEvent *e = gdk_event_new(GDK_SCROLL);
    e->scroll.window = g_object_ref(gtk_widget_get_window(w));
    e->scroll.direction = GDK_SCROLL_DOWN;
    gdk_event_set_device(e, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
    gtk_widget_event(w, e);
    gdk_event_free(e);
  }
  if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), wheel, NULL);
}
static gboolean when_asked(gpointer u) {
  if (g_access(g_getenv("FLIP"), F_OK)) return TRUE;
  int done = 0;
  GList *tops = gtk_window_list_toplevels();
  for (GList *l = tops; l; l = l->next) { wheel(l->data, NULL); flip(l->data, &done); }
  return FALSE;
}
__attribute__((constructor)) static void start(void) { g_timeout_add(50, when_asked, NULL); }
""")
    flags = subprocess.check_output(['pkg-config', '--cflags', '--libs', 'gtk+-3.0'], text=True).split()
    subprocess.run(['cc', '-shared', '-fPIC', home/'flip.c', '-o', home/'flip.so', *flags], check=True)
    env = dict(HOME=tmp, XDG_RUNTIME_DIR=tmp, PATH=os.environ['PATH'], WLR_BACKENDS='headless', WLR_RENDERER='pixman',
               GSETTINGS_BACKEND='memory', GIO_USE_VFS='local', NO_AT_BRIDGE='1', DBUS_SESSION_BUS_ADDRESS=f'unix:path={tmp}/disabled')
    (home/'labwc').mkdir()
    labwc = subprocess.Popen(['labwc', '-C', home/'labwc'], env=env, stderr=subprocess.DEVNULL)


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
                wait(lambda: [*cfg.glob('settings.ini.damaged-*')] and ini.exists() and expected in ini.read_text(), f'{expected} in settings.ini')
                assert [p.read_text() for p in cfg.glob('settings.ini.damaged-*')] == [BAD], 'the damaged file was not kept'
                time.sleep(.3)
                assert win.poll() is None, 'Settings did not open after the repair'
            else:
                assert win.wait(timeout=5) == 1 and ini.read_text() == BAD and not list(cfg.glob('*.damaged-*')), 'Cancel must change nothing'
        finally:
            if win.poll() is None:
                win.terminate()
                win.wait(timeout=5)
    def merge():
        """the wheel over every control, then the first switch of Power, while another program has written the file"""
        cfg = home/'merge/labwc'
        cfg.mkdir(parents=True)
        ini, go = cfg/'settings.ini', home/'go'
        ini.write_text('[bar]\nposition=top\n')
        win = subprocess.Popen([binary, 'Power'], stderr=subprocess.DEVNULL,
                               env=env | dict(XDG_CONFIG_HOME=str(cfg.parent), WAYLAND_DISPLAY='wayland-0', LD_PRELOAD=str(home/'flip.so'), FLIP=str(go)))
        try:
            time.sleep(1.5)
            ini.write_text('[bar]\nposition=bottom\nshow_volume=false\n')
            go.touch()
            wait(lambda: 'screen_off_locked=false' in ini.read_text(), 'the change made in Settings')
            got = [line for line in ini.read_text().split('\n') if '=' in line]
            assert got == ['position=bottom', 'show_volume=false', 'screen_off_locked=false'], f'only the switch had to change: {got}'
        finally:
            win.terminate()
            win.wait(timeout=5)
    try:
        wait((home/'wayland-0').exists, 'the compositor')
        merge()
        with ThreadPoolExecutor() as pool:
            list(pool.map(case, range(len(CASES))))
    finally:
        labwc.terminate()
        labwc.wait(timeout=5)
print('A damaged settings.ini is repaired, reset or left alone, saving keeps what others wrote, and the wheel changes nothing')
