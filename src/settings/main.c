/* settings/main.c: arranque de labwc-settings y sus modos sin ventana (--find, --title-icons, --restore-trash...) */
#include "settings/settings.h"

static void dark_theme(void) {
  g_object_set(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", TRUE, NULL);
  theme_load();
}
int main(int argc, char **argv) {
  const char *mode = argc > 1 ? argv[1] : "";
  /* sin ventana: salen antes de cargar GTK */
  if (argc == 3 && !strcmp(mode, "--find")) return find_local(argv[2]);
  if (argc >= 4 && !strcmp(mode, "--restore-trash")) return restore_files(argc, argv);
  if (argc > 2 && !strcmp(mode, "keys")) return keys_apply(argv[2]); /* lo llama apply */
  if (argc == 4 && !strcmp(mode, "--title-icons")) { g_setenv("GIO_USE_VFS", "local", TRUE); return title_icons(argv[2], argv[3]); }
  if (argc == 3 && !strcmp(mode, "wallpaper")) return wallpaper_file(argv[2]);
  if (argc == 2 && !strcmp(mode, "--startup")) {
    if (cfg_open(NULL)) start_session_apps();
    return 0;
  }
  if (argc == 2 && *mode != '-' && page_send(mode)) return 0; /* ya hay una ventana: cambia de pagina */
  g_set_prgname("labwc-settings");
  gtk_init(&argc, &argv);
  if (argc == 2 && !strcmp(mode, "--welcome")) { welcome(); return 0; }
  if (argc == 2 && !strcmp(mode, "--empty-trash")) return confirm_empty();
  g_autoptr(GError) error = NULL;
  gboolean ok = cfg_open(&error);
  if (!strcmp(mode, "share")) { dark_theme(); share_dialog(); return 0; } /* lo llama el portal de captura de pantalla */
  if (argc > 3 && !strcmp(mode, "open-with")) { dark_theme(); return open_with(argv[2], argv + 3); }
  if (!strcmp(mode, "wallpaper")) { dark_theme(); wallpaper_dialog(); return 0; } /* solo el selector de fondo (menu del escritorio) */
  if (!ok && !g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT) && !cfg_repair(error->message)) return 1;
  dark_theme();
  window_open(mode); /* labwc-settings Taskbar */
  gtk_main();
  if (cfg_save_id) { g_source_remove(cfg_save_id); cfg_save(NULL); } /* guardar lo pendiente al cerrar */
  return 0;
}
