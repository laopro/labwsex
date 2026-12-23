/* settings/start_button.c: texto e icono del boton de Inicio */
#include "settings/settings.h"

static void start_icon_browse(GtkButton *b, gpointer entry) {
  GtkWidget *d = gtk_file_chooser_dialog_new("Choose Start button icon", NULL, GTK_FILE_CHOOSER_ACTION_OPEN, "Cancel", GTK_RESPONSE_CANCEL,
                                             "Use this icon", GTK_RESPONSE_ACCEPT, NULL);
  GtkFileFilter *f = gtk_file_filter_new();
  gtk_file_filter_set_name(f, "Pictures");
  for (const char *const *e = (const char *const[]){"*.svg", "*.png", "*.jpg", "*.jpeg", "*.SVG", "*.PNG", NULL}; *e; e++) gtk_file_filter_add_pattern(f, *e);
  gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
  gtk_file_chooser_add_shortcut_folder(GTK_FILE_CHOOSER(d), "/usr/share/icons", NULL);
  gtk_window_set_default_size(GTK_WINDOW(d), 800, 520);
  if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
    char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d));
    if (path) gtk_entry_set_text(GTK_ENTRY(entry), path);
    g_free(path);
  }
  gtk_widget_destroy(d);
}
void start_button(GtkWidget *b) {
  GtkWidget *t = ui_entry("bar", "start_text", "Start", "No text", 14);
  ui_row(b, "Start button text", "Leave it empty to show only the icon", t);
  GtkWidget *i = ui_entry("bar", "start_icon", "", "No icon", 18), *br = gtk_button_new_with_label("Browse...");
  g_signal_connect(br, "clicked", G_CALLBACK(start_icon_browse), i);
  ui_row(b, "Start button icon", "A picture (SVG or PNG) or an icon name, like start-here", ui_hbox(i, br));
}
