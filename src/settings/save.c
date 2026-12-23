/* settings/save.c: leer y guardar settings.ini (cfg_*); corre "apply" si hace falta */
#include "settings/settings.h"

GKeyFile *cfg_file;
char *ini_path, *cfg_dir;
guint cfg_save_id;
gboolean cfg_need_apply;

/* ---------- guardar ---------- */
gboolean cfg_save(gpointer u) {
  cfg_save_id = 0;
  char *old = NULL, *bak = g_strconcat(ini_path, ".bak", NULL); /* respaldo: la version anterior queda en settings.ini.bak */
  if (g_file_get_contents(ini_path, &old, NULL, NULL) && *old)
    g_file_set_contents_full(bak, old, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, NULL);
  g_free(old); g_free(bak);
  g_autofree char *data = g_key_file_to_data(cfg_file, NULL, NULL);
  g_autoptr(GError) error = NULL;
  if (!g_file_set_contents_full(ini_path, data, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, &error)) {
    GtkWidget *msg = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE,
                                            "Could not save settings: %s", error->message);
    gtk_dialog_run(GTK_DIALOG(msg));
    gtk_widget_destroy(msg);
    return G_SOURCE_REMOVE;
  }
  if (cfg_need_apply) {
    char *a = g_build_filename(cfg_dir, "apply", NULL);
    char *v[] = {a, NULL};
    g_spawn_async(NULL, v, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL);
    g_free(a);
    cfg_need_apply = FALSE;
  }
  return G_SOURCE_REMOVE;
}
void cfg_changed(gboolean apply) {
  cfg_need_apply |= apply;
  if (cfg_save_id) g_source_remove(cfg_save_id);
  cfg_save_id = g_timeout_add(350, cfg_save, NULL);
}
char *cfg_str(const char *g, const char *k, const char *def) {
  char *v = g_key_file_get_string(cfg_file, g, k, NULL);
  if (v && *v) return v;
  g_free(v);
  return g_strdup(def);
}
gboolean cfg_bool(const char *g, const char *k, gboolean def) {
  char *v = g_key_file_get_string(cfg_file, g, k, NULL);
  gboolean r = def;
  if (v && (!g_ascii_strcasecmp(v, "true") || !g_ascii_strcasecmp(v, "yes") || !strcmp(v, "1"))) r = TRUE;
  if (v && (!g_ascii_strcasecmp(v, "false") || !g_ascii_strcasecmp(v, "no") || !strcmp(v, "0"))) r = FALSE;
  g_free(v);
  return r;
}
int cfg_int(const char *g, const char *k, int def) {
  char *v = g_key_file_get_string(cfg_file, g, k, NULL);
  gint64 parsed;
  int r = v && g_ascii_string_to_signed(v, 10, G_MININT, G_MAXINT, &parsed, NULL) ? (int)parsed : def;
  g_free(v);
  return r;
}
Key *cfg_key(const char *g, const char *k, gboolean apply) {
  Key *x = g_new(Key, 1);
  x->group = g; x->key = k; x->apply = apply;
  return x;
}
