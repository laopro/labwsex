/* settings/window.c: ventana de Settings: categorias (CATS), barra lateral y cambio de pagina */
#include "settings/settings.h"

/* cada pagina se arma la primera vez que se ve: abrir Settings es rapido y usa menos memoria */
GtkWidget *main_win;

/* ---------- inicio y categorias (Configuracion de Windows 10) ---------- */
typedef struct { const char *name, *icon; } PageInfo;
typedef struct { const char *name, *desc, *icon; PageInfo pg[6]; } Cat;
static const Cat CATS[] = {
  {"System", "", "computer-symbolic",
   {{"Display", "video-display-symbolic"}, {"Sound", "audio-volume-high-symbolic"}, {"Notifications", "preferences-system-notifications-symbolic"},
    {"Power", "system-shutdown-symbolic"}, {"Clipboard", "edit-paste-symbolic"}, {"About", "help-about-symbolic"}}},
  {"Devices", "", "input-keyboard-symbolic",
   {{"Bluetooth", "bluetooth-active-symbolic"}, {"Keyboard & mouse", "input-mouse-symbolic"},
       {"Shortcuts", "preferences-desktop-keyboard-shortcuts-symbolic"}, {"Printers", "printer-symbolic"}}},
  {"Network & Internet", "", "network-wireless-symbolic", {{"Network", "network-wireless-symbolic"}}},
  {"Personalization", "", "preferences-desktop-wallpaper-symbolic",
   {{"Personalization", "preferences-desktop-wallpaper-symbolic"}, {"Taskbar", "focus-windows-symbolic"}, {"Start menu", "view-app-grid-symbolic"}}},
  {"Apps", "", "preferences-desktop-apps-symbolic", {{"Default apps", "application-x-executable-symbolic"}, {"Startup apps", "system-run-symbolic"}}},
  {"Time & Language", "", "preferences-system-time-symbolic", {{"Date & time", "preferences-system-time-symbolic"}}},
};
#define NCATS (int)(sizeof CATS / sizeof *CATS)/* palabras para el buscador del inicio */
const char *const FIND[][2] = {
    {"Startup apps", "login sign in startup authentication polkit admin inicio"},
    {"Printers", "printer cups print queue impresora"},
    {"Display", "screen screenshot capture folder text size font monitor resolution scale refresh night brightness pantalla"},
    {"Power", "sleep battery screen lock hibernate suspend energia"},
    {"Notifications", "do not disturb alerts avisos"},
    {"Clipboard", "copy paste history portapapeles"},
    {"About", "version memory system update"},
    {"Keyboard & mouse", "touchpad layout language speed scroll teclado raton"},
    {"Shortcuts", "keys hotkeys atajos"},
    {"Personalization", "background wallpaper colors accent theme icons cursor lock fondo"},
    {"Taskbar",
     "bar window thumbnails previews clock tray icons bluetooth battery barra ram cpu memory network temperature ghz speed meter monitor temperatura"},
    {"Start menu", "start apps pinned inicio"},
    {"Default apps", "browser terminal files editor video music aplicaciones predeterminadas"},
    {"Sound", "audio volume speakers headphones microphone output input sonido volumen audifonos microfono"},
    {"Bluetooth", "devices pair headphones mouse audifonos emparejar dispositivos"},
    {"Network", "wifi wi-fi internet wireless ethernet password red contrasena"},
    {"Date & time", "clock time zone ntp hora fecha zona reloj"},
};
GtkStack *pages;
GtkListBox *side;
char *search_query; /* lo escrito en el buscador (minusculas) */
/* al buscar solo quedan las paginas que coinciden (sin los titulos de categoria) */
static gboolean side_filter(GtkListBoxRow *r, gpointer u) {
  const char *p = g_object_get_data(G_OBJECT(r), "page");
  return p ? page_matches(p) : !search_query || !*search_query;
}
static void select_page(const char *name) {
  for (int i = 0;; i++) {
    GtkListBoxRow *r = gtk_list_box_get_row_at_index(side, i);
    if (!r) break;
    const char *p = g_object_get_data(G_OBJECT(r), "page");
    if (p && !strcmp(p, name)) { gtk_list_box_select_row(side, r); break; }
  }
}
void open_page(const char *name) {
  if (!gtk_stack_get_child_by_name(pages, name)) return;
  gtk_stack_set_visible_child_name(pages, name);
  build_visible(pages);
  select_page(name);
}
static void side_pick(GtkListBox *lb, GtkListBoxRow *r, gpointer u) {
  const char *p = r ? g_object_get_data(G_OBJECT(r), "page") : NULL;
  if (p) open_page(p);
}
GtkWidget *side_build(void) {
  GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_style_context_add_class(gtk_widget_get_style_context(v), "nav");
  gtk_widget_set_size_request(v, 250, -1);
  GtkWidget *e = gtk_search_entry_new();
  gtk_entry_set_placeholder_text(GTK_ENTRY(e), "Find a setting (Ctrl+F)");
  g_signal_connect(main_win, "key-press-event", G_CALLBACK(find_setting), e);
  gtk_widget_set_margin_start(e, 14); gtk_widget_set_margin_end(e, 14);
  gtk_widget_set_margin_top(e, 14); gtk_widget_set_margin_bottom(e, 6);
  g_signal_connect(e, "search-changed", G_CALLBACK(search_changed), NULL);
  g_signal_connect(e, "activate", G_CALLBACK(search_go), NULL);
  gtk_box_pack_start(GTK_BOX(v), e, FALSE, FALSE, 0);
  side = GTK_LIST_BOX(gtk_list_box_new());
  gtk_list_box_set_filter_func(side, side_filter, NULL, NULL);
  g_signal_connect(side, "row-activated", G_CALLBACK(side_pick), NULL);
  for (int c = 0; c < NCATS; c++) {
    GtkWidget *hd = gtk_label_new(CATS[c].name), *r = gtk_list_box_row_new();
    gtk_label_set_xalign(GTK_LABEL(hd), 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(hd), "navhead");
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(r), FALSE);
    gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(r), FALSE);
    gtk_container_add(GTK_CONTAINER(r), hd);
    gtk_list_box_insert(side, r, -1);
    for (int i = 0; i < 6 && CATS[c].pg[i].name; i++) {
      r = gtk_list_box_row_new();
      gtk_container_add(GTK_CONTAINER(r), icon_label(CATS[c].pg[i].icon, CATS[c].pg[i].name, 16));
      g_object_set_data(G_OBJECT(r), "page", (gpointer)CATS[c].pg[i].name);
      gtk_list_box_insert(side, r, -1);
    }
  }
  GtkWidget *sc = gtk_scrolled_window_new(NULL, NULL);
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_container_add(GTK_CONTAINER(sc), GTK_WIDGET(side));
  gtk_box_pack_start(GTK_BOX(v), sc, TRUE, TRUE, 0);
  return v;
}

void remember_size(GtkWidget *win, gpointer data) {
  if (gtk_window_is_maximized(GTK_WINDOW(win))) return;
  int w, h;
  gtk_window_get_size(GTK_WINDOW(win), &w, &h);
  g_autofree char *path = g_build_filename(cfg_dir, "settings-size", NULL);
  g_autofree char *size = g_strdup_printf("%d %d", w, h);
  g_file_set_contents(path, size, -1, NULL);
}
static void choose_page(GtkButton *button, gpointer data) {
  g_autofree char *self = g_file_read_link("/proc/self/exe", NULL);
  const char *v[] = {self, data, NULL};
  g_spawn_async(NULL, (char **)v, NULL, 0, NULL, NULL, NULL, NULL);
}
void welcome(void) {
  g_autofree char *pending = g_build_filename(g_get_user_data_dir(), "labwc-ligero", "welcome-pending", NULL);
  const char *pages[] = {"Keyboard & mouse", "Display", "Default apps", "Shortcuts"};
  GtkWidget *d = gtk_dialog_new_with_buttons("Welcome to labwsex", NULL, 0, "Skip", GTK_RESPONSE_CANCEL, "Done", GTK_RESPONSE_OK, NULL);
  GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(d));
  gtk_container_set_border_width(GTK_CONTAINER(box), 20);
  gtk_box_set_spacing(GTK_BOX(box), 12);
  gtk_box_pack_start(GTK_BOX(box), gtk_label_new("Press Win and type to search. Win + I opens Settings."), FALSE, FALSE, 0);
  for (int i = 0; i < 4; i++) {
    GtkWidget *btn = gtk_button_new_with_label(i == 1 ? "Display, resolution and text size" : pages[i]);
    gtk_box_pack_start(GTK_BOX(box), btn, FALSE, FALSE, 0);
    g_signal_connect(btn, "clicked", G_CALLBACK(choose_page), (gpointer)pages[i]);
  }
  const char *tools[] = {"thunar", "gio", "grim", "wl-copy", "wlr-randr", "pactl", "nmcli", "bluetoothctl"};
  GString *missing = g_string_new("");
  for (size_t i = 0; i < G_N_ELEMENTS(tools); i++) {
    g_autofree char *path = g_find_program_in_path(tools[i]);
    if (!path) g_string_append_printf(missing, "%s%s", missing->len ? ", " : "Missing tools — ", tools[i]);
  }
  if (missing->len) {
    GtkWidget *msg = gtk_label_new(missing->str);
    gtk_label_set_line_wrap(GTK_LABEL(msg), TRUE);
    gtk_box_pack_start(GTK_BOX(box), msg, FALSE, FALSE, 0);
  }
  g_string_free(missing, TRUE);
  gtk_widget_show_all(d);
  gtk_dialog_run(GTK_DIALOG(d));
  gtk_widget_destroy(d);
  g_unlink(pending);
}
