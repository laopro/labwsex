/* Test stand-in for BlueZ on a private bus: one adapter and a few devices that misbehave like real ones. Prints every call it gets.
 * On stdin: "drop N" (device N goes away on its own), "back N" (it reconnects on its own), "fail" (device 8 answers), "agent N METHOD" (BlueZ asks the agent about device N).
 *   1 headphones: the first connection after pairing has no sound, the second does     2 mouse     3 speaker that is never there
 *   4 keyboard: shows a code while pairing     5 headphones that never get sound     6 device without a name, whose Pair never gets an answer
 *   7 headset that also never answers     8 phone whose Pair fails when the key is already saved */
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <systemd/sd-bus.h>

#define A "/org/bluez/hci0"
static sd_bus *b;
static char agent[64];
static int powered = 1, discovering;
typedef struct { const char *name, *icon, *uuid; int paired, connected, trusted, links, sound; char path[64], fd[80]; sd_bus_slot *snd; } Dev;
static Dev D[] = {{0}, {"Buds", "audio-headphones", "0000110b-0000-1000-8000-00805f9b34fb"}, {"Mouse", "input-mouse", "00001124-0000-1000-8000-00805f9b34fb", 1},
                  {"Speaker", "audio-speakers", "0000110b-0000-1000-8000-00805f9b34fb", 1}, {"Keyboard", "input-keyboard", "00001124-0000-1000-8000-00805f9b34fb"},
                  {"Mute", "audio-headphones", "0000110b-0000-1000-8000-00805f9b34fb", 1}, {"AA-BB-CC-DD-EE-06", "", ""},
                  {"Stuck", "audio-headset", "00001124-0000-1000-8000-00805f9b34fb"}, {"Phone", "phone", "00001124-0000-1000-8000-00805f9b34fb"}};
#define N ((int)(sizeof D / sizeof *D))
#define DEV "org.bluez.Device1"
static const sd_bus_vtable SOUND[] = {SD_BUS_VTABLE_START(0), SD_BUS_VTABLE_END};
static void say(Dev *d, const char *what) { printf("%s %d\n", what, (int)(d - D)); }
static void sound(Dev *d, int on) {
  if (d->sound == on) return;
  d->sound = on;
  if (on) {
    sd_bus_add_object_vtable(b, &d->snd, d->fd, "org.bluez.MediaTransport1", SOUND, d);
    sd_bus_emit_interfaces_added(b, d->fd, "org.bluez.MediaTransport1", NULL);
  } else {
    sd_bus_emit_interfaces_removed(b, d->fd, "org.bluez.MediaTransport1", NULL);
    d->snd = sd_bus_slot_unref(d->snd);
  }
}
static void link_set(Dev *d, int on) {
  if (d->connected == on) return;
  d->connected = on;
  sd_bus_emit_properties_changed(b, d->path, DEV, "Connected", NULL);
  if (!on) sound(d, 0);
  else if (d->uuid[7] == 'b' && ++d->links != 1 && d != &D[5]) sound(d, 1);
}
static int fail(sd_bus_message *m, const char *text) { return sd_bus_reply_method_errorf(m, "org.bluez.Error.Failed", "%s", text); }
static int m_connect(sd_bus_message *m, void *u, sd_bus_error *e) {
  Dev *d = u;
  say(d, "connect");
  if (d == &D[3]) return fail(m, "br-connection-page-timeout");
  link_set(d, 1);
  return sd_bus_reply_method_return(m, "");
}
static int m_disconnect(sd_bus_message *m, void *u, sd_bus_error *e) { say(u, "disconnect"); link_set(u, 0); return sd_bus_reply_method_return(m, ""); }
static int agent_answer(sd_bus_message *m, void *u, sd_bus_error *e) { printf("agent %s\n", sd_bus_message_is_method_error(m, NULL) ? "no" : "yes"); return 0; }
static sd_bus_message *answer_late; /* "fail": el error del telefono, ya con la clave guardada */
static int m_pair(sd_bus_message *m, void *u, sd_bus_error *e) {
  Dev *d = u;
  say(d, "pair");
  if (d == &D[4]) sd_bus_call_method_async(b, NULL, agent, "/labwc/agent", "org.bluez.Agent1", "DisplayPasskey", agent_answer, NULL, "ouq", d->path, 1234, 0);
  d->paired = 1;
  sd_bus_emit_properties_changed(b, d->path, DEV, "Paired", NULL);
  link_set(d, 1);
  if (d == &D[8]) { answer_late = sd_bus_message_ref(m); return 1; }
  return d == &D[6] || d == &D[7] ? 1 : sd_bus_reply_method_return(m, "");
}
static int m_agent(sd_bus_message *m, void *u, sd_bus_error *e) {
  snprintf(agent, sizeof agent, "%s", sd_bus_message_get_sender(m));
  puts("agent registered");
  return sd_bus_reply_method_return(m, "");
}
static int m_ok(sd_bus_message *m, void *u, sd_bus_error *e) { return sd_bus_reply_method_return(m, ""); }
static int m_scan(sd_bus_message *m, void *u, sd_bus_error *e) {
  discovering = !strcmp(sd_bus_message_get_member(m), "StartDiscovery");
  puts(discovering ? "scan" : "scan stopped");
  sd_bus_emit_properties_changed(b, A, "org.bluez.Adapter1", "Discovering", NULL);
  return sd_bus_reply_method_return(m, "");
}
static int m_remove(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *p;
  sd_bus_message_read(m, "o", &p);
  for (int i = 1; i < N; i++) if (!strcmp(p, D[i].path)) { say(&D[i], "remove"); D[i].paired = 0; link_set(&D[i], 0); }
  return sd_bus_reply_method_return(m, "");
}
static int set_trusted(sd_bus *b, const char *p, const char *i, const char *n, sd_bus_message *v, void *u, sd_bus_error *e) {
  say(&D[atoi(strrchr(p, '_') + 1)], "trust");
  return sd_bus_message_read(v, "b", u);
}
static int set_quiet(sd_bus *b, const char *p, const char *i, const char *n, sd_bus_message *v, void *u, sd_bus_error *e) { return 0; }
static int get_uuids(sd_bus *b, const char *p, const char *i, const char *n, sd_bus_message *r, void *u, sd_bus_error *e) {
  return sd_bus_message_append(r, "as", 1, *(const char **)u);
}
static const sd_bus_vtable DEVICE[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Connect", "", "", m_connect, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Disconnect", "", "", m_disconnect, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Pair", "", "", m_pair, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_PROPERTY("Alias", "s", NULL, offsetof(Dev, name), 0),
    SD_BUS_PROPERTY("Icon", "s", NULL, offsetof(Dev, icon), 0),
    SD_BUS_PROPERTY("UUIDs", "as", get_uuids, offsetof(Dev, uuid), 0),
    SD_BUS_PROPERTY("Paired", "b", NULL, offsetof(Dev, paired), SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("Connected", "b", NULL, offsetof(Dev, connected), SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_WRITABLE_PROPERTY("Trusted", "b", NULL, set_trusted, offsetof(Dev, trusted), SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};
static const sd_bus_vtable ADAPTER[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("StartDiscovery", "", "", m_scan, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("StopDiscovery", "", "", m_scan, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RemoveDevice", "o", "", m_remove, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_PROPERTY("Powered", "b", NULL, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_WRITABLE_PROPERTY("Pairable", "b", NULL, set_quiet, 0, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};
static const sd_bus_vtable MANAGER[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("RegisterAgent", "os", "", m_agent, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestDefaultAgent", "o", "", m_ok, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};
int main(void) {
  setvbuf(stdout, NULL, _IOLBF, 0);
  setvbuf(stdin, NULL, _IONBF, 0);
  if (sd_bus_open_system(&b) < 0) return 1;
  sd_bus_add_object_manager(b, NULL, "/");
  sd_bus_add_object_vtable(b, NULL, "/org/bluez", "org.bluez.AgentManager1", MANAGER, NULL);
  sd_bus_add_object_vtable(b, NULL, A, "org.bluez.Adapter1", ADAPTER, &powered);
  for (int i = 1; i < N; i++) {
    snprintf(D[i].path, sizeof D[i].path, A "/dev_AA_BB_CC_DD_EE_0%d", i);
    snprintf(D[i].fd, sizeof D[i].fd, "%s/fd0", D[i].path);
    if (sd_bus_add_object_vtable(b, NULL, D[i].path, DEV, DEVICE, &D[i]) < 0) return 2;
  }
  if (sd_bus_request_name(b, "org.bluez", 0) < 0) return 3;
  puts("ready");
  for (char line[64];;) {
    while (sd_bus_process(b, NULL) > 0) {}
    sd_bus_flush(b);
    struct pollfd f[] = {{sd_bus_get_fd(b), POLLIN, 0}, {0, POLLIN, 0}};
    if (poll(f, 2, -1) < 0) return 4;
    if (!f[1].revents) continue;
    if (!fgets(line, sizeof line, stdin)) return 0;
    int i;
    char what[32];
    if (!strncmp(line, "fail", 4)) sd_bus_reply_method_errorf(answer_late, "org.bluez.Error.AuthenticationCanceled", "x");
    else if (sscanf(line, "agent %d %31s", &i, what) == 2) {
      bool service = !strcmp(what, "AuthorizeService"), code = !strcmp(what, "RequestConfirmation");
      if (service) sd_bus_call_method_async(b, NULL, agent, "/labwc/agent", "org.bluez.Agent1", what, agent_answer, NULL, "os", D[i].path, D[1].uuid);
      else if (code) sd_bus_call_method_async(b, NULL, agent, "/labwc/agent", "org.bluez.Agent1", what, agent_answer, NULL, "ou", D[i].path, 123456);
      else sd_bus_call_method_async(b, NULL, agent, "/labwc/agent", "org.bluez.Agent1", what, agent_answer, NULL, "o", D[i].path);
    } else if (sscanf(line, "drop %d", &i) == 1) link_set(&D[i], 0);
    else if (sscanf(line, "back %d", &i) == 1) link_set(&D[i], 1);
  }
}
