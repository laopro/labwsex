/* pane/bluetooth.c: panel de Bluetooth: la lista, buscar y los clics (lo demas, en system/bluetooth.c) */
#include "pane/pane.h"

static bool shown(void) { return P.open && P.kind == PANE_BT; }
void bt_pane_changed(void) { if (shown()) pane_rebuild(); }
bool bt_pane_say(const char *text) { if (shown()) pane_say(text); return shown(); } /* false: cerrado, va como aviso */
static bool nameless(const char *s) { return strlen(s) == 17 && s[2] == '-' && s[5] == '-'; }
/* como el Wi-Fi: clic despliega el aparato con sus botones */
static void device_row(const BtDev *d, int i) {
  const char *doing = bt_doing(d->path);
  char sub[96];
  if (doing) snprintf(sub, sizeof sub, "%s", doing);
  else if (d->connected && d->battery >= 0) snprintf(sub, sizeof sub, "Connected · Battery %d%%", d->battery);
  else snprintf(sub, sizeof sub, "%s", d->connected ? "Connected" : d->paired ? "Not connected" : "Not paired");
  Row *r = row_add(R_ITEM, 100 + i, d->name, sub);
  bool open = !strcmp(P.sel, d->path);
  r->on = d->connected || open;
  snprintf(r->icon, sizeof r->icon, "%s-symbolic", d->icon[0] ? d->icon : "bluetooth");
  snprintf(r->data, sizeof r->data, "%s", d->path);
  if (!open) return;
  bool cancel = doing && !d->connected;
  r = row_add(R_BTNS, 3, cancel ? "Cancel" : d->connected ? "Disconnect" : d->paired ? "Connect" : "Pair", d->paired ? "Remove" : NULL);
  r->val = cancel || d->connected ? BT_DISCONNECT : d->paired ? BT_CONNECT : BT_PAIR;
  snprintf(r->data, sizeof r->data, "%s", d->path);
}
static int devices(bool paired) { /* los conectados primero */
  int n = 0;
  for (int pass = 1; pass >= 0; pass--)
    for (int i = 0; i < bt.n; i++) {
      const BtDev *d = &bt.dev[i];
      if (d->connected != pass || (d->paired || d->connected) != paired || !d->name[0] || (!paired && nameless(d->name))) continue;
      if (!n++ && !paired) row_add(R_TEXT, 0, "Other devices", NULL);
      device_row(d, i);
    }
  return n;
}
void bt_rows(void) {
  if (bt.on < 0) { row_add(R_TITLE, 0, "Bluetooth", NULL); row_add(R_TEXT, 0, "No Bluetooth adapter", NULL); return; }
  row_add(R_TOGGLE, 1, "Bluetooth", NULL)->on = bt.on;
  pane_status();
  row_add(R_SEP, 0, NULL, NULL);
  if (bt.on) {
    int mine = devices(true), others = devices(false);
    if (bt_scanning() && !others) row_add(R_TEXT, 0, "Put the device in pairing mode", NULL);
    else if (!mine && !others) row_add(R_TEXT, 0, "No devices yet", NULL);
    row_add(R_BUTTON, 2, bt_scanning() ? "Searching…" : "Add a device", NULL);
  } else row_add(R_TEXT, 0, "Bluetooth is off", NULL);
  row_add(R_LINK, 900, "Bluetooth settings", NULL); /* como Windows 10: al final, la pagina de Configuracion */
}
void bt_act(Row *r, int part) {
  if (r->id == 900) { pane_close(); open_settings("Bluetooth"); return; }
  P.status[0] = 0;
  if (r->id == 1) {
    r->on = !r->on;
    surf_dirty(&P.surf);
    bt_power(r->on);
  } else if (r->id == 2) bt_scan(!bt_scanning());
  else if (r->id == 3) {
    char path[128];
    snprintf(path, sizeof path, "%s", r->data); /* la fila se rehace al empezar */
    bt_do(part == 2 ? BT_FORGET : r->val, path);
  } else if (r->id >= 100) {
    bool same = !strcmp(P.sel, r->data);
    snprintf(P.sel, sizeof P.sel, "%s", same ? "" : r->data);
    pane_rebuild();
  }
}
