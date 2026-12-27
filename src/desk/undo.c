/* desk/undo.c: deshacer y rehacer archivos: un solo historial para el Escritorio y Thunar */
/* deshacer y rehacer archivos: un solo historial para el Escritorio y Thunar, como en Windows.
 * Lo de Thunar lo deshace Thunar (thunar.c avisa cada operacion): aqui solo se guarda en que orden paso. */
#include "shell.h"

#define MAX_OPS 30
#define MAX_FM 10 /* los que recuerda Thunar (misc-undo-redo-history-size) */
typedef struct UndoOp {
  int kind;    /* U_MOVE: a -> b; U_COPY: b es nuevo; U_TRASH: b es el id del archivo a; 0 = solo lo sabe Thunar */
  bool fm;     /* lo hizo Thunar */
  int n;
  char **a, **b;
  int *cell;   /* casilla del Escritorio de cada a (o -1) */
} Op;
static Op *ops[MAX_OPS + 1];
static int nops, pos; /* ops[0..pos) hechas; ops[pos..nops) se pueden rehacer */
static bool busy;
static int queued;    /* se pidio otro mientras trabajaba: 1 deshacer, 2 rehacer */

static void op_free(Op *o) {
  for (int i = 0; i < o->n; i++) { free(o->a[i]); free(o->b[i]); }
  free(o->a); free(o->b); free(o->cell); free(o);
}
static void op_drop(int i) {
  op_free(ops[i]);
  memmove(ops + i, ops + i + 1, (--nops - i) * sizeof *ops);
  if (pos > i) pos--;
}
static void op_push(Op *o) {
  while (nops > pos) op_drop(nops - 1); /* algo nuevo: ya no hay que rehacer */
  ops[nops++] = o; pos = nops;
  if (nops > MAX_OPS) op_drop(0);
  int fm = 0;
  for (int i = nops - 1; i >= 0; i--)
    if (ops[i]->fm && ++fm > MAX_FM) { if (ops[i]->kind) ops[i]->fm = false; else op_drop(i); }
}
Op *undo_new(int kind) { Op *o = calloc(1, sizeof *o); o->kind = kind; return o; }
void undo_pair(Op *o, const char *a, const char *b) {
  o->a = realloc(o->a, (o->n + 1) * sizeof *o->a);
  o->b = realloc(o->b, (o->n + 1) * sizeof *o->b);
  o->cell = realloc(o->cell, (o->n + 1) * sizeof *o->cell);
  o->a[o->n] = strdup(a ? a : ""); o->b[o->n] = strdup(b ? b : "");
  o->cell[o->n++] = a ? desk_cell(a) : -1;
}
static bool there(const char *p) { struct stat st; return !lstat(p, &st); }
/* termino: solo cuenta lo que de verdad se hizo */
void undo_done(Op *o) {
  int k = 0;
  for (int i = 0; i < o->n; i++) {
    bool ok = o->kind == U_TRASH ? !there(o->a[i]) : there(o->b[i]) && (o->kind == U_COPY || !there(o->a[i]));
    if (ok) { o->a[k] = o->a[i]; o->b[k] = o->b[i]; o->cell[k++] = o->cell[i]; }
    else { free(o->a[i]); free(o->b[i]); }
  }
  o->n = k;
  if (k) op_push(o); else op_free(o);
}

/* ---------- hacer ---------- */
static void step(bool redo);
static void idle_next(void) {
  busy = false;
  if (queued) { bool r = queued == 2; queued = 0; step(r); }
}
static void undone(const char *out, int st, void *u) { file_errors(out, "Couldn't undo"); idle_next(); }
static void redone(const char *out, int st, void *u) { file_errors(out, "Couldn't redo"); idle_next(); }
static void moved(const char *out, int st, void *u) { file_errors(out, "Couldn't move"); undo_done(u); }
static void copied(const char *out, int st, void *u) { file_errors(out, "Couldn't copy"); undo_done(u); }
static void run_own(Op *o, bool redo, CaptureFn fn) {
  /* cada archivo: orden, de, a. Nunca pisa uno que ya este ahi */
  static const char SH[] =
      "bin=$1; shift; while [ $# -gt 2 ]; do n=${3##*/}; case $1 in"
      " restore) e=$(\"$bin\" --restore-trash \"$2\" \"$3\" 2>&1) || printf '%s\\n' \"${2##*/}: could not be restored\";;"
      " trash) e=$(gio trash -- \"$2\" 2>&1) || printf '%s\\n' \"${2##*/}: not found\";;"
      " *) if [ -e \"$3\" ] || [ -L \"$3\" ]; then printf '%s\\n' \"$n: there is already a file with that name\";"
      " elif [ \"$1\" = mv ]; then mkdir -p -- \"${3%/*}\"; e=$(mv -nT -- \"$2\" \"$3\" 2>&1) || printf '%s\\n' \"$n: ${e##*: }\";"
      " elif [ \"$1\" = mkdir ]; then mkdir -- \"$3\"; elif [ \"$1\" = new ]; then : > \"$3\";"
      " else e=$(cp -aT -- \"$2\" \"$3\" 2>&1) || printf '%s\\n' \"$n: ${e##*: }\"; fi;; esac; shift 3; done";
  char *bin = path_join(G.cfg, "bin/labwc-settings");
  const char **v = calloc(o->n * 3 + 6, sizeof *v);
  int n = 0;
  v[n++] = "/bin/sh"; v[n++] = "-c"; v[n++] = SH; v[n++] = "sh"; v[n++] = bin;
  for (int i = 0; i < o->n; i++) {
    const char *a = o->a[i], *b = o->b[i];
    if (o->kind == U_TRASH) { v[n++] = redo ? "trash" : "restore"; v[n++] = a; v[n++] = b; }
    else if (o->kind == U_MOVE) { v[n++] = "mv"; v[n++] = redo ? a : b; v[n++] = redo ? b : a; }
    else if (!redo) { v[n++] = "trash"; v[n++] = b; v[n++] = ""; } /* lo copiado va a la Papelera, por si acaso */
    else { v[n++] = !*a ? "new" : !strcmp(a, "/") ? "mkdir" : "cp"; v[n++] = a; v[n++] = b; }
  }
  capture(v, fn, o);
  free(v); free(bin);
}
void undo_do(Op *o) { run_own(o, true, o->kind == U_MOVE ? moved : copied); }
static void moved_pos(Op *o, bool redo) {
  pos += redo ? 1 : -1;
  if (!redo && (o->kind == U_MOVE || o->kind == U_TRASH)) /* vuelve a la casilla donde estaba */
    for (int i = 0; i < o->n; i++) desk_cell_set(o->a[i], o->cell[i]);
}
typedef struct { Op *o; bool redo; } Ask;
static int asked(sd_bus_message *m, void *u, sd_bus_error *e) {
  Ask k = *(Ask *)u;
  free(u);
  int ok = 0;
  if (!sd_bus_message_is_method_error(m, NULL)) sd_bus_message_read(m, "b", &ok);
  int i = 0;
  while (i < nops && ops[i] != k.o) i++;
  if (!k.o || i == nops) { idle_next(); return 0; }
  if (ok) { moved_pos(k.o, k.redo); idle_next(); }
  /* Thunar ya se cerro, pero se sabe que movio */
  else if (k.o->kind) { k.o->fm = false; moved_pos(k.o, k.redo); run_own(k.o, k.redo, k.redo ? redone : undone); }
  else { op_drop(i); busy = false; step(k.redo); } /* se perdio con Thunar: seguir con el anterior */
  return 0;
}
/* rehacer una copia: si ya hay algo en el destino es de otro; se olvida, para que Ctrl+Z no lo mande a la Papelera */
static bool redo_free(Op *o) {
  int k = 0;
  for (int i = 0; i < o->n; i++) {
    if (!there(o->b[i])) { o->a[k] = o->a[i]; o->b[k] = o->b[i]; o->cell[k++] = o->cell[i]; continue; }
    char *msg = NULL, *name = strrchr(o->b[i], '/');
    if (asprintf(&msg, "%s: there is already a file with that name\n", name ? name + 1 : o->b[i]) > 0) file_errors(msg, "Couldn't redo");
    free(msg); free(o->a[i]); free(o->b[i]);
  }
  o->n = k;
  return k > 0;
}
static void settle(void);
static void step(bool redo) {
  settle();
  if (busy) { queued = redo ? 2 : 1; return; }
  Op *o = redo ? (pos < nops ? ops[pos] : NULL) : (pos ? ops[pos - 1] : NULL);
  if (redo && o && !o->fm && o->kind == U_COPY && !redo_free(o)) { op_drop(pos); return; }
  if (o && !o->fm) { busy = true; moved_pos(o, redo); run_own(o, redo, redo ? redone : undone); return; }
  if (!G.user || (!o && nops)) return;
  /* sin historial (la barra se reinicio): puede que Thunar si tenga */
  Ask *k = malloc(sizeof *k);
  *k = (Ask){o, redo};
  busy = true;
  if (sd_bus_call_method_async(G.user, NULL, "io.labwsex.Thunar", "/io/labwsex/Thunar", "io.labwsex.Thunar", "Undo", asked, k, "b", (int)redo) < 0) {
    free(k);
    busy = false;
  }
}
void undo_step(bool redo) { step(redo); }

/* ---------- arrastrado del Escritorio a otra app ---------- */
/* La otra app mueve los archivos y no dice a donde; un descriptor abierto antes los sigue: /proc da su ruta nueva. */
static struct { Op *op; int *fd; int tries; bool dropped, fm; } W;
static void watch_end(void) {
  if (!W.op) return;
  for (int i = 0; i < W.op->n; i++) close(W.fd[i]);
  free(W.fd);
  op_free(W.op);
  memset(&W, 0, sizeof W);
}
void undo_drag_begin(char *const *paths, int n) {
  settle(); watch_end();
  W.op = undo_new(U_MOVE);
  W.fd = calloc(n + 1, sizeof *W.fd);
  for (int i = 0; i < n; i++) {
    int fd = open(paths[i], O_PATH | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) continue;
    W.fd[W.op->n] = fd;
    undo_pair(W.op, paths[i], NULL);
  }
}
static bool all_moved(void) { /* de paso apunta a donde fue cada uno */
  Op *o = W.op;
  int k = 0;
  for (int i = 0; i < o->n; i++) {
    char l[64], p[4096];
    snprintf(l, sizeof l, "/proc/self/fd/%d", W.fd[i]);
    ssize_t n = readlink(l, p, sizeof p - 1);
    if (n <= 0) continue;
    p[n] = 0;
    if (strcmp(p, o->a[i]) && there(p)) { free(o->b[i]); o->b[i] = strdup(p); k++; }
  }
  return k == o->n;
}
/* ya se sabe en que acabo: al historial */
static void settle(void) {
  if (!W.op || !W.dropped) return;
  all_moved();
  Op *o = undo_new(U_MOVE);
  for (int i = 0; i < W.op->n; i++) if (*W.op->b[i]) undo_pair(o, W.op->a[i], W.op->b[i]);
  for (int i = 0, k = 0; i < W.op->n; i++) if (*W.op->b[i]) o->cell[k++] = W.op->cell[i]; /* la de antes de arrastrar */
  o->fm = W.fm;
  if (!o->n) o->kind = 0;
  if (o->n || o->fm) op_push(o); else op_free(o);
  watch_end();
}
static int watch_tick(sd_event_source *s, uint64_t us, void *u) {
  sd_event_source_unref(s);
  if (!W.op || u != W.op) return 0;
  W.tries++;
  if ((all_moved() && W.tries > 3) || W.tries > 12) settle(); /* un momento mas, por si es Thunar y avisa */
  else timer_after(W.tries < 4 ? 200 : 1000, watch_tick, u);
  return 0;
}
void undo_drag_end(bool dropped) {
  if (!dropped) { watch_end(); return; }
  if (!W.op) return; /* Thunar ya aviso */
  W.dropped = true;
  timer_after(200, watch_tick, W.op);
}

/* ---------- avisos de Thunar ---------- */
void undo_fm(const char *what) {
  if (!strcmp(what, "commit")) {
    if (W.op) { W.fm = W.dropped = true; settle(); return; } /* es lo que se le arrastro */
    Op *o = calloc(1, sizeof *o);
    o->fm = true;
    op_push(o);
  } else if (!strcmp(what, "undone")) { /* con el menu Edit de Thunar */
    int i = pos - 1;
    while (i >= 0 && !ops[i]->fm) i--;
    if (i < 0) return;
    if (i == pos - 1) pos--; else op_drop(i);
  }
}
