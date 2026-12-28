/* settings/title_icons.c: "--title-icons": iconos chicos para la barra de titulo de las ventanas */
#include "settings/settings.h"
#include <errno.h>
#include <unistd.h>

/* Iconos de la barra de titulo: labwc los centra en un hueco del tamano de un boton y no deja elegir otra cosa. Se le da un tema
 * propio, que solo usa el, con los mismos iconos y margen transparente. "apps" tiene la forma del hueco (el boton menos una decima a
 * cada lado) y el icono a 16 px del borde: el titulo
 * siempre empieza donde acaba el hueco, y a 8 px, como Windows 10, el icono quedaba muy lejos de el.
 * Alt+Tab pide un cuadro de 31 (item.icon.size) y con esa forma saldria corrido: para el va "square", en 31 px y en lo que da con la pantalla a 125, 150, 175 y 200 % */
static void icon_save(GdkPixbuf *a, const char *dir, const char *name, int box_w, int x) {
  enum { BOX_H = 64 };
  int w = gdk_pixbuf_get_width(a), h = gdk_pixbuf_get_height(a);
  if (x < 0) x = (box_w - w) / 2;
  if (x + w > box_w || h > BOX_H) return;
  g_autoptr(GdkPixbuf) b = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, box_w, BOX_H);
  gdk_pixbuf_fill(b, 0);
  gdk_pixbuf_copy_area(a, 0, 0, w, h, b, x, (BOX_H - h) / 2);
  g_autofree char *f = g_strdup_printf("%s/%s.png", dir, name);
  gdk_pixbuf_save(b, f, "png", NULL, NULL);
}
int title_icons(const char *dir, const char *theme) {
  enum { PX = 34 };
  GtkIconTheme *it = gtk_icon_theme_new();
  gtk_icon_theme_set_custom_theme(it, theme);
  g_autofree char *out = g_build_filename(dir, "apps", NULL), *square = g_build_filename(dir, "square", NULL);
  if (g_mkdir_with_parents(out, 0755) || g_mkdir_with_parents(square, 0755)) return 1;
  GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
  GList *all = g_app_info_get_all();
  g_hash_table_add(seen, g_strdup("labwc")); /* el que usa labwc con lo que no conoce */
  for (GList *l = all; l; l = l->next) {
    g_autofree char *n = g_desktop_app_info_get_string(l->data, "Icon");
    if (!n || !*n || strchr(n, '/')) continue;
    char *dot = strrchr(n, '.');
    if (dot && (!strcmp(dot, ".png") || !strcmp(dot, ".svg") || !strcmp(dot, ".xpm"))) *dot = 0;
    g_hash_table_add(seen, g_strdup(n));
  }
  g_list_free_full(all, g_object_unref);
  GHashTableIter i;
  gpointer k;
  g_hash_table_iter_init(&i, seen);
  while (g_hash_table_iter_next(&i, &k, NULL)) {
    GdkPixbuf *p = gtk_icon_theme_load_icon(it, k, PX, GTK_ICON_LOOKUP_FORCE_SIZE, NULL);
    if (!p) continue;
    g_autoptr(GdkPixbuf) a = gdk_pixbuf_get_has_alpha(p) ? g_object_ref(p) : gdk_pixbuf_add_alpha(p, FALSE, 0, 0, 0);
    icon_save(a, out, k, 80, 25);
    icon_save(a, square, k, 64, -1);
    g_object_unref(p);
  }
  g_hash_table_unref(seen);
  g_autofree char *idx = g_build_filename(dir, "index.theme", NULL);
  static const struct { const char *name; int size, scale; } SQUARE[] = {{"square", 31, 1}, {"square125", 39, 1}, {"square150", 47, 1},
                                                                         {"square175", 54, 1}, {"square200", 31, 2}};
  GString *dirs = g_string_new(NULL), *about = g_string_new(NULL);
  for (guint n = 0; n < G_N_ELEMENTS(SQUARE); n++) {
    g_autofree char *link = g_build_filename(dir, SQUARE[n].name, NULL);
    if (n && symlink("square", link) && errno != EEXIST) continue;
    g_string_append_printf(dirs, "%s,", SQUARE[n].name);
    g_string_append_printf(about, "\n[%s]\nSize=%d\nScale=%d\nType=Fixed\n", SQUARE[n].name, SQUARE[n].size, SQUARE[n].scale);
  }
  g_autofree char *s = g_strdup_printf("[Icon Theme]\nName=labwsex title bar\nComment=%s\nHidden=true\nInherits=hicolor\nDirectories=%sapps\n%s\n"
                                       "[apps]\nSize=64\nType=Scalable\nMinSize=1\nMaxSize=512\n", theme, dirs->str, about->str);
  g_string_free(dirs, TRUE); g_string_free(about, TRUE);
  return !g_file_set_contents(idx, s, -1, NULL);
}
