/* desk/kinds.c: que es cada archivo: su tipo MIME y sus clases (carpeta, comprimido, imagen, programa...) para el menu */
#include "desk/desk.h"

static bool starts(const char *s, const char *p) { return !strncmp(s, p, strlen(p)); }
/* lo primero del archivo. Solo archivos normales: abrir una tuberia trabaria la barra */
static int head(const char *path, unsigned char *b, int max) {
  struct stat st;
  int fd = stat(path, &st) || !S_ISREG(st.st_mode) ? -1 : open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
  if (fd < 0) return -1;
  int n = read(fd, b, max);
  close(fd);
  return n;
}
int prog_kind(const char *path) { /* por su contenido, no por el permiso: en discos NTFS/FAT todo lo tiene */
  unsigned char h[4];
  int n = head(path, h, sizeof h);
  return n >= 2 && h[0] == '#' && h[1] == '!' ? PROG_SCRIPT : n == 4 && !memcmp(h, "\x7f" "ELF", 4) ? PROG_ELF : 0;
}
char *file_mime(const Item *t, const char *path) { /* necesita mime_globs leido */
  if (t->dir) return strdup("inode/directory");
  char *m = mime_of(t->file);
  if (m) return m;
  unsigned char b[512]; /* sin extension conocida: texto o no */
  int n = head(path, b, sizeof b);
  return strdup(n >= 0 && !memchr(b, 0, n) ? "text/plain" : "application/octet-stream");
}
static bool archive(const char *m) {
  static const char *const A[] = {"zip", "x-7z-compressed", "vnd.rar", "x-rar", "x-tar", "gzip", "x-xz", "x-bzip", "x-bzip2", "bzip2", "zstd", "x-lzma",
                                  "x-lz4", "x-compress", "x-lha", "x-arj", "x-cpio", "vnd.ms-cab-compressed"};
  if (!starts(m, "application/")) return false;
  for (size_t i = 0; i < sizeof A / sizeof *A; i++) if (!strcmp(m + 12, A[i])) return true;
  return strstr(m, "compressed-tar") != NULL;
}
unsigned file_kinds(const Item *t, const char *path, const char *mime, bool one) { /* one: es el unico elegido; solo asi hace falta saber si es un programa */
  if (t->dir) return K_ANY | K_DIR;
  if (t->app) return K_ANY | K_APP;
  unsigned k = K_ANY | (archive(mime) ? K_ARCHIVE : 0) | (starts(mime, "image/") ? K_IMAGE : 0);
  if (t->exec || t->url) return k | K_LAUNCHER; /* .desktop sin permiso: item_fill lo leyo, pero no es app */
  if (one && strcmp(mime, "application/x-sharedlib") && prog_kind(path)) k |= K_PROG | (access(path, X_OK) ? K_LOCKED : 0);
  return k;
}
