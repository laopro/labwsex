"""Settings > Shortcuts, pressing real keys in a hidden labwc: keys already in use are captured instead of doing their old action,
replaced, put back and cancelled. Buttons are pressed by their text. usage: shortcuts.py BINARIES [PICTURES]"""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import time

from common import stop, wait

bins = Path(sys.argv[1]).resolve()
pictures = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else None
repo = Path(__file__).resolve().parent.parent
with tempfile.TemporaryDirectory() as tmp:
    home = Path(tmp)
    cfg = home/'.config/labwc'
    (cfg/'bin').mkdir(parents=True)
    (home/'press.c').write_text("""#include <gtk/gtk.h>
#include <glib/gstdio.h>
static GtkWidget *found;
static void find(GtkWidget *w, gpointer text) {
  if (!found && GTK_IS_BUTTON(w) && gtk_widget_get_mapped(w) && gtk_widget_get_sensitive(w) && !g_strcmp0(gtk_button_get_label(GTK_BUTTON(w)), text)) found = w;
  if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), find, text);
}
static gboolean press(gpointer u) { gtk_button_clicked(GTK_BUTTON(found)); return FALSE; }
static gboolean look(gpointer u) {
  char *text = NULL;
  if (!g_file_get_contents(g_getenv("PRESS"), &text, NULL, NULL)) return TRUE;
  found = NULL;
  GList *tops = gtk_window_list_toplevels();
  if (gtk_grab_get_current()) find(gtk_grab_get_current(), text); /* the dialog, not the page behind */
  else for (GList *l = tops; l; l = l->next) if (gtk_widget_get_mapped(l->data)) find(l->data, text);
  g_list_free(tops);
  if (found) g_idle_add(press, NULL); /* a dialog runs inside the click: this timer must be free */
  if (found) g_unlink(g_getenv("PRESS"));
  g_free(text);
  return TRUE;
}
__attribute__((constructor)) static void start(void) { g_timeout_add(30, look, NULL); }
""")
    flags = subprocess.check_output(['pkg-config', '--cflags', '--libs', 'gtk+-3.0'], text=True).split()
    subprocess.run(['cc', '-shared', '-fPIC', home/'press.c', '-o', home/'press.so', *flags], check=True)
    (cfg/'rc.xml').write_text((repo/'config/labwc/rc.xml').read_text().replace('@CFG@', str(cfg)))
    for name in ('lock', 'files'):
        (cfg/name).write_text(f'#!/bin/sh\necho {name} >> {tmp}/ran\n')
        (cfg/name).chmod(0o755)
    msg = cfg/'bin/labwc-msg'  # the real one, writing down what it was asked
    msg.write_text(f'#!/bin/sh\necho "$*" >> {tmp}/asked\nexec {bins}/labwc-msg "$@"\n')
    msg.chmod(0o755)
    (cfg/'autostart').write_text('')
    (cfg/'shortcuts').write_text('c\tW-b\t/opt/my-tool --fast\n')
    env = dict(HOME=tmp, XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=str(cfg.parent), PATH=os.environ['PATH'],
               LC_ALL='C.UTF-8', WLR_BACKENDS='headless', WLR_RENDERER='pixman', GSETTINGS_BACKEND='memory', GIO_USE_VFS='local', NO_AT_BRIDGE='1',
               DBUS_SESSION_BUS_ADDRESS=os.environ['DBUS_SESSION_BUS_ADDRESS'])
    procs = [subprocess.Popen(['labwc', '-C', cfg], env=env, stderr=subprocess.DEVNULL)]

    def press(text):
        (home/'press.new').write_text(text)
        (home/'press.new').rename(home/'press')
        wait(lambda: not (home/'press').exists(), f'a button "{text}"')
        time.sleep(.5)  # the window opens and asks for the keys
    def keys(*args):
        subprocess.run(['wtype', *args], env=env, check=True)
        time.sleep(.3)
    def saved():
        return sorted((cfg/'shortcuts').read_text().splitlines())
    def expect(what, *lines):
        try:
            wait(lambda: saved() == sorted(lines), what)
        except BaseException:
            print('saved:', saved())
            picture('failed')
            raise
    def picture(name):
        if pictures:
            pictures.mkdir(parents=True, exist_ok=True)
            subprocess.run(['grim', pictures/f'{name}.png'], env=env, check=True)
    ran = lambda: (home/'ran').read_text().split() if (home/'ran').exists() else []
    MINE = 'c\tW-b\t/opt/my-tool --fast'
    try:
        wait(lambda: (home/'wayland-0').exists(), 'labwc')
        env['WAYLAND_DISPLAY'] = 'wayland-0'
        subprocess.run(['wlr-randr', '--output', 'HEADLESS-1', '--custom-mode', '1000x2300'], env=env)
        procs.append(subprocess.Popen([bins/'labwc-shell'], env=env, stderr=subprocess.DEVNULL))
        wait(lambda: (home/'labwc-shell.fifo').exists(), 'the bar')
        procs.append(subprocess.Popen([bins/'labwc-settings', 'Shortcuts'], env=dict(env, LD_PRELOAD=str(home/'press.so'), PRESS=str(home/'press'))))
        time.sleep(1.5)
        keys('-M', 'logo', '-k', 'Up', '-m', 'logo')
        keys('-M', 'logo', 'l', '-m', 'logo')
        wait(lambda: ran() == ['lock'], 'Super+L to work before')
        picture('page')
        press('Super + E'); picture('ask')
        keys('-M', 'logo', 'l', '-m', 'logo'); picture('used')
        assert ran() == ['lock'], 'choosing keys did their old action'
        assert 'menu' not in (home/'asked').read_text().split('\n'), 'Start opened while choosing keys'
        press('Replace')
        expect('the key to be replaced', MINE, 'd\tW-e\tW-l', 'd\tW-l\t')
        picture('replaced')
        press('Not set'); keys('-k', 'Escape')
        press('Not set'); keys('x'); picture('letter'); keys('-k', 'Escape')
        expect('Esc to change nothing', MINE, 'd\tW-e\tW-l', 'd\tW-l\t')
        press('Not set'); keys('-M', 'logo', '-M', 'alt', 'j', '-m', 'alt', '-m', 'logo')
        expect('a free key to be saved at once', MINE, 'd\tW-e\tW-l', 'd\tW-l\tW-A-j')
        press('Add shortcut...'); picture('new')
        works = lambda n: keys('-M', 'logo', 'l', '-m', 'logo') or wait(lambda: ran() == ['lock'] * n, 'the shortcuts of the desktop to work')
        works(2)  # nobody is choosing keys yet
        press('Click here to choose the keys'); picture('choosing')
        keys('-M', 'logo', 'b', '-m', 'logo'); picture('command')
        works(3)  # writing the command
        keys('true testapp'); keys('-k', 'Return')
        expect('a command over my own shortcut', 'c\tW-b\ttrue testapp', 'd\tW-e\tW-l', 'd\tW-l\tW-A-j')
        press('Super + B'); picture('edit'); press('Super + B'); keys('-M', 'logo', 'n', '-m', 'logo'); keys(' x'); press('Save')
        expect('both parts to be edited', 'c\tW-n\ttrue testapp x', 'd\tW-e\tW-l', 'd\tW-l\tW-A-j')
        press('Restore the original shortcuts')
        expect('the original shortcuts, and mine kept', 'c\tW-n\ttrue testapp x')
        press('Super + E'); keys('-M', 'logo', '-k', 'Escape', '-m', 'logo')
        expect('Super+Esc to be a valid key', 'c\tW-n\ttrue testapp x', 'd\tW-e\tW-Escape')
        assert procs[2].poll() is None
        keys('-M', 'logo', 'l', '-m', 'logo')
        wait(lambda: ran() == ['lock'] * 4, 'the desktop to get its keys back')
    finally:
        stop(*reversed(procs))
print('shortcuts: ok')
