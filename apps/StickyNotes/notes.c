/* Sticky Notes - a HorizonOS app.

   Coloured notes on a board. Click a note to type on it, drag it by its top
   strip, click the dot to change its colour and the x (twice) to throw it
   away. Everything is saved in /Documents/Sticky Notes.txt. */
#define HZAPP_APP
#include "../../sdk/hzapp.h"

#define W 660
#define H 460
#define BAR 40                                  /* toolbar height */
#define NW 176                                  /* note size */
#define NH 156
#define STRIP 20
#define MAXNOTES 16
#define MAXTEXT 320
#define COLS ((NW - 12) / 8)                    /* characters per line */
#define ROWS ((NH - STRIP - 10) / 16)           /* lines that fit */

static const char *SAVE = "/Documents/Sticky Notes.txt";

struct note { int x, y, color, len, cur; char text[MAXTEXT + 1]; };
struct state {
    struct note n[MAXNOTES]; int count;         /* drawn in order: the last is on top */
    int focus;                                  /* note being typed on, or -1 */
    int drag; int dx, dy;                       /* note being dragged, or -1 */
    int del_armed; hz_u32 del_until;            /* first click on x: armed for 2 s */
    int dirty; hz_u32 changed_at;
    int pressed_new;
};

static const hz_color paper[] = { HZ_RGB(255, 236, 120), HZ_RGB(255, 170, 200), HZ_RGB(170, 235, 150),
                                  HZ_RGB(150, 210, 255), HZ_RGB(255, 196, 120), HZ_RGB(210, 180, 255) };
static const hz_color strip[] = { HZ_RGB(240, 212, 70), HZ_RGB(240, 130, 170), HZ_RGB(120, 205, 100),
                                  HZ_RGB(100, 175, 240), HZ_RGB(245, 160, 70), HZ_RGB(175, 140, 240) };
#define NCOLORS 6
static const hz_color INK = HZ_RGB(40, 36, 30);

/* ---------------------------------------------------------------- saving and loading */
static void save(struct state *s) {
    int cap = 64 + s->count * (MAXTEXT * 3 + 40);
    char *buf = hz->alloc(cap);
    if (!buf) return;
    int p = hz->format(buf, cap, "HorizonOS Sticky Notes 1\n");
    for (int i = 0; i < s->count; i++) {
        struct note *n = &s->n[i];
        p += hz->format(buf + p, cap - p, "@ %d %d %d\n| ", n->x, n->y, n->color);
        for (int k = 0; k < n->len && p < cap - 4; k++) {
            buf[p++] = n->text[k];
            if (n->text[k] == '\n') { buf[p++] = '|'; buf[p++] = ' '; }
        }
        buf[p++] = '\n';
    }
    hz->file_write(SAVE, buf, p);
    hz->free(buf);
    s->dirty = 0;
}
static int num(const char **p) {
    int v = 0, neg = 0;
    while (**p == ' ') (*p)++;
    if (**p == '-') { neg = 1; (*p)++; }
    while (**p >= '0' && **p <= '9') v = v * 10 + *(*p)++ - '0';
    return neg ? -v : v;
}
static void load(struct state *s) {
    void *data; hz_u32 size;
    if (!hz->file_read(SAVE, &data, &size)) return;
    const char *t = data, *end = t + size;
    struct note *n = 0; int lines = 0;
    while (t < end) {
        const char *e = t; while (e < end && *e != '\n') e++;
        if (*t == '@' && s->count < MAXNOTES) {
            const char *q = t + 1;
            n = &s->n[s->count++];
            n->x = num(&q); n->y = num(&q); n->color = num(&q) % NCOLORS;
            if (n->color < 0) n->color = 0;
            n->len = 0; lines = 0;
        } else if (*t == '|' && n) {
            const char *q = t + 1; if (q < e && *q == ' ') q++;
            if (lines++ && n->len < MAXTEXT) n->text[n->len++] = '\n';     /* a line after the first */
            while (q < e && n->len < MAXTEXT) n->text[n->len++] = *q++;
        }
        t = e + 1;
    }
    for (int i = 0; i < s->count; i++) {
        struct note *m = &s->n[i];
        m->text[m->len] = 0; m->cur = m->len;
        if (m->x < 0) m->x = 0;
        if (m->x > W - NW) m->x = W - NW;
        if (m->y < BAR) m->y = BAR;
        if (m->y > H - NH) m->y = H - NH;
    }
    hz->free(data);
}
static void changed(struct state *s) { s->dirty = 1; s->changed_at = hz->ms(); hz->redraw(); }

/* ---------------------------------------------------------------- layout: wrap a note's text */
/* calls fn for every screen line: start index, length, row */
struct line { int start, len; };
static int wrap(const struct note *n, struct line *out, int max) {
    int count = 0, i = 0;
    while (count < max) {
        int start = i, last_space = -1, len = 0;
        while (i < n->len && n->text[i] != '\n' && len < COLS) { if (n->text[i] == ' ') last_space = i; i++; len++; }
        if (i < n->len && n->text[i] != '\n' && len == COLS && last_space > start) { i = last_space + 1; len = i - start; }
        out[count].start = start; out[count].len = len; count++;
        if (i < n->len && n->text[i] == '\n') { i++; if (i == n->len && count < max) { out[count].start = i; out[count].len = 0; count++; break; } }
        else if (i >= n->len) break;
    }
    return count;
}

/* ---------------------------------------------------------------- drawing */
static void paint(hz_window *w) {
    struct state *s = hz->window_data(w);
    hz->fill(w, 0, 0, W, H, HZ_RGB(58, 64, 80));
    for (int y = BAR; y < H; y += 24) for (int x = (y / 24 % 2) * 12; x < W; x += 24) hz->fill(w, x, y, 2, 2, HZ_RGB(70, 77, 95));
    hz->fill(w, 0, 0, W, BAR, HZ_RGB(36, 40, 52));
    hz->button(w, 8, 6, 120, 28, "+ New note", s->pressed_new);
    char info[80];
    hz->format(info, sizeof info, "%d note%s. Saved in Documents.", s->count, s->count == 1 ? "" : "s");
    hz->text(w, 140, 12, s->count ? info : "Click + New note (or Ctrl+N) to start.", HZ_RGB(170, 176, 200), 1);
    for (int i = 0; i < s->count; i++) {
        struct note *n = &s->n[i];
        hz->fill(w, n->x + 4, n->y + 4, NW, NH, HZ_RGB(36, 40, 50));            /* shadow */
        hz->fill(w, n->x, n->y, NW, NH, paper[n->color]);
        hz->fill(w, n->x, n->y, NW, STRIP, strip[n->color]);
        hz->circle(w, n->x + 11, n->y + 10, 5, paper[(n->color + 1) % NCOLORS], 1);   /* colour dot: shows the next colour */
        hz->circle(w, n->x + 11, n->y + 10, 5, INK, 0);
        int armed = s->del_armed == i + 1;
        if (armed) { hz->fill(w, n->x + NW - 66, n->y + 2, 64, 16, HZ_RGB(200, 50, 50)); hz->text(w, n->x + NW - 62, n->y + 2, "Delete?", HZ_RGB(255, 255, 255), 1); }
        else hz->text(w, n->x + NW - 14, n->y + 2, "x", INK, 1);
        if (s->focus == i) hz->rect(w, n->x - 2, n->y - 2, NW + 4, NH + 4, HZ_RGB(255, 255, 255));
        struct line ln[ROWS + 8]; int nl = wrap(n, ln, ROWS + 8);
        int first = 0;
        if (s->focus == i) {                                /* keep the cursor's line in view */
            int cl = 0; for (int k = 0; k < nl; k++) if (n->cur >= ln[k].start) cl = k;
            if (cl >= ROWS) first = cl - ROWS + 1;
        }
        for (int r = 0; r < ROWS && first + r < nl; r++) {
            char t[COLS + 1]; int L = ln[first + r].len;
            for (int k = 0; k < L; k++) t[k] = n->text[ln[first + r].start + k];
            t[L] = 0;
            hz->text(w, n->x + 6, n->y + STRIP + 4 + r * 16, t, INK, 1);
        }
        if (!n->len && s->focus != i) hz->text(w, n->x + 6, n->y + STRIP + 4, "(empty)", HZ_RGB(140, 130, 100), 1);
        if (s->focus == i && (hz->ms() / 500) % 2 == 0) {
            int cl = 0; for (int k = 0; k < nl; k++) if (n->cur >= ln[k].start) cl = k;
            int col = n->cur - ln[cl].start; if (col > COLS) col = COLS;
            int row = cl - first;
            if (row >= 0 && row < ROWS) hz->fill(w, n->x + 6 + col * 8, n->y + STRIP + 4 + row * 16, 2, 16, INK);
        }
    }
}

/* ---------------------------------------------------------------- notes */
static void raise_note(struct state *s, int i) {             /* to the top; returns its new index via s->focus */
    struct note t = s->n[i];
    for (int k = i; k < s->count - 1; k++) s->n[k] = s->n[k + 1];
    s->n[s->count - 1] = t;
}
static void new_note(struct state *s) {
    if (s->count >= MAXNOTES) { hz->message("Sticky Notes", "The board is full (16 notes). Throw one away first."); return; }
    struct note *n = &s->n[s->count];
    n->x = 20 + (s->count * 37) % (W - NW - 40);
    n->y = BAR + 14 + (s->count * 23) % (H - NH - BAR - 20);
    n->color = s->count % NCOLORS; n->len = n->cur = 0; n->text[0] = 0;
    s->focus = s->count++;
    changed(s);
}
static void delete_note(struct state *s, int i) {
    for (int k = i; k < s->count - 1; k++) s->n[k] = s->n[k + 1];
    s->count--;
    s->focus = -1;
    changed(s);
}

static void mouse(hz_window *w, int x, int y, int buttons, int kind) {
    struct state *s = hz->window_data(w);
    if (kind == HZ_MOUSE_MOVE && s->drag >= 0) {
        struct note *n = &s->n[s->drag];
        n->x = x - s->dx; n->y = y - s->dy;
        if (n->x < 0) n->x = 0;
        if (n->x > W - NW) n->x = W - NW;
        if (n->y < BAR) n->y = BAR;
        if (n->y > H - NH) n->y = H - NH;
        hz->redraw();
        return;
    }
    if (kind == HZ_MOUSE_UP) {
        if (s->drag >= 0) { s->drag = -1; changed(s); }
        if (s->pressed_new) { s->pressed_new = 0; if (x >= 8 && x < 128 && y >= 6 && y < 34) new_note(s); hz->redraw(); }
        return;
    }
    if (kind != HZ_MOUSE_DOWN && kind != HZ_DOUBLE_CLICK) return;
    if (y < BAR) { if (x >= 8 && x < 128 && y >= 6 && y < 34) { s->pressed_new = 1; hz->redraw(); } return; }
    for (int i = s->count - 1; i >= 0; i--) {                 /* top note first */
        struct note *n = &s->n[i];
        if (x < n->x || x >= n->x + NW || y < n->y || y >= n->y + NH) continue;
        int armed = s->del_armed == i + 1;
        s->del_armed = 0;
        if (y < n->y + STRIP && x >= n->x + NW - (armed ? 68 : 20)) {           /* x: arm, then delete */
            if (armed) delete_note(s, i);
            else { s->del_armed = i + 1; s->del_until = hz->ms() + 2000; }
            hz->redraw();
            return;
        }
        if (y < n->y + STRIP && x < n->x + 22) { n->color = (n->color + 1) % NCOLORS; changed(s); }
        raise_note(s, i);
        int top = s->count - 1;
        s->focus = top;
        if (y < s->n[top].y + STRIP) { s->drag = top; s->dx = x - s->n[top].x; s->dy = y - s->n[top].y; }
        hz->redraw();
        return;
    }
    s->focus = -1; s->del_armed = 0;
    if (kind == HZ_DOUBLE_CLICK) {                             /* double-click the board: a note right there */
        new_note(s);
        struct note *n = &s->n[s->count - 1];
        n->x = x - NW / 2; n->y = y - STRIP / 2;
        if (n->x < 0) n->x = 0;
        if (n->x > W - NW) n->x = W - NW;
        if (n->y < BAR) n->y = BAR;
        if (n->y > H - NH) n->y = H - NH;
    }
    hz->redraw();
}

static void key(hz_window *w, int k, int mods) {
    struct state *s = hz->window_data(w);
    if ((mods & 2) && (k == 'n' || k == 'N' || k == 14)) { new_note(s); return; }
    if (s->focus < 0) { if (k == HZ_KEY_ESC) hz->window_close(w); return; }
    struct note *n = &s->n[s->focus];
    if (k == HZ_KEY_ESC) { s->focus = -1; hz->redraw(); return; }
    if (k == HZ_KEY_LEFT) { if (n->cur) n->cur--; }
    else if (k == HZ_KEY_RIGHT) { if (n->cur < n->len) n->cur++; }
    else if (k == HZ_KEY_HOME) { while (n->cur && n->text[n->cur - 1] != '\n') n->cur--; }
    else if (k == HZ_KEY_END) { while (n->cur < n->len && n->text[n->cur] != '\n') n->cur++; }
    else if (k == HZ_KEY_BACKSPACE) {
        if (n->cur) { for (int i = n->cur - 1; i < n->len; i++) n->text[i] = n->text[i + 1]; n->len--; n->cur--; changed(s); }
    } else if (k == HZ_KEY_DELETE) {
        if (n->cur < n->len) { for (int i = n->cur; i < n->len; i++) n->text[i] = n->text[i + 1]; n->len--; changed(s); }
    } else if ((k == HZ_KEY_ENTER || (k >= 32 && k < 256)) && n->len < MAXTEXT) {
        for (int i = n->len; i > n->cur; i--) n->text[i] = n->text[i - 1];
        n->text[n->cur++] = k == HZ_KEY_ENTER ? '\n' : (char)k;
        n->text[++n->len] = 0;
        changed(s);
    }
    hz->redraw();
}

static void tick(hz_window *w) {
    struct state *s = hz->window_data(w);
    hz_u32 now = hz->ms();
    if (s->dirty && s->drag < 0 && now - s->changed_at > 1500) save(s);
    if (s->del_armed && (int)(now - s->del_until) > 0) { s->del_armed = 0; hz->redraw(); }
    static hz_u32 blink;
    if (s->focus >= 0 && now / 500 != blink) { blink = now / 500; hz->redraw(); }
}
static void closed(hz_window *w) {
    struct state *s = hz->window_data(w);
    if (s->dirty) save(s);
    hz->free(s);
}

HZ_MAIN {
    struct state *s = hz->alloc(sizeof *s);
    if (!s) return 1;
    s->focus = s->drag = -1;
    load(s);
    static const struct hz_handlers h = { paint, key, mouse, tick, closed };
    if (!hz->window_open("Sticky Notes", W, H, &h, s)) { hz->free(s); return 2; }
    return 0;
}
