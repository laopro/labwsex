/* settings/mice.c: ajustes del mouse y del touchpad; como XFCE, arriba se elige el aparato y abajo sale solo lo suyo */
#include "settings/settings.h"

/* cada mouse con ajustes propios es un grupo "mouse:NOMBRE" de settings.ini; lo que no tenga (o este vacio) lo toma de [mouse] */
#define OWN "mouse:"
#define PAD_ID "]" /* el touchpad en la lista: ningun aparato se puede llamar asi */
static const char *const KEYS[] = {"speed", "acceleration", "scroll", "natural_scroll", "left_handed"};
#define WORD (8 * (int)sizeof(long))

static gboolean bit(const char *line, int n) { /* "B: KEY=ff0000 0 0": palabras en hexadecimal, la mas alta primero */
  const char *eq = line ? strchr(line, '=') : NULL;
  if (!eq) return FALSE;
  g_auto(GStrv) w = g_strsplit(eq + 1, " ", -1);
  int len = (int)g_strv_length(w);
  if (len && !*w[len - 1]) len--; /* el kernel puede dejar un espacio al final */
  int i = len - 1 - n / WORD;
  return i >= 0 && (g_ascii_strtoull(w[i], NULL, 16) >> (n % WORD)) & 1;
}
enum { OTHER, MOUSE, TOUCHPAD };
static int kind_of(char **l) { /* se mueve en X y Y y tiene boton izquierdo; las pantallas tactiles y las plumas no cuentan */
  const char *rel = NULL, *abs = NULL, *key = NULL;
  for (; *l; l++) {
    if (g_str_has_prefix(*l, "B: REL=")) rel = *l;
    if (g_str_has_prefix(*l, "B: ABS=")) abs = *l;
    if (g_str_has_prefix(*l, "B: KEY=")) key = *l;
  }
  gboolean moves = (bit(rel, 0) && bit(rel, 1)) || (bit(abs, 0) && bit(abs, 1));
  if (!moves || !bit(key, 0x110) || bit(key, 0x140)) return OTHER; /* BTN_LEFT, BTN_TOOL_PEN */
  return bit(key, 0x145) ? TOUCHPAD : bit(key, 0x14a) ? OTHER : MOUSE; /* BTN_TOOL_FINGER, BTN_TOUCH */
}
static void add_name(GPtrArray *v, const char *name) {
  if (*name && !strpbrk(name, "[]") && g_utf8_validate(name, -1, NULL) && !g_ptr_array_find_with_equal_func(v, name, g_str_equal, NULL))
    g_ptr_array_add(v, g_strdup(name));
}
static gboolean custom(GKeyFile *f, const char *g) {
  if (!g_str_has_prefix(g, OWN)) return FALSE;
  for (size_t i = 0; i < G_N_ELEMENTS(KEYS); i++) {
    g_autofree char *v = g_key_file_get_string(f, g, KEYS[i], NULL);
    if (v && *v) return TRUE;
  }
  return FALSE;
}
/* conectados, y los que ya tienen ajustes aunque ahora no esten */
static GPtrArray *mice(gboolean *pad) {
  GPtrArray *v = g_ptr_array_new_with_free_func(g_free);
  g_autofree char *t = NULL;
  g_file_get_contents("/proc/bus/input/devices", &t, NULL, NULL);
  g_auto(GStrv) devs = g_strsplit(t ? t : "", "\n\n", -1);
  for (char **d = devs; *d; d++) {
    g_auto(GStrv) l = g_strsplit(*d, "\n", -1);
    for (char **n = l; *n; n++) {
      char *end = g_str_has_prefix(*n, "N: Name=\"") ? strrchr(*n, '"') : NULL;
      int kind = end && end >= *n + 9 ? kind_of(l) : OTHER;
      *pad |= kind == TOUCHPAD;
      if (kind != MOUSE) continue;
      *end = 0;
      add_name(v, *n + 9);
    }
  }
  g_auto(GStrv) groups = g_key_file_get_groups(cfg_file, NULL);
  for (char **g = groups; *g; g++) if (custom(cfg_file, *g)) add_name(v, *g + strlen(OWN));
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
    if (!custom(f, *g)) continue;
    double sp = number(f, *g, "speed", number(f, "touchpad", "speed", 0)), sc = number(f, *g, "scroll", 1);
    char speed[G_ASCII_DTOSTR_BUF_SIZE], scroll[G_ASCII_DTOSTR_BUF_SIZE];
    g_ascii_formatd(speed, sizeof speed, "%.2f", CLAMP(sp, -1, 1));
    g_ascii_formatd(scroll, sizeof scroll, "%.2f", CLAMP(sc, 0.1, 10));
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
static void picked(GtkComboBox *c, gpointer u);
static void touchpad_rows(void) {
  GtkWidget *mac = ui_switch(rows, "Mac-style clicks", "Press to click, press with two fingers to right click. Taps and the right corner are off",
                             "touchpad", "mac_clicks", FALSE, TRUE);
  GtkWidget *tap = ui_switch(rows, "Tap to click", NULL, "touchpad", "tap", TRUE, TRUE);
  g_object_bind_property(mac, "active", tap, "sensitive", G_BINDING_SYNC_CREATE | G_BINDING_INVERT_BOOLEAN);
  ui_switch(rows, "Natural scrolling", "Content moves with your fingers", "touchpad", "natural_scroll", TRUE, TRUE);
  ui_switch(rows, "Turn off touchpad while typing", "Leave off to move and type at the same time (games)", "touchpad", "disable_while_typing", FALSE, TRUE);
  ui_slider(rows, "Pointer speed", NULL, "touchpad", "speed", g_strdup("0"), -1, 1, 0.1);
  ui_slider(rows, "Scrolling speed", "How far two fingers move the page", "touchpad", "scroll", g_strdup("1.0"), 0.2, 2, 0.1);
}
static gboolean refill(gpointer combo) { picked(combo, NULL); return G_SOURCE_REMOVE; }
static void reset(GtkButton *b, gpointer combo) {
  g_autofree char *g = g_strconcat(OWN, gtk_combo_box_get_active_id(combo), NULL);
  for (size_t i = 0; i < G_N_ELEMENTS(KEYS); i++) cfg_set(g, KEYS[i], "", TRUE);
  g_idle_add(refill, combo); /* fuera de la senal del boton, que se borra */
}
static void mouse_rows(const char *name, GtkComboBox *combo) {
  g_autofree char *group = *name ? g_strconcat(OWN, name, NULL) : g_strdup("mouse");
  const char *g = g_intern_string(group); /* las filas se quedan con el puntero */
  g_autofree char *pad = cfg_str("touchpad", "speed", "0");
  ui_slider(rows, "Pointer speed", NULL, g, "speed", cfg_str("mouse", "speed", pad), -1, 1, 0.1);
  ui_switch(rows, "Mouse acceleration", "Off is better for games: the pointer moves the same at any speed", g, "acceleration",
            cfg_bool("mouse", "acceleration", FALSE), TRUE);
  ui_slider(rows, "Scrolling speed", "How far each step of the wheel moves the page", g, "scroll", cfg_str("mouse", "scroll", "1.0"), 0.2, 3, 0.1);
  ui_switch(rows, "Reverse scrolling", "The wheel moves the page the other way", g, "natural_scroll", cfg_bool("mouse", "natural_scroll", FALSE), TRUE);
  ui_switch(rows, "Left-handed", "Swaps the left and right buttons", g, "left_handed", cfg_bool("mouse", "left_handed", FALSE), TRUE);
  if (*name) ui_row(rows, "Reset this device", "Back to the settings of all mice", ui_small_button("Reset", NULL, G_CALLBACK(reset), combo));
}
static void picked(GtkComboBox *c, gpointer u) {
  g_list_free_full(gtk_container_get_children(GTK_CONTAINER(rows)), (GDestroyNotify)gtk_widget_destroy);
  const char *id = gtk_combo_box_get_active_id(c);
  if (!strcmp(id, PAD_ID)) touchpad_rows(); else mouse_rows(id, c);
  gtk_widget_show_all(rows);
}
void mouse_section(GtkWidget *b) {
  gboolean pad = FALSE;
  g_autoptr(GPtrArray) v = mice(&pad);
  ui_section(b, "Mouse & touchpad");
  GtkWidget *c = gtk_combo_box_text_new();
  gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), "", "All mice");
  if (pad) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), PAD_ID, "Touchpad");
  for (guint i = 0; i < v->len; i++) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), v->pdata[i], v->pdata[i]);
  ui_row(b, "Device", "What you change below is only for this one", c);
  rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_box_pack_start(GTK_BOX(b), rows, FALSE, FALSE, 0);
  g_signal_connect(c, "changed", G_CALLBACK(picked), NULL);
  gtk_combo_box_set_active(GTK_COMBO_BOX(c), 0);
}
