/* settings/mice.c: ajustes del mouse, para todos o para uno en especial (como XFCE: arriba se elige el aparato) */
#include "settings/settings.h"

/* cada mouse con ajustes propios es un grupo "mouse:NOMBRE" de settings.ini; lo que no tenga lo toma de [mouse] */
#define OWN "mouse:"
#define WORD (8 * (int)sizeof(long))

static gboolean bit(const char *line, int n) { /* "B: KEY=ff0000 0 0": palabras en hexadecimal, la mas alta primero */
  const char *eq = line ? strchr(line, '=') : NULL;
  if (!eq) return FALSE;
  g_auto(GStrv) w = g_strsplit(g_strstrip(g_strdelimit(g_strdup(eq + 1), "\n", ' ')), " ", -1);
  int i = (int)g_strv_length(w) - 1 - n / WORD;
  return i >= 0 && (g_ascii_strtoull(w[i], NULL, 16) >> (n % WORD)) & 1;
}
static gboolean is_mouse(char **l) { /* se mueve en X y Y, tiene boton izquierdo y no es para tocar ni una pluma */
  const char *rel = NULL, *abs = NULL, *key = NULL;
  for (; *l; l++) {
    if (g_str_has_prefix(*l, "B: REL=")) rel = *l;
    if (g_str_has_prefix(*l, "B: ABS=")) abs = *l;
    if (g_str_has_prefix(*l, "B: KEY=")) key = *l;
  }
  gboolean moves = (bit(rel, 0) && bit(rel, 1)) || (bit(abs, 0) && bit(abs, 1));
  return moves && bit(key, 0x110) && !bit(key, 0x140) && !bit(key, 0x145) && !bit(key, 0x14a); /* BTN_LEFT, PEN, FINGER, TOUCH */
}
static void add_name(GPtrArray *v, const char *name) {
  if (*name && !strpbrk(name, "[]") && g_utf8_validate(name, -1, NULL) && !g_ptr_array_find_with_equal_func(v, name, g_str_equal, NULL))
    g_ptr_array_add(v, g_strdup(name));
}
/* conectados, y los que ya tienen ajustes aunque ahora no esten */
static GPtrArray *mice(void) {
  GPtrArray *v = g_ptr_array_new_with_free_func(g_free);
  g_autofree char *t = NULL;
  g_file_get_contents("/proc/bus/input/devices", &t, NULL, NULL);
  g_auto(GStrv) devs = g_strsplit(t ? t : "", "\n\n", -1);
  for (char **d = devs; *d; d++) {
    g_auto(GStrv) l = g_strsplit(*d, "\n", -1);
    for (char **n = l; *n; n++) {
      char *end = g_str_has_prefix(*n, "N: Name=\"") ? strrchr(*n, '"') : NULL;
      if (!end || end < *n + 9 || !is_mouse(l)) continue;
      *end = 0;
      add_name(v, *n + 9);
    }
  }
  g_auto(GStrv) groups = g_key_file_get_groups(cfg_file, NULL);
  for (char **g = groups; *g; g++) if (g_str_has_prefix(*g, OWN) && cfg_bool(*g, "own", FALSE)) add_name(v, *g + strlen(OWN));
  return v;
}

/* ---------- rc.xml: labwc no mezcla categorias, asi que cada aparato lleva todos sus ajustes ---------- */
static double number(GKeyFile *f, const char *g, const char *k, double def) {
  g_autofree char *v = g_key_file_get_string(f, g, k, NULL);
  return v && *v ? g_ascii_strtod(v, NULL) : g_strcmp0(g, "mouse") ? number(f, "mouse", k, def) : def;
}
static gboolean yes(GKeyFile *f, const char *g, const char *k) {
  g_autofree char *v = g_key_file_get_string(f, g, k, NULL);
  return v && *v ? !strcmp(v, "true") : g_strcmp0(g, "mouse") ? yes(f, "mouse", k) : FALSE;
}
char *mice_apply(const char *dir, char *rc) { /* antes de </libinput>, que apply acaba de escribir */
  g_autofree char *path = g_build_filename(dir, "settings.ini", NULL);
  g_autoptr(GKeyFile) f = g_key_file_new();
  char *at = strstr(rc, "</libinput>");
  if (!at || !g_key_file_load_from_file(f, path, G_KEY_FILE_NONE, NULL)) return rc;
  while (at > rc && at[-1] == ' ') at--;
  g_autoptr(GString) add = g_string_new(NULL);
  g_auto(GStrv) groups = g_key_file_get_groups(f, NULL);
  for (char **g = groups; *g; g++) {
    if (!g_str_has_prefix(*g, OWN) || !yes(f, *g, "own")) continue;
    char speed[G_ASCII_DTOSTR_BUF_SIZE], scroll[G_ASCII_DTOSTR_BUF_SIZE];
    g_ascii_formatd(speed, sizeof speed, "%.2f", CLAMP(number(f, *g, "speed", number(f, "touchpad", "speed", 0)), -1, 1));
    g_ascii_formatd(scroll, sizeof scroll, "%.2f", CLAMP(number(f, *g, "scroll", 1), 0.1, 10));
    g_autofree char *name = g_markup_escape_text(*g + strlen(OWN), -1);
    g_string_append_printf(add, "    <device category=\"%s\"><accelProfile>%s</accelProfile><pointerSpeed>%s</pointerSpeed><naturalScroll>%s</naturalScroll>"
                           "<leftHanded>%s</leftHanded><scrollFactor>%s</scrollFactor></device>\n", name, yes(f, *g, "acceleration") ? "adaptive" : "flat",
                           speed, yes(f, *g, "natural_scroll") ? "yes" : "no", yes(f, *g, "left_handed") ? "yes" : "no", scroll);
  }
  if (!add->len) return rc;
  g_autofree char *tail = g_strdup(at);
  *at = 0;
  char *n = g_strconcat(rc, add->str, tail, NULL);
  g_free(rc);
  return n;
}

/* ---------- pagina ---------- */
static GtkWidget *rows; /* los ajustes del aparato elegido */
static void rows_fill(const char *name) {
  g_list_free_full(gtk_container_get_children(GTK_CONTAINER(rows)), (GDestroyNotify)gtk_widget_destroy);
  const char *g = "mouse";
  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  if (*name) {
    g_autofree char *group = g_strconcat(OWN, name, NULL);
    g = g_intern_string(group); /* las filas se quedan con el puntero */
    GtkWidget *own = ui_switch(rows, "Use different settings for this device", "Off: the same as all mice", g, "own", FALSE, TRUE);
    g_object_bind_property(own, "active", box, "sensitive", G_BINDING_SYNC_CREATE);
  }
  gtk_box_pack_start(GTK_BOX(rows), box, FALSE, FALSE, 0);
  g_autofree char *pad = cfg_str("touchpad", "speed", "0"), *speed = cfg_str("mouse", "speed", pad);
  ui_slider(box, "Pointer speed", NULL, g, "speed", g_strdup(speed), -1, 1, 0.1);
  ui_switch(box, "Mouse acceleration", "Off is better for games: the pointer moves the same at any speed", g, "acceleration",
            cfg_bool("mouse", "acceleration", FALSE), TRUE);
  ui_slider(box, "Scrolling speed", "How far each step of the wheel moves the page", g, "scroll", cfg_str("mouse", "scroll", "1.0"), 0.2, 3, 0.1);
  ui_switch(box, "Reverse scrolling", "The wheel moves the page the other way", g, "natural_scroll", cfg_bool("mouse", "natural_scroll", FALSE), TRUE);
  ui_switch(box, "Left-handed", "Swaps the left and right buttons", g, "left_handed", cfg_bool("mouse", "left_handed", FALSE), TRUE);
  gtk_widget_show_all(rows);
}
static void picked(GtkComboBox *c, gpointer u) { rows_fill(gtk_combo_box_get_active_id(c)); }
void mouse_section(GtkWidget *b) {
  ui_section(b, "Mouse");
  GtkWidget *c = gtk_combo_box_text_new();
  gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), "", "All mice");
  g_autoptr(GPtrArray) v = mice();
  for (guint i = 0; i < v->len; i++) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), v->pdata[i], v->pdata[i]);
  gtk_combo_box_set_active(GTK_COMBO_BOX(c), 0);
  ui_row(b, "Device", "Choose one to give it its own settings", c);
  rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_box_pack_start(GTK_BOX(b), rows, FALSE, FALSE, 0);
  rows_fill("");
  g_signal_connect(c, "changed", G_CALLBACK(picked), NULL);
}
