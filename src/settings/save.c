/* settings/save.c: leer y guardar settings.ini (cfg_*); corre "apply" si hace falta */
#include "settings/settings.h"

GKeyFile *cfg_file;
char *ini_path, *cfg_dir;
guint cfg_save_id;
gboolean cfg_need_apply;
static GKeyFile *pending; /* lo cambiado aqui y sin guardar */

/* abre settings.ini; FALSE: no existe o no se entiende (error dice cual), y todo queda de fabrica */
gboolean cfg_open(GError **error) {
  cfg_dir = g_build_filename(g_get_user_config_dir(), "labwc", NULL);
  ini_path = g_build_filename(cfg_dir, "settings.ini", NULL);
  cfg_file = g_key_file_new();
  return g_key_file_load_from_file(cfg_file, ini_path, G_KEY_FILE_KEEP_COMMENTS, error);
}
/* settings.ini danado: pregunta si usar el respaldo o empezar de cero, y aparta el malo. FALSE: no se toco nada */
gboolean cfg_repair(const char *why) {
  g_autofree char *bak = g_strconcat(ini_path, ".bak", NULL);
  g_key_file_free(cfg_file);
  cfg_file = g_key_file_new();
  gboolean valid = g_key_file_load_from_file(cfg_file, bak, G_KEY_FILE_KEEP_COMMENTS, NULL);
  if (ui_message(GTK_MESSAGE_WARNING, GTK_BUTTONS_OK_CANCEL, valid ? "Cannot read settings. Use the last backup?" : "Cannot read settings. Use defaults?",
                 why) != GTK_RESPONSE_OK) return FALSE;
  g_autofree char *copy = g_strdup_printf("%s.damaged-%" G_GINT64_FORMAT, ini_path, g_get_real_time());
  if (g_rename(ini_path, copy) != 0) return FALSE;
  if (!valid) {
    g_key_file_free(cfg_file);
    cfg_file = g_key_file_new();
    g_key_file_set_string(cfg_file, "appearance", "accent", "#0078d4");
  }
  cfg_save(NULL);
  return TRUE;
}

/* ---------- guardar ----------
 * La barra y otra ventana de Settings tambien escriben settings.ini: se guarda solo lo cambiado, sobre lo que haya ahora en el archivo. */
void cfg_reload(void) {
  GKeyFile *now = g_key_file_new();
  if (!g_key_file_load_from_file(now, ini_path, G_KEY_FILE_KEEP_COMMENTS, NULL)) { g_key_file_free(now); return; }
  g_auto(GStrv) groups = pending ? g_key_file_get_groups(pending, NULL) : NULL;
  for (char **g = groups; g && *g; g++) {
    g_auto(GStrv) keys = g_key_file_get_keys(pending, *g, NULL, NULL);
    for (char **k = keys; k && *k; k++) {
      g_autofree char *v = g_key_file_get_value(pending, *g, *k, NULL);
      g_key_file_set_value(now, *g, *k, v);
    }
  }
  g_key_file_free(cfg_file);
  cfg_file = now;
}
gboolean cfg_save(gpointer u) {
  cfg_save_id = 0;
  if (pending) cfg_reload();
  char *old = NULL, *bak = g_strconcat(ini_path, ".bak", NULL); /* respaldo: la version anterior queda en settings.ini.bak */
  if (g_file_get_contents(ini_path, &old, NULL, NULL) && *old)
    g_file_set_contents_full(bak, old, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, NULL);
  g_free(old); g_free(bak);
  g_autofree char *data = g_key_file_to_data(cfg_file, NULL, NULL);
  g_autoptr(GError) error = NULL;
  if (!g_file_set_contents_full(ini_path, data, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, &error)) {
    ui_message(GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "Could not save settings", error->message);
    return G_SOURCE_REMOVE;
  }
  g_clear_pointer(&pending, g_key_file_free);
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
void cfg_set(const char *g, const char *k, const char *v, gboolean apply) {
  if (!pending) pending = g_key_file_new();
  g_key_file_set_string(pending, g, k, v);
  g_key_file_set_string(cfg_file, g, k, v);
  cfg_changed(apply);
}
void cfg_set_int(const char *g, const char *k, int v, gboolean apply) {
  char s[16];
  g_snprintf(s, sizeof s, "%d", v);
  cfg_set(g, k, s, apply);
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
