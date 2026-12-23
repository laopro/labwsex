/* settings/monitor_arrange.c: acomodar las pantallas arrastrandolas */
#include "settings/settings.h"

/* ---------- acomodo: arrastrar las pantallas como en Windows (se guarda en ~/.config/labwc/layouts,
 * una linea por cada combinacion de pantallas; la barra la aplica al conectarlas) ---------- */
GtkWidget *arr_area;
static Mon *arr_drag;
static double arr_k = 1, arr_ox, arr_oy, arr_px, arr_py;
static int arr_sx, arr_sy;

static void monitor_size(Mon *m, int *w, int *h) {
  int a = 1920, b = 1080;
  if (m->mode) sscanf(m->mode, "%dx%d", &a, &b);
  double s = m->scale > 0 ? m->scale : 1;
  *w = (int)((m->turned ? b : a) / s + .5);
  *h = (int)((m->turned ? a : b) / s + .5);
}
static gboolean monitor_overlap(Mon *a, int x, int y, Mon *b) {
  int aw, ah, bw, bh;
  monitor_size(a, &aw, &ah); monitor_size(b, &bw, &bh);
  return x < b->x + bw && x + aw > b->x && y < b->y + bh && y + ah > b->y;
}
/* pega m al borde mas cercano de alguna de las pantallas fijas: sin huecos ni encimadas,
 * para que el raton siempre pueda pasar */
static void monitor_snap(Mon *m, GPtrArray *fixed) {
  int w, h, bx = m->x, by = m->y;
  double best = -1;
  monitor_size(m, &w, &h);
  for (guint i = 0; i < fixed->len; i++) {
    Mon *o = fixed->pdata[i];
    int ow, oh;
    monitor_size(o, &ow, &oh);
    for (int side = 0; side < 4; side++) { /* izquierda, derecha, arriba, abajo */
      gboolean horiz = side < 2;
      int len = horiz ? h : w, olen = horiz ? oh : ow, o0 = horiz ? o->y : o->x, v = horiz ? m->y : m->x;
      int min = MIN(len, olen) / 5, grab = MIN(len, olen) / 8;
      v = CLAMP(v, o0 - len + min, o0 + olen - min);
      /* iman: alinear arriba, centro o abajo */
      if (ABS(v - o0) < grab) v = o0;
      else if (ABS(v - (o0 + olen - len)) < grab) v = o0 + olen - len;
      else if (ABS(v - (o0 + (olen - len) / 2)) < grab) v = o0 + (olen - len) / 2;
      int x = horiz ? (side == 0 ? o->x - w : o->x + ow) : v;
      int y = horiz ? v : (side == 2 ? o->y - h : o->y + oh);
      gboolean hit = FALSE;
      for (guint j = 0; j < fixed->len; j++) hit |= monitor_overlap(m, x, y, fixed->pdata[j]);
      double d = (double)(x - m->x) * (x - m->x) + (double)(y - m->y) * (y - m->y);
      if (!hit && (best < 0 || d < best)) { best = d; bx = x; by = y; }
    }
  }
  m->x = bx; m->y = by;
}
static gboolean monitor_touch(Mon *a, Mon *b) {
  int aw, ah, bw, bh;
  monitor_size(a, &aw, &ah); monitor_size(b, &bw, &bh);
  gboolean ox = a->x < b->x + bw && b->x < a->x + aw, oy = a->y < b->y + bh && b->y < a->y + ah;
  return ((a->x + aw == b->x || b->x + bw == a->x) && oy) || ((a->y + ah == b->y || b->y + bh == a->y) && ox);
}
/* a partir de "base": las que ya la tocan sin encimarse se quedan, las demas se pegan */
void monitor_arrange(Mon *base) {
  GPtrArray *done = g_ptr_array_new();
  g_ptr_array_add(done, base);
  gboolean more = TRUE;
  while (more) {
    more = FALSE;
    for (guint i = 0; i < monitors->len; i++) {
      Mon *m = monitors->pdata[i];
      if (g_ptr_array_find(done, m, NULL)) continue;
      gboolean touch = FALSE, hit = FALSE;
      for (guint j = 0; j < done->len; j++) { touch |= monitor_touch(m, done->pdata[j]); hit |= monitor_overlap(m, m->x, m->y, done->pdata[j]); }
      if (touch && !hit) { g_ptr_array_add(done, m); more = TRUE; }
    }
    if (more) continue;
    for (guint i = 0; i < monitors->len; i++) {
      Mon *m = monitors->pdata[i];
      if (g_ptr_array_find(done, m, NULL)) continue;
      monitor_snap(m, done);
      g_ptr_array_add(done, m);
      more = TRUE;
      break;
    }
  }
  g_ptr_array_free(done, TRUE);
  int x0 = G_MAXINT, y0 = G_MAXINT;
  for (guint i = 0; i < monitors->len; i++) { Mon *m = monitors->pdata[i]; x0 = MIN(x0, m->x); y0 = MIN(y0, m->y); }
  for (guint i = 0; i < monitors->len; i++) { Mon *m = monitors->pdata[i]; m->x -= x0; m->y -= y0; }
}
static gboolean layout_same(const char *line) { /* la linea es de estas mismas pantallas? */
  guint n = 0;
  for (const char *p = line; (p = strstr(p, "--output ")); p += 9) n++;
  if (n != monitors->len) return FALSE;
  for (guint i = 0; i < monitors->len; i++) {
    char *tag = g_strdup_printf("--output %s ", ((Mon *)monitors->pdata[i])->name);
    gboolean in = strstr(line, tag) != NULL;
    g_free(tag);
    if (!in) return FALSE;
  }
  return TRUE;
}
void layout_apply(void) {
  GString *c = g_string_new("wlr-randr");
  for (guint i = 0; i < monitors->len; i++) {
    Mon *m = monitors->pdata[i];
    g_string_append_printf(c, " --output %s --pos %d,%d", m->name, m->x, m->y);
  }
  int st = -1;
  g_spawn_command_line_sync(c->str, NULL, NULL, &st, NULL);
  if (st == 0) {
    char *p = g_build_filename(cfg_dir, "layouts", NULL), *old = NULL;
    GString *s = g_string_new("# Acomodo de las pantallas (Settings > Display). Una linea por combinacion.\n");
    if (g_file_get_contents(p, &old, NULL, NULL)) {
      char **l = g_strsplit(old, "\n", -1);
      for (char **x = l; *x; x++)
        if (g_str_has_prefix(*x, "wlr-randr ") && !layout_same(*x)) g_string_append_printf(s, "%s\n", *x);
      g_strfreev(l);
    }
    g_string_append_printf(s, "%s\n", c->str);
    g_file_set_contents(p, s->str, -1, NULL);
    g_free(p); g_free(old);
    g_string_free(s, TRUE);
  }
  g_string_free(c, TRUE);
}
static gboolean arr_draw(GtkWidget *a, cairo_t *cr, gpointer u) {
  int W = gtk_widget_get_allocated_width(a), H = gtk_widget_get_allocated_height(a);
  if (!arr_drag) { /* ajustar la vista; quieta mientras se arrastra */
    int x0 = G_MAXINT, y0 = G_MAXINT, x1 = G_MININT, y1 = G_MININT;
    for (guint i = 0; i < monitors->len; i++) {
      Mon *m = monitors->pdata[i];
      int w, h;
      monitor_size(m, &w, &h);
      x0 = MIN(x0, m->x); y0 = MIN(y0, m->y); x1 = MAX(x1, m->x + w); y1 = MAX(y1, m->y + h);
    }
    arr_k = MIN(W / ((x1 - x0) * 1.6), H / ((y1 - y0) * 1.4));
    arr_ox = (W - (x1 - x0) * arr_k) / 2 - x0 * arr_k;
    arr_oy = (H - (y1 - y0) * arr_k) / 2 - y0 * arr_k;
  }
  cairo_set_source_rgb(cr, .10, .11, .13);
  cairo_paint(cr);
  for (guint i = 0; i < monitors->len; i++) {
    Mon *m = monitors->pdata[i];
    int w, h;
    monitor_size(m, &w, &h);
    double x = arr_ox + m->x * arr_k, y = arr_oy + m->y * arr_k;
    cairo_rectangle(cr, x + 1, y + 1, w * arr_k - 2, h * arr_k - 2);
    if (m == arr_drag) cairo_set_source_rgba(cr, .0, .47, .84, .85);
    else cairo_set_source_rgb(cr, .22, .24, .28);
    cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, .45, .5, .58);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    char *t = g_strdup_printf("%u\n%s\n%d × %d", i + 1, m->name, w, h);
    PangoLayout *l = gtk_widget_create_pango_layout(a, t);
    pango_layout_set_alignment(l, PANGO_ALIGN_CENTER);
    int tw, th;
    pango_layout_get_pixel_size(l, &tw, &th);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_move_to(cr, x + (w * arr_k - tw) / 2, y + (h * arr_k - th) / 2);
    pango_cairo_show_layout(cr, l);
    g_object_unref(l);
    g_free(t);
  }
  return TRUE;
}
static gboolean arr_press(GtkWidget *a, GdkEventButton *e, gpointer u) {
  if (e->button != 1) return TRUE;
  for (guint i = 0; i < monitors->len; i++) {
    Mon *m = monitors->pdata[i];
    int w, h;
    monitor_size(m, &w, &h);
    double x = (e->x - arr_ox) / arr_k, y = (e->y - arr_oy) / arr_k;
    if (x >= m->x && x < m->x + w && y >= m->y && y < m->y + h) {
      arr_drag = m; arr_px = e->x; arr_py = e->y; arr_sx = m->x; arr_sy = m->y;
    }
  }
  gtk_widget_queue_draw(a);
  return TRUE;
}
static gboolean arr_motion(GtkWidget *a, GdkEventMotion *e, gpointer u) {
  if (!arr_drag) return TRUE;
  arr_drag->x = arr_sx + (int)((e->x - arr_px) / arr_k);
  arr_drag->y = arr_sy + (int)((e->y - arr_py) / arr_k);
  gtk_widget_queue_draw(a);
  return TRUE;
}
static gboolean arr_release(GtkWidget *a, GdkEventButton *e, gpointer u) {
  if (!arr_drag || e->button != 1) return TRUE;
  Mon *m = arr_drag;
  arr_drag = NULL;
  if (m->x != arr_sx || m->y != arr_sy) {
    GPtrArray *others = g_ptr_array_new();
    for (guint i = 0; i < monitors->len; i++) if (monitors->pdata[i] != m) g_ptr_array_add(others, monitors->pdata[i]);
    monitor_snap(m, others);
    /* si al moverla otra quedo suelta (3 o mas), tambien se pega */
    monitor_arrange(others->len > 1 ? others->pdata[0] : m);
    g_ptr_array_free(others, TRUE);
    layout_apply();
  }
  gtk_widget_queue_draw(a);
  return TRUE;
}
void arrange_section(GtkWidget *box) {
  ui_section(box, "Arrangement");
  GtkWidget *l = gtk_label_new("Drag each screen to where it really is: the mouse crosses through the sides that touch.");
  gtk_label_set_xalign(GTK_LABEL(l), 0);
  gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
  gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 4);
  arr_area = gtk_drawing_area_new();
  gtk_widget_set_size_request(arr_area, -1, 230);
  gtk_widget_add_events(arr_area, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_BUTTON1_MOTION_MASK);
  g_signal_connect(arr_area, "draw", G_CALLBACK(arr_draw), NULL);
  g_signal_connect(arr_area, "button-press-event", G_CALLBACK(arr_press), NULL);
  g_signal_connect(arr_area, "motion-notify-event", G_CALLBACK(arr_motion), NULL);
  g_signal_connect(arr_area, "button-release-event", G_CALLBACK(arr_release), NULL);
  gtk_box_pack_start(GTK_BOX(box), arr_area, FALSE, FALSE, 0);
}
