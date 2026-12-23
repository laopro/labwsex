/* settings/pg_notifications.c: pagina Notifications */
#include "settings/settings.h"

static char *dnd_path(void) { return g_build_filename(g_get_user_runtime_dir(), "labwc-dnd", NULL); }
static void on_dnd(GObject *o, GParamSpec *p) {
  char *f = dnd_path();
  if (gtk_switch_get_active(GTK_SWITCH(o))) g_file_set_contents(f, "", 0, NULL); else g_unlink(f);
  g_free(f);
}

void pg_notifications(GtkWidget *b) {
  ui_spin(b, "History", "Recent notifications to keep (0 disables history)", "notifications", "history", 20, 0, 20, FALSE);
  GtkWidget *entry = gtk_entry_new();
  g_autofree char *apps = cfg_str("notifications", "muted", "");
  gtk_entry_set_max_length(GTK_ENTRY(entry), 63);
  gtk_entry_set_text(GTK_ENTRY(entry), apps);
  gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "Firefox, Discord");
  g_signal_connect(entry, "changed", G_CALLBACK(on_entry_text), cfg_key("notifications", "muted", FALSE));
  ui_row(b, "Mute pop-ups", "App names separated by commas", entry);
  GtkWidget *dnd = gtk_switch_new();
  char *df = dnd_path();
  gtk_switch_set_active(GTK_SWITCH(dnd), g_file_test(df, G_FILE_TEST_EXISTS));
  g_free(df);
  g_signal_connect(dnd, "notify::active", G_CALLBACK(on_dnd), NULL);
  ui_row(b, "Do not disturb", "Notifications go straight to the list", dnd);
  ui_spin(b, "Show notifications for", "Seconds", "notifications", "timeout", 6, 2, 30, FALSE);
  ui_combo(b, "Position", NULL, "notifications", "position", "bottom-right", FALSE, "bottom-right", "Bottom right", "top-right", "Top right", NULL);
}
