/* Stopwatch & Timer - a HorizonOS app.

   Stopwatch: Start/Stop (Space), Lap (L), Reset (R).
   Timer: set it with the buttons or the arrow keys, Start/Pause (Space),
   Reset (R). It rings when it reaches zero.
   Tab switches between the two. */
#define HZAPP_APP
#include "../../sdk/hzapp.h"

#define W 380
#define H 330
#define MAXLAPS 50

struct state {
    int tab;                                    /* 0 stopwatch, 1 timer */
    /* stopwatch */
    int sw_running; hz_u32 sw_start, sw_acc;    /* acc: ms counted before the last start */
    hz_u32 laps[MAXLAPS]; int nlaps;
    /* timer */
    int tm_running, tm_ringing; hz_u32 tm_set, tm_left, tm_last, ring_next; int rings;
    int pressed;                                /* button under the mouse, for drawing */
    hz_u32 last_paint;
};

static const hz_color BG = HZ_RGB(24, 26, 38), PANEL = HZ_RGB(36, 39, 56), DIM = HZ_RGB(130, 136, 170),
                      TEXT = HZ_RGB(235, 238, 255), RED = HZ_RGB(255, 96, 96), GREEN = HZ_RGB(110, 230, 140);

static hz_u32 sw_now(struct state *s) { return s->sw_acc + (s->sw_running ? hz->ms() - s->sw_start : 0); }

/* "mm:ss.cc", or "h:mm:ss.cc" past an hour */
static void fmt_time(char *buf, int size, hz_u32 ms, int hundredths) {
    hz_u32 h = ms / 3600000, m = ms / 60000 % 60, sec = ms / 1000 % 60, cs = ms / 10 % 100;
    if (hundredths) {
        if (h) hz->format(buf, size, "%u:%u%u:%u%u.%u%u", h, m / 10, m % 10, sec / 10, sec % 10, cs / 10, cs % 10);
        else hz->format(buf, size, "%u%u:%u%u.%u%u", m / 10, m % 10, sec / 10, sec % 10, cs / 10, cs % 10);
    } else {
        if (h) hz->format(buf, size, "%u:%u%u:%u%u", h, m / 10, m % 10, sec / 10, sec % 10);
        else hz->format(buf, size, "%u%u:%u%u", m / 10, m % 10, sec / 10, sec % 10);
    }
}

/* ---------------------------------------------------------------- buttons */
struct btn { int x, y, w, h, id; const char *label; };
enum { B_TAB_SW = 1, B_TAB_TM, B_START, B_LAP, B_RESET, B_M1, B_M3, B_M5, B_M10, B_PLUS_M, B_MINUS_M, B_PLUS_S, B_MINUS_S };
static int buttons(struct state *s, struct btn *b) {
    int n = 0;
    b[n++] = (struct btn){ 10, 10, 175, 30, B_TAB_SW, "Stopwatch" };
    b[n++] = (struct btn){ 195, 10, 175, 30, B_TAB_TM, "Timer" };
    if (s->tab == 0) {
        b[n++] = (struct btn){ 20, 150, 105, 34, B_START, s->sw_running ? "Stop" : "Start" };
        b[n++] = (struct btn){ 137, 150, 105, 34, B_LAP, "Lap" };
        b[n++] = (struct btn){ 254, 150, 105, 34, B_RESET, "Reset" };
    } else {
        if (!s->tm_running) {
            b[n++] = (struct btn){ 60, 64, 40, 24, B_PLUS_M, "+" };
            b[n++] = (struct btn){ 60, 128, 40, 24, B_MINUS_M, "-" };
            b[n++] = (struct btn){ 280, 64, 40, 24, B_PLUS_S, "+" };
            b[n++] = (struct btn){ 280, 128, 40, 24, B_MINUS_S, "-" };
        }
        b[n++] = (struct btn){ 20, 170, 160, 34, B_START, s->tm_ringing ? "Stop ringing" : s->tm_running ? "Pause" : "Start" };
        b[n++] = (struct btn){ 200, 170, 160, 34, B_RESET, "Reset" };
        b[n++] = (struct btn){ 20, 220, 75, 28, B_M1, "1 min" };
        b[n++] = (struct btn){ 105, 220, 75, 28, B_M3, "3 min" };
        b[n++] = (struct btn){ 200, 220, 75, 28, B_M5, "5 min" };
        b[n++] = (struct btn){ 285, 220, 75, 28, B_M10, "10 min" };
    }
    return n;
}

/* ---------------------------------------------------------------- drawing */
static void center(hz_window *w, int y, const char *t, hz_color c, int scale) { hz->text(w, (W - hz->text_width(t, scale)) / 2, y, t, c, scale); }

static void paint(hz_window *w) {
    struct state *s = hz->window_data(w);
    hz->fill(w, 0, 0, W, H, BG);
    struct btn b[16]; int n = buttons(s, b);
    char t[40];
    if (s->tab == 0) {
        fmt_time(t, sizeof t, sw_now(s), 1);
        hz->fill(w, 20, 56, W - 40, 80, PANEL);
        center(w, 72, t, s->sw_running ? GREEN : TEXT, 3);
        center(w, 120, s->sw_running ? "running" : sw_now(s) ? "stopped" : "Space starts, L takes a lap", DIM, 1);
        hz->text(w, 20, 198, "Laps", DIM, 1);
        if (!s->nlaps) hz->text(w, 20, 220, "No laps yet.", DIM, 1);
        /* newest first, as many as fit */
        for (int i = s->nlaps - 1, row = 0; i >= 0 && row < 6; i--, row++) {
            char a[24], d[24], line[64];
            fmt_time(a, sizeof a, s->laps[i], 1);
            fmt_time(d, sizeof d, s->laps[i] - (i ? s->laps[i - 1] : 0), 1);
            hz->format(line, sizeof line, "Lap %d", i + 1);
            int y = 218 + row * 18;
            hz->text(w, 20, y, line, TEXT, 1);
            hz->text(w, 110, y, d, GREEN, 1);
            hz->text(w, 230, y, a, DIM, 1);
        }
    } else {
        hz_u32 left = s->tm_running || s->tm_left != s->tm_set || s->tm_ringing ? s->tm_left : s->tm_set;
        fmt_time(t, sizeof t, left + 999, 0);                  /* round up: 0:00 only at the end */
        if (s->tm_ringing) fmt_time(t, sizeof t, 0, 0);
        int flash = s->tm_ringing && (hz->ms() / 300) % 2;
        hz->fill(w, 20, 56, W - 40, 104, flash ? HZ_RGB(120, 30, 40) : PANEL);
        center(w, 84, t, s->tm_ringing ? RED : s->tm_running ? GREEN : TEXT, 4);
        if (!s->tm_running && !s->tm_ringing) { hz->text(w, 112, 70, "minutes", DIM, 1); hz->text(w, 214, 136, "seconds", DIM, 1); }
        hz->text(w, 20, 268, s->tm_ringing ? "Time's up!" : s->tm_running ? "Counting down..." : "Arrows: Up/Down minutes, Left/Right seconds", s->tm_ringing ? RED : DIM, 1);
    }
    for (int i = 0; i < n; i++) {
        int active = (b[i].id == B_TAB_SW && s->tab == 0) || (b[i].id == B_TAB_TM && s->tab == 1);
        hz->button(w, b[i].x, b[i].y, b[i].w, b[i].h, b[i].label, s->pressed == b[i].id || active);
    }
    hz->text(w, 20, H - 24, "Tab: switch   Space: start/stop   R: reset", HZ_RGB(80, 86, 120), 1);
}

/* ---------------------------------------------------------------- actions */
static void set_timer(struct state *s, hz_u32 ms) {
    if (ms > 99 * 60000 + 59000) ms = 99 * 60000 + 59000;
    s->tm_set = s->tm_left = ms; s->tm_running = s->tm_ringing = 0;
}
static void act(hz_window *w, struct state *s, int id) {
    hz_u32 now = hz->ms();
    switch (id) {
    case B_TAB_SW: s->tab = 0; break;
    case B_TAB_TM: s->tab = 1; break;
    case B_START:
        if (s->tab == 0) {
            if (s->sw_running) { s->sw_acc += now - s->sw_start; s->sw_running = 0; }
            else { s->sw_start = now; s->sw_running = 1; }
        } else if (s->tm_ringing) { s->tm_ringing = 0; s->tm_left = s->tm_set; }
        else if (s->tm_running) s->tm_running = 0;
        else if (s->tm_left) { s->tm_running = 1; s->tm_last = now; }
        break;
    case B_LAP:
        if (s->tab == 0 && s->sw_running && s->nlaps < MAXLAPS) s->laps[s->nlaps++] = sw_now(s);
        break;
    case B_RESET:
        if (s->tab == 0) { s->sw_running = 0; s->sw_acc = 0; s->nlaps = 0; }
        else { s->tm_running = s->tm_ringing = 0; s->tm_left = s->tm_set; }
        break;
    case B_M1: set_timer(s, 60000); break;
    case B_M3: set_timer(s, 180000); break;
    case B_M5: set_timer(s, 300000); break;
    case B_M10: set_timer(s, 600000); break;
    case B_PLUS_M: set_timer(s, s->tm_set + 60000); break;
    case B_MINUS_M: set_timer(s, s->tm_set >= 60000 ? s->tm_set - 60000 : 0); break;
    case B_PLUS_S: set_timer(s, s->tm_set + 5000); break;
    case B_MINUS_S: set_timer(s, s->tm_set >= 5000 ? s->tm_set - 5000 : 0); break;
    }
    hz->window_title(w, s->tab ? "Timer" : "Stopwatch");
    hz->redraw();
}

static void mouse(hz_window *w, int x, int y, int buttons_, int kind) {
    (void)buttons_;
    struct state *s = hz->window_data(w);
    struct btn b[16]; int n = buttons(s, b), hit = 0;
    for (int i = 0; i < n; i++) if (x >= b[i].x && x < b[i].x + b[i].w && y >= b[i].y && y < b[i].y + b[i].h) hit = b[i].id;
    if (kind == HZ_MOUSE_DOWN || kind == HZ_DOUBLE_CLICK) { s->pressed = hit; hz->redraw(); }
    else if (kind == HZ_MOUSE_UP) { if (hit && hit == s->pressed) act(w, s, hit); s->pressed = 0; hz->redraw(); }
}
static void key(hz_window *w, int k, int mods) {
    (void)mods;
    struct state *s = hz->window_data(w);
    if (k == HZ_KEY_TAB) act(w, s, s->tab ? B_TAB_SW : B_TAB_TM);
    else if (k == ' ' || k == HZ_KEY_ENTER) act(w, s, B_START);
    else if (k == 'r' || k == 'R') act(w, s, B_RESET);
    else if (k == 'l' || k == 'L') act(w, s, B_LAP);
    else if (s->tab == 1 && !s->tm_running) {
        if (k == HZ_KEY_UP) act(w, s, B_PLUS_M);
        else if (k == HZ_KEY_DOWN) act(w, s, B_MINUS_M);
        else if (k == HZ_KEY_RIGHT) act(w, s, B_PLUS_S);
        else if (k == HZ_KEY_LEFT) act(w, s, B_MINUS_S);
    }
}

static void tick(hz_window *w) {
    struct state *s = hz->window_data(w);
    hz_u32 now = hz->ms();
    if (s->tm_running) {
        hz_u32 d = now - s->tm_last; s->tm_last = now;
        if (d >= s->tm_left) {
            s->tm_left = 0; s->tm_running = 0; s->tm_ringing = 1; s->rings = 0; s->ring_next = now;
            hz->notify("Timer: time's up!");
            if (s->tab != 1) { s->tab = 1; hz->window_title(w, "Timer"); }
        } else s->tm_left -= d;
    }
    if (s->tm_ringing && (int)(now - s->ring_next) >= 0) {
        if (s->rings < 10) {                            /* three short beeps, every second, ten times */
            for (int i = 0; i < 3; i++) hz->tone(1320, 90, HZ_TRIANGLE, i * 140);
            s->rings++;
        }
        s->ring_next = now + 1000;
    }
    /* the clock face changes every 10 ms; repaint a little less often */
    if ((s->sw_running || s->tm_running || s->tm_ringing) && now - s->last_paint >= 30) { s->last_paint = now; hz->redraw(); }
}
static void closed(hz_window *w) { hz->free(hz->window_data(w)); }

HZ_MAIN {
    struct state *s = hz->alloc(sizeof *s);
    if (!s) return 1;
    s->tm_set = s->tm_left = 5 * 60000;
    static const struct hz_handlers h = { paint, key, mouse, tick, closed };
    if (!hz->window_open("Stopwatch", W, H, &h, s)) { hz->free(s); return 2; }
    return 0;
}
