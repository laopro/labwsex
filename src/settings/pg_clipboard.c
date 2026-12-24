/* settings/pg_clipboard.c: pagina Clipboard */
#include "settings/settings.h"

static void clear_clip(GtkButton *b, gpointer u) {
  if (ui_message(GTK_MESSAGE_QUESTION, GTK_BUTTONS_OK_CANCEL, "Clear the clipboard history?", "Pinned items are kept.") != GTK_RESPONSE_OK) return;
  run_sh("cliphist wipe");
}

void pg_clipboard(GtkWidget *b) {
  ui_switch(b, "Keep history after restarting", "Text and pictures stay in Win + V", "clipboard", "keep_after_restart", TRUE, FALSE);
  ui_spin(b, "Items to remember", NULL, "clipboard", "max_items", 25, 5, 200, FALSE);
  ui_switch(b, "Paste automatically", "Choosing an item in Win + V pastes it right away", "clipboard", "auto_paste", TRUE, FALSE);
  ui_spin(b, "Items shown in Win + V", "Rows visible before scrolling", "clipboard", "rows", 8, 4, 14, FALSE);
  ui_button(b, "Clear history", "Pinned items are kept", "Clear", G_CALLBACK(clear_clip));
}
