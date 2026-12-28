/* settings/search.c: buscador de Settings */
#include "settings/settings.h"

gboolean page_matches(GtkListBoxRow *row) {
  const char *name = g_object_get_data(G_OBJECT(row), "page");
  if (!name) return FALSE;
  const char *keywords = g_object_get_data(G_OBJECT(row), "words");
  g_autofree char *all = g_strdup_printf("%s %s", name, keywords), *hay = g_utf8_casefold(all, -1);
  g_auto(GStrv) words = g_strsplit_set(search_query, " \t", -1);
  for (int i = 0; words[i]; i++) if (!strstr(hay, words[i])) return FALSE;
  return TRUE;
}
void search_changed(GtkSearchEntry *e, gpointer u) {
  g_free(search_query);
  search_query = g_utf8_casefold(gtk_entry_get_text(GTK_ENTRY(e)), -1);
  if (!*search_query) gtk_entry_set_icon_from_icon_name(GTK_ENTRY(e), GTK_ENTRY_ICON_SECONDARY, "system-search-symbolic"); /* GTK deja solo la x */
  side_sync();
}
void home_typed(GtkEditable *e, gpointer u) { /* escribir en la portada: sigue en la barra lateral, con los resultados */
  g_autofree char *text = g_strdup(gtk_entry_get_text(GTK_ENTRY(e)));
  if (!*text) return;
  gtk_entry_set_text(side_search, text);
  search_changed(GTK_SEARCH_ENTRY(side_search), NULL); /* sin esperar: ya se tiene que ver para darle el teclado */
  gtk_entry_grab_focus_without_selecting(side_search);
  gtk_editable_set_position(GTK_EDITABLE(side_search), -1);
  gtk_entry_set_text(GTK_ENTRY(e), "");
}
static void search_go(void) { /* Enter: la primera que coincide */
  search_changed(GTK_SEARCH_ENTRY(side_search), NULL); /* GTK avisa un poco despues de escribir */
  if (!*search_query) return;
  for (int i = 0;; i++) {
    GtkListBoxRow *r = gtk_list_box_get_row_at_index(side, i);
    if (!r) break;
    if (page_matches(r)) { open_page(g_object_get_data(G_OBJECT(r), "page")); break; }
  }
}
gboolean find_setting(GtkWidget *win, GdkEventKey *event, gpointer search) {
  if (!gtk_widget_get_mapped(search)) search = home_search;
  if ((event->state & GDK_CONTROL_MASK) && event->keyval == GDK_KEY_f) {
    gtk_widget_grab_focus(search);
    gtk_editable_select_region(GTK_EDITABLE(search), 0, -1);
    return TRUE;
  }
  if ((event->keyval == GDK_KEY_Return || event->keyval == GDK_KEY_KP_Enter) && gtk_widget_has_focus(GTK_WIDGET(side_search))) {
    search_go();
    return TRUE;
  }
  if (event->keyval == GDK_KEY_Escape && gtk_widget_has_focus(search)) {
    gtk_entry_set_text(GTK_ENTRY(search), "");
    gtk_widget_grab_focus(gtk_widget_get_mapped(GTK_WIDGET(side)) ? GTK_WIDGET(side) : GTK_WIDGET(home_search));
    return TRUE;
  }
  return FALSE;
}
