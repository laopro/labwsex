/* settings/main.c: arranque de labwc-settings y sus modos sin ventana (--find, --title-icons, --restore-trash...) */
#include "settings/settings.h"

int main(int argc, char **argv) {
  if (argc == 3 && !strcmp(argv[1], "--find")) return find_local(argv[2]);
  if (argc >= 4 && !strcmp(argv[1], "--restore-trash")) return restore_files(argc, argv);
  if (argc > 2 && !strcmp(argv[1], "keys")) return keys_apply(argv[2]); /* lo llama apply, sin ventana */
  if (argc > 4 && !strcmp(argv[1], "dim")) return dim_image(argv[2], argv[3], atoi(argv[4]));
  if (argc == 4 && !strcmp(argv[1], "--title-icons")) { g_setenv("GIO_USE_VFS", "local", TRUE); return title_icons(argv[2], argv[3]); }
  if (argc == 2 && !strcmp(argv[1], "--startup")) {
    g_autofree char *ini = g_build_filename(g_get_user_config_dir(), "labwc", "settings.ini", NULL);
    cfg_file = g_key_file_new();
    if (g_key_file_load_from_file(cfg_file, ini, G_KEY_FILE_NONE, NULL)) start_session_apps();
    g_key_file_free(cfg_file);
    return 0;
  }
  g_set_prgname("labwc-settings");
  gtk_init(&argc, &argv);
  if (argc == 2 && !strcmp(argv[1], "--welcome")) {
    welcome();
    return 0;
  }
  if (argc == 2 && !strcmp(argv[1], "--empty-trash")) return confirm_empty();
  if (argc > 1 && !strcmp(argv[1], "share")) { /* lo llama el portal de captura de pantalla */
    g_object_set(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", TRUE, NULL);
    cfg_file = g_key_file_new();
    char *ini = g_build_filename(g_get_user_config_dir(), "labwc", "settings.ini", NULL);
    g_key_file_load_from_file(cfg_file, ini, G_KEY_FILE_NONE, NULL);
    g_free(ini);
    theme_load();
    share_dialog();
    return 0;
  }
  if (argc > 1 && !strcmp(argv[1], "wallpaper")) { /* solo el selector de fondo (menu del escritorio) */
    g_object_set(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", TRUE, NULL);
    cfg_dir = g_build_filename(g_get_user_config_dir(), "labwc", NULL);
    cfg_file = g_key_file_new();
    char *ini = g_build_filename(cfg_dir, "settings.ini", NULL);
    g_key_file_load_from_file(cfg_file, ini, G_KEY_FILE_NONE, NULL);
    g_free(ini);
    theme_load();
    wallpaper_dialog();
    return 0;
  }
  cfg_dir = g_build_filename(g_get_user_config_dir(), "labwc", NULL);
  ini_path = g_build_filename(cfg_dir, "settings.ini", NULL);
  cfg_file = g_key_file_new();
  g_autoptr(GError) load_error = NULL;
  if (!g_key_file_load_from_file(cfg_file, ini_path, G_KEY_FILE_KEEP_COMMENTS, &load_error) && !g_error_matches(load_error, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
    g_autofree char *bak = g_strconcat(ini_path, ".bak", NULL);
    g_key_file_free(cfg_file);
    cfg_file = g_key_file_new();
    gboolean valid = g_key_file_load_from_file(cfg_file, bak, G_KEY_FILE_KEEP_COMMENTS, NULL);
    GtkWidget *msg = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_OK_CANCEL, "Cannot read settings. Use %s?",
                                            valid ? "the last backup" : "defaults");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(msg), "%s", load_error->message);
    int r = gtk_dialog_run(GTK_DIALOG(msg));
    gtk_widget_destroy(msg);
    if (r != GTK_RESPONSE_OK) return 1;
    g_autofree char *copy = g_strdup_printf("%s.damaged-%" G_GINT64_FORMAT, ini_path, g_get_real_time());
    if (g_rename(ini_path, copy) != 0) return 1;
    if (!valid) {
      g_key_file_free(cfg_file);
      cfg_file = g_key_file_new();
      g_key_file_set_string(cfg_file, "appearance", "accent", "#0078d4");
    }
    cfg_save(NULL);
  }
  g_object_set(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", TRUE, NULL);

  theme_load();

  GtkWidget *win = main_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
  gtk_window_set_title(GTK_WINDOW(win), "Settings");
  /* sin icono propio: en Wayland no se usa y GTK lo cargaria en cinco tamanos */
  GdkMonitor *monitor = gdk_display_get_monitor(gdk_display_get_default(), 0);
  GdkRectangle area = {0, 0, 960, 700};
  if (monitor) gdk_monitor_get_workarea(monitor, &area);
  g_autofree char *size_path = g_build_filename(cfg_dir, "settings-size", NULL), *size = NULL;
  int w = 900, saved_height = 620;
  if (g_file_get_contents(size_path, &size, NULL, NULL)) {
    int sw, sh;
    if (sscanf(size, "%5d %5d", &sw, &sh) == 2 && sw >= 480 && sh >= 320) {
      w = sw;
      saved_height = sh;
    }
  }
  gtk_window_set_default_size(GTK_WINDOW(win), MIN(w, MAX(1, area.width - 32)), MIN(saved_height, MAX(1, area.height - 64)));
  g_signal_connect(win, "destroy", G_CALLBACK(remember_size), NULL);
  g_signal_connect(win, "destroy", G_CALLBACK(gtk_main_quit), NULL);
  /* como Configuracion de Windows 10: a la izquierda el buscador y todas las paginas, agrupadas por categoria */
  GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  GtkWidget *stack = gtk_stack_new();
  gtk_stack_set_transition_type(GTK_STACK(stack), GTK_STACK_TRANSITION_TYPE_NONE);
  gtk_stack_set_homogeneous(GTK_STACK(stack), FALSE);
  gtk_box_pack_start(GTK_BOX(h), side_build(), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(h), stack, TRUE, TRUE, 0);
  gtk_container_add(GTK_CONTAINER(win), h);
  GtkStack *st = pages = GTK_STACK(stack);

  ui_page(st, "Personalization", "Personalization", pg_personalization);
  ui_page(st, "Taskbar", "Taskbar", pg_taskbar);
  ui_page(st, "Keyboard & mouse", "Keyboard & mouse", pg_keyboard_mouse);
  ui_page(st, "Shortcuts", "Shortcuts", pg_shortcuts);
  ui_page(st, "Start menu", "Start menu", pg_start_menu);
  ui_page(st, "Power", "Power", pg_power);
  ui_page(st, "Display", "Display", pg_display);
  ui_page(st, "Notifications", "Notifications", pg_notifications);
  ui_page(st, "Clipboard", "Clipboard", pg_clipboard);
  ui_page(st, "Startup apps", "Startup apps", pg_startup);
  ui_page(st, "Printers", "Printers", pg_printers);
  ui_page(st, "Default apps", "Default apps", pg_default_apps);
  ui_page(st, "About", "About", pg_about);
  ui_page(st, "Bluetooth", "Bluetooth & other devices", pg_bluetooth);
  ui_page(st, "Sound", "Sound", pg_sound);
  ui_page(st, "Network", "Network & Internet", pg_network);
  ui_page(st, "Date & time", "Date & time", pg_datetime);

  gtk_widget_show_all(win);
  open_page(argc > 1 && gtk_stack_get_child_by_name(st, argv[1]) ? argv[1] : "Display"); /* labwc-settings Taskbar */
  g_signal_connect(st, "notify::visible-child", G_CALLBACK(on_page), NULL);
  gtk_main();
  if (cfg_save_id) { g_source_remove(cfg_save_id); cfg_save(NULL); } /* guardar lo pendiente al cerrar */
  return 0;
}
