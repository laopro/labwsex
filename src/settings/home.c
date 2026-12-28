/* settings/home.c: portada de Settings: buscador y una casilla por categoria, como Windows 10 */
#include "settings/settings.h"

GtkEntry *home_search;
/* la casilla abre la primera pagina de su categoria */
static const struct { const char *name, *icon, *text, *page; } TILES[] = {
  {"System", "computer-symbolic", "Display, sound, notifications, power", "Display"},
  {"Devices", "input-keyboard-symbolic", "Bluetooth, printers, mouse, shortcuts", "Bluetooth"},
  {"Network & Internet", "network-wireless-symbolic", "Wi-Fi, wired connection", "Network"},
  {"Personalization", "preferences-desktop-wallpaper-symbolic", "Background, colors, taskbar, Start", "Personalization"},
  {"Apps", "view-app-grid-symbolic", "Default apps, startup apps", "Default apps"},
  {"Time & Language", "preferences-system-time-symbolic", "Date, time zone", "Date & time"},
};
static void tile_open(GtkButton *b, gpointer page) { open_page(page); }
static GtkWidget *text_new(const char *s, const char *class, float x) {
  GtkWidget *l = gtk_label_new(s);
  gtk_label_set_xalign(GTK_LABEL(l), x);
  gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
  gtk_label_set_max_width_chars(GTK_LABEL(l), 24);
  if (class) gtk_style_context_add_class(gtk_widget_get_style_context(l), class);
  return l;
}
static GtkWidget *tile_new(int i) {
  GtkWidget *b = gtk_button_new(), *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14), *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  GtkWidget *im = icon_image(TILES[i].icon, 32);
  gtk_widget_set_valign(im, GTK_ALIGN_START);
  gtk_box_pack_start(GTK_BOX(v), text_new(TILES[i].name, NULL, 0), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(v), text_new(TILES[i].text, "dim", 0), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(h), im, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(h), v, TRUE, TRUE, 0);
  gtk_container_add(GTK_CONTAINER(b), h);
  gtk_style_context_add_class(gtk_widget_get_style_context(b), "tile");
  gtk_widget_set_size_request(b, 260, 84);
  g_signal_connect(b, "clicked", G_CALLBACK(tile_open), (gpointer)TILES[i].page);
  return b;
}
GtkWidget *home_build(void) {
  GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), *flow = gtk_flow_box_new();
  gtk_container_set_border_width(GTK_CONTAINER(v), 24);
  gtk_box_pack_start(GTK_BOX(v), text_new("Settings", "title", .5), FALSE, FALSE, 8);
  home_search = GTK_ENTRY(gtk_entry_new());
  gtk_entry_set_placeholder_text(home_search, "Find a setting");
  gtk_entry_set_icon_from_icon_name(home_search, GTK_ENTRY_ICON_SECONDARY, "system-search-symbolic");
  gtk_widget_set_size_request(GTK_WIDGET(home_search), 350, -1);
  gtk_widget_set_halign(GTK_WIDGET(home_search), GTK_ALIGN_CENTER);
  g_signal_connect(home_search, "changed", G_CALLBACK(home_typed), NULL);
  gtk_box_pack_start(GTK_BOX(v), GTK_WIDGET(home_search), FALSE, FALSE, 0);
  gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow), GTK_SELECTION_NONE);
  gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(flow), TRUE);
  gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(flow), 4);
  gtk_widget_set_halign(flow, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(flow, GTK_ALIGN_START);
  gtk_widget_set_margin_top(flow, 36);
  for (size_t i = 0; i < G_N_ELEMENTS(TILES); i++) {
    gtk_container_add(GTK_CONTAINER(flow), tile_new(i));
    gtk_widget_set_can_focus(GTK_WIDGET(gtk_flow_box_get_child_at_index(GTK_FLOW_BOX(flow), i)), FALSE); /* el foco, al boton */
  }
  gtk_box_pack_start(GTK_BOX(v), flow, FALSE, FALSE, 0);
  GtkWidget *sc = gtk_scrolled_window_new(NULL, NULL);
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_container_add(GTK_CONTAINER(sc), v);
  return sc;
}
