/* settings/icons.c: iconos SVG de Settings con nanosvg */
#include "settings/settings.h"
#include "icon_priority.h"
#include "vendor/nanosvg.h"
#include "vendor/nanosvgrast.h"

/* Iconos simbolicos con nanosvg, igual que la barra: el cargador de GTK (glycin) abre procesos aparte y suma ~5 MB */
typedef struct { char *path; int px, scale; cairo_surface_t *mask; } Sym;
static void sym_free(gpointer p, GClosure *k) { Sym *m = p; g_free(m->path); if (m->mask) cairo_surface_destroy(m->mask); g_free(m); }
static gboolean sym_draw(GtkWidget *w, cairo_t *cr, gpointer u) {
  Sym *m = u;
  int s = gtk_widget_get_scale_factor(w), n = m->px * s;
  if (!m->mask || m->scale != s) {
    if (m->mask) cairo_surface_destroy(m->mask);
    m->mask = cairo_image_surface_create(CAIRO_FORMAT_A8, n, n);
    m->scale = s;
    NSVGimage *img = nsvgParseFromFile(m->path, "px", 96);
    NSVGrasterizer *r = nsvgCreateRasterizer();
    guchar *rgba = g_malloc0((gsize)n * n * 4), *a = cairo_image_surface_get_data(m->mask);
    int st = cairo_image_surface_get_stride(m->mask);
    if (img && r && img->width > 0 && img->height > 0) nsvgRasterize(r, img, 0, 0, n / MAX(img->width, img->height), rgba, n, n, n * 4);
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) a[y * st + x] = rgba[(y * n + x) * 4 + 3];
    g_free(rgba);
    if (r) nsvgDeleteRasterizer(r);
    if (img) nsvgDelete(img);
    cairo_surface_mark_dirty(m->mask);
    cairo_surface_set_device_scale(m->mask, s, s);
  }
  GdkRGBA c;
  GtkStyleContext *sc = gtk_widget_get_style_context(w);
  gtk_style_context_get_color(sc, gtk_style_context_get_state(sc), &c);
  gdk_cairo_set_source_rgba(cr, &c);
  cairo_mask_surface(cr, m->mask, (gtk_widget_get_allocated_width(w) - m->px) / 2, (gtk_widget_get_allocated_height(w) - m->px) / 2);
  return TRUE;
}
GtkWidget *icon_image(const char *icon, int px) {
  static GtkIconTheme *theme;
  static char *current;
  g_autoptr(GtkIconInfo) info = NULL;
  if (g_str_has_suffix(icon, "-symbolic") && !own_icon_first(icon)) {
    g_autofree char *name = cfg_str("appearance", "icon_theme", "Papirus-Dark");
    if (!theme) theme = gtk_icon_theme_new();
    if (g_strcmp0(current, name)) {
      gtk_icon_theme_set_custom_theme(theme, name);
      g_free(current);
      current = g_steal_pointer(&name);
    }
    info = gtk_icon_theme_lookup_icon(theme, icon, px, GTK_ICON_LOOKUP_FORCE_SVG);
  }
  g_autofree char *ours = info ? NULL : g_strdup_printf("%s/icons/%s.svg", cfg_dir, icon);
  const char *path = info ? gtk_icon_info_get_filename(info) : ours;
  if (path && g_str_has_suffix(path, ".svg") && g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
    Sym *m = g_new0(Sym, 1);
    m->path = g_strdup(path);
    m->px = px;
    GtkWidget *w = gtk_drawing_area_new();
    gtk_widget_set_size_request(w, px, px);
    g_signal_connect_data(w, "draw", G_CALLBACK(sym_draw), m, sym_free, 0);
    return w;
  }
  GtkWidget *im = gtk_image_new_from_icon_name(icon, GTK_ICON_SIZE_BUTTON);
  gtk_image_set_pixel_size(GTK_IMAGE(im), px);
  return im;
}
GtkWidget *icon_label(const char *icon, const char *text, int px) {
  GtkWidget *b = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
  GtkWidget *im = icon_image(icon, px);
  GtkWidget *l = gtk_label_new(text);
  gtk_label_set_xalign(GTK_LABEL(l), 0);
  gtk_box_pack_start(GTK_BOX(b), im, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(b), l, TRUE, TRUE, 0);
  return b;
}
