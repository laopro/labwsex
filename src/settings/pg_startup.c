/* settings/pg_startup.c: pagina Startup apps y abrirlas al iniciar sesion */
#include "settings/settings.h"

/* The startup list contains desktop IDs, never command lines. Only labwc reads it. */
static const char *auth_agent(void) {
  static const char *const agents[] = {
    "/usr/lib/polkit-gnome/polkit-gnome-authentication-agent-1",
    "/usr/libexec/polkit-gnome-authentication-agent-1",
    "/usr/lib/policykit-1-gnome/polkit-gnome-authentication-agent-1",
    "/usr/lib/polkit-kde-authentication-agent-1",
    "/usr/libexec/polkit-kde-authentication-agent-1",
    "/usr/lib/x86_64-linux-gnu/libexec/polkit-kde-authentication-agent-1",
    "/usr/bin/lxqt-policykit-agent", "/usr/bin/mate-polkit", NULL
  };
  for (int i = 0; agents[i]; i++) if (access(agents[i], X_OK) == 0) return agents[i];
  return NULL;
}
void start_session_apps(void) {
  const char *agent = auth_agent();
  if (agent && cfg_bool("startup", "authentication", FALSE)) run_sh(agent);
  g_auto(GStrv) ids = g_key_file_get_string_list(cfg_file, "startup", "apps", NULL, NULL);
  g_autoptr(GHashTable) seen = g_hash_table_new(g_str_hash, g_str_equal);
  for (int i = 0; ids && ids[i]; i++) {
    if (!g_str_has_suffix(ids[i], ".desktop") || strchr(ids[i], '/') || !g_hash_table_add(seen, ids[i])) continue;
    g_autoptr(GDesktopAppInfo) app = g_desktop_app_info_new(ids[i]);
    if (app && !g_desktop_app_info_get_is_hidden(app)) g_app_info_launch(G_APP_INFO(app), NULL, NULL, NULL);
  }
}
static void edit_startup(GtkButton *button, gpointer box) {
  GtkComboBox *picker = g_object_get_data(G_OBJECT(button), "picker");
  const char *id = picker ? gtk_combo_box_get_active_id(picker) : g_object_get_data(G_OBJECT(button), "remove");
  if (!id) return;
  g_auto(GStrv) ids = g_key_file_get_string_list(cfg_file, "startup", "apps", NULL, NULL);
  g_autoptr(GPtrArray) updated = g_ptr_array_new();
  for (int i = 0; ids && ids[i]; i++)
    if (strcmp(ids[i], id)) g_ptr_array_add(updated, ids[i]);
  if (picker) g_ptr_array_add(updated, (gpointer)id);
  if (updated->len) g_key_file_set_string_list(cfg_file, "startup", "apps", (const char *const *)updated->pdata, updated->len);
  else g_key_file_remove_key(cfg_file, "startup", "apps", NULL);
  cfg_changed(FALSE);
  page_refresh(box);
}
static int app_order(gconstpointer a, gconstpointer b) {
  return g_utf8_collate(g_app_info_get_display_name((GAppInfo *)a), g_app_info_get_display_name((GAppInfo *)b));
}
void pg_startup(GtkWidget *b) {
  ui_section(b, "Launch at sign-in");
  ui_text_row(b, "Only applies to labwc. Removing an app here does not uninstall it.");
  g_auto(GStrv) ids = g_key_file_get_string_list(cfg_file, "startup", "apps", NULL, NULL);
  for (int i = 0; ids && ids[i]; i++) {
    g_autoptr(GDesktopAppInfo) app = g_desktop_app_info_new(ids[i]);
    GtkWidget *remove = gtk_button_new_with_label("Remove");
    g_object_set_data_full(G_OBJECT(remove), "remove", g_strdup(ids[i]), g_free);
    g_signal_connect(remove, "clicked", G_CALLBACK(edit_startup), b);
    ui_row(b, app ? g_app_info_get_display_name(G_APP_INFO(app)) : ids[i], app ? NULL : "App unavailable", remove);
  }
  GtkWidget *picker = gtk_combo_box_text_new();
  GList *apps = g_list_sort(g_app_info_get_all(), app_order);
  for (GList *it = apps; it; it = it->next) {
    GAppInfo *a = it->data;
    const char *id = g_app_info_get_id(a);
    if (id && g_app_info_should_show(a) && (!ids || !g_strv_contains((const gchar *const *)ids, id)))
      gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(picker), id, g_app_info_get_display_name(a));
  }
  g_list_free_full(apps, g_object_unref);
  gtk_combo_box_set_active(GTK_COMBO_BOX(picker), 0);
  GtkWidget *add = gtk_button_new_with_label("Add");
  g_object_set_data(G_OBJECT(add), "picker", picker);
  gtk_widget_set_sensitive(add, gtk_combo_box_get_active(GTK_COMBO_BOX(picker)) >= 0);
  g_signal_connect(add, "clicked", G_CALLBACK(edit_startup), b);
  GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_box_pack_start(GTK_BOX(line), picker, TRUE, TRUE, 0);
  gtk_box_pack_end(GTK_BOX(line), add, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(b), line, FALSE, FALSE, 0);
  ui_section(b, "Administrator prompts");
  if (auth_agent())
    ui_switch(b, "Graphical authentication", "Start a polkit agent at sign-in. Leave off if another agent already runs.", "startup", "authentication",
        FALSE, FALSE);
  else ui_text_row(b, "Install a polkit agent such as lxqt-policykit to enable graphical prompts.");
}
