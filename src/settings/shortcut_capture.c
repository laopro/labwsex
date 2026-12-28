/* settings/shortcut_capture.c: nombres de los atajos, y las ventanas para elegir teclas y app */
#include "settings/settings.h"

/* en el orden y los grupos en que se ven en la pagina; lo que no esta aqui (volumen, brillo...) no se lista */
const KeyName KEY_NAMES[] = {
    {"Windows", "A-F4", "Close window / power menu"}, {"Windows", "W-Tab", "Switch windows"}, {"Windows", "W-Up", "Maximize"},
    {"Windows", "W-Down", "Restore / minimize"}, {"Windows", "W-Left", "Left half of the screen"}, {"Windows", "W-Right", "Right half of the screen"},
    {"Windows", "W-S-Up", "Full height"}, {"Windows", "W-S-Down", "Minimize"},
    {"Windows", "W-S-Left", "Move to the screen on the left"}, {"Windows", "W-S-Right", "Move to the screen on the right"},
    {"Windows", "W-C-t", "Always on top"}, {"Windows", "W-d", "Show desktop"}, {"Windows", "W-m", "Minimize everything"},
    {"Windows", "W-S-m", "Bring everything back"}, {"Windows", "W-Home", "Minimize the other windows"},
    {"Apps and menus", "Super_L", "Start menu"}, {"Apps and menus", "W-s", "Search"}, {"Apps and menus", "W-e", "File manager"},
    {"Apps and menus", "C-A-t", "Terminal"}, {"Apps and menus", "C-S-Escape", "Task manager"}, {"Apps and menus", "W-i", "Settings"},
    {"Apps and menus", "W-v", "Clipboard history"}, {"Apps and menus", "W-x", "Start button menu"}, {"Apps and menus", "W-Pause", "About this computer"},
    {"Screenshots", "Print", "Whole screen"}, {"Screenshots", "W-S-s", "Part of the screen"},
    {"Panels and screen", "W-a", "Notifications"}, {"Panels and screen", "W-k", "Bluetooth"}, {"Panels and screen", "W-A-d", "Calendar"},
    {"Panels and screen", "W-p", "Project to another screen"}, {"Panels and screen", "W-l", "Lock the screen"},
    {"Sound", "C-S-Up", "Volume up"}, {"Sound", "C-S-Down", "Volume down"}, {"Sound", "C-S-space", "Play / pause"},
    {"Sound", "C-S-Right", "Next song"}, {"Sound", "C-S-Left", "Previous song"},
    {TASKBAR_KEYS, "W-1", "Taskbar app 1"}, {TASKBAR_KEYS, "W-2", "Taskbar app 2"}, {TASKBAR_KEYS, "W-3", "Taskbar app 3"},
    {TASKBAR_KEYS, "W-4", "Taskbar app 4"}, {TASKBAR_KEYS, "W-5", "Taskbar app 5"}, {TASKBAR_KEYS, "W-6", "Taskbar app 6"},
    {TASKBAR_KEYS, "W-7", "Taskbar app 7"}, {TASKBAR_KEYS, "W-8", "Taskbar app 8"}, {TASKBAR_KEYS, "W-9", "Taskbar app 9"}, {NULL}};
const char *base_name(const char *key) {
  for (const KeyName *n = KEY_NAMES; n->key; n++) if (kb_same(n->key, key)) return n->name;
  return "another shortcut";
}
char *kb_label(const char *k) {
  static const char *const NICE[][2] = {{"Super_L", "Super"}, {"Escape", "Esc"}, {"Print", "Print Screen"}, {"space", "Space"}, {"Return", "Enter"},
                                        {"Up", "↑"}, {"Down", "↓"}, {"Left", "←"}, {"Right", "→"}, {"Prior", "Page Up"}, {"Next", "Page Down"}};
  if (!*k) return g_strdup("Not set");
  GString *s = g_string_new(NULL);
  for (; k[0] && k[1] == '-' && k[2]; k += 2) {
    char m = g_ascii_toupper(k[0]);
    g_string_append(s, m == 'W' ? "Super + " : m == 'C' ? "Ctrl + " : m == 'A' ? "Alt + " : "Shift + ");
  }
  for (guint i = 0; i < G_N_ELEMENTS(NICE); i++) if (!strcmp(k, NICE[i][0])) k = NICE[i][1];
  if (!k[1]) g_string_append_c(s, g_ascii_toupper(k[0]));
  else g_string_append(s, k);
  return g_string_free(s, FALSE);
}
Short *short_default(const char *key) {
  for (guint i = 0; i < shortcuts->len; i++) {
    Short *s = shortcuts->pdata[i];
    if (s->type == 'd' && kb_same(s->key, key)) return s;
  }
  return NULL;
}
const char *base_current(Base *b) { Short *s = short_default(b->key); return s ? s->val : b->key; }
void default_set(const char *defkey, const char *newkey) { /* NULL = volver al original */
  Short *s = short_default(defkey);
  if (s) g_ptr_array_remove(shortcuts, s);
  if (newkey && !(*newkey && kb_same(defkey, newkey))) short_add('d', defkey, newkey);
}
/* ---------- apps ---------- */
static char *app_command(GAppInfo *a) { /* sin %u, %F... NULL: no se muestra */
  const char *x = g_app_info_get_commandline(a);
  if (!x || !g_app_info_should_show(a)) return NULL;
  GString *s = g_string_new(NULL);
  for (; *x; x++) { if (*x == '%' && x[1]) x++; else g_string_append_c(s, *x); }
  g_strdelimit(s->str, "\t\r\n", ' ');
  return g_strstrip(g_string_free(s, FALSE));
}
const char *command_name(const char *command) { /* "Firefox"; si no es de una app, el programa sin su ruta */
  static GHashTable *names;
  char *n = names ? g_hash_table_lookup(names, command) : NULL;
  if (n) return n;
  if (!names) names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
  GList *l = g_app_info_get_all();
  for (GList *i = l; i && !n; i = i->next) {
    char *c = app_command(i->data);
    if (c && !strcmp(c, command)) n = g_strdup(g_app_info_get_display_name(i->data));
    g_free(c);
  }
  g_list_free_full(l, g_object_unref);
  if (!n) {
    char *first = g_strndup(command, strcspn(command, " "));
    n = g_path_get_basename(first);
    g_free(first);
  }
  g_hash_table_insert(names, g_strdup(command), n);
  return n;
}

/* quien usa ya esa tecla (sin contar "skip") */
const char *key_user(const char *key, const void *skip, Base **bo, Short **so) {
  if (bo) *bo = NULL;
  if (so) *so = NULL;
  for (guint i = 0; i < shortcuts->len; i++) {
    Short *s = shortcuts->pdata[i];
    if (s->type == 'c' && s != skip && kb_same(s->key, key)) { if (so) *so = s; return command_name(s->val); }
  }
  for (guint i = 0; i < base_shortcuts->len; i++) {
    Base *b = base_shortcuts->pdata[i];
    if (b != skip && *base_current(b) && kb_same(base_current(b), key)) {
      if (bo) *bo = b;
      return base_name(b->key);
    }
  }
  return NULL;
}
void key_free(const char *key, const void *skip) { /* dejar libre una tecla: el propio se quita, el del sistema queda sin tecla */
  Base *b;
  Short *s;
  while (key_user(key, skip, &b, &s)) {
    if (s) g_ptr_array_remove(shortcuts, s);
    else default_set(b->key, "");
  }
}

/* ---------- elegir teclas, y el comando si es un atajo propio ---------- */
typedef struct {
  GtkWidget *dlg, *big, *note, *ok, *command;
  char *key;
  const void *skip;
  gboolean choosing;
} Capture;
#define PICK_KEYS "Click here to choose the keys"
/* solo mientras se elige, labwc no usa sus atajos en esta ventana: asi se pueden apretar los que ya existen.
 * Quedan fuera Alt+Tab, Alt+F4 y Super solo, que en rc.xml funcionan siempre (overrideInhibition) */
static void cap_choose(Capture *c, gboolean on) {
  if (c->choosing == on) return;
  g_autofree char *msg = g_build_filename(cfg_dir, "bin/labwc-msg", NULL);
  char *argv[] = {msg, "grab-keys", NULL}; /* la accion de labwc prende y apaga */
  c->choosing = on;
  g_spawn_async(NULL, argv, NULL, 0, NULL, NULL, NULL, NULL);
}
static gboolean cap_focus(GtkWidget *w, GdkEvent *e, Capture *c) { /* cambiar uno del sistema: ya se dio clic en sus teclas */
  g_signal_handlers_disconnect_by_func(w, cap_focus, c);
  cap_choose(c, TRUE);
  return FALSE;
}
static void cap_click(GtkWidget *w, Capture *c) {
  gtk_button_set_label(GTK_BUTTON(c->big), "Press the keys...");
  gtk_label_set_text(GTK_LABEL(c->note), "For example, Super + B");
  g_clear_pointer(&c->key, g_free);
  gtk_widget_set_sensitive(c->ok, FALSE);
  cap_choose(c, TRUE);
}
static void cap_moved(GtkWindow *w, GtkWidget *focus, Capture *c) { /* se fue a otra parte de la ventana sin elegir */
  if (!c->choosing || focus == c->big) return;
  if (!c->key) gtk_button_set_label(GTK_BUTTON(c->big), PICK_KEYS);
  cap_choose(c, FALSE);
}
static void cap_ready(GtkWidget *w, Capture *c) { /* se guarda cuando esta todo */
  if (!c->command) return;
  const char *text = gtk_entry_get_text(GTK_ENTRY(c->command));
  gtk_widget_set_sensitive(c->ok, c->key && text[strspn(text, " ")]);
}
static gboolean cap_press(GtkWidget *w, GdkEventKey *e, Capture *c) {
  guint v = 0, st = e->state & (GDK_SUPER_MASK | GDK_MOD4_MASK | GDK_CONTROL_MASK | GDK_MOD1_MASK | GDK_SHIFT_MASK);
  gdk_keymap_translate_keyboard_state(gdk_keymap_get_for_display(gdk_display_get_default()), e->hardware_keycode, 0, e->group, &v, NULL, NULL, NULL);
  if (!v) v = e->keyval;
  if (!st && v == GDK_KEY_Escape) { gtk_dialog_response(GTK_DIALOG(c->dlg), GTK_RESPONSE_CANCEL); return TRUE; }
  if (c->command && gtk_widget_has_focus(c->command) && (v == GDK_KEY_Return || v == GDK_KEY_KP_Enter)) {
    if (gtk_widget_get_sensitive(c->ok)) gtk_dialog_response(GTK_DIALOG(c->dlg), GTK_RESPONSE_ACCEPT);
    return TRUE;
  }
  if (c->command && !c->choosing) return FALSE; /* escribiendo el comando */
  if (!st && c->key && (v == GDK_KEY_Return || v == GDK_KEY_KP_Enter || v == GDK_KEY_Tab || v == GDK_KEY_space)) return FALSE; /* los botones */
  const char *n = gdk_keyval_name(v);
  if (e->is_modifier || (v >= GDK_KEY_Shift_L && v <= GDK_KEY_Hyper_R) || v == GDK_KEY_ISO_Level3_Shift || !n || !kb_valid(n)) return TRUE;
  gboolean media = v >= 0x1008fe00, alone = media || (v >= GDK_KEY_F1 && v <= GDK_KEY_F35) || v == GDK_KEY_Print || v == GDK_KEY_Pause;
  g_free(c->key);
  c->key = g_strconcat(st & (GDK_SUPER_MASK | GDK_MOD4_MASK) ? "W-" : "", st & GDK_CONTROL_MASK ? "C-" : "", st & GDK_MOD1_MASK ? "A-" : "",
                       st & GDK_SHIFT_MASK ? "S-" : "", media && !g_str_has_prefix(n, "XF86") ? "XF86" : "", n, NULL);
  Short *own;
  const char *who = key_user(c->key, c->skip, NULL, &own);
  gboolean typing = !alone && !(st & ~GDK_SHIFT_MASK);
  char *label = kb_label(c->key), *note = NULL;
  gtk_button_set_label(GTK_BUTTON(c->big), label);
  if (typing) note = g_strdup("That key is for typing. Hold Super, Ctrl or Alt too");
  else if (who) note = g_strdup_printf(own ? "Already used by \"%s\", which will be removed" : "Already used by \"%s\", which will be left without keys", who);
  gtk_label_set_text(GTK_LABEL(c->note), note ? note : "");
  if (typing) g_clear_pointer(&c->key, g_free);
  if (c->command) {
    cap_ready(NULL, c);
    if (c->key) { /* sigue el comando, sin seleccionarlo: no se borra al escribir */
      gtk_entry_grab_focus_without_selecting(GTK_ENTRY(c->command));
      gtk_editable_set_position(GTK_EDITABLE(c->command), -1);
    }
  } else {
    gtk_widget_set_visible(c->ok, who && c->key);
    if (who && c->key) gtk_widget_grab_focus(c->ok);
    else if (c->key) gtk_dialog_response(GTK_DIALOG(c->dlg), GTK_RESPONSE_ACCEPT); /* libre: queda de una vez */
  }
  g_free(label); g_free(note);
  return TRUE;
}
/* La combinacion elegida, o NULL si se cancela. Con command pide tambien que se ejecuta: entra y sale el texto (g_free). key: la de ahora, o NULL */
char *capture_dialog(GtkWidget *parent, const char *title, const void *skip, const char *key, char **command) {
  char *now = key ? kb_label(key) : NULL;
  Capture c = {.skip = skip, .key = g_strdup(key), .big = gtk_button_new_with_label(now ? now : command ? PICK_KEYS : "Press the new keys"),
               .note = gtk_label_new(command ? now ? "Click the keys to change them" : "" : "For example, Super + B. Esc cancels")};
  g_free(now);
  c.dlg = gtk_dialog_new_with_buttons(title, GTK_WINDOW(gtk_widget_get_toplevel(parent)), GTK_DIALOG_MODAL, "Cancel", GTK_RESPONSE_CANCEL, NULL);
  c.ok = gtk_dialog_add_button(GTK_DIALOG(c.dlg), command ? "Save" : "Replace", GTK_RESPONSE_ACCEPT);
  GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(c.dlg));
  gtk_style_context_add_class(gtk_widget_get_style_context(c.ok), "suggested-action");
  gtk_style_context_add_class(gtk_widget_get_style_context(c.big), "keys");
  gtk_style_context_add_class(gtk_widget_get_style_context(c.note), "dim");
  gtk_label_set_line_wrap(GTK_LABEL(c.note), TRUE);
  gtk_label_set_max_width_chars(GTK_LABEL(c.note), 46);
  gtk_box_set_spacing(GTK_BOX(box), 10);
  gtk_container_set_border_width(GTK_CONTAINER(box), 16);
  gtk_window_set_default_size(GTK_WINDOW(c.dlg), 420, -1);
  gtk_box_pack_start(GTK_BOX(box), c.big, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(box), c.note, FALSE, FALSE, 0);
  if (command) {
    GtkWidget *l = gtk_label_new("Command to run");
    c.command = gtk_entry_new();
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_entry_set_text(GTK_ENTRY(c.command), *command ? *command : "");
    gtk_entry_set_placeholder_text(GTK_ENTRY(c.command), "For example, firefox");
    g_signal_connect(c.command, "changed", G_CALLBACK(cap_ready), &c);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), c.command, FALSE, FALSE, 0);
  }
  g_signal_connect(c.dlg, "key-press-event", G_CALLBACK(cap_press), &c);
  if (command) {
    g_signal_connect(c.big, "clicked", G_CALLBACK(cap_click), &c);
    g_signal_connect(c.dlg, "set-focus", G_CALLBACK(cap_moved), &c);
  } else g_signal_connect(c.dlg, "focus-in-event", G_CALLBACK(cap_focus), &c);
  gtk_widget_show_all(c.dlg);
  gtk_widget_set_visible(c.ok, command != NULL);
  gtk_widget_grab_focus(c.big);
  cap_ready(NULL, &c);
  gboolean ok = gtk_dialog_run(GTK_DIALOG(c.dlg)) == GTK_RESPONSE_ACCEPT;
  if (ok && command) {
    g_free(*command);
    *command = g_strstrip(g_strdelimit(g_strdup(gtk_entry_get_text(GTK_ENTRY(c.command))), "\t\r\n", ' '));
  }
  gtk_widget_destroy(c.dlg);
  if (!ok) g_clear_pointer(&c.key, g_free);
  return c.key;
}
