/* settings/pg_apps.c: pagina Default apps (y la terminal) */
#include "settings/settings.h"

typedef struct { const char *title, *type; const char *const *all; } AppKind;
static const char *const WEB[] = {"x-scheme-handler/http", "x-scheme-handler/https", "text/html", NULL};
static const char *const DIRS[] = {"inode/directory", NULL};
static const char *const TXT[] = {"text/plain", "text/markdown", "application/json", "application/x-yaml", "application/xml", "text/x-csrc",
                                  "text/x-python", "text/x-shellscript", "application/x-shellscript", "text/x-log", "application/toml", NULL};
static const char *const ARC[] = {"application/zip", "application/x-7z-compressed", "application/vnd.rar", "application/x-tar",
                                  "application/x-compressed-tar", "application/x-xz-compressed-tar", "application/x-zstd-compressed-tar", NULL};
static const char *const IMG[] = {"image/png", "image/jpeg", "image/gif", "image/webp", "image/bmp", "image/svg+xml", NULL};
static const char *const VID[] = {"video/mp4", "video/x-matroska", "video/webm", "video/quicktime", "video/x-msvideo", NULL};
static const char *const AUD[] = {"audio/mpeg", "audio/flac", "audio/ogg", "audio/x-wav", "audio/mp4", NULL};
static const char *const PDF[] = {"application/pdf", NULL};
static const AppKind KINDS[] = {{"Web browser", "x-scheme-handler/https", WEB}, {"Files", "inode/directory", DIRS}, {"Text editor", "text/plain", TXT},
                                {"Pictures", "image/png", IMG}, {"Videos", "video/mp4", VID}, {"Music", "audio/mpeg", AUD},
                                {"PDF documents", "application/pdf", PDF},
                                {"Compressed files", "application/zip", ARC}};
static char *mime_path(void) { return g_build_filename(g_get_user_config_dir(), "labwc-mimeapps.list", NULL); }
static void on_app(GtkAppChooserButton *b, const AppKind *k) {
  GAppInfo *a = gtk_app_chooser_get_app_info(GTK_APP_CHOOSER(b));
  if (!a) return;
  char *p = mime_path();
  GKeyFile *m = g_key_file_new();
  g_key_file_load_from_file(m, p, G_KEY_FILE_KEEP_COMMENTS, NULL);
  GPtrArray *types = g_ptr_array_new();
  for (int i = 0; k->all[i]; i++) g_ptr_array_add(types, (gpointer)k->all[i]);
  /* fotos, videos, musica y texto: tambien todo lo demas de ese grupo que la app diga abrir */
  const char *slash = strchr(k->type, '/'), **sup = g_app_info_get_supported_types(a);
  if (sup && (g_str_has_prefix(k->type, "image/") || g_str_has_prefix(k->type, "video/") || g_str_has_prefix(k->type, "audio/") ||
      g_str_has_prefix(k->type, "text/")))
    for (int i = 0; sup[i]; i++)
      if (!strncmp(sup[i], k->type, slash - k->type + 1) && strcmp(sup[i], "text/html")) g_ptr_array_add(types, (gpointer)sup[i]);
  for (guint i = 0; i < types->len; i++) {
    const char *type = g_ptr_array_index(types, i);
    /* el elegido primero; los anteriores quedan de respaldo */
    char *old = g_key_file_get_string(m, "Default Applications", type, NULL), *v;
    v = old && *old ? g_strdup_printf("%s;%s", g_app_info_get_id(a), old) : g_strdup(g_app_info_get_id(a));
    char **parts = g_strsplit(v, ";", -1);
    GString *s = g_string_new(NULL);
    GHashTable *seen = g_hash_table_new(g_str_hash, g_str_equal);
    for (int j = 0; parts[j]; j++)
      if (*parts[j] && !g_hash_table_contains(seen, parts[j])) { g_hash_table_add(seen, parts[j]); g_string_append_printf(s, "%s;", parts[j]); }
    g_key_file_set_string(m, "Default Applications", type, s->str);
    g_hash_table_unref(seen); g_string_free(s, TRUE); g_strfreev(parts); g_free(old); g_free(v);
  }
  g_ptr_array_free(types, TRUE);
  g_key_file_save_to_file(m, p, NULL);
  g_key_file_free(m); g_free(p); g_object_unref(a);
}
/* terminal: no hay un tipo de archivo para ella, asi que se listan las apps de la categoria TerminalEmulator */
static void on_term(GtkComboBox *c, gpointer u) {
  const char *id = gtk_combo_box_get_active_id(c);
  if (id) { g_key_file_set_string(cfg_file, "apps", "terminal", id); cfg_changed(FALSE); }
}
static void term_row(GtkWidget *box) {
  GtkListStore *ls = gtk_list_store_new(3, G_TYPE_STRING, G_TYPE_ICON, G_TYPE_STRING); /* comando, icono, nombre */
  GList *all = g_app_info_get_all();
  for (GList *l = all; l; l = l->next) {
    GDesktopAppInfo *a = l->data;
    const char *cat = g_desktop_app_info_get_categories(a), *ex = g_app_info_get_commandline(l->data);
    if (!cat || !strstr(cat, "TerminalEmulator") || !ex || !g_app_info_should_show(l->data)) continue;
    GString *cmd = g_string_new(NULL); /* sin los codigos %f %U */
    for (const char *s = ex; *s; s++) if (*s == '%' && s[1]) s++; else g_string_append_c(cmd, *s);
    gtk_list_store_insert_with_values(ls, NULL, -1, 0, g_strstrip(cmd->str), 1, g_app_info_get_icon(l->data), 2, g_app_info_get_display_name(l->data), -1);
    g_string_free(cmd, TRUE);
  }
  g_list_free_full(all, g_object_unref);
  GtkWidget *c = gtk_combo_box_new_with_model(GTK_TREE_MODEL(ls));
  g_object_unref(ls);
  gtk_combo_box_set_id_column(GTK_COMBO_BOX(c), 0);
  GtkCellRenderer *ic = gtk_cell_renderer_pixbuf_new(), *tx = gtk_cell_renderer_text_new();
  g_object_set(tx, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
  gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(c), ic, FALSE);
  gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(c), tx, TRUE);
  gtk_cell_layout_set_attributes(GTK_CELL_LAYOUT(c), ic, "gicon", 1, NULL);
  gtk_cell_layout_set_attributes(GTK_CELL_LAYOUT(c), tx, "text", 2, NULL);
  char *cur = cfg_str("apps", "terminal", "foot");
  if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(c), cur)) gtk_combo_box_set_active(GTK_COMBO_BOX(c), 0);
  g_free(cur);
  gtk_widget_set_size_request(c, 240, -1);
  g_signal_connect(c, "changed", G_CALLBACK(on_term), NULL);
  ui_row(box, "Terminal", NULL, c);
}
static void apps_page(GtkWidget *box) {
  char *p = mime_path();
  GKeyFile *m = g_key_file_new();
  g_key_file_load_from_file(m, p, 0, NULL);
  for (size_t i = 0; i < G_N_ELEMENTS(KINDS); i++) {
    GtkWidget *b = gtk_app_chooser_button_new(KINDS[i].type);
    char *cur = g_key_file_get_string(m, "Default Applications", KINDS[i].type, NULL);
    if (cur) { /* mostrar el que se usa en labwc */
      char **ids = g_strsplit(cur, ";", -1);
      for (int j = 0; ids[j]; j++) {
        GDesktopAppInfo *a = *ids[j] ? g_desktop_app_info_new(ids[j]) : NULL;
        if (a) {
          GtkTreeModel *tm = gtk_combo_box_get_model(GTK_COMBO_BOX(b));
          GtkTreeIter it;
          gboolean ok = gtk_tree_model_get_iter_first(tm, &it);
          for (int n = 0; ok; n++, ok = gtk_tree_model_iter_next(tm, &it)) {
            GAppInfo *x = NULL;
            gtk_tree_model_get(tm, &it, 0, &x, -1); /* columna 0: GAppInfo */
            if (x && G_IS_APP_INFO(x) && !g_strcmp0(g_app_info_get_id(x), ids[j])) { gtk_combo_box_set_active(GTK_COMBO_BOX(b), n); ok = FALSE; }
            if (x && G_IS_OBJECT(x)) g_object_unref(x);
          }
          g_object_unref(a);
          break;
        }
      }
      g_strfreev(ids);
      g_free(cur);
    }
    gtk_widget_set_size_request(b, 240, -1);
    g_signal_connect(b, "changed", G_CALLBACK(on_app), (gpointer)&KINDS[i]);
    ui_row(box, KINDS[i].title, NULL, b);
    if (i == 1) term_row(box); /* debajo de Files */
  }
  g_key_file_free(m);
  g_free(p);
}

void pg_default_apps(GtkWidget *b) {
  apps_page(b);
}
