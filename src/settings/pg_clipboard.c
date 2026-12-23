/* settings/pg_clipboard.c: pagina Clipboard */
#include "settings/settings.h"

static void clear_clip(GtkButton *b, gpointer u) {
  GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(gtk_widget_get_toplevel(GTK_WIDGET(b))), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_OK_CANCEL,
                                        "Clear the clipboard history?");
  gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "Pinned items are kept.");
  if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
    run_sh("cliphist wipe");
    char *t = g_build_filename(g_get_user_cache_dir(), "labwc-clip", NULL);
    GDir *dir = g_dir_open(t, 0, NULL);
    const char *n;
    while (dir && (n = g_dir_read_name(dir))) { char *f = g_build_filename(t, n, NULL); g_unlink(f); g_free(f); }
    if (dir) g_dir_close(dir);
    g_free(t);
  }
  gtk_widget_destroy(d);
}

void pg_clipboard(GtkWidget *b) {
  ui_switch(b, "Keep history after restarting", "Text and pictures stay in Win + V", "clipboard", "keep_after_restart", TRUE, FALSE);
  ui_spin(b, "Items to remember", NULL, "clipboard", "max_items", 25, 5, 200, FALSE);
  ui_switch(b, "Paste automatically", "Choosing an item in Win + V pastes it right away", "clipboard", "auto_paste", TRUE, FALSE);
  ui_spin(b, "Items shown in Win + V", "Rows visible before scrolling", "clipboard", "rows", 8, 4, 14, FALSE);
  ui_button(b, "Clear history", "Pinned items are kept", "Clear", G_CALLBACK(clear_clip));
}
