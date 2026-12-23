/* settings/share_dialog.c: ventana "que compartir" (OBS, videollamadas) */
#include "settings/settings.h"

/* ---------- que compartir (OBS, videollamadas) ----------
 * xdg-desktop-portal-wlr manda una linea por pantalla o ventana; se devuelve la elegida tal cual. */
static void share_pick(GtkListBox *l, GtkListBoxRow *r, GtkDialog *d) { gtk_dialog_response(d, gtk_list_box_row_get_index(r) + 1); }
void share_dialog(void) {
  GPtrArray *a = g_ptr_array_new_with_free_func(g_free);
  char b[1024];
  while (fgets(b, sizeof b, stdin)) {
    b[strcspn(b, "\n")] = 0;
    if (*b) g_ptr_array_add(a, g_strdup(b));
  }
  if (a->len == 1) puts(a->pdata[0]); /* solo hay una opcion: sin preguntar */
  if (a->len < 2) return;
  GtkWidget *d = gtk_dialog_new_with_buttons("Share your screen", NULL, 0, "Cancel", GTK_RESPONSE_CANCEL, NULL);
  GtkWidget *l = gtk_list_box_new(), *sw = gtk_scrolled_window_new(NULL, NULL);
  gtk_list_box_set_selection_mode(GTK_LIST_BOX(l), GTK_SELECTION_NONE);
  for (guint i = 0; i < a->len; i++) {
    const char *s = a->pdata[i];
    gboolean win = g_str_has_prefix(s, "Window: "), mon = g_str_has_prefix(s, "Monitor: ");
    char *name = g_strdup(win ? s + 8 : mon ? s + 9 : s);
    char *p = win ? g_strrstr(name, " (") : NULL; /* el identificador interno no se muestra */
    if (p) *p = 0;
    GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *t = gtk_label_new(name);
    gtk_label_set_xalign(GTK_LABEL(t), 0);
    gtk_label_set_ellipsize(GTK_LABEL(t), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(t), 50);
    gtk_box_pack_start(GTK_BOX(h), gtk_image_new_from_icon_name(win ? "window-new" : "video-display", GTK_ICON_SIZE_DND), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), t, TRUE, TRUE, 0);
    g_object_set(h, "margin", 10, NULL);
    gtk_container_add(GTK_CONTAINER(l), h);
    g_free(name);
  }
  g_signal_connect(l, "row-activated", G_CALLBACK(share_pick), d);
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(sw), TRUE);
  gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(sw), 420);
  gtk_container_add(GTK_CONTAINER(sw), l);
  gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))), sw, TRUE, TRUE, 0);
  gtk_window_set_default_size(GTK_WINDOW(d), 460, -1);
  gtk_window_set_position(GTK_WINDOW(d), GTK_WIN_POS_CENTER);
  gtk_widget_show_all(d);
  gtk_widget_grab_focus(GTK_WIDGET(gtk_list_box_get_row_at_index(GTK_LIST_BOX(l), 0)));
  int r = gtk_dialog_run(GTK_DIALOG(d));
  if (r > 0 && r <= (int)a->len) puts(a->pdata[r - 1]);
}
