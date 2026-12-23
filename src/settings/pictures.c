/* settings/pictures.c: elegir imagen de fondo y de bloqueo */
#include "settings/settings.h"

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
      char *v = g_strdup_printf("#%02x%02x%02x", (int)(rgba.red * 255 + .5), (int)(rgba.green * 255 + .5), (int)(rgba.blue * 255 + .5));
      g_file_set_contents(cfg, v, -1, NULL); g_free(v);
    }
    gtk_widget_destroy(c);
  }
  if (r == GTK_RESPONSE_ACCEPT) {
    char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d));
    GdkPixbufFormat *fmt = path ? gdk_pixbuf_get_file_info(path, NULL, NULL) : NULL;
    char *name = fmt ? gdk_pixbuf_format_get_name(fmt) : NULL, *copy = g_strconcat(cfg, ".jpg", NULL);
    /* labwc-shell solo lee JPEG y PNG: de lo demas (WebP, GIF, BMP...) se guarda una copia */
    gboolean direct = !g_strcmp0(name, "jpeg") || !g_strcmp0(name, "png");
    if (direct || (path && !dim_image(path, copy, 0))) g_file_set_contents(cfg, direct ? path : copy, -1, NULL);
    g_free(name); g_free(copy);
    g_free(path);
  }
  g_free(cfg);
  gtk_widget_destroy(d);
  }
void wallpaper_dialog(void) { picture_dialog("wallpaper"); }
void wallpaper(GtkButton *b, gpointer u) { wallpaper_dialog(); }
void on_dim(GtkRange *r, gpointer u) {
  g_key_file_set_integer(cfg_file, "lock", "dim", (int)gtk_range_get_value(r));
  cfg_changed(FALSE);
}
/* labwc-settings dim ORIGEN DESTINO PORCENTAJE: copia oscurecida para la pantalla de bloqueo */
int dim_image(const char *src, const char *dst, int pct) {
  GdkPixbuf *p = gdk_pixbuf_new_from_file(src, NULL);
  if (!p) return 1;
  int w = gdk_pixbuf_get_width(p), h = gdk_pixbuf_get_height(p);
  if (w > 3840) { /* mas grande no se nota y tarda en bloquear */
    GdkPixbuf *s = gdk_pixbuf_scale_simple(p, 3840, (int)((double)h * 3840 / w), GDK_INTERP_BILINEAR);
    g_object_unref(p); p = s;
    if (!p) return 1;
  }
  if (gdk_pixbuf_get_has_alpha(p)) { GdkPixbuf *s = gdk_pixbuf_add_alpha(p, FALSE, 0, 0, 0); g_object_unref(p); p = s; }
  int n = gdk_pixbuf_get_n_channels(p), rs = gdk_pixbuf_get_rowstride(p), k = 100 - CLAMP(pct, 0, 95);
  w = gdk_pixbuf_get_width(p); h = gdk_pixbuf_get_height(p);
  guchar *px = gdk_pixbuf_get_pixels(p);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      guchar *q = px + y * rs + x * n;
      for (int c = 0; c < 3; c++) q[c] = q[c] * k / 100;
    }
  char *tmp = g_strconcat(dst, ".tmp", NULL);
  gboolean ok = gdk_pixbuf_save(p, tmp, "jpeg", NULL, "quality", "92", NULL) && !g_rename(tmp, dst);
  g_unlink(tmp); g_free(tmp);
  g_object_unref(p);
  return !ok;
}
void lock_bg(GtkButton *b, gpointer u) { picture_dialog("lockscreen"); }
