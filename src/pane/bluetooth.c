/* pane/bluetooth.c: panel de Bluetooth: la lista, buscar y los clics (lo demas, en system/bluetooth.c) */
#include "pane/pane.h"

static bool shown(void) { return P.open && P.kind == PANE_BT; }
void bt_pane_changed(void) { if (shown()) pane_rebuild(); }
bool bt_pane_say(const char *text) { if (shown()) pane_say(text); return shown(); } /* false: cerrado, va como aviso */
static bool nameless(const char *s) { return strlen(s) == 17 && s[2] == '-' && s[5] == '-'; }
static void device_row(const BtDev *d, int i) {
  const char *doing = bt_doing(d->path);
  char sub[96];
  if (doing) snprintf(sub, sizeof sub, "%s", doing);
  else if (d->connected && d->battery >= 0) snprintf(sub, sizeof sub, "Connected · battery %d%%", d->battery);
  else snprintf(sub, sizeof sub, "%s", d->connected ? "Connected · click to disconnect" : d->paired ? "Paired · click to connect" : "Click to pair");
  Row *r = row_add(R_ITEM, 100 + i, d->name, sub);
  r->on = d->connected;
  r->trash = d->paired;
  r->val = d->connected ? BT_DISCONNECT : d->paired ? BT_CONNECT : BT_PAIR;
  snprintf(r->icon, sizeof r->icon, "%s", d->icon[0] ? d->icon : "bluetooth-symbolic");
  snprintf(r->data, sizeof r->data, "%s", d->path);
}
void bt_rows(void) {
  if (bt.on < 0) { row_add(R_TITLE, 0, "Bluetooth", NULL); row_add(R_TEXT, 0, "No Bluetooth adapter", NULL); return; }
  row_add(R_TOGGLE, 1, "Bluetooth", NULL)->on = bt.on;
  if (P.status[0]) row_add(R_TEXT, 0, P.status, NULL);
  row_add(R_SEP, 0, NULL, NULL);
  if (!bt.on) row_add(R_TEXT, 0, "Bluetooth is off", NULL);
  /* conectados primero, luego emparejados, luego el resto */
  for (int pass = 0; bt.on && pass < 3; pass++)
    for (int i = 0; i < bt.n; i++) {
      const BtDev *d = &bt.dev[i];
      if ((d->connected ? 0 : d->paired ? 1 : 2) == pass && d->name[0] && (pass < 2 || !nameless(d->name))) device_row(d, i);
    }
  if (bt.on) row_add(R_BUTTON, 2, bt_scanning() ? "Searching…" : "Search for devices", NULL);
  row_add(R_LINK, 900, "Bluetooth settings", NULL); /* como Windows 10: al final, la pagina de Configuracion */
}
void bt_act(Row *r, int part) {
  if (r->id == 900) { pane_close(); open_settings("Bluetooth"); return; }
  P.status[0] = 0;
  if (r->id == 1) {
    r->on = !r->on;
    surf_dirty(&P.surf);
    bt_power(r->on);
  } else if (r->id == 2) bt_scan(true);
  else if (r->id >= 100) {
    char path[128];
    snprintf(path, sizeof path, "%s", r->data); /* la fila se rehace al empezar */
    bt_do(part == 1 && r->trash ? BT_FORGET : r->val, path);
  }
}
