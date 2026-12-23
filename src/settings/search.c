/* settings/search.c: buscador de Settings y sus palabras */
#include "settings/settings.h"

gboolean page_matches(const char *name) {
  if (!search_query || !*search_query) return TRUE;
  char *n = g_utf8_casefold(name, -1);
  GString *hay = g_string_new(n);
  gboolean ok = TRUE;
  g_free(n);
  for (size_t i = 0; i < G_N_ELEMENTS(FIND); i++)
    if (!strcmp(FIND[i][0], name)) {
      char *kw = g_utf8_casefold(FIND[i][1], -1);
      g_string_append_c(hay, ' ');
      g_string_append(hay, kw);
      g_free(kw);
    }
  g_auto(GStrv) words = g_strsplit_set(search_query, " \t", -1);
  for (int i = 0; words[i]; i++)
    if (!strstr(hay->str, words[i])) ok = FALSE;
  g_string_free(hay, TRUE);
  return ok;
}
void search_changed(GtkSearchEntry *e, gpointer u) {
  g_free(search_query);
  search_query = g_utf8_casefold(gtk_entry_get_text(GTK_ENTRY(e)), -1);
  gtk_list_box_invalidate_filter(side);
}
void search_go(GtkEntry *e, gpointer u) { /* Enter: la primera que coincide */
  for (int i = 0;; i++) {
    GtkListBoxRow *r = gtk_list_box_get_row_at_index(side, i);
    if (!r) break;
    const char *p = g_object_get_data(G_OBJECT(r), "page");
    if (p && page_matches(p)) { open_page(p); break; }
  }
}
gboolean find_setting(GtkWidget *win, GdkEventKey *event, gpointer search) {
  if ((event->state & GDK_CONTROL_MASK) && event->keyval == GDK_KEY_f) {
    gtk_widget_grab_focus(search);
    gtk_editable_select_region(GTK_EDITABLE(search), 0, -1);
    return TRUE;
  }
  if (event->keyval == GDK_KEY_Escape && gtk_widget_has_focus(search)) {
    gtk_entry_set_text(GTK_ENTRY(search), "");
    gtk_widget_grab_focus(GTK_WIDGET(side));
    return TRUE;
  }
  return FALSE;
}
