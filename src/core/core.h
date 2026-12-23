#pragma once
#include "shell.h"

/* core/process.c */
int on_sigchld(sd_event_source *s, const struct signalfd_siginfo *si, void *u);

/* core/commands.c */
void fifo_init(void);

/* core/surface.c */
void buf_free(Buf *b);
void surf_render(Surf *f);

/* core/keyboard.c */
extern struct wl_keyboard *kbd;
void rep_stop(void);
extern bool want_kb, has_kb; /* has_kb: el asiento tiene teclado (en sesiones sin teclado pedirlo es un error) */
void kb_bind(void);

/* core/pointer.c */
extern const struct wl_seat_listener SEAT_EV;

/* core/dnd_in.c */
extern const struct wl_data_device_listener DD_EV;

/* core/registry.c */
extern const struct wl_registry_listener REG_EV;

/* core/loop.c */
int on_wayland(sd_event_source *s, int fd, uint32_t ev, void *u);
void stuck_init(void);
int main_loop(void);
int on_post(sd_event_source *s, void *u);
extern sd_event_source *clock_tick;
uint64_t next_tick(void);
int on_tick(sd_event_source *s, uint64_t t, void *u);
int on_quit(sd_event_source *s, const struct signalfd_siginfo *si, void *u);

/* core/watch_files.c */
int on_runtime(sd_event_source *s, const struct inotify_event *e, void *u);
int on_config(sd_event_source *s, const struct inotify_event *e, void *u);
void mime_sync(const char *dir);
int on_dotconfig(sd_event_source *s, const struct inotify_event *e, void *u);
