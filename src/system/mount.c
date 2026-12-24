/* system/mount.c: montar memorias USB solo (UDisks2) y su menu */
/* Automontaje con UDisks2 por D-Bus (sd-bus).
 * - Only automatically mount removable volumes that UDisks marks as suitable.
 * - Icono "Quitar con seguridad" en la barra mientras haya una unidad extraible montada. */
#include "shell.h"
#include <stdarg.h>

#define UD "org.freedesktop.UDisks2"
typedef struct Dev { struct Dev *next; char *obj, *drive, *mount, *name; } Dev;
static Dev *mounted;
static int nmounted;
static char **tried; /* ya montadas una vez: si el usuario las desmonta no se vuelven a montar */
static int ntried;
static sd_event_source *pending;

static bool was_tried(const char *o) {
  for (int i = 0; i < ntried; i++) if (!strcmp(tried[i], o)) return true;
  return false;
}
static void set_tried(const char *o) {
  if (was_tried(o)) return;
  tried = realloc(tried, sizeof(char *) * (ntried + 1));
  tried[ntried++] = strdup(o);
}
static void untry(const char *o) {
  for (int i = 0; i < ntried; i++)
    if (!strcmp(tried[i], o)) { free(tried[i]); tried[i] = tried[--ntried]; return; }
}
static void dev_free(Dev *d) { free(d->obj); free(d->drive); free(d->mount); free(d->name); free(d); }
int mount_count(void) { return nmounted; }

/* ---------- lectura de propiedades ---------- */
typedef struct {
  bool blk, fs, ignore, fstab, system, manual;
  uint64_t size;
  char *drive, *label, *usage, *type, *mount;
} Info;
static void read_props(sd_bus_message *m, const char *iface, Info *in, bool *drive_rm) {
  bool blk = !strcmp(iface, UD ".Block"), fs = !strcmp(iface, UD ".Filesystem"), drv = !strcmp(iface, UD ".Drive");
  in->blk |= blk;
  in->fs |= fs;
  for (const char *k = NULL; bus_next(m, "sv", &k);) {
    char **s = !blk ? NULL : !strcmp(k, "Drive") ? &in->drive : !strcmp(k, "IdLabel") ? &in->label : !strcmp(k, "IdUsage") ? &in->usage
               : !strcmp(k, "IdType") ? &in->type : NULL;
    if (s) { free(*s); *s = bus_str(m); }
    else if (blk && !strcmp(k, "HintIgnore")) in->ignore = bus_int(m, "b", 0);
    else if (blk && !strcmp(k, "HintSystem")) in->system = bus_int(m, "b", 0);
    else if (blk && !strcmp(k, "HintAuto")) in->manual = !bus_int(m, "b", 1);
    else if (blk && !strcmp(k, "Size")) sd_bus_message_read(m, "v", "t", &in->size);
    else if (drv && (!strcmp(k, "Removable") || !strcmp(k, "MediaRemovable"))) *drive_rm |= bus_int(m, "b", 0);
    else if (blk && !strcmp(k, "Configuration") && sd_bus_message_enter_container(m, 'v', "a(sa{sv})") > 0) {
      sd_bus_message_enter_container(m, 'a', "(sa{sv})");
      while (!sd_bus_message_at_end(m, false)) { in->fstab = true; sd_bus_message_skip(m, "(sa{sv})"); }
      sd_bus_message_exit_container(m);
      sd_bus_message_exit_container(m);
    } else if (fs && !strcmp(k, "MountPoints") && sd_bus_message_enter_container(m, 'v', "aay") > 0) {
      sd_bus_message_enter_container(m, 'a', "ay");
      const void *p;
      size_t n;
      while (sd_bus_message_read_array(m, 'y', &p, &n) > 0) if (n && !in->mount) in->mount = strndup(p, n); /* basta la primera */
      sd_bus_message_exit_container(m);
      sd_bus_message_exit_container(m);
    }
  }
}

/* ---------- montar ---------- */
typedef struct { char *obj, *name, *type; bool ro; } Ctx2;
static void do_mount(Ctx2 *c);
static int mounted_cb(sd_bus_message *m, void *u, sd_bus_error *e) {
  Ctx2 *c = u;
  const sd_bus_error *err = sd_bus_message_get_error(m);
  if (!err) {
    const char *path = "";
    sd_bus_message_read(m, "s", &path);
    char *body;
    if (asprintf(&body, c->ro ? "%s\nRead-only: Windows did not shut down fully. Turn off Fast Startup in Windows to be able to edit it." : "%s", path) >= 0) {
      notify_local("Drives", "drive-removable-media", c->name, body);
      free(body);
    }
  } else {
    const char *msg = err->message ? err->message : "";
    if (!c->ro && c->type && !strcmp(c->type, "ntfs") && strstr(msg, "wrong fs type")) {
      /* NTFS "sucio" (inicio rapido de Windows): solo lectura, sin riesgo */
      c->ro = true;
      do_mount(c);
      return 0;
    }
    if (!strstr(msg, "Not authorized") && !strstr(msg, "already mounted"))
      notify_local("Drives", "drive-removable-media", c->name,
                   strstr(msg, "dirty") || strstr(msg, "hibernat")
                       ? "Windows did not shut down fully. Turn off Fast Startup in Windows to open it here." : msg);
  }
  free(c->obj); free(c->name); free(c->type); free(c);
  return 0;
}
static void do_mount(Ctx2 *c) {
  sd_bus_message *call = NULL;
  if (sd_bus_message_new_method_call(G.sys, &call, UD, c->obj, UD ".Filesystem", "Mount") < 0) goto failed;
  if (c->ro) sd_bus_message_append(call, "a{sv}", 1, "options", "s", "ro");
  else sd_bus_message_append(call, "a{sv}", 0);
  int ret = sd_bus_call_async(G.sys, NULL, call, mounted_cb, c, 60 * 1000000ULL);
  sd_bus_message_unref(call);
  if (ret >= 0) return;
failed:
  free(c->obj); free(c->name); free(c->type); free(c);
}

typedef struct { char *obj; bool rm; } DriveRm;
static int got_objects(sd_bus_message *m, void *u, sd_bus_error *e) {
  if (sd_bus_message_is_method_error(m, NULL)) return 0;
  DriveRm *drives = NULL;
  int nd = 0;
  for (int pass = 0; pass < 2; pass++) {
    if (pass) {
      sd_bus_message_rewind(m, true);
      while (mounted) { Dev *d = mounted; mounted = d->next; dev_free(d); }
      nmounted = 0;
    }
    for (const char *obj = NULL; bus_next(m, "oa{sa{sv}}", &obj);) {
      Info in = {0};
      bool rm = false, is_drive = false;
      for (const char *iface = NULL; bus_next(m, "sa{sv}", &iface);) {
        bool drv = !strcmp(iface, UD ".Drive");
        is_drive |= drv;
        if (pass || drv) read_props(m, iface, &in, &rm);
      }
      if (pass == 0 && is_drive) {
        drives = realloc(drives, sizeof *drives * (nd + 1));
        drives[nd++] = (DriveRm){strdup(obj), rm};
      }
      if (pass == 1 && in.blk && in.fs) {
        bool removable = false;
        for (int i = 0; i < nd; i++) if (in.drive && !strcmp(drives[i].obj, in.drive)) removable = drives[i].rm;
        char *name;
        if (in.label && *in.label) name = strdup(in.label);
        else if (asprintf(&name, "%.1f GB drive", in.size / 1e9) < 0) name = strdup("Drive");
        if (in.mount && removable) {
          Dev *d = calloc(1, sizeof *d);
          d->obj = strdup(obj); d->drive = strdup(in.drive ? in.drive : "/"); d->mount = strdup(in.mount); d->name = strdup(name);
          d->next = mounted; mounted = d; nmounted++;
        }
        bool wanted = !in.ignore && !in.fstab && in.usage && !strcmp(in.usage, "filesystem") && removable && !in.system && !in.manual;
        if (!in.mount && wanted && !was_tried(obj)) {
          set_tried(obj);
          Ctx2 *c = calloc(1, sizeof *c);
          c->obj = strdup(obj); c->name = strdup(name); c->type = strdup(in.type ? in.type : "");
          do_mount(c);
        }
        if (in.mount) set_tried(obj);
        free(name);
      }
      free(in.drive); free(in.label); free(in.usage); free(in.type); free(in.mount);
    }
  }
  for (int i = 0; i < nd; i++) free(drives[i].obj);
  free(drives);
  bar_dirty_all();
  return 0;
}
static int rescan(sd_event_source *s, uint64_t t, void *u) {
  if (pending) { sd_event_source_unref(pending); pending = NULL; }
  sd_bus_call_method_async(G.sys, NULL, UD, "/org/freedesktop/UDisks2", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", got_objects, NULL, "");
  return 0;
}
static int changed(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *mem = sd_bus_message_get_member(m), *o;
  if (mem && !strcmp(mem, "InterfacesRemoved") && sd_bus_message_read(m, "o", &o) > 0) untry(o);
  if (!pending) pending = timer_after(400, rescan, NULL);
  return 0;
}

/* ---------- quitar con seguridad ---------- */
static int powered(sd_bus_message *m, void *u, sd_bus_error *e) {
  const sd_bus_error *err = sd_bus_message_get_error(m);
  if (err) notify_local("Drives", "dialog-warning", "Could not power off drive", err->message ? err->message : u);
  else notify_local("Drives", "drive-removable-media", "Safe to remove", u);
  free(u);
  return 0;
}
typedef struct { char *drive, *name; } Ej;
static int unmounted(sd_bus_message *m, void *u, sd_bus_error *e) {
  Ej *j = u;
  const sd_bus_error *err = sd_bus_message_get_error(m);
  if (!err) {
    sd_bus_message *call = NULL;
    if (sd_bus_message_new_method_call(G.sys, &call, UD, j->drive, UD ".Drive", "PowerOff") >= 0) {
      sd_bus_message_append(call, "a{sv}", 0);
      if (sd_bus_call_async(G.sys, NULL, call, powered, j->name, 30 * 1000000ULL) >= 0)
        j->name = NULL;
      sd_bus_message_unref(call);
    }
    if (j->name) notify_local("Drives", "dialog-warning", "Could not power off drive", j->name);
  } else
    notify_local("Drives", "drive-removable-media", "Can't remove yet",
                 err->message && strstr(err->message, "busy") ? "A program is still using it. Close it and try again." : err->message ? err->message : "");
  free(j->drive); free(j->name); free(j);
  return 0;
}
typedef struct { int n; Dev *v; } Snap;
static void snap_free(void *p) {
  Snap *s = p;
  for (int i = 0; i < s->n; i++) { free(s->v[i].obj); free(s->v[i].drive); free(s->v[i].mount); free(s->v[i].name); }
  free(s->v); free(s);
}
static void drive_action(int id, void *data) {
  Snap *s = data;
  Dev *d = &s->v[id / 2];
  if (id % 2 == 0) {
    char *f = path_join(G.cfg, "files");
    const char *v[] = {f, d->mount, NULL};
    spawn(v, -1);
    free(f);
    return;
  }
  Ej *j = calloc(1, sizeof *j);
  j->drive = strdup(d->drive); j->name = strdup(d->name);
  sd_bus_message *call = NULL;
  if (sd_bus_message_new_method_call(G.sys, &call, UD, d->obj, UD ".Filesystem", "Unmount") >= 0) {
    sd_bus_message_append(call, "a{sv}", 0);
    int ret = sd_bus_call_async(G.sys, NULL, call, unmounted, j, 60 * 1000000ULL);
    sd_bus_message_unref(call);
    if (ret >= 0) return;
  }
  notify_local("Drives", "dialog-warning", "Could not unmount drive", j->name);
  free(j->name); free(j->drive); free(j);
}
void mount_menu(Surf *bar, int ax, int aw) {
  Snap *s = calloc(1, sizeof *s);
  s->v = calloc(nmounted ? nmounted : 1, sizeof(Dev));
  MItem *it = calloc(nmounted * 3 + 1, sizeof *it);
  int n = 0;
  for (Dev *d = mounted; d; d = d->next) {
    Dev *c = &s->v[s->n];
    c->obj = strdup(d->obj); c->drive = strdup(d->drive); c->mount = strdup(d->mount); c->name = strdup(d->name);
    if (n) it[n++] = (MItem){strdup(""), 0, false, true};
    char *a, *b;
    if (asprintf(&a, "Open %s", d->name) < 0 || asprintf(&b, "Eject %s", d->name) < 0) break;
    it[n++] = (MItem){a, s->n * 2, true};
    it[n++] = (MItem){b, s->n * 2 + 1, true};
    s->n++;
  }
  menu_show(bar, ax, aw, it, n, drive_action, s, snap_free);
}

void mount_init(void) {
  sd_bus_match_signal(G.sys, NULL, UD, "/org/freedesktop/UDisks2", "org.freedesktop.DBus.ObjectManager", "InterfacesAdded", changed, NULL);
  sd_bus_match_signal(G.sys, NULL, UD, "/org/freedesktop/UDisks2", "org.freedesktop.DBus.ObjectManager", "InterfacesRemoved", changed, NULL);
  sd_bus_add_match(G.sys, NULL,
                   "type='signal',sender='" UD "',interface='org.freedesktop.DBus.Properties',member='PropertiesChanged',arg0='" UD ".Filesystem'",
                   changed, NULL);
  rescan(NULL, 0, NULL);
}
