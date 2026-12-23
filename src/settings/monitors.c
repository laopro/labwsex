/* settings/monitors.c: leer y cambiar pantallas con wlr-randr */
#include "settings/settings.h"

GPtrArray *monitors;
guint revert_id;
int revert_left;
GtkWidget *revert_dlg;

static char *monitor_cmd(Mon *m, const char *mode, double scale) {
  char s[G_ASCII_DTOSTR_BUF_SIZE];
  g_ascii_formatd(s, sizeof s, "%g", scale);
  return g_strdup_printf("wlr-randr --output %s --mode %s --scale %s", m->name, mode, s);
}
gboolean monitor_set(Mon *m, const char *mode, double scale) {
  char *c = monitor_cmd(m, mode, scale);
  int st = -1;
  g_spawn_command_line_sync(c, NULL, NULL, &st, NULL);
  g_free(c);
  return st == 0;
}
/* archivos monitors y layouts: quita las lineas que stale diga y agrega cmd al final */
void monitor_lines(const char *file, const char *head, gboolean (*stale)(const char *line, const char *tag), const char *tag, const char *cmd) {
  char *p = g_build_filename(cfg_dir, file, NULL), *old = NULL;
  GString *s = g_string_new(head);
  if (g_file_get_contents(p, &old, NULL, NULL)) {
    char **l = g_strsplit(old, "\n", -1);
    for (char **x = l; *x; x++)
      if (g_str_has_prefix(*x, "wlr-randr ") && !stale(*x, tag)) g_string_append_printf(s, "%s\n", *x);
    g_strfreev(l);
  }
  g_string_append_printf(s, "%s\n", cmd);
  g_file_set_contents(p, s->str, -1, NULL);
  g_free(old); g_free(p);
  g_string_free(s, TRUE);
}
static gboolean same_monitor(const char *line, const char *tag) { return strstr(line, tag) != NULL; }
void monitor_save(Mon *m) {
  char *tag = g_strdup_printf("--output %s ", m->name), *c = monitor_cmd(m, m->mode, m->scale);
  monitor_lines("monitors", "#!/bin/sh\n# Pantallas de esta compu (Settings > Display). La barra aplica cada linea al conectarse esa pantalla.\n",
      same_monitor, tag, c);
  g_free(c); g_free(tag);
}
