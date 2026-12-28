/* settings/window.c: ventana de Settings: tabla de paginas (PAGES), barra lateral y cambio de pagina */
#include "settings/settings.h"

GtkWidget *main_win;
static GtkStack *pages;
GtkListBox *side;
GtkEntry *side_search;
static GtkWidget *nav;
static const char *group = ""; /* categoria a la vista */
char *search_query; /* lo escrito en el buscador (minusculas) */

/* todas las paginas, en el orden de la barra lateral; words: lo que encuentra el buscador, ademas del nombre */
static const struct { const char *group, *name, *icon; void (*build)(GtkWidget *); const char *words, *title; } PAGES[] = {
  {"System", "Display", "video-display-symbolic", pg_display,
   "screen screenshot capture folder monitor resolution scale refresh night brightness pantalla"},
  {"System", "Sound", "audio-volume-high-symbolic", pg_sound, "audio volume speakers headphones microphone output input sonido volumen audifonos microfono"},
  {"System", "Notifications", "preferences-system-notifications-symbolic", pg_notifications, "do not disturb alerts avisos"},
  {"System", "Power", "system-shutdown-symbolic", pg_power, "sleep battery screen lock hibernate suspend lid saver mode charge limit dim energia"},
  {"System", "Clipboard", "edit-paste-symbolic", pg_clipboard, "copy paste history portapapeles"},
  {"System", "About", "help-about-symbolic", pg_about, "version memory system update"},
  {"Devices", "Bluetooth", "bluetooth-active-symbolic", pg_bluetooth, "devices pair headphones mouse audifonos emparejar dispositivos",
   "Bluetooth & other devices"},
  {"Devices", "Keyboard & mouse", "input-mouse-symbolic", pg_keyboard_mouse, "touchpad layout language speed scroll device left handed teclado raton zurdo"},
  {"Devices", "Shortcuts", "preferences-desktop-keyboard-shortcuts-symbolic", pg_shortcuts, "keys hotkeys atajos"},
  {"Devices", "Printers", "printer-symbolic", pg_printers, "printer cups print queue impresora"},
  {"Network & Internet", "Network", "network-wireless-symbolic", pg_network, "wifi wi-fi internet wireless ethernet password red contrasena",
   "Network & Internet"},
  {"Personalization", "Personalization", "preferences-desktop-wallpaper-symbolic", pg_personalization,
   "background wallpaper colors accent theme icons cursor lock alt tab alt+tab switch windows fondo ventanas"},
  {"Personalization", "Taskbar", "focus-windows-symbolic", pg_taskbar,
   "bar window thumbnails previews clock tray icons small bluetooth battery barra ram cpu memory network temperature ghz speed meter monitor temperatura"},
  {"Personalization", "Start menu", "view-app-grid-symbolic", pg_start_menu, "start apps pinned inicio"},
  {"Apps", "Default apps", "application-x-executable-symbolic", pg_default_apps, "browser terminal files editor video music aplicaciones predeterminadas"},
  {"Apps", "Startup apps", "system-run-symbolic", pg_startup, "login sign in startup authentication polkit admin inicio"},
  {"Time & Language", "Date & time", "preferences-system-time-symbolic", pg_datetime, "clock time zone ntp hora fecha zona reloj"},
};
static void page_add(int i) {
  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
  gtk_widget_set_margin_top(box, 18); gtk_widget_set_margin_bottom(box, 18);
  GtkWidget *h = gtk_label_new(PAGES[i].title ? PAGES[i].title : PAGES[i].name);
  gtk_style_context_add_class(gtk_widget_get_style_context(h), "title");
  gtk_label_set_xalign(GTK_LABEL(h), 0);
  gtk_box_pack_start(GTK_BOX(box), h, FALSE, FALSE, 4);
  GtkWidget *sc = gtk_scrolled_window_new(NULL, NULL);
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
  gtk_container_add(GTK_CONTAINER(sc), box);
  g_object_set_data(G_OBJECT(sc), "box", box);
  g_object_set_data(G_OBJECT(sc), "build", PAGES[i].build);
  g_object_set_data(G_OBJECT(box), "rebuild", PAGES[i].build);
  gtk_stack_add_named(pages, sc, PAGES[i].name);
}
/* cada pagina se arma la primera vez que se ve: abrir Settings es rapido y usa menos memoria */
static void build_visible(void) {
  GtkWidget *sc = gtk_stack_get_visible_child(pages);
  void (*build)(GtkWidget *) = sc ? g_object_get_data(G_OBJECT(sc), "build") : NULL;
  if (!build) return;
  g_object_set_data(G_OBJECT(sc), "build", NULL);
  cfg_reload();
  build(g_object_get_data(G_OBJECT(sc), "box"));
  gtk_widget_show_all(sc);
}
/* la categoria de la pagina abierta; al buscar, las paginas de todas que coinciden (sin titulo) */
static gboolean side_filter(GtkListBoxRow *r, gpointer u) {
  if (search_query && *search_query) return page_matches(r);
  return !strcmp(g_object_get_data(G_OBJECT(r), "group"), group);
}
/* en la portada no hay barra lateral, salvo al buscar */
void side_sync(void) {
  gtk_list_box_invalidate_filter(side);
  gtk_widget_set_visible(nav, g_strcmp0(gtk_stack_get_visible_child_name(pages), "Home") || (search_query && *search_query));
}
void open_page(const char *name) {
  GtkWidget *sc = gtk_stack_get_child_by_name(pages, name);
  if (!sc) return;
  gtk_stack_set_visible_child_name(pages, name);
  build_visible();
  GtkListBoxRow *row = g_object_get_data(G_OBJECT(sc), "row");
  if (row) {
    group = g_object_get_data(G_OBJECT(row), "group");
    gtk_list_box_select_row(side, row);
  }
  gtk_entry_set_text(side_search, ""); /* encontrada: se ve su categoria */
  side_sync();
  if (!strcmp(name, "Home")) gtk_widget_grab_focus(GTK_WIDGET(home_search));
}
static void side_pick(GtkListBox *lb, GtkListBoxRow *r, gpointer u) {
  const char *p = r ? g_object_get_data(G_OBJECT(r), "page") : NULL;
  if (p) open_page(p);
}
static void go_home(GtkButton *b, gpointer u) { open_page("Home"); }
static GtkWidget *side_build(void) {
  GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_style_context_add_class(gtk_widget_get_style_context(v), "nav");
  gtk_widget_set_size_request(v, 320, -1);
  GtkWidget *home = gtk_button_new();
  gtk_container_add(GTK_CONTAINER(home), icon_label("go-home-symbolic", "Home", 16));
  gtk_style_context_add_class(gtk_widget_get_style_context(home), "home");
  g_signal_connect(home, "clicked", G_CALLBACK(go_home), NULL);
  gtk_box_pack_start(GTK_BOX(v), home, FALSE, FALSE, 0);
  GtkWidget *e = gtk_search_entry_new();
  side_search = GTK_ENTRY(e);
  gtk_entry_set_icon_from_icon_name(side_search, GTK_ENTRY_ICON_PRIMARY, NULL); /* la lupa, a la derecha */
  gtk_entry_set_icon_from_icon_name(side_search, GTK_ENTRY_ICON_SECONDARY, "system-search-symbolic");
  gtk_entry_set_placeholder_text(GTK_ENTRY(e), "Find a setting");
  g_signal_connect(main_win, "key-press-event", G_CALLBACK(find_setting), e);
  gtk_widget_set_margin_start(e, 14); gtk_widget_set_margin_end(e, 14);
  gtk_widget_set_margin_top(e, 6); gtk_widget_set_margin_bottom(e, 6);
  g_signal_connect(e, "search-changed", G_CALLBACK(search_changed), NULL);
  gtk_box_pack_start(GTK_BOX(v), e, FALSE, FALSE, 0);
  side = GTK_LIST_BOX(gtk_list_box_new());
  gtk_list_box_set_filter_func(side, side_filter, NULL, NULL);
  g_signal_connect(side, "row-activated", G_CALLBACK(side_pick), NULL);
  for (size_t i = 0; i < G_N_ELEMENTS(PAGES); i++) {
    GtkWidget *r;
    if (!i || strcmp(PAGES[i].group, PAGES[i - 1].group)) { /* empieza otra categoria: su titulo */
      GtkWidget *hd = gtk_label_new(PAGES[i].group);
      gtk_label_set_xalign(GTK_LABEL(hd), 0);
      gtk_style_context_add_class(gtk_widget_get_style_context(hd), "navhead");
      r = gtk_list_box_row_new();
      gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(r), FALSE);
      gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(r), FALSE);
      gtk_container_add(GTK_CONTAINER(r), hd);
      g_object_set_data(G_OBJECT(r), "group", (gpointer)PAGES[i].group);
      gtk_list_box_insert(side, r, -1);
    }
    r = gtk_list_box_row_new();
    gtk_container_add(GTK_CONTAINER(r), icon_label(PAGES[i].icon, PAGES[i].name, 16));
    g_object_set_data(G_OBJECT(gtk_stack_get_child_by_name(pages, PAGES[i].name)), "row", r);
    g_object_set_data(G_OBJECT(r), "words", (gpointer)PAGES[i].words);
    g_object_set_data(G_OBJECT(r), "page", (gpointer)PAGES[i].name);
    g_object_set_data(G_OBJECT(r), "group", (gpointer)PAGES[i].group);
    gtk_list_box_insert(side, r, -1);
  }
  GtkWidget *sc = gtk_scrolled_window_new(NULL, NULL);
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_container_add(GTK_CONTAINER(sc), GTK_WIDGET(side));
  gtk_box_pack_start(GTK_BOX(v), sc, TRUE, TRUE, 0);
  return v;
}

static void remember_size(GtkWidget *win, gpointer data) {
  if (gtk_window_is_maximized(GTK_WINDOW(win))) return;
  int w, h;
  gtk_window_get_size(GTK_WINDOW(win), &w, &h);
  g_autofree char *path = g_build_filename(cfg_dir, "settings-size", NULL);
  g_autofree char *size = g_strdup_printf("%d %d", w, h);
  g_file_set_contents(path, size, -1, NULL);
}
/* tamano de la ultima vez, sin pasarse de la pantalla */
static void restore_size(void) {
  GdkMonitor *monitor = gdk_display_get_monitor(gdk_display_get_default(), 0);
  GdkRectangle area = {0, 0, 1132, 804};
  if (monitor) gdk_monitor_get_workarea(monitor, &area);
  g_autofree char *path = g_build_filename(cfg_dir, "settings-size", NULL), *size = NULL;
  int w, h;
  if (!g_file_get_contents(path, &size, NULL, NULL) || sscanf(size, "%5d %5d", &w, &h) != 2 || w < 480 || h < 320) { w = 1100; h = 740; }
  gtk_window_set_default_size(GTK_WINDOW(main_win), MIN(w, MAX(1, area.width - 32)), MIN(h, MAX(1, area.height - 64)));
}
static gboolean page_got(GIOChannel *ch, GIOCondition cond, gpointer u) {
  g_autofree char *line = NULL;
  if (g_io_channel_read_line(ch, &line, NULL, NULL, NULL) == G_IO_STATUS_NORMAL) open_page(g_strchomp(line));
  return G_SOURCE_CONTINUE;
}
static char *page_fifo(void) { return g_build_filename(g_get_user_runtime_dir(), "labwc-settings.fifo", NULL); }
gboolean page_send(const char *name) { /* a la ventana abierta; FALSE: no hay */
  g_autofree char *path = page_fifo(), *line = g_strconcat(name, "\n", NULL);
  int fd = open(path, O_WRONLY | O_NONBLOCK | O_CLOEXEC); /* sin nadie que lea, falla */
  if (fd < 0) return FALSE;
  gboolean ok = write(fd, line, strlen(line)) > 0;
  close(fd);
  return ok;
}
static void page_listen(void) {
  g_autofree char *path = page_fifo();
  g_unlink(path);
  int fd = mkfifo(path, 0600) ? -1 : open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) return;
  GIOChannel *ch = g_io_channel_unix_new(fd);
  g_io_add_watch(ch, G_IO_IN, page_got, NULL);
}
/* la rueda siempre mueve la pagina: GTK cambiaba el valor del menu, la barra o el numero que quedara bajo el raton */
static gboolean wheel_pass(GtkWidget *w, GdkEventScroll *e) { return FALSE; }
static void wheel_only_scrolls(void) {
  const GType types[] = {GTK_TYPE_COMBO_BOX, GTK_TYPE_COMBO_BOX_TEXT, GTK_TYPE_APP_CHOOSER_BUTTON, GTK_TYPE_SCALE, GTK_TYPE_SPIN_BUTTON};
  for (guint i = 0; i < G_N_ELEMENTS(types); i++) GTK_WIDGET_CLASS(g_type_class_ref(types[i]))->scroll_event = wheel_pass;
}
void window_open(const char *page) {
  wheel_only_scrolls();
  page_listen();
  main_win = gtk_window_new(GTK_WINDOW_TOPLEVEL); /* sin icono propio: en Wayland no se usa y GTK lo cargaria en cinco tamanos */
  gtk_window_set_title(GTK_WINDOW(main_win), "Settings");
  restore_size();
  g_signal_connect(main_win, "destroy", G_CALLBACK(remember_size), NULL);
  g_signal_connect(main_win, "destroy", G_CALLBACK(gtk_main_quit), NULL);
  pages = GTK_STACK(gtk_stack_new());
  gtk_stack_set_transition_type(pages, GTK_STACK_TRANSITION_TYPE_NONE);
  gtk_stack_set_homogeneous(pages, FALSE);
  for (size_t i = 0; i < G_N_ELEMENTS(PAGES); i++) page_add(i);
  gtk_stack_add_named(pages, home_build(), "Home");
  GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  nav = side_build();
  gtk_box_pack_start(GTK_BOX(h), nav, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(h), GTK_WIDGET(pages), TRUE, TRUE, 0);
  gtk_container_add(GTK_CONTAINER(main_win), h);
  gtk_widget_show_all(main_win);
  open_page(page && gtk_stack_get_child_by_name(pages, page) ? page : "Home");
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
    GtkWidget *btn = gtk_button_new_with_label(i == 1 ? "Display and resolution" : pages[i]);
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
