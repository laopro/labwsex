/* settings/title_icons.c: "--title-icons": iconos chicos para la barra de titulo de las ventanas */
#include "settings/settings.h"

/* Iconos de la barra de titulo: labwc los dibuja del alto de la barra y no deja elegir otro tamano. Se le da un tema
 * propio con los mismos iconos y margen transparente alrededor; solo lo usa labwc. */
int title_icons(const char *dir, const char *theme) {
  enum { BOX = 64, PX = 44 };
  GtkIconTheme *it = gtk_icon_theme_new();
  gtk_icon_theme_set_custom_theme(it, theme);
  g_autofree char *out = g_build_filename(dir, "apps", NULL);
  if (g_mkdir_with_parents(out, 0755)) return 1;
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
    int w = gdk_pixbuf_get_width(p), h = gdk_pixbuf_get_height(p);
    if (w <= BOX && h <= BOX) {
      GdkPixbuf *b = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, BOX, BOX);
      gdk_pixbuf_fill(b, 0);
      GdkPixbuf *a = gdk_pixbuf_get_has_alpha(p) ? g_object_ref(p) : gdk_pixbuf_add_alpha(p, FALSE, 0, 0, 0);
      gdk_pixbuf_copy_area(a, 0, 0, w, h, b, (BOX - w) / 2, (BOX - h) / 2);
      g_autofree char *f = g_strdup_printf("%s/%s.png", out, (char *)k);
      gdk_pixbuf_save(b, f, "png", NULL, NULL);
      g_object_unref(a); g_object_unref(b);
    }
    g_object_unref(p);
  }
  g_hash_table_unref(seen);
  g_autofree char *idx = g_build_filename(dir, "index.theme", NULL);
  g_autofree char *s = g_strdup_printf("[Icon Theme]\nName=labwsex title bar\nComment=%s\nHidden=true\nInherits=hicolor\nDirectories=apps\n\n"
                                       "[apps]\nSize=64\nType=Scalable\nMinSize=1\nMaxSize=512\n", theme);
  return !g_file_set_contents(idx, s, -1, NULL);
}
