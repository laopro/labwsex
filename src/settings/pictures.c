/* settings/pictures.c: elegir imagen de fondo y de bloqueo */
#include "settings/settings.h"

/* copia que la barra sabe leer (WebP, GIF...), de 3840 px como mucho */
static gboolean to_jpeg(const char *src, const char *dst) {
  int w = 0, h = 0;
  if (!gdk_pixbuf_get_file_info(src, &w, &h)) return FALSE;
  /* reducida al leerla: una foto enorme no pasa entera por la memoria si su formato lo permite */
  g_autoptr(GdkPixbuf) small = w > 3840 || h > 7680 ? gdk_pixbuf_new_from_file_at_scale(src, 3840, 7680, TRUE, NULL) : gdk_pixbuf_new_from_file(src, NULL);
  g_autofree char *tmp = g_strconcat(dst, ".tmp", NULL);
  gboolean ok = small && gdk_pixbuf_save(small, tmp, "jpeg", NULL, "quality", "92", NULL) && !g_rename(tmp, dst);
  g_unlink(tmp);
  return ok;
}
/* pone una imagen de fondo. labwc-shell solo lee JPEG y PNG: de lo demas (WebP, GIF, BMP...) se guarda una copia */
static gboolean picture_set(const char *file, const char *path) {
  g_autofree char *cfg = g_build_filename(g_get_user_config_dir(), "labwc", file, NULL), *copy = g_strconcat(cfg, ".jpg", NULL);
  GdkPixbufFormat *fmt = gdk_pixbuf_get_file_info(path, NULL, NULL);
  g_autofree char *name = fmt ? gdk_pixbuf_format_get_name(fmt) : NULL;
  gboolean direct = !g_strcmp0(name, "jpeg") || !g_strcmp0(name, "png");
  return (direct || to_jpeg(path, copy)) && g_file_set_contents(cfg, direct ? path : copy, -1, NULL);
}
int wallpaper_file(const char *path) { /* "wallpaper ARCHIVO": menu del escritorio, sin ventana */
  if (picture_set("wallpaper", path)) return 0;
  g_autofree char *name = g_path_get_basename(path);
  g_print("%s: this picture cannot be used\n", name);
  return 1;
}
/* file: "wallpaper" o "lockscreen" (este ademas puede volver a usar el fondo del escritorio) */
static void picture_dialog(const char *file) {
  gboolean lockscr = !strcmp(file, "lockscreen");
  GtkWidget *d = gtk_file_chooser_dialog_new(lockscr ? "Choose lock screen background" : "Choose wallpaper", NULL, GTK_FILE_CHOOSER_ACTION_OPEN,
                                             "Solid color...", 1, "Cancel", GTK_RESPONSE_CANCEL, lockscr ? "Use this picture" : "Set as wallpaper",
                                             GTK_RESPONSE_ACCEPT, NULL);
  if (lockscr) gtk_dialog_add_button(GTK_DIALOG(d), "Same as desktop", 2);
  GtkFileFilter *f = gtk_file_filter_new();
  gtk_file_filter_set_name(f, "Pictures");
  gtk_file_filter_add_pixbuf_formats(f);
  gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
  const char *pics = g_get_user_special_dir(G_USER_DIRECTORY_PICTURES);
  if (pics) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), pics);
  gtk_file_chooser_add_shortcut_folder(GTK_FILE_CHOOSER(d), "/usr/share/wallpapers", NULL);
  gtk_window_set_default_size(GTK_WINDOW(d), 800, 520);
  int r = gtk_dialog_run(GTK_DIALOG(d));
  char *cfg = g_build_filename(g_get_user_config_dir(), "labwc", file, NULL);
  if (r == 2) g_file_set_contents(cfg, "desktop", -1, NULL);
  if (r == 1) { /* color liso: casi no gasta memoria */
    gtk_widget_hide(d);
    GtkWidget *c = gtk_color_chooser_dialog_new("Wallpaper color", NULL);
    gtk_color_chooser_set_use_alpha(GTK_COLOR_CHOOSER(c), FALSE);
    if (gtk_dialog_run(GTK_DIALOG(c)) == GTK_RESPONSE_OK) {
      GdkRGBA rgba; gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(c), &rgba);
      char *v = color_hex(&rgba);
      g_file_set_contents(cfg, v, -1, NULL); g_free(v);
    }
    gtk_widget_destroy(c);
  }
  if (r == GTK_RESPONSE_ACCEPT) {
    char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d));
    if (path) picture_set(file, path);
    g_free(path);
  }
  g_free(cfg);
  gtk_widget_destroy(d);
}
void wallpaper_dialog(void) { picture_dialog("wallpaper"); }
void wallpaper(GtkButton *b, gpointer u) { wallpaper_dialog(); }
void on_dim(GtkRange *r, gpointer u) {
  cfg_set_int("lock", "dim", (int)gtk_range_get_value(r), FALSE);
}
void lock_bg(GtkButton *b, gpointer u) { picture_dialog("lockscreen"); }
