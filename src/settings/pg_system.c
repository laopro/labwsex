/* settings/pg_system.c: pagina About: memoria, version, actualizar y restaurar */
#include "settings/settings.h"

static long kb_to_text(const char *path, const char *field) {
  char *s = NULL;
  long v = 0;
  if (g_file_get_contents(path, &s, NULL, NULL)) { char *p = strstr(s, field); if (p) v = atol(p + strlen(field)); }
  g_free(s);
  return v;
}
static long bar_kb(void) { /* PSS de la barra y su vigilante */
  GDir *d = g_dir_open("/proc", 0, NULL);
  const char *n;
  long sum = 0;
  while (d && (n = g_dir_read_name(d))) {
    if (n[0] < '1' || n[0] > '9') continue;
    g_autofree char *c = g_strdup_printf("/proc/%s/comm", n), *f = g_strdup_printf("/proc/%s/smaps_rollup", n), *s = NULL;
    if (g_file_get_contents(c, &s, NULL, NULL) && !strcmp(g_strstrip(s), "labwc-shell")) sum += kb_to_text(f, "\nPss:");
  }
  if (d) g_dir_close(d);
  return sum;
}
static char *memory_text(void) {
  long total = kb_to_text("/proc/meminfo", "MemTotal:"), avail = kb_to_text("/proc/meminfo", "MemAvailable:");
  const char *pid = g_getenv("LABWC_PID"); /* el labwc de esta sesion */
  g_autofree char *p = g_strdup_printf("/proc/%s/status", pid ? pid : "0");
  long lab = kb_to_text(p, "RssAnon:") + kb_to_text(p, "RssShmem:"), sh = bar_kb();
  return g_strdup_printf("Desktop: %ld MB (labwc %ld MB, bar %ld MB)\nWhole system: %ld MB used of %ld MB", (lab + sh) / 1024, lab / 1024, sh / 1024,
                         (total - avail) / 1024, total / 1024);
}

/* ---------- restaurar ---------- */
static void rollback_files(GtkButton *b, gpointer data) {
  if (ui_message(GTK_MESSAGE_WARNING, GTK_BUTTONS_OK_CANCEL, "Undo the last installation or update?",
                 "Undoing the first installation removes the installed desktop files. Save your work first.") != GTK_RESPONSE_OK) return;
  g_autofree char *cmd = g_build_filename(g_get_home_dir(), ".local/bin/labwsex", NULL);
  g_autoptr(GError) err = NULL;
  g_autoptr(GSubprocess) proc = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_MERGE, &err, cmd, "rollback", NULL);
  g_autofree char *output = NULL;
  gboolean ok = proc && g_subprocess_communicate_utf8(proc, NULL, NULL, &output, NULL, &err) && g_subprocess_get_successful(proc);
  ui_message(ok ? GTK_MESSAGE_INFO : GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, err ? err->message : output, NULL);
  if (ok) gtk_main_quit();
}
static void reset_all(GtkButton *b, gpointer win) {
  GtkComboBoxText *choice = g_object_get_data(G_OBJECT(b), "choice");
  g_autofree char *group = gtk_combo_box_get_active(GTK_COMBO_BOX(choice)) > 0 ? gtk_combo_box_text_get_active_text(choice) : NULL;
  g_autofree char *prompt = g_strdup_printf("Reset %s to defaults?", group ? group : "all settings");
  if (ui_message(GTK_MESSAGE_QUESTION, GTK_BUTTONS_OK_CANCEL, prompt,
      "Wallpaper, default apps and clipboard history are not changed.") != GTK_RESPONSE_OK) return;
  if (cfg_save_id) { g_source_remove(cfg_save_id); cfg_save(NULL); } /* sin nada pendiente que regrese lo borrado */
  cfg_reload();
  if (group)
    g_key_file_remove_group(cfg_file, group, NULL);
  else {
    g_key_file_free(cfg_file);
    cfg_file = g_key_file_new();
  }
  /* escribe algo para que la barra note el cambio */
  if (!g_key_file_has_group(cfg_file, "appearance")) g_key_file_set_string(cfg_file, "appearance", "accent", "#0078d4");
  cfg_need_apply = TRUE;
  cfg_save(NULL);
  /* reabrir con los valores nuevos */
  char *self = g_file_read_link("/proc/self/exe", NULL);
  char *v[] = {self, NULL};
  g_spawn_async(NULL, v, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL);
  g_free(self);
  gtk_main_quit();
}

void pg_about(GtkWidget *b) {
  char *mt = memory_text();
  GtkWidget *ml = gtk_label_new(mt);
  g_free(mt);
  gtk_label_set_xalign(GTK_LABEL(ml), 0);
  ui_row(b, "Memory", NULL, ml);
  /* version y actualizar (labwsex update en una terminal) */
  char *vf = g_build_filename(g_get_user_config_dir(), "labwc", "VERSION", NULL), *vt = NULL;
  if (g_file_get_contents(vf, &vt, NULL, NULL)) g_strstrip(vt);
  g_free(vf);
  ui_button(b, "Version", vt && *vt ? vt : "Unknown", "Check for updates", G_CALLBACK(update_now));
  g_free(vt);
  g_autofree char *journal = g_build_filename(g_get_user_data_dir(), "labwc-ligero", "previous.json", NULL);
  GtkWidget *undo = ui_button(b, "Previous installation", "Restore desktop files, then sign out", "Undo installation", G_CALLBACK(rollback_files));
  gtk_widget_set_sensitive(undo, g_file_test(journal, G_FILE_TEST_IS_REGULAR));
  GtkWidget *choice = gtk_combo_box_text_new();
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(choice), "All settings");
  g_auto(GStrv) groups = g_key_file_get_groups(cfg_file, NULL);
  for (int i = 0; groups[i]; i++)
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(choice), groups[i]);
  gtk_combo_box_set_active(GTK_COMBO_BOX(choice), 0);
  ui_row(b, "Reset category", "Choose which saved preferences to reset", choice);
  GtkWidget *rb = gtk_button_new_with_label("Restore defaults");
  g_object_set_data(G_OBJECT(rb), "choice", choice);
  g_signal_connect(rb, "clicked", G_CALLBACK(reset_all), main_win);
  ui_row(b, "Restore defaults", "Applies to the selection above", rb);
}
