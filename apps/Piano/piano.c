/* Piano - a HorizonOS app.

   Two octaves you can play with the mouse or the keyboard:
     lower row  Z S X D C V G B H N J M , L . ; /   from C
     upper row  Q 2 W 3 E R 5 T 6 Y 7 U I           an octave higher
   Up/Down move everything an octave. Pick a sound and a note length, and
   record a tune, play it back, and save it in Documents. */
#define HZAPP_APP
#include "../../sdk/hzapp.h"

#define W 720
#define H 330
#define NKEYS 25                                /* C to C, two octaves */
#define KX 30                                   /* keyboard position */
#define KY 120
#define WW 44                                   /* white key size */
#define WH 180
#define BW 28                                   /* black key size */
#define BH 112
#define MAXEV 2000

static const char *SAVE = "/Documents/Piano tune.txt";
/* C4 .. C6 in Hz */
static const int freq[NKEYS] = { 262, 277, 294, 311, 330, 349, 370, 392, 415, 440, 466, 494,
                                 523, 554, 587, 622, 659, 698, 740, 784, 831, 880, 932, 988, 1047 };
static const int is_black[12] = { 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0 };
static const char *names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
static const char lower_row[] = "zsxdcvgbhnjm,l.;/";      /* keys 0..16 */
static const char upper_row[] = "q2w3er5t6y7ui";          /* keys 12..24 */

struct ev { hz_u32 t; short key, octave, wave, len; };
struct state {
    int wave, len_ms, octave;                   /* octave: -2 .. +2 */
    hz_u32 lit_until[NKEYS]; hz_u32 last_hit[NKEYS];
    int last_key;                               /* for the note name display */
    int recording, playing; hz_u32 rec_start, play_start; int play_idx;
    struct ev ev[MAXEV]; int nev;
    int pressed;                                /* button held with the mouse */
    char status[80];
};

enum { B_SQUARE = 1, B_SAW, B_TRI, B_SHORT, B_MEDIUM, B_LONG, B_REC, B_PLAY, B_STOP, B_SAVE, B_LOAD, B_OCT_DOWN, B_OCT_UP };
struct btn { int x, y, w, h, id; const char *label; };
static const struct btn btns[] = {
    { 20, 12, 74, 26, B_SQUARE, "Square" }, { 98, 12, 74, 26, B_SAW, "Saw" }, { 176, 12, 74, 26, B_TRI, "Soft" },
    { 20, 44, 74, 26, B_SHORT, "Short" }, { 98, 44, 74, 26, B_MEDIUM, "Medium" }, { 176, 44, 74, 26, B_LONG, "Long" },
    { 300, 12, 84, 26, B_REC, "Record" }, { 388, 12, 84, 26, B_PLAY, "Play" }, { 476, 12, 84, 26, B_STOP, "Stop" },
    { 300, 44, 84, 26, B_SAVE, "Save" }, { 388, 44, 84, 26, B_LOAD, "Load" },
    { 600, 12, 34, 26, B_OCT_DOWN, "-" }, { 666, 12, 34, 26, B_OCT_UP, "+" },
};
#define NBTN ((int)(sizeof btns / sizeof btns[0]))

/* ---------------------------------------------------------------- the keyboard's layout */
static int white_index(int k) { static const int wi[12] = { 0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6 }; return (k / 12) * 7 + wi[k % 12]; }
static void key_rect(int k, int *x, int *y, int *w, int *h) {
    if (is_black[k % 12]) { *x = KX + (white_index(k) + 1) * WW - BW / 2; *y = KY; *w = BW; *h = BH; }
    else { *x = KX + white_index(k) * WW; *y = KY; *w = WW; *h = WH; }
}
static int key_at(int x, int y) {
    for (int pass = 0; pass < 2; pass++)                /* black keys lie on top */
        for (int k = 0; k < NKEYS; k++) {
            if (is_black[k % 12] != !pass) continue;
            int kx, ky, kw, kh; key_rect(k, &kx, &ky, &kw, &kh);
            if (x >= kx && x < kx + kw && y >= ky && y < ky + kh) return k;
        }
    return -1;
}
static char key_label(int k) {
    for (int i = 0; upper_row[i]; i++) if (i + 12 == k) return upper_row[i];
    if (k < (int)sizeof lower_row - 1) return lower_row[k];
    return 0;
}

/* ---------------------------------------------------------------- sound */
static int note_hz(int k, int octave) {
    int f = freq[k];
    if (octave > 0) f <<= octave; else if (octave < 0) f >>= -octave;
    return f;
}
static void sound(struct state *s, int k, int octave, int wave, int len) {
    hz->tone(note_hz(k, octave), len, wave, 0);
    s->lit_until[k] = hz->ms() + (len < 200 ? 200 : len);
    s->last_key = k + 12 * (octave + 4);              /* a MIDI-style note count from C0 */
    hz->redraw();
}
static void play_key(struct state *s, int k) {
    hz_u32 now = hz->ms();
    if (now - s->last_hit[k] < 90) { s->last_hit[k] = now; return; }   /* the key is held down: no machine-gun */
    s->last_hit[k] = now;
    sound(s, k, s->octave, s->wave, s->len_ms);
    if (s->recording && s->nev < MAXEV) {
        struct ev *e = &s->ev[s->nev++];
        e->t = now - s->rec_start; e->key = k; e->octave = s->octave; e->wave = s->wave; e->len = s->len_ms;
        hz->format(s->status, sizeof s->status, "Recording: %d notes", s->nev);
    }
}

/* ---------------------------------------------------------------- saving a tune */
static void save(struct state *s) {
    if (!s->nev) { hz->format(s->status, sizeof s->status, "Nothing to save: record a tune first"); return; }
    int cap = 64 + s->nev * 40;
    char *buf = hz->alloc(cap);
    if (!buf) return;
    int p = hz->format(buf, cap, "HorizonOS Piano 1\n");
    for (int i = 0; i < s->nev; i++)
        p += hz->format(buf + p, cap - p, "%u %d %d %d %d\n", s->ev[i].t, s->ev[i].key, s->ev[i].octave, s->ev[i].wave, s->ev[i].len);
    int ok = hz->file_write(SAVE, buf, p);
    hz->free(buf);
    hz->format(s->status, sizeof s->status, ok ? "Saved %d notes in Documents" : "Couldn't save the tune", s->nev);
}
static int num(const char **p, const char *end) {
    int v = 0, neg = 0;
    while (*p < end && **p == ' ') (*p)++;
    if (*p < end && **p == '-') { neg = 1; (*p)++; }
    while (*p < end && **p >= '0' && **p <= '9') v = v * 10 + *(*p)++ - '0';
    return neg ? -v : v;
}
static void load(struct state *s) {
    void *data; hz_u32 size;
    if (!hz->file_read(SAVE, &data, &size)) { hz->format(s->status, sizeof s->status, "No saved tune in Documents yet"); return; }
    const char *t = data, *end = t + size;
    s->nev = 0; s->recording = s->playing = 0;
    while (t < end && s->nev < MAXEV) {
        const char *e = t; while (e < end && *e != '\n') e++;
        if (*t >= '0' && *t <= '9') {
            struct ev *v = &s->ev[s->nev];
            v->t = (hz_u32)num(&t, e); v->key = num(&t, e); v->octave = num(&t, e); v->wave = num(&t, e); v->len = num(&t, e);
            if (v->key >= 0 && v->key < NKEYS && v->octave >= -2 && v->octave <= 2 && v->wave >= 0 && v->wave <= 3 && v->len > 0 && v->len <= 2000) s->nev++;
        }
        t = e + 1;
    }
    hz->free(data);
    hz->format(s->status, sizeof s->status, "Loaded %d notes: press Play", s->nev);
}

/* ---------------------------------------------------------------- drawing */
static int selected(struct state *s, int id) {
    return (id == B_SQUARE && s->wave == HZ_SQUARE) || (id == B_SAW && s->wave == HZ_SAW) || (id == B_TRI && s->wave == HZ_TRIANGLE) ||
           (id == B_SHORT && s->len_ms == 150) || (id == B_MEDIUM && s->len_ms == 350) || (id == B_LONG && s->len_ms == 800) ||
           (id == B_REC && s->recording) || (id == B_PLAY && s->playing);
}
static void paint(hz_window *w) {
    struct state *s = hz->window_data(w);
    hz_u32 now = hz->ms();
    hz->fill(w, 0, 0, W, H, HZ_RGB(30, 24, 22));
    hz->fill(w, KX - 10, KY - 10, NKEYS / 12 * 7 * WW + WW + 20, WH + 20, HZ_RGB(70, 30, 24));   /* the piano's wood */
    for (int i = 0; i < NBTN; i++) hz->button(w, btns[i].x, btns[i].y, btns[i].w, btns[i].h, btns[i].label, s->pressed == btns[i].id || selected(s, btns[i].id));
    char t[64];
    hz->format(t, sizeof t, "Octave %s%d", s->octave > 0 ? "+" : "", s->octave);
    hz->text(w, 638 - hz->text_width(t, 1) / 2 + 12, 46, t, HZ_RGB(230, 210, 190), 1);
    if (s->last_key >= 0) {
        hz->format(t, sizeof t, "%s%d", names[s->last_key % 12], s->last_key / 12);
        hz->text(w, 580, 76, t, HZ_RGB(255, 220, 140), 2);
    }
    hz->text(w, 20, 84, s->status, s->recording ? HZ_RGB(255, 120, 110) : HZ_RGB(200, 190, 180), 1);
    if (s->recording && (now / 400) % 2) hz->circle(w, 290, 25, 5, HZ_RGB(255, 60, 60), 1);
    for (int pass = 0; pass < 2; pass++)
        for (int k = 0; k < NKEYS; k++) {
            int black = is_black[k % 12];
            if (black != pass) continue;
            int x, y, kw, kh; key_rect(k, &x, &y, &kw, &kh);
            int lit = (int)(s->lit_until[k] - now) > 0;
            hz_color c = black ? (lit ? HZ_RGB(90, 140, 230) : HZ_RGB(20, 20, 24)) : (lit ? HZ_RGB(170, 205, 255) : HZ_RGB(250, 248, 240));
            hz->fill(w, x, y, kw, kh, c);
            hz->rect(w, x, y, kw, kh, HZ_RGB(20, 16, 14));
            char lab[2] = { key_label(k), 0 };
            if (lab[0] >= 'a' && lab[0] <= 'z') lab[0] -= 32;
            if (lab[0]) hz->text(w, x + kw / 2 - 4, y + kh - 22, lab, black ? HZ_RGB(170, 170, 180) : HZ_RGB(120, 110, 100), 1);
        }
}

/* ---------------------------------------------------------------- input */
static void act(struct state *s, int id) {
    switch (id) {
    case B_SQUARE: s->wave = HZ_SQUARE; break;
    case B_SAW: s->wave = HZ_SAW; break;
    case B_TRI: s->wave = HZ_TRIANGLE; break;
    case B_SHORT: s->len_ms = 150; break;
    case B_MEDIUM: s->len_ms = 350; break;
    case B_LONG: s->len_ms = 800; break;
    case B_REC:
        s->playing = 0; s->recording = !s->recording;
        if (s->recording) { s->nev = 0; s->rec_start = hz->ms(); hz->format(s->status, sizeof s->status, "Recording: play something!"); }
        else hz->format(s->status, sizeof s->status, "Recorded %d notes", s->nev);
        break;
    case B_PLAY:
        if (!s->nev) { hz->format(s->status, sizeof s->status, "Nothing recorded yet: press Record"); break; }
        s->recording = 0; s->playing = 1; s->play_idx = 0; s->play_start = hz->ms();
        hz->format(s->status, sizeof s->status, "Playing %d notes", s->nev);
        break;
    case B_STOP:
        if (s->recording) hz->format(s->status, sizeof s->status, "Recorded %d notes", s->nev);
        else if (s->playing) hz->format(s->status, sizeof s->status, "Stopped");
        s->recording = s->playing = 0;
        break;
    case B_SAVE: save(s); break;
    case B_LOAD: load(s); break;
    case B_OCT_DOWN: if (s->octave > -2) s->octave--; break;
    case B_OCT_UP: if (s->octave < 2) s->octave++; break;
    }
    hz->redraw();
}
static void mouse(hz_window *w, int x, int y, int buttons, int kind) {
    struct state *s = hz->window_data(w);
    if (kind == HZ_MOUSE_DOWN || kind == HZ_DOUBLE_CLICK) {
        int k = key_at(x, y);
        if (k >= 0) { s->last_hit[k] = 0; play_key(s, k); return; }
        for (int i = 0; i < NBTN; i++)
            if (x >= btns[i].x && x < btns[i].x + btns[i].w && y >= btns[i].y && y < btns[i].y + btns[i].h) { s->pressed = btns[i].id; hz->redraw(); }
    } else if (kind == HZ_MOUSE_UP && s->pressed) {
        int id = s->pressed; s->pressed = 0;
        for (int i = 0; i < NBTN; i++)
            if (btns[i].id == id && x >= btns[i].x && x < btns[i].x + btns[i].w && y >= btns[i].y && y < btns[i].y + btns[i].h) act(s, id);
        hz->redraw();
    }
}
static void key(hz_window *w, int k, int mods) {
    struct state *s = hz->window_data(w);
    if (k == HZ_KEY_ESC) { if (s->recording || s->playing) act(s, B_STOP); else hz->window_close(w); return; }
    if (k == HZ_KEY_UP) { act(s, B_OCT_UP); return; }
    if (k == HZ_KEY_DOWN) { act(s, B_OCT_DOWN); return; }
    if (k == HZ_KEY_ENTER) { act(s, s->playing ? B_STOP : B_PLAY); return; }
    if (k >= 'A' && k <= 'Z') k += 32;
    for (int i = 0; upper_row[i]; i++) if (upper_row[i] == k) { play_key(s, 12 + i); return; }
    for (int i = 0; lower_row[i]; i++) if (lower_row[i] == k) { play_key(s, i); return; }
}
static void tick(hz_window *w) {
    struct state *s = hz->window_data(w);
    hz_u32 now = hz->ms();
    if (s->playing) {
        while (s->play_idx < s->nev && s->ev[s->play_idx].t <= now - s->play_start) {
            struct ev *e = &s->ev[s->play_idx++];
            sound(s, e->key, e->octave, e->wave, e->len);
        }
        if (s->play_idx >= s->nev && now - s->play_start > s->ev[s->nev - 1].t + 800) {
            s->playing = 0; hz->format(s->status, sizeof s->status, "Done. Enter plays it again");
        }
    }
    /* keys go dark again, and the recording light blinks */
    static hz_u32 last;
    if (now - last > 50) { last = now; hz->redraw(); }
}
static void closed(hz_window *w) { hz->free(hz->window_data(w)); }

HZ_MAIN {
    struct state *s = hz->alloc(sizeof *s);
    if (!s) return 1;
    s->wave = HZ_TRIANGLE; s->len_ms = 350; s->last_key = -1;
    hz->format(s->status, sizeof s->status, "Play with the mouse or the letter keys");
    static const struct hz_handlers h = { paint, key, mouse, tick, closed };
    if (!hz->window_open("Piano", W, H, &h, s)) { hz->free(s); return 2; }
    return 0;
}
