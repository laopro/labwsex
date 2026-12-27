/* settings/shortcut_capture.c: capturar una combinacion de teclas */
#include "settings/settings.h"

static const char *NAMES[][2] = {
    {"Super_L", "Start menu"}, {"A-F4", "Close window / power menu"}, {"W-e", "File manager"}, {"C-A-t", "Terminal (second shortcut)"},
    {"C-S-Escape", "Task manager"}, {"W-l", "Lock the screen"}, {"Print", "Screenshot of the whole screen"},
    {"W-S-s", "Screenshot of an area"}, {"W-v", "Clipboard history"}, {"W-d", "Show desktop"}, {"W-Up", "Window up / maximize"},
    {"W-Down", "Window down / minimize"}, {"W-Left", "Window to the left half"}, {"W-Right", "Window to the right half"},
    {"W-S-Left", "Window to the screen on the left"}, {"W-S-Right", "Window to the screen on the right"}, {"W-C-t", "Window always on top"},
    {"C-S-Up", "Volume up"},
    {"C-S-Down", "Volume down"}, {"C-S-space", "Play / pause"}, {"C-S-Right", "Next song"}, {"C-S-Left", "Previous song"},
    {"W-p", "Project to another screen"}, {"W-i", "Settings"}, {"W-Pause", "About this computer"}, {"W-m", "Minimize everything"}, {"W-x", "Start button menu"},
    {"W-a", "Notifications"}, {"W-k", "Bluetooth"}, {"W-s", "Search"}, {"W-Tab", "Switch windows"},
    {"W-1", "Taskbar app 1"}, {"W-2", "Taskbar app 2"}, {"W-3", "Taskbar app 3"}, {"W-4", "Taskbar app 4"}, {"W-5", "Taskbar app 5"},
    {"W-6", "Taskbar app 6"}, {"W-7", "Taskbar app 7"}, {"W-8", "Taskbar app 8"}, {"W-9", "Taskbar app 9"}};
const char *base_name(const char *key) {
  for (guint i = 0; i < G_N_ELEMENTS(NAMES); i++) if (kb_same(NAMES[i][0], key)) return NAMES[i][1];
  return NULL;
}
char *kb_label(const char *k) {
  if (!*k) return g_strdup("Off");
  if (!strcmp(k, "Super_L")) return g_strdup("Super");
  GString *s = g_string_new(NULL);
  for (; k[0] && k[1] == '-' && k[2]; k += 2) {
    char m = g_ascii_toupper(k[0]);
    g_string_append(s, m == 'W' ? "Super + " : m == 'C' ? "Ctrl + " : m == 'A' ? "Alt + " : "Shift + ");
  }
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
const char *base_current(Base *b) { Short *s = short_default(b->key); return s ? s->val : tab_key(b->key); }
void default_set(const char *defkey, const char *newkey) { /* NULL = volver al original */
  Short *s = short_default(defkey);
  if (s) g_ptr_array_remove(shortcuts, s);
  if (newkey && !(*newkey && kb_same(defkey, newkey))) short_add('d', defkey, newkey);
}
/* quien usa ya esa tecla (sin contar "skip") */
const char *key_user(const char *key, const void *skip, Base **bo, Short **so) {
  if (bo) *bo = NULL;
  if (so) *so = NULL;
  for (guint i = 0; i < shortcuts->len; i++) {
    Short *s = shortcuts->pdata[i];
    if (s->type == 'c' && s != skip && kb_same(s->key, key)) { if (so) *so = s; return s->val; }
  }
  for (guint i = 0; i < base_shortcuts->len; i++) {
    Base *b = base_shortcuts->pdata[i];
    if (b != skip && *base_current(b) && kb_same(base_current(b), key)) {
      if (bo) *bo = b;
      return base_name(b->key) ? base_name(b->key) : b->key;
    }
  }
  return NULL;
}
void key_free(const char *key, const void *skip) { /* dejar libre una tecla antes de asignarla */
  Base *b;
  Short *s;
  while (key_user(key, skip, &b, &s) && s) g_ptr_array_remove(shortcuts, s);
}

typedef struct {
  GtkWidget *dlg, *mod[4], *keyl, *warn, *cmd;
  char *key; /* sin modificadores */
  const void *skip;
} Capture;
static char *cap_combo(Capture *c) {
  if (!c->key) return NULL;
  GString *s = g_string_new(NULL);
  for (int i = 0; i < 4; i++)
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c->mod[i]))) g_string_append_printf(s, "%c-", "WCAS"[i]);
  g_string_append(s, c->key);
  return g_string_free(s, FALSE);
}
static void cap_check(Capture *c) {
  char *k = cap_combo(c), *lbl = k ? kb_label(k) : g_strdup("Press the keys...");
  gtk_button_set_label(GTK_BUTTON(c->keyl), lbl);
  Base *bo = NULL;
  const char *msg = "", *who = k ? key_user(k, c->skip, &bo, NULL) : NULL;
  gboolean ok = k != NULL;
  char *tmp = NULL;
  if (k && strlen(k) == 1) { msg = "Add Super, Ctrl or Alt: a single letter would block typing."; ok = FALSE; }
  else if (bo) { msg = tmp = g_strdup_printf("Already used by \"%s\". Change that one first or pick another combination.", who); ok = FALSE; }
  else if (who) msg = tmp = g_strdup_printf("Now used by: %s. It will be replaced.", who);
  if (c->cmd && !*gtk_entry_get_text(GTK_ENTRY(c->cmd))) ok = FALSE;
  gtk_label_set_text(GTK_LABEL(c->warn), msg);
  gtk_dialog_set_response_sensitive(GTK_DIALOG(c->dlg), GTK_RESPONSE_ACCEPT, ok);
  g_free(tmp); g_free(lbl); g_free(k);
}
static void cap_changed(GtkWidget *w, Capture *c) { cap_check(c); }
static gboolean cap_press(GtkWidget *w, GdkEventKey *e, Capture *c) {
  if (c->cmd && gtk_widget_has_focus(c->cmd)) return FALSE; /* escribiendo el comando */
  guint v = 0;
  gdk_keymap_translate_keyboard_state(gdk_keymap_get_for_display(gdk_display_get_default()), e->hardware_keycode, 0, e->group, &v, NULL, NULL, NULL);
  if (!v) v = e->keyval;
  guint st = e->state & (GDK_SUPER_MASK | GDK_MOD4_MASK | GDK_CONTROL_MASK | GDK_MOD1_MASK | GDK_SHIFT_MASK);
  GtkWidget *save = gtk_dialog_get_widget_for_response(GTK_DIALOG(c->dlg), GTK_RESPONSE_ACCEPT);
  if (!st && (e->keyval == GDK_KEY_Return || e->keyval == GDK_KEY_KP_Enter) && gtk_widget_has_focus(save)) {
    gtk_dialog_response(GTK_DIALOG(c->dlg), GTK_RESPONSE_ACCEPT);
    return TRUE;
  }
  if (!st && (e->keyval == GDK_KEY_Escape || e->keyval == GDK_KEY_Tab || e->keyval == GDK_KEY_Return || e->keyval == GDK_KEY_KP_Enter)) return FALSE;
  if (e->is_modifier || (v >= GDK_KEY_Shift_L && v <= GDK_KEY_Hyper_R) || v == GDK_KEY_ISO_Level3_Shift) return TRUE;
  const char *n = gdk_keyval_name(v);
  if (!n || !kb_valid(n)) return TRUE;
  g_free(c->key);
  c->key = g_strdup(n);
  if (st) { /* sin modificadores pulsados se respetan las casillas marcadas a mano */
    gboolean on[4] = {st & (GDK_SUPER_MASK | GDK_MOD4_MASK), st & GDK_CONTROL_MASK, st & GDK_MOD1_MASK, st & GDK_SHIFT_MASK};
    for (int i = 0; i < 4; i++) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c->mod[i]), on[i] != 0);
  }
  cap_check(c);
  if (gtk_widget_get_sensitive(save)) gtk_widget_grab_focus(save); /* Enter guarda */
  return TRUE;
}
static void app_picked(GtkComboBox *b, GtkEntry *e) {
  const char *id = gtk_combo_box_get_active_id(b);
  if (id) gtk_entry_set_text(e, id);
}
static gint app_cmp(gconstpointer a, gconstpointer b) {
  return g_utf8_collate(g_app_info_get_display_name((GAppInfo *)a), g_app_info_get_display_name((GAppInfo *)b));
}
/* devuelve la combinacion elegida (o NULL si se cancela); con command != NULL pide tambien que abrir */
char *capture_dialog(GtkWidget *parent, const char *title, const void *skip, char **command) {
  Capture c = {.skip = skip};
  c.dlg = gtk_dialog_new_with_buttons(title, GTK_WINDOW(gtk_widget_get_toplevel(parent)), GTK_DIALOG_MODAL, "Cancel", GTK_RESPONSE_CANCEL, "Save",
                                      GTK_RESPONSE_ACCEPT, NULL);
  GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(c.dlg));
  gtk_box_set_spacing(GTK_BOX(box), 10);
  gtk_container_set_border_width(GTK_CONTAINER(box), 16);
  if (command) {
    GtkWidget *apps = gtk_combo_box_text_new();
    c.cmd = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(c.cmd), "Command, e.g. firefox --private-window");
    GList *l = g_list_sort(g_app_info_get_all(), app_cmp);
    for (GList *i = l; i; i = i->next) {
      const char *x = g_app_info_get_commandline(i->data);
      if (!x || !g_app_info_should_show(i->data)) continue;
      GString *s = g_string_new(NULL); /* quitar %u, %F... */
      for (; *x; x++) { if (*x == '%' && x[1]) x++; else g_string_append_c(s, *x); }
      g_strstrip(s->str);
      gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(apps), s->str, g_app_info_get_display_name(i->data));
      g_string_free(s, TRUE);
    }
    g_list_free_full(l, g_object_unref);
    g_signal_connect(apps, "changed", G_CALLBACK(app_picked), c.cmd);
    g_signal_connect(c.cmd, "changed", G_CALLBACK(cap_changed), &c);
    gtk_box_pack_start(GTK_BOX(box), gtk_label_new("Choose an app, or type a command"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), apps, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), c.cmd, FALSE, FALSE, 0);
  }
  c.keyl = gtk_button_new_with_label(""); /* con el foco aqui se captura lo que pulses */
  gtk_widget_set_size_request(c.keyl, -1, 48);
  gtk_box_pack_start(GTK_BOX(box), c.keyl, FALSE, FALSE, 6);
  GtkWidget *hint = gtk_label_new("If pressing a combination does its old action instead, tick the boxes and press only the key.");
  gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE);
  gtk_label_set_max_width_chars(GTK_LABEL(hint), 46);
  gtk_style_context_add_class(gtk_widget_get_style_context(hint), "dim");
  gtk_box_pack_start(GTK_BOX(box), hint, FALSE, FALSE, 0);
  GtkWidget *mods = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
  const char *mn[4] = {"Super", "Ctrl", "Alt", "Shift"};
  for (int i = 0; i < 4; i++) {
    c.mod[i] = gtk_check_button_new_with_label(mn[i]);
    gtk_widget_set_can_focus(c.mod[i], FALSE);
    g_signal_connect(c.mod[i], "toggled", G_CALLBACK(cap_changed), &c);
    gtk_box_pack_start(GTK_BOX(mods), c.mod[i], FALSE, FALSE, 0);
  }
  gtk_widget_set_halign(mods, GTK_ALIGN_CENTER);
  gtk_box_pack_start(GTK_BOX(box), mods, FALSE, FALSE, 0);
  c.warn = gtk_label_new(NULL);
  gtk_label_set_line_wrap(GTK_LABEL(c.warn), TRUE);
  gtk_label_set_max_width_chars(GTK_LABEL(c.warn), 46);
  gtk_box_pack_start(GTK_BOX(box), c.warn, FALSE, FALSE, 0);
  gtk_window_set_default_size(GTK_WINDOW(c.dlg), 420, -1);
  g_signal_connect(c.dlg, "key-press-event", G_CALLBACK(cap_press), &c);
  gtk_widget_show_all(c.dlg);
  if (!command) gtk_widget_grab_focus(c.keyl);
  cap_check(&c);
  char *r = NULL;
  if (gtk_dialog_run(GTK_DIALOG(c.dlg)) == GTK_RESPONSE_ACCEPT) {
    r = cap_combo(&c);
    if (command) { *command = g_strdup(gtk_entry_get_text(GTK_ENTRY(c.cmd))); g_strdelimit(*command, "\t\r\n", ' '); }
  }
  gtk_widget_destroy(c.dlg);
  g_free(c.key);
  return r;
}
