/* pane/calendar.c: panel del reloj: hora, mes y dias */
#include "pane/pane.h"
#include <langinfo.h>

static void cal_schedule(void);

static int cal_tick(sd_event_source *src, uint64_t t, void *data) {
  P.clock_timer = sd_event_source_unref(src);
  if (P.open && P.kind == PANE_CAL) {
    if (time(NULL) % 60) pane_row_dirty(0); else surf_dirty(&P.surf); /* solo la hora; cada minuto todo, por si cambio el dia */
    cal_schedule();
  }
  return 0;
}
static void cal_schedule(void) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  P.clock_timer = timer_after(1000 - ts.tv_nsec / 1000000, cal_tick, NULL);
}
void cal_clock(Ctx *c, int y) {
  time_t now = time(NULL);
  struct tm tm;
  localtime_r(&now, &tm);
  char digits[32], suffix[32] = "";
  strftime(digits, sizeof digits, S.clock24 ? "%H:%M:%S" : "%I:%M:%S", &tm);
  if (!S.clock24) strftime(suffix, sizeof suffix, "%p", &tm);
  int w = text_px(c, 46, true, 22, y, 60, C_FG, digits + (!S.clock24 && digits[0] == '0'));
  if (*suffix && text_px_width(c, 19, suffix) <= PW - w - 48)
    text_px(c, 19, false, 32 + w, y + 22, 30, C_DIM, suffix);
  else if (*suffix) text_draw(c, F_NORMAL, 32 + w, y + 21, 30, PW - w - 48, C_DIM, suffix);
}
void cal_rows(void) {
  time_t now = time(NULL);
  char date[96];
  strftime(date, sizeof date, "%A, %B %-d, %Y", localtime(&now));
  row_add(R_TITLE, 0, NULL, NULL);
  row_add(R_LINK, 1, date, NULL);
  row_add(R_SEP, 0, NULL, NULL);
  row_add(R_CAL, 2, NULL, NULL);
  row_add(R_SEP, 0, NULL, NULL);
  row_add(R_LINK, 3, "Date and time settings", NULL);
  if (!P.clock_timer) cal_schedule();
}
static void cal_month(int *y, int *m) { /* el mes que se ve */
  time_t t = time(NULL);
  struct tm tm;
  localtime_r(&t, &tm);
  int k = tm.tm_year * 12 + tm.tm_mon + P.cal;
  *y = k / 12 + 1900; *m = k % 12;
}
static int first_wday(void) { /* el primer dia de la semana segun el idioma (1 = domingo) */
  int d = 1;
#ifdef _NL_TIME_FIRST_WEEKDAY
  d = *nl_langinfo(_NL_TIME_FIRST_WEEKDAY);
#endif
  return d >= 1 && d <= 7 ? d - 1 : 0;
}
void cal_paint(Ctx *c, int y) {
  int yy, mm;
  cal_month(&yy, &mm);
  struct tm tm = {.tm_year = yy - 1900, .tm_mon = mm, .tm_mday = 1, .tm_hour = 12};
  mktime(&tm);
  char s[64];
  strftime(s, sizeof s, "%B %Y", &tm);
  bool hot = P.hover >= 0 && P.r[P.hover].k == R_CAL;
  text_draw(c, F_NORMAL, 24, y, CAL_HEAD, PW - 140, hot && P.hpart == 3 ? C_LINK : C_FG, s);
  for (int b = 0; b < 2; b++) { /* flechas: mes anterior (arriba) y siguiente (abajo) */
    int bx = PW - PAD - 96 + b * 48;
    if (hot && P.hpart == b + 1) fill(c, bx, y + 4, 48, CAL_HEAD - 8, C_HOVER);
    for (int k = 0; k < 8; k++) {
      int ry = y + CAL_HEAD / 2 + (b ? k - 4 : 4 - k);
      fill(c, bx + 16 + k, ry, 2, 1, C_FG);
      fill(c, bx + 30 - k, ry, 2, 1, C_FG);
    }
  }
  int fw = first_wday(), cw = CAL_CW, x0 = PAD + (PW - 2 * PAD - 7 * cw) / 2;
  y += CAL_HEAD;
  for (int i = 0; i < 7; i++) {
    struct tm w = {.tm_wday = (fw + i) % 7};
    char a[16];
    strftime(a, sizeof a, "%a", &w);
    char *end = a;
    for (int j = 0; j < 2 && *end; j++) {
      end++;
      while ((*end & 0xc0) == 0x80) end++;
    }
    *end = 0;
    text_draw(c, F_NORMAL, x0 + i * cw + (cw - text_width(c, F_NORMAL, a)) / 2, y, CAL_WD, 0, C_FG, a);
  }
  y += CAL_WD;
  time_t now = time(NULL);
  struct tm today;
  localtime_r(&now, &today);
  static const int DM[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  bool leap = (yy % 4 == 0 && yy % 100) || yy % 400 == 0;
  int pm = (mm + 11) % 12, ppy = mm ? yy : yy - 1;
  bool pleap = (ppy % 4 == 0 && ppy % 100) || ppy % 400 == 0;
  int days = DM[mm] + (mm == 1 && leap), pdays = DM[pm] + (pm == 1 && pleap);
  int lead = (tm.tm_wday - fw + 7) % 7;
  bool this_month = today.tm_year == yy - 1900 && today.tm_mon == mm;
  for (int k = 0; k < 42; k++) {
    int day = k - lead + 1, cx = x0 + k % 7 * cw, cy = y + k / 7 * CAL_CELL;
    bool in = day >= 1 && day <= days, is_today = in && this_month && day == today.tm_mday;
    bool selected = P.selected_date ? P.selected_date == (yy * 12 + mm) * 100 + day && in : is_today;
    if (selected || (hot && P.hpart == k + 10)) {
      fill(c, cx + 1, cy + 1, cw - 2, CAL_CELL - 2, selected ? C_ACCENT_HI : C_LINE);
      fill(c, cx + 3, cy + 3, cw - 6, CAL_CELL - 6, C_BG);
    }
    if (is_today) fill(c, cx + 4, cy + 4, cw - 8, CAL_CELL - 8, C_ACCENT);
    char n[4];
    snprintf(n, sizeof n, "%d", day < 1 ? pdays + day : day > days ? day - days : day);
    text_draw(c, F_NORMAL, cx + (cw - text_width(c, F_NORMAL, n)) / 2, cy, CAL_CELL, 0, in ? C_FG : C_DIM, n);
  }
}
int cal_part(int x, int y) { /* 1 anterior, 2 siguiente, 3 el titulo (vuelve a hoy) */
  if (y < CAL_HEAD) {
    if (x >= PW - PAD - 96 && x < PW - PAD) return 1 + (x - (PW - PAD - 96)) / 48;
    return x < PW / 2 ? 3 : 0;
  }
  y -= CAL_HEAD + CAL_WD;
  if (y < 0 || y >= 6 * CAL_CELL || x < PAD || x >= PW - PAD) return 0;
  return 10 + y / CAL_CELL * 7 + (x - PAD) / CAL_CW;
}
void cal_act(Row *r, int part) {
  if (r->id == 3) { pane_close(); open_settings("Date & time"); return; }
  if (r->id == 1 || part == 3) P.cal = P.selected_date = 0;
  else if (part >= 10) {
    int yy, mm;
    cal_month(&yy, &mm);
    struct tm tm = {.tm_year = yy - 1900, .tm_mon = mm, .tm_mday = 1, .tm_hour = 12, .tm_isdst = -1};
    mktime(&tm);
    tm.tm_mday += part - 10 - (tm.tm_wday - first_wday() + 7) % 7;
    tm.tm_isdst = -1;
    mktime(&tm);
    int month = (tm.tm_year + 1900) * 12 + tm.tm_mon;
    P.cal += month - (yy * 12 + mm);
    P.selected_date = month * 100 + tm.tm_mday;
  } else if (part) P.cal += part == 1 ? -1 : 1;
  surf_dirty(&P.surf);
}
void pane_tick(void) { if (P.open && P.kind == PANE_CAL) pane_rebuild(); }
