/* A Box of DOS - the BIOS and DOS, written in C.

   Programs call them with INT nn as usual. Every vector points at a stub
   F1 nn CF in the ROM area; the CPU passes F1 nn to hle(nn) and the CF
   (IRET) returns to the program. Flags a service returns (CF, ZF) are set
   in the copy INT pushed on the stack, so IRET hands them back.

   When a service has to wait (for a key, say) it moves IP back to the F1
   and ends the time slice: the next slice runs the stub again. */
#include "box.h"

struct zfile { const char *name; const unsigned char *data; unsigned size; };
#include "zdrive.h"                                 /* made by build.ps1: the Z: drive's files */
#define NZ ((int)(sizeof zfiles / sizeof zfiles[0]))

#define R (B->c.r)
#define S (B->c.sr)
#define IP (B->c.ip)
#define MEM (B->mem)

/* ---------------------------------------------------------------- small helpers */
int str_len(const char *s) { int n = 0; while (s[n]) n++; return n; }
void str_copy(char *d, const char *s, int size) { int i = 0; for (; s[i] && i < size - 1; i++) d[i] = s[i]; d[i] = 0; }
void str_cat(char *d, const char *s, int size) { int n = str_len(d); str_copy(d + n, s, size - n); }
int to_upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
int str_icmp(const char *a, const char *b) {
    for (; *a && to_upper((u8)*a) == to_upper((u8)*b); a++, b++) {}
    return to_upper((u8)*a) - to_upper((u8)*b);
}
static u8 rb(u32 a) { return MEM[a & 0xFFFFF]; }
static u16 rw(u32 a) { return (u16)(rb(a) | rb(a + 1) << 8); }
static void wb(u32 a, u8 v) { a &= 0xFFFFF; if (a < 0xF0000) MEM[a] = v; }
static void ww(u32 a, u16 v) { wb(a, (u8)v); wb(a + 1, (u8)(v >> 8)); }
static void get_str(u32 a, char *out, int size) { int i = 0; for (; i < size - 1 && rb(a + i); i++) out[i] = (char)rb(a + i); out[i] = 0; }

/* the flags the INT pushed: [SP] IP, [SP+2] CS, [SP+4] flags */
static void ret_flag(int f, int on) {
    u32 a = lin(S[SS], (u16)(R[SP] + 4));
    u16 v = rw(a);
    ww(a, on ? (u16)(v | f) : (u16)(v & ~f));
}
static void ok(void) { ret_flag(CF, 0); }
static void fail(u16 code) { R[AX] = code; ret_flag(CF, 1); }
static void wait_here(void) { IP -= 2; B->yield = 1; }       /* run this service again next slice */
#define AH ((u8)(R[AX] >> 8))
#define AL ((u8)R[AX])
#define SET_AL(v) (R[AX] = (u16)((R[AX] & 0xFF00) | (u8)(v)))
#define SET_AH(v) (R[AX] = (u16)((R[AX] & 0x00FF) | (u8)(v) << 8))

/* ---------------------------------------------------------------- the text screen */
#define TEXT 0xB8000u
#define BDA_MODE 0x449
#define BDA_CURSOR 0x450
int cursor_x(void) { return MEM[BDA_CURSOR]; }
int cursor_y(void) { return MEM[BDA_CURSOR + 1]; }
void set_cursor(int x, int y) { MEM[BDA_CURSOR] = (u8)x; MEM[BDA_CURSOR + 1] = (u8)y; B->dirty = 1; }
static void scroll_up(int lines, u8 attr, int top, int left, int bottom, int right) {
    if (lines <= 0 || lines > bottom - top) lines = bottom - top + 1;
    for (int y = top; y <= bottom; y++)
        for (int x = left; x <= right; x++) {
            int from = y + lines;
            u16 cell = from <= bottom ? (u16)(MEM[TEXT + (from * 80 + x) * 2] | MEM[TEXT + (from * 80 + x) * 2 + 1] << 8) : (u16)(' ' | attr << 8);
            MEM[TEXT + (y * 80 + x) * 2] = (u8)cell; MEM[TEXT + (y * 80 + x) * 2 + 1] = (u8)(cell >> 8);
        }
    B->dirty = 1;
}
static void scroll_down(int lines, u8 attr, int top, int left, int bottom, int right) {
    if (lines <= 0 || lines > bottom - top) lines = bottom - top + 1;
    for (int y = bottom; y >= top; y--)
        for (int x = left; x <= right; x++) {
            int from = y - lines;
            u16 cell = from >= top ? (u16)(MEM[TEXT + (from * 80 + x) * 2] | MEM[TEXT + (from * 80 + x) * 2 + 1] << 8) : (u16)(' ' | attr << 8);
            MEM[TEXT + (y * 80 + x) * 2] = (u8)cell; MEM[TEXT + (y * 80 + x) * 2 + 1] = (u8)(cell >> 8);
        }
    B->dirty = 1;
}
void screen_clear(void) {
    for (int i = 0; i < 80 * 25; i++) { MEM[TEXT + i * 2] = ' '; MEM[TEXT + i * 2 + 1] = 0x07; }
    set_cursor(0, 0);
}
/* attr 0: keep the colour already in the cell, as the BIOS's teletype does */
void tty_putc(u8 ch, u8 attr) {
    if (B->mode != 3) return;                       /* no font for graphics mode text */
    int x = cursor_x(), y = cursor_y();
    switch (ch) {
    case 7: hz->tone(880, 120, HZ_SQUARE, 0); return;
    case 8: if (x) x--; break;
    case 10: y++; break;
    case 13: x = 0; break;
    default:
        MEM[TEXT + (y * 80 + x) * 2] = ch;
        if (attr) MEM[TEXT + (y * 80 + x) * 2 + 1] = attr;
        if (++x >= 80) { x = 0; y++; }
    }
    if (y >= 25) { scroll_up(1, 0x07, 0, 0, 24, 79); y = 24; }
    set_cursor(x, y);
}
void tty_puts(const char *s, u8 attr) {
    for (; *s; s++) { if (*s == '\n') tty_putc(13, attr); tty_putc((u8)*s, attr); }
}

/* ---------------------------------------------------------------- VGA */
static void default_palette(void) {
    static const u8 ega[16][3] = { {0,0,0},{0,0,42},{0,42,0},{0,42,42},{42,0,0},{42,0,42},{42,21,0},{42,42,42},
                                   {21,21,21},{21,21,63},{21,63,21},{21,63,63},{63,21,21},{63,21,63},{63,63,21},{63,63,63} };
    for (int i = 0; i < 16; i++) for (int c = 0; c < 3; c++) B->pal[i][c] = ega[i][c];
    static const u8 grey[16] = { 0, 5, 8, 11, 14, 17, 20, 24, 28, 32, 36, 40, 45, 50, 56, 63 };
    for (int i = 0; i < 16; i++) B->pal[16 + i][0] = B->pal[16 + i][1] = B->pal[16 + i][2] = grey[i];
    /* 32..247: a ring of 24 hues, at 3 strengths and 3 brightnesses, like the VGA's own */
    static const u8 hi[3] = { 63, 28, 16 }, lo_part[3] = { 0, 31, 45 };
    for (int i = 32; i < 248; i++) {
        int k = i - 32, bright = k / 72, sat = (k % 72) / 24, hue = k % 24;
        int top = hi[bright], low = top * lo_part[sat] / 63;
        int seg = hue / 4, pos = hue % 4, up = low + (top - low) * pos / 4, down = top - (top - low) * pos / 4;
        int r, g, b;
        switch (seg) {
        case 0: r = low; g = low; b = top; r = up; break;     /* blue -> magenta */
        case 1: r = top; g = low; b = down; break;            /* magenta -> red */
        case 2: r = top; g = up; b = low; break;              /* red -> yellow */
        case 3: r = down; g = top; b = low; break;            /* yellow -> green */
        case 4: r = low; g = top; b = up; break;              /* green -> cyan */
        default: r = low; g = down; b = top; break;           /* cyan -> blue */
        }
        B->pal[i][0] = (u8)r; B->pal[i][1] = (u8)g; B->pal[i][2] = (u8)b;
    }
    for (int i = 248; i < 256; i++) B->pal[i][0] = B->pal[i][1] = B->pal[i][2] = 0;
}
void set_mode(int mode) {
    if (mode == 0x13) {
        for (u32 i = 0; i < 64000; i++) MEM[0xA0000 + i] = 0;
        default_palette();
    } else { mode = 3; screen_clear(); }
    B->mode = mode;
    MEM[BDA_MODE] = (u8)mode;
    B->dirty = 1;
}

/* ---------------------------------------------------------------- keyboard */
void key_push(u16 k) { int n = (B->khead + 1) & 31; if (n != B->ktail) { B->keys[B->khead] = k; B->khead = n; } }
int key_avail(void) { return B->khead != B->ktail; }
u16 key_peek(void) { return B->keys[B->ktail]; }
u16 key_pop(void) { u16 k = B->keys[B->ktail]; B->ktail = (B->ktail + 1) & 31; return k; }
static int pending_scan = -1;                       /* DOS reads an extended key as 0, then its scan code */
static int dos_getc(u8 *c) {
    if (pending_scan >= 0) { *c = (u8)pending_scan; pending_scan = -1; return 1; }
    if (!key_avail()) return 0;
    u16 k = key_pop();
    if ((k & 0xFF) == 0 || (k & 0xFF) == 0xE0) { pending_scan = k >> 8; *c = 0; }
    else *c = (u8)k;
    return 1;
}

/* ---------------------------------------------------------------- timer: 18.2 ticks a second */
static u32 bios_ticks(void) { u32 ms = hz->ms(); return B->ticks_base + ms / 10000 * 182 + ms % 10000 * 182 / 10000; }
void timer_check(void) {
    u32 now = hz->ms();
    if ((s32)(now - B->next_timer) < 0 || !(B->c.flags & IF)) return;
    B->next_timer += 55;
    if ((s32)(now - B->next_timer) > 500) B->next_timer = now + 55;     /* far behind: don't catch up */
    cpu_interrupt(8);
}

/* ---------------------------------------------------------------- ports */
static u8 crtc_index;
static int pit0_hi;
u8 port_in(u16 port) {
    switch (port) {
    case 0x60: return B->port60;
    case 0x61: B->port61 ^= 0x10; return B->port61;             /* the refresh bit flips, for delay loops */
    case 0x64: return (u8)(0x14 | (key_avail() ? 1 : 0));
    case 0x40: { u16 v = (u16)(0xFFFF - (hz->ms() * 1193u)); pit0_hi = !pit0_hi; return pit0_hi ? (u8)v : (u8)(v >> 8); }
    case 0x3C7: return 3;
    case 0x3C9: { u8 v = B->pal[B->dac_read][B->dac_comp]; if (++B->dac_comp == 3) { B->dac_comp = 0; B->dac_read = (B->dac_read + 1) & 255; } return v; }
    case 0x3DA:                                                 /* vertical retrace, once per time slice */
        if (B->retrace) { B->retrace = 0; return 0x09; }
        if (++B->polls > 3) { B->polls = 0; B->yield = 1; }
        return 0x00;
    case 0x3D5: return 0;
    case 0x201: return 0xFF;                                    /* no joystick */
    }
    return 0xFF;
}
void port_out(u16 port, u8 v) {
    switch (port) {
    case 0x42: if (!B->pit2_hi) B->pit2 = (u16)((B->pit2 & 0xFF00) | v); else B->pit2 = (u16)((B->pit2 & 0x00FF) | v << 8); B->pit2_hi = !B->pit2_hi; break;
    case 0x43: B->pit2_hi = 0; break;
    case 0x61: B->port61 = v; B->speaker = (v & 3) == 3 && B->pit2 ? (int)(1193182u / B->pit2) : 0; break;
    case 0x3C7: B->dac_read = v; B->dac_comp = 0; break;
    case 0x3C8: B->dac_write = v; B->dac_comp = 0; break;
    case 0x3C9: B->pal[B->dac_write][B->dac_comp] = v & 63; if (++B->dac_comp == 3) { B->dac_comp = 0; B->dac_write = (B->dac_write + 1) & 255; } B->dirty = 1; break;
    case 0x3D4: crtc_index = v; break;
    case 0x3D5:
        if (crtc_index == 0x0E || crtc_index == 0x0F) {
            int pos = cursor_y() * 80 + cursor_x();
            pos = crtc_index == 0x0E ? (pos & 0xFF) | v << 8 : (pos & 0xFF00) | v;
            if (pos < 2000) set_cursor(pos % 80, pos / 80);
        } else if (crtc_index == 0x0A) MEM[0x461] = v;
        break;
    }
}

/* ---------------------------------------------------------------- drives and paths */
static int z_find(const char *name) { for (int i = 0; i < NZ; i++) if (!str_icmp(zfiles[i].name, name)) return i; return -1; }
static int is_z(const char *host) { return host[0] == 'Z' && host[1] == ':'; }
int host_exists(const char *host) {
    if (is_z(host)) { const char *n = host + 2; while (*n == '/') n++; return !*n ? 2 : z_find(n) >= 0; }
    return hz->file_exists(host);
}
int host_list(const char *host, int index, char *name, int size) {
    if (is_z(host)) { if (index >= NZ) return 0; str_copy(name, zfiles[index].name, size); return 1; }
    return hz->folder_list(host, index, name, size);
}
int host_read(const char *host, u8 **data, u32 *size) {
    if (is_z(host)) {
        const char *n = host + 2; while (*n == '/') n++;
        int i = z_find(n); if (i < 0) return 0;
        u8 *d = hz->alloc(zfiles[i].size + 1); if (!d) return 0;
        for (u32 k = 0; k < zfiles[i].size; k++) d[k] = zfiles[i].data[k];
        *data = d; *size = zfiles[i].size; return 1;
    }
    void *d; hz_u32 n;
    if (!hz->file_read(host, &d, &n)) return 0;
    *data = d; *size = n; return 1;
}
int host_write(const char *host, const u8 *data, u32 size) { return is_z(host) ? 0 : hz->file_write(host, data, size); }

/* "*.COM", "HELLO.?OM": DOS wildcards, any case; "*.*" is everything */
int wild_match(const char *p, const char *n) {
    if (!str_icmp(p, "*.*")) return 1;
    if (*p == 0) return *n == 0;
    if (*p == '*') { for (;; n++) { if (wild_match(p + 1, n)) return 1; if (!*n) return 0; } }
    if (!*n) return !str_icmp(p, ".*") || !str_icmp(p, ".");
    if (*p == '?' || to_upper((u8)*p) == to_upper((u8)*n)) return wild_match(p + 1, n + 1);
    return 0;
}

void drive_path(int d, char *out, int size) {
    char t[4] = { (char)('A' + d), ':', '\\', 0 };
    str_copy(out, t, size); str_cat(out, B->cwd[d], size);
}
static void join(char *host, const char *name, int size) {
    int n = str_len(host);
    if (!n || host[n - 1] != '/') str_cat(host, "/", size);
    str_cat(host, name, size);
}
/* A DOS path to a HorizonOS path. Each folder and file name is matched
   whatever its case. rel gets the DOS path from the drive's root, as found. */
static int resolve(const char *dos, char *host, int hsize, char *rel, int rsize, int must_exist, int *drive) {
    int d = B->drive;
    while (*dos == ' ') dos++;
    if (dos[0] && dos[1] == ':') { d = to_upper((u8)dos[0]) - 'A'; dos += 2; }
    if (d < 0 || d >= NDRIVES || (d != ZDRIVE && !B->mount[d][0])) return 0;
    if (drive) *drive = d;
    char comp[16][64]; int nc = 0;
    const char *parts[2] = { (*dos == '\\' || *dos == '/') ? "" : B->cwd[d], dos };
    for (int k = 0; k < 2; k++)
        for (const char *p = parts[k]; *p;) {
            while (*p == '\\' || *p == '/') p++;
            if (!*p) break;
            char c[64]; int n = 0;
            while (*p && *p != '\\' && *p != '/') { if (n < 63) c[n++] = *p; p++; }
            c[n] = 0;
            while (n && c[n - 1] == ' ') c[--n] = 0;
            if (!str_icmp(c, ".")) continue;
            if (!str_icmp(c, "..")) { if (nc) nc--; continue; }
            if (nc < 16) str_copy(comp[nc++], c, 64);
        }
    if (d == ZDRIVE) {
        str_copy(host, "Z:/", hsize);
        if (nc > 1) return 0;
        if (nc) {
            int i = z_find(comp[0]);
            if (i < 0 && must_exist) return 0;
            str_cat(host, i >= 0 ? zfiles[i].name : comp[0], hsize);
        }
        if (rel) str_copy(rel, nc ? comp[0] : "", rsize);
        return 1;
    }
    str_copy(host, B->mount[d], hsize);
    if (rel) rel[0] = 0;
    for (int i = 0; i < nc; i++) {
        char name[128]; int found = 0;
        for (int k = 0; host_list(host, k, name, sizeof name); k++) if (!str_icmp(name, comp[i])) { found = 1; break; }
        if (!found) {
            if (i < nc - 1 || must_exist) return 0;
            str_copy(name, comp[i], sizeof name);
        }
        join(host, name, hsize);
        if (rel) { if (i) str_cat(rel, "\\", rsize); str_cat(rel, name, rsize); }
    }
    return 1;
}
int dos_resolve(const char *dos, char *host, int size, int must_exist) { return resolve(dos, host, size, 0, 0, must_exist, 0); }
static int change_dir(const char *dos) {
    char host[260], rel[200]; int d;
    if (!resolve(dos, host, sizeof host, rel, sizeof rel, 1, &d) || host_exists(host) != 2) return 0;
    str_copy(B->cwd[d], rel, sizeof B->cwd[d]);
    return 1;
}

/* ---------------------------------------------------------------- files for programs (handles 5 and up) */
static void flush_file(struct file *f) {
    if (f->dirty && !f->readonly) host_write(f->host, f->data, f->size);
    f->dirty = 0;
}
static void close_file(struct file *f) { flush_file(f); hz->free(f->data); f->data = 0; f->used = 0; }
static int open_file(const char *dos, int create, int *err) {
    int h = -1;
    for (int i = 5; i < NFILES; i++) if (!B->files[i].used) { h = i; break; }
    if (h < 0) { *err = 4; return -1; }
    struct file *f = &B->files[h];
    char host[260];
    if (!dos_resolve(dos, host, sizeof host, !create)) { *err = create ? 3 : 2; return -1; }
    int ex = host_exists(host);
    if (ex == 2) { *err = 5; return -1; }
    for (int i = 0; i < NFILES; i++) f->host[i] = 0;
    str_copy(f->host, host, sizeof f->host);
    f->readonly = is_z(host); f->pos = 0; f->dirty = 0;
    if (create) {
        if (f->readonly) { *err = 5; return -1; }
        f->data = hz->alloc(256); f->cap = 256; f->size = 0; f->dirty = 1;
    } else {
        if (!ex) { *err = 2; return -1; }
        u8 *data; u32 size;
        if (!host_read(host, &data, &size)) { *err = 5; return -1; }
        f->data = data; f->size = f->cap = size;
    }
    if (!f->data && create) { *err = 8; return -1; }
    f->used = 1;
    return h;
}
static int file_write(struct file *f, u32 src, u32 n) {
    if (f->readonly) return -1;
    if (!n) { f->size = f->pos; f->dirty = 1; return 0; }       /* writing 0 bytes cuts the file here */
    if (f->pos + n > f->cap) {
        u32 cap = (f->pos + n) * 2 + 256;
        u8 *d = hz->alloc(cap);
        if (!d) return -1;
        for (u32 i = 0; i < f->size; i++) d[i] = f->data[i];
        hz->free(f->data); f->data = d; f->cap = cap;
    }
    for (u32 i = f->size; i < f->pos; i++) f->data[i] = 0;
    for (u32 i = 0; i < n; i++) f->data[f->pos + i] = rb(src + i);
    f->pos += n;
    if (f->pos > f->size) f->size = f->pos;
    f->dirty = 1;
    return (int)n;
}

/* ---------------------------------------------------------------- finding files (INT 21h 4Eh / 4Fh) */
static int find_attr;
static int find_next(void) {
    char name[128];
    for (;;) {
        if (!host_list(B->find_dir, B->find_index++, name, sizeof name)) return 0;
        int n = str_len(name);
        if (n > 12 || !wild_match(B->find_pattern, name)) continue;
        char full[400]; str_copy(full, B->find_dir, sizeof full); join(full, name, sizeof full);
        int ex = host_exists(full);
        if (ex == 2 && !(find_attr & 0x10)) continue;
        u32 size = 0;
        if (ex == 1) { u8 *d; if (host_read(full, &d, &size)) hz->free(d); }
        u32 dta = lin(B->dta_seg, B->dta_off);
        int y, mo, dd, h, mi, s; hz->clock(&y, &mo, &dd, &h, &mi, &s);
        wb(dta + 0x15, ex == 2 ? 0x10 : 0x20);
        ww(dta + 0x16, (u16)(h << 11 | mi << 5 | s / 2));
        ww(dta + 0x18, (u16)((y - 1980) << 9 | mo << 5 | dd));
        ww(dta + 0x1A, (u16)size); ww(dta + 0x1C, (u16)(size >> 16));
        for (int i = 0; i < 13; i++) wb(dta + 0x1E + i, (u8)(i < n ? to_upper((u8)name[i]) : 0));
        return 1;
    }
}
static int find_first(const char *spec, int attr) {
    char dir[260], pat[64]; int cut = -1;
    for (int i = 0; spec[i]; i++) if (spec[i] == '\\' || spec[i] == '/' || spec[i] == ':') cut = i;
    str_copy(pat, spec + cut + 1, sizeof pat);
    if (!pat[0]) str_copy(pat, "*.*", sizeof pat);
    char dpart[200]; int n = 0;
    for (int i = 0; i <= cut && n < 199; i++) dpart[n++] = spec[i];
    dpart[n] = 0;
    if (!dpart[0]) str_copy(dpart, ".", sizeof dpart);
    if (!dos_resolve(dpart, dir, sizeof dir, 1) || host_exists(dir) != 2) return 0;
    str_copy(B->find_dir, dir, sizeof B->find_dir);
    str_copy(B->find_pattern, pat, sizeof B->find_pattern);
    B->find_index = 0; find_attr = attr;
    return find_next();
}

/* ---------------------------------------------------------------- reading a line (INT 21h 0Ah, and handle 0) */
/* 1: the line is done (Enter); 0: wait for more keys */
static int line_input(int max, int echo_lf) {
    if (!B->line_started) { B->line_started = 1; B->line_len = 0; }
    u8 c;
    while (dos_getc(&c)) {
        if (c == 0) { pending_scan = -1; continue; }            /* arrows and the like: not in DOS's line input */
        if (c == 3) { tty_puts("^C\n", 0); B->line_started = 0; prog_exit(0); B->yield = 1; return 0; }
        if (c == 13) {
            tty_putc(13, 0); if (echo_lf) tty_putc(10, 0);
            B->line_started = 0;
            return 1;
        }
        if (c == 8) { if (B->line_len) { B->line_len--; tty_putc(8, 0); tty_putc(' ', 0); tty_putc(8, 0); } continue; }
        if (c == 27) { while (B->line_len) { B->line_len--; tty_putc(8, 0); tty_putc(' ', 0); tty_putc(8, 0); } continue; }
        if (B->line_len < max - 1 && B->line_len < 250) { B->line[B->line_len++] = (char)c; tty_putc(c, 0); }
        else tty_putc(7, 0);
    }
    return 0;
}

/* ---------------------------------------------------------------- INT 10h: video */
static void int10(void) {
    switch (AH) {
    case 0x00: set_mode((AL & 0x7F) == 0x13 ? 0x13 : 3); break;
    case 0x01: MEM[0x460] = (u8)R[CX]; MEM[0x461] = (u8)(R[CX] >> 8); B->dirty = 1; break;
    case 0x02: set_cursor((u8)R[DX] < 80 ? (u8)R[DX] : 79, (R[DX] >> 8) < 25 ? R[DX] >> 8 : 24); break;
    case 0x03: R[DX] = (u16)(cursor_y() << 8 | cursor_x()); R[CX] = (u16)(MEM[0x461] << 8 | MEM[0x460]); break;
    case 0x05: break;
    case 0x06: scroll_up(AL ? AL : 25, (u8)(R[BX] >> 8), R[CX] >> 8, (u8)R[CX], (R[DX] >> 8) > 24 ? 24 : R[DX] >> 8, (u8)R[DX] > 79 ? 79 : (u8)R[DX]); break;
    case 0x07: scroll_down(AL ? AL : 25, (u8)(R[BX] >> 8), R[CX] >> 8, (u8)R[CX], (R[DX] >> 8) > 24 ? 24 : R[DX] >> 8, (u8)R[DX] > 79 ? 79 : (u8)R[DX]); break;
    case 0x08: { u32 a = TEXT + (cursor_y() * 80 + cursor_x()) * 2; R[AX] = (u16)(MEM[a] | MEM[a + 1] << 8); break; }
    case 0x09: case 0x0A: {
        if (B->mode != 3) break;
        int pos = cursor_y() * 80 + cursor_x();
        for (int i = 0; i < R[CX] && pos + i < 2000; i++) {
            MEM[TEXT + (pos + i) * 2] = AL;
            if (AH == 0x09) MEM[TEXT + (pos + i) * 2 + 1] = (u8)R[BX];
        }
        B->dirty = 1; break; }
    case 0x0C: if (B->mode == 0x13 && R[CX] < 320 && R[DX] < 200) { MEM[0xA0000 + R[DX] * 320 + R[CX]] = AL; B->dirty = 1; } break;
    case 0x0D: if (B->mode == 0x13 && R[CX] < 320 && R[DX] < 200) SET_AL(MEM[0xA0000 + R[DX] * 320 + R[CX]]); break;
    case 0x0E: tty_putc(AL, 0); break;
    case 0x0F: R[AX] = (u16)((B->mode == 0x13 ? 40 : 80) << 8 | B->mode); R[BX] &= 0x00FF; break;
    case 0x10:
        if (AL == 0x10) { int i = R[BX] & 255; B->pal[i][0] = (u8)((R[DX] >> 8) & 63); B->pal[i][1] = (u8)((R[CX] >> 8) & 63); B->pal[i][2] = (u8)(R[CX] & 63); B->dirty = 1; }
        else if (AL == 0x12) { u32 a = lin(S[ES], R[DX]); for (int i = 0; i < R[CX]; i++) for (int c = 0; c < 3; c++) B->pal[(R[BX] + i) & 255][c] = rb(a + i * 3 + c) & 63; B->dirty = 1; }
        else if (AL == 0x15) { int i = R[BX] & 255; R[DX] = (u16)(B->pal[i][0] << 8 | (R[DX] & 0xFF)); R[CX] = (u16)(B->pal[i][1] << 8 | B->pal[i][2]); }
        else if (AL == 0x17) { u32 a = lin(S[ES], R[DX]); for (int i = 0; i < R[CX]; i++) for (int c = 0; c < 3; c++) wb(a + i * 3 + c, B->pal[(R[BX] + i) & 255][c]); }
        break;
    case 0x11: if (AL == 0x30) { R[CX] = 16; R[DX] = (u16)((R[DX] & 0xFF00) | 24); S[ES] = 0xF000; R[BP] = 0xFA6E; } break;
    case 0x12: if ((u8)R[BX] == 0x10) { R[BX] = 0x0003; R[CX] = 0; } break;
    case 0x13: {
        u32 a = lin(S[ES], R[BP]); int x = (u8)R[DX], y = R[DX] >> 8, ox = cursor_x(), oy = cursor_y();
        set_cursor(x, y);
        for (int i = 0; i < R[CX]; i++) {
            u8 ch = rb(a), at = (u8)R[BX];
            if (AL & 2) { at = rb(a + 1); a += 2; } else a++;
            tty_putc(ch, at);
        }
        if (!(AL & 1)) set_cursor(ox, oy);
        break; }
    case 0x1A: if (AL == 0) { SET_AL(0x1A); R[BX] = 0x0008; } break;
    case 0x4F: R[AX] = 0x014F; break;                           /* no VESA */
    }
}

/* ---------------------------------------------------------------- INT 16h: keyboard */
static void int16(void) {
    switch (AH) {
    case 0x00: case 0x10:
        if (!key_avail()) { wait_here(); return; }
        R[AX] = key_pop(); break;
    case 0x01: case 0x11:
        if (key_avail()) { R[AX] = key_peek(); ret_flag(ZF, 0); } else { ret_flag(ZF, 1); B->yield = 1; }   /* polling: let time pass */
        break;
    case 0x02: case 0x12: SET_AL((B->mods & 1 ? 2 : 0) | (B->mods & 2 ? 4 : 0) | (B->mods & 4 ? 8 : 0)); break;
    }
}

/* ---------------------------------------------------------------- INT 1Ah: time */
static u8 bcd(int v) { return (u8)((v / 10) << 4 | (v % 10)); }
static void int1a(void) {
    int y, mo, d, h, mi, s; hz->clock(&y, &mo, &d, &h, &mi, &s);
    switch (AH) {
    case 0x00: { u32 t = rw(0x46C) | (u32)rw(0x46E) << 16; R[CX] = (u16)(t >> 16); R[DX] = (u16)t; SET_AL(0); break; }
    case 0x02: R[CX] = (u16)(bcd(h) << 8 | bcd(mi)); R[DX] = (u16)(bcd(s) << 8); ok(); break;
    case 0x04: R[CX] = (u16)(bcd(y / 100) << 8 | bcd(y % 100)); R[DX] = (u16)(bcd(mo) << 8 | bcd(d)); ok(); break;
    }
}

/* ---------------------------------------------------------------- INT 21h: DOS */
static int flushed;                                             /* for AH=0Ch: empty the keyboard once */
static u32 wait_until; static int waiting;                      /* INT 15h AH=86h */
static u16 alloc_next;

static void int21(void) {
    u8 c; int err;
    switch (AH) {
    case 0x00: prog_exit(0); break;
    case 0x01: if (!dos_getc(&c)) { wait_here(); return; } if (c == 3) { tty_puts("^C\n", 0); prog_exit(0); return; } if (c) tty_putc(c, 0); SET_AL(c); break;
    case 0x02: tty_putc((u8)R[DX], 0); SET_AL((u8)R[DX]); break;
    case 0x05: break;
    case 0x06:
        if ((u8)R[DX] == 0xFF) { if (dos_getc(&c)) { SET_AL(c); ret_flag(ZF, 0); } else { SET_AL(0); ret_flag(ZF, 1); B->yield = 1; } }
        else { tty_putc((u8)R[DX], 0); SET_AL((u8)R[DX]); }
        break;
    case 0x07: case 0x08:
        if (!dos_getc(&c)) { wait_here(); return; }
        if (AH == 0x08 && c == 3) { tty_puts("^C\n", 0); prog_exit(0); return; }
        SET_AL(c); break;
    case 0x09: { u32 a = lin(S[DS], R[DX]); for (int i = 0; i < 65535 && rb(a + i) != '$'; i++) tty_putc(rb(a + i), 0); SET_AL('$'); break; }
    case 0x0A: {
        u32 a = lin(S[DS], R[DX]); int max = rb(a);
        if (!max) break;
        if (!line_input(max, 0)) { if (B->running) wait_here(); return; }
        wb(a + 1, (u8)B->line_len);
        for (int i = 0; i < B->line_len; i++) wb(a + 2 + i, (u8)B->line[i]);
        wb(a + 2 + B->line_len, 13);
        break; }
    case 0x0B: SET_AL(key_avail() || pending_scan >= 0 ? 0xFF : 0); if (!key_avail()) B->yield = 1; break;
    case 0x0C: {
        if (!flushed) { B->khead = B->ktail = 0; pending_scan = -1; flushed = 1; }
        u8 f = AL;
        if (f == 0x01 || f == 0x06 || f == 0x07 || f == 0x08 || f == 0x0A) {
            R[AX] = (u16)(f << 8 | (R[AX] & 0xFF)); int21();
            if (B->yield && rb(lin(S[CS], IP)) == 0xF1) R[AX] = (u16)(0x0C00 | f);   /* waiting: keep asking for 0Ch */
            else flushed = 0;
        } else flushed = 0;
        return; }
    case 0x0D: break;
    case 0x0E: if ((u8)R[DX] < NDRIVES && (B->mount[(u8)R[DX]][0] || (u8)R[DX] == ZDRIVE)) B->drive = (u8)R[DX]; SET_AL(NDRIVES); break;
    case 0x19: SET_AL(B->drive); break;
    case 0x1A: B->dta_seg = S[DS]; B->dta_off = R[DX]; break;
    case 0x25: ww((u32)AL * 4, R[DX]); ww((u32)AL * 4 + 2, S[DS]); break;
    case 0x2A: { int y, mo, d, h, mi, s; hz->clock(&y, &mo, &d, &h, &mi, &s);
        static const int k[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 }; int yy = mo < 3 ? y - 1 : y;
        R[CX] = (u16)y; R[DX] = (u16)(mo << 8 | d); SET_AL((yy + yy / 4 - yy / 100 + yy / 400 + k[mo - 1] + d) % 7); break; }
    case 0x2B: case 0x2D: SET_AL(0); break;
    case 0x2C: { int y, mo, d, h, mi, s; hz->clock(&y, &mo, &d, &h, &mi, &s);
        R[CX] = (u16)(h << 8 | mi); R[DX] = (u16)(s << 8 | (hz->ms() / 10 % 100)); break; }
    case 0x2F: S[ES] = B->dta_seg; R[BX] = B->dta_off; break;
    case 0x30: R[AX] = 0x0005; R[BX] = 0; R[CX] = 0; break;       /* DOS 5.0 */
    case 0x33: if (AL == 0) R[DX] &= 0xFF00; else if (AL == 5) R[DX] = (u16)((R[DX] & 0xFF00) | 3); break;
    case 0x35: R[BX] = rw((u32)AL * 4); S[ES] = rw((u32)AL * 4 + 2); break;
    case 0x36: { int d = (u8)R[DX] ? (u8)R[DX] - 1 : B->drive;
        if (d >= NDRIVES || (d != ZDRIVE && !B->mount[d][0])) { R[AX] = 0xFFFF; break; }
        R[AX] = 64; R[BX] = d == ZDRIVE ? 0 : 0x7FFF; R[CX] = 512; R[DX] = 0xFFFF; break; }
    case 0x39: case 0x3A: case 0x41: case 0x56: fail(5); return;  /* make/remove folders, delete, rename: not in a box */
    case 0x3B: { char p[200]; get_str(lin(S[DS], R[DX]), p, sizeof p); if (change_dir(p)) ok(); else fail(3); return; }
    case 0x3C: case 0x5B: {
        char p[200]; get_str(lin(S[DS], R[DX]), p, sizeof p);
        if (AH == 0x5B) { char host[260]; if (dos_resolve(p, host, sizeof host, 1) && host_exists(host)) { fail(0x50); return; } }
        int h = open_file(p, 1, &err); if (h < 0) { fail((u16)err); return; }
        R[AX] = (u16)h; ok(); return; }
    case 0x3D: { char p[200]; get_str(lin(S[DS], R[DX]), p, sizeof p);
        int h = open_file(p, 0, &err); if (h < 0) { fail((u16)err); return; }
        if ((AL & 3) == 0) B->files[h].readonly |= 2;           /* opened for reading only */
        R[AX] = (u16)h; ok(); return; }
    case 0x3E: { int h = R[BX]; if (h < 5) { ok(); return; } if (h >= NFILES || !B->files[h].used) { fail(6); return; }
        B->files[h].readonly &= 1; close_file(&B->files[h]); ok(); return; }
    case 0x3F: {
        int h = R[BX]; u32 dst = lin(S[DS], R[DX]); u16 n = R[CX];
        if (h == 0) {                                           /* the keyboard: a line, ending in CR LF */
            if (!line_input(n > 2 ? n - 1 : 2, 1)) { if (B->running) wait_here(); return; }
            int k = 0;
            for (; k < B->line_len && k < n; k++) wb(dst + k, (u8)B->line[k]);
            if (k < n) wb(dst + k++, 13);
            if (k < n) wb(dst + k++, 10);
            R[AX] = (u16)k; ok(); return;
        }
        if (h < 5) { R[AX] = 0; ok(); return; }
        if (h >= NFILES || !B->files[h].used) { fail(6); return; }
        struct file *f = &B->files[h];
        u32 left = f->pos < f->size ? f->size - f->pos : 0; if (left > n) left = n;
        for (u32 i = 0; i < left; i++) wb(dst + i, f->data[f->pos + i]);
        f->pos += left; R[AX] = (u16)left; ok(); return; }
    case 0x40: {
        int h = R[BX]; u32 src = lin(S[DS], R[DX]); u16 n = R[CX];
        if (h == 1 || h == 2) { for (u32 i = 0; i < n; i++) tty_putc(rb(src + i), 0); R[AX] = n; ok(); return; }
        if (h < 5) { R[AX] = n; ok(); return; }
        if (h >= NFILES || !B->files[h].used) { fail(6); return; }
        int w = B->files[h].readonly ? -1 : file_write(&B->files[h], src, n);
        if (w < 0) { fail(5); return; }
        R[AX] = (u16)w; ok(); return; }
    case 0x42: {
        int h = R[BX]; if (h < 5) { R[AX] = R[DX] = 0; ok(); return; }
        if (h >= NFILES || !B->files[h].used) { fail(6); return; }
        struct file *f = &B->files[h];
        s32 off = (s32)((u32)R[CX] << 16 | R[DX]), base = AL == 0 ? 0 : AL == 1 ? (s32)f->pos : (s32)f->size;
        if (AL > 2) { fail(1); return; }
        s32 np = base + off; if (np < 0) { fail(0x19); return; }
        f->pos = (u32)np; R[AX] = (u16)np; R[DX] = (u16)((u32)np >> 16); ok(); return; }
    case 0x43: { char p[200], host[260]; get_str(lin(S[DS], R[DX]), p, sizeof p);
        if (!dos_resolve(p, host, sizeof host, 1) || !host_exists(host)) { fail(2); return; }
        if (AL == 0) R[CX] = host_exists(host) == 2 ? 0x10 : (is_z(host) ? 0x21 : 0x20);
        ok(); return; }
    case 0x44:
        if (AL == 0) { int h = R[BX]; R[DX] = h < 5 ? (h == 0 ? 0x80D1 : 0x80D2) : 0x0002; ok(); return; }
        if (AL == 8) { R[AX] = 1; ok(); return; }
        if (AL == 1) { ok(); return; }
        fail(1); return;
    case 0x45: if (R[BX] < 5) { ok(); return; } fail(4); return;
    case 0x46: ok(); return;
    case 0x47: { int d = (u8)R[DX] ? (u8)R[DX] - 1 : B->drive; u32 a = lin(S[DS], R[SI]);
        if (d >= NDRIVES) { fail(15); return; }
        int i = 0; for (; B->cwd[d][i] && i < 63; i++) wb(a + i, (u8)to_upper((u8)B->cwd[d][i]));
        wb(a + i, 0); R[AX] = 0x0100; ok(); return; }
    case 0x48:
        if (alloc_next + R[BX] < TOP_SEG) { R[AX] = (u16)(alloc_next + 1); alloc_next = (u16)(alloc_next + R[BX] + 1); ok(); }
        else { R[BX] = (u16)(alloc_next + 1 < TOP_SEG ? TOP_SEG - alloc_next - 1 : 0); fail(8); }
        return;
    case 0x49: ok(); return;
    case 0x4A:
        if (S[ES] == PSP_SEG) {
            if ((u32)PSP_SEG + R[BX] > TOP_SEG) { R[BX] = TOP_SEG - PSP_SEG; fail(8); return; }
            B->mem_end = (u16)(PSP_SEG + R[BX]);
            alloc_next = B->mem_end;
        }
        ok(); return;
    case 0x4B: fail(2); return;                                 /* running a program from a program: not yet */
    case 0x4C: case 0x31: prog_exit(AL); break;
    case 0x4D: R[AX] = (u16)B->exit_code; break;
    case 0x4E: { char p[200]; get_str(lin(S[DS], R[DX]), p, sizeof p);
        if (find_first(p, R[CX])) ok(); else fail(0x12); return; }
    case 0x4F: if (find_next()) ok(); else fail(0x12); return;
    case 0x50: break;
    case 0x51: case 0x62: R[BX] = PSP_SEG; break;
    case 0x52: S[ES] = 0x0060; R[BX] = 0x0010; break;
    case 0x54: SET_AL(0); break;
    case 0x57: if (AL == 0) { R[CX] = 0; R[DX] = 0x0021; } ok(); return;
    case 0x58: R[AX] = 0; ok(); return;
    case 0x59: R[AX] = 2; R[BX] = 0x0101; R[CX] &= 0x00FF; R[CX] |= 0x0100; break;
    case 0x6C: {                                                /* extended open or create */
        char p[200], host[260]; get_str(lin(S[DS], R[SI]), p, sizeof p);
        int exists = dos_resolve(p, host, sizeof host, 1) && host_exists(host) == 1, act = R[DX], h;
        if (exists && (act & 0x0F) == 1) { h = open_file(p, 0, &err); R[CX] = 1; }
        else if (exists && (act & 0x0F) == 2) { h = open_file(p, 1, &err); R[CX] = 3; }
        else if (!exists && (act & 0xF0) == 0x10) { h = open_file(p, 1, &err); R[CX] = 2; }
        else { fail(exists ? 0x50 : 2); return; }
        if (h < 0) { fail((u16)err); return; }
        R[AX] = (u16)h; ok(); return; }
    default:
        if (AH < 0x0C) SET_AL(0);
        else fail(1);
        return;
    }
}

/* ---------------------------------------------------------------- the dispatcher */
static void stop_program(const char *why) {
    str_copy(B->status, why, sizeof B->status);
    tty_puts("\n", 0x07);
    tty_puts(why, 0x0C);
    tty_puts("\n", 0x07);
    prog_exit(255);
}
void hle(int n) {
    switch (n) {
    case 0x00: stop_program("Divide overflow"); break;
    case 0x06: { char m[96]; u32 st = lin(S[SS], R[SP]);
        hz->format(m, sizeof m, "Unknown instruction at %x:%x: this program may need a newer CPU than the 80186.", rw(st + 2), rw(st) - 2);
        stop_program(m); break; }
    case 0x08: { u32 t = bios_ticks(); ww(0x46C, (u16)t); ww(0x46E, (u16)(t >> 16)); break; }
    case 0x10: int10(); break;
    case 0x11: R[AX] = 0x0021; break;                           /* equipment: 80x25 colour, no floppies */
    case 0x12: R[AX] = 640; break;                              /* 640 KB */
    case 0x13: SET_AH(1); ret_flag(CF, 1); break;              /* no BIOS disks */
    case 0x14: case 0x17: SET_AH(0x80); break;                  /* serial and printer: time out */
    case 0x15:
        if (AH == 0x86) {                                       /* wait CX:DX microseconds */
            if (!waiting) { waiting = 1; wait_until = hz->ms() + ((u32)R[CX] << 16 | R[DX]) / 1000; }
            if ((s32)(hz->ms() - wait_until) < 0) { wait_here(); return; }
            waiting = 0; ok();
        } else { SET_AH(0x86); ret_flag(CF, 1); }
        break;
    case 0x16: int16(); break;
    case 0x1A: int1a(); break;
    case 0x20: prog_exit(0); break;
    case 0x21: int21(); break;
    case 0x2F: if (AL == 0) SET_AL(0); break;                   /* nothing installed */
    case 0x33: if (R[AX] == 0) R[AX] = 0; break;                /* no mouse driver */
    }
}

/* ---------------------------------------------------------------- start up */
static u8 saved_ivt[1024];
void bios_init(void) {
    for (u32 i = 0; i < MEM_SIZE; i++) MEM[i] = 0;
    for (int n = 0; n < 256; n++) {                             /* the stubs, and the vectors pointing at them */
        u32 s = lin(STUB_SEG, (u16)(n * 4));
        MEM[s] = 0xF1; MEM[s + 1] = (u8)n; MEM[s + 2] = 0xCF; MEM[s + 3] = 0x90;
        MEM[n * 4] = (u8)(n * 4); MEM[n * 4 + 1] = (u8)((n * 4) >> 8); MEM[n * 4 + 2] = (u8)STUB_SEG; MEM[n * 4 + 3] = (u8)(STUB_SEG >> 8);
    }
    /* INT 8 (the timer) also calls INT 1Ch, which programs may hook */
    u32 s8 = lin(STUB_SEG, 0x400);
    MEM[s8] = 0xF1; MEM[s8 + 1] = 0x08; MEM[s8 + 2] = 0xCD; MEM[s8 + 3] = 0x1C; MEM[s8 + 4] = 0xCF;
    MEM[8 * 4] = 0x00; MEM[8 * 4 + 1] = 0x04;
    /* the BIOS data area */
    MEM[0x410] = 0x21; MEM[0x413] = 0x80; MEM[0x414] = 0x02;    /* equipment; 640 KB */
    MEM[0x44A] = 80; MEM[0x484] = 24; MEM[0x485] = 16;
    MEM[0x460] = 0x0D; MEM[0x461] = 0x0E;                       /* an underline cursor */
    MEM[0x463] = 0xD4; MEM[0x464] = 0x03;                       /* the CRTC is at 3D4h */
    /* the ROM's date and machine type, which some programs look at */
    const char *date = "12/14/26"; for (int i = 0; i < 8; i++) MEM[0xFFFF5 + i] = (u8)date[i];
    MEM[0xFFFFE] = 0xFC;                                        /* an AT */
    int y, mo, d, h, mi, sec; hz->clock(&y, &mo, &d, &h, &mi, &sec);
    u32 secs = (u32)(h * 3600 + mi * 60 + sec), ms = hz->ms();
    B->ticks_base = secs * 182 / 10 - (ms / 10000 * 182 + ms % 10000 * 182 / 10000);
    hle(8);
    default_palette();
    set_mode(3);
    for (int i = 0; i < 1024; i++) saved_ivt[i] = MEM[i];
}

/* ---------------------------------------------------------------- programs */
int prog_start(const char *host, const char *name, const char *args, char *err, int errsize) {
    u8 *data; u32 size;
    if (!host_read(host, &data, &size)) { str_copy(err, "File not found", errsize); return 0; }
    for (int i = 0; i < 1024; i++) saved_ivt[i] = MEM[i];
    /* the environment: a few variables, then the program's own name */
    u32 env = lin(ENV_SEG, 0); int e = 0;
    const char *vars[] = { "PATH=Z:\\", "COMSPEC=Z:\\COMMAND.COM", "PROMPT=$P$G", "BLASTER=", 0 };
    for (int v = 0; vars[v] && vars[v][0] != 'B'; v++) { for (const char *p = vars[v]; *p; p++) MEM[env + e++] = (u8)*p; MEM[env + e++] = 0; }
    MEM[env + e++] = 0; MEM[env + e++] = 1; MEM[env + e++] = 0;
    char full[200]; drive_path(B->drive, full, sizeof full);
    if (full[str_len(full) - 1] != '\\') str_cat(full, "\\", sizeof full);
    str_cat(full, name, sizeof full);
    for (int i = 0; full[i] && e < 0x0FF0; i++) MEM[env + e++] = (u8)to_upper((u8)full[i]);
    MEM[env + e] = 0;
    /* the PSP */
    u32 psp = lin(PSP_SEG, 0);
    for (int i = 0; i < 256; i++) MEM[psp + i] = 0;
    MEM[psp] = 0xCD; MEM[psp + 1] = 0x20;                       /* INT 20h: what RET from a .COM reaches */
    MEM[psp + 2] = (u8)TOP_SEG; MEM[psp + 3] = (u8)(TOP_SEG >> 8);
    MEM[psp + 0x2C] = (u8)ENV_SEG; MEM[psp + 0x2D] = (u8)(ENV_SEG >> 8);
    MEM[psp + 0x50] = 0xCD; MEM[psp + 0x51] = 0x21; MEM[psp + 0x52] = 0xCB;
    for (int f = 0; f < 2; f++) for (int i = 1; i < 12; i++) MEM[psp + 0x5C + f * 16 + i] = ' ';
    int al = 0;
    if (args[0]) { MEM[psp + 0x81] = ' '; al = 1; }
    for (int i = 0; args[i] && al < 126; i++) MEM[psp + 0x81 + al++] = (u8)args[i];
    MEM[psp + 0x80] = (u8)al; MEM[psp + 0x81 + al] = 13;
    for (int i = 0; i < 8; i++) B->c.r[i] = 0;
    u16 load = PSP_SEG + 0x10;
    if (size >= 28 && ((data[0] == 'M' && data[1] == 'Z') || (data[0] == 'Z' && data[1] == 'M'))) {
        u16 *hd = (u16 *)data;
        u32 total = (u32)hd[2] * 512 - (hd[1] ? 512 - hd[1] : 0), header = (u32)hd[4] * 16;
        if (total > size) total = size;
        if (header >= total) { hz->free(data); str_copy(err, "This .EXE file is damaged", errsize); return 0; }
        u32 image = total - header;
        if ((u32)load * 16 + image + (u32)hd[5] * 16 > (u32)TOP_SEG * 16) { hz->free(data); str_copy(err, "Not enough memory for this program", errsize); return 0; }
        for (u32 i = 0; i < image; i++) MEM[(u32)load * 16 + i] = data[header + i];
        for (u32 i = 0; i < hd[3]; i++) {                       /* relocations: add the load segment */
            u32 at = hd[12] + i * 4;
            if (at + 4 > size) break;
            u16 off = (u16)(data[at] | data[at + 1] << 8), seg = (u16)(data[at + 2] | data[at + 3] << 8);
            u32 a = lin((u16)(load + seg), off);
            u16 v = rw(a); ww(a, (u16)(v + load));
        }
        B->c.sr[CS] = (u16)(load + hd[11]); B->c.ip = hd[10];
        B->c.sr[SS] = (u16)(load + hd[7]); B->c.r[SP] = hd[8];
        B->c.sr[DS] = B->c.sr[ES] = PSP_SEG;
    } else {
        if (size > 0xFF00) { hz->free(data); str_copy(err, "This .COM file is too big", errsize); return 0; }
        for (u32 i = 0; i < size; i++) MEM[psp + 0x100 + i] = data[i];
        B->c.sr[CS] = B->c.sr[DS] = B->c.sr[ES] = B->c.sr[SS] = PSP_SEG;
        B->c.ip = 0x100; B->c.r[SP] = 0xFFFE;
        MEM[psp + 0xFFFE] = 0; MEM[psp + 0xFFFF] = 0;           /* RET goes to PSP:0000 */
        B->c.r[CX] = 0x00FF; B->c.r[DX] = PSP_SEG; B->c.r[SI] = 0x100; B->c.r[DI] = 0xFFFE;
    }
    hz->free(data);
    B->c.flags = 0x0202;
    B->dta_seg = PSP_SEG; B->dta_off = 0x80;
    B->mem_end = TOP_SEG; alloc_next = TOP_SEG;
    B->line_started = 0; pending_scan = -1; flushed = 0; waiting = 0;
    B->status[0] = 0;
    B->next_timer = hz->ms() + 55;
    B->running = 1;
    return 1;
}
void prog_exit(int code) {
    if (!B->running) return;
    for (int i = 5; i < NFILES; i++) if (B->files[i].used) { B->files[i].readonly &= 1; close_file(&B->files[i]); }
    for (int i = 0; i < 1024; i++) MEM[i] = saved_ivt[i];      /* take back any hooked interrupts */
    B->running = 0; B->yield = 1;
    B->exit_code = code;
    B->speaker = 0;
    if (B->mode != 3) set_mode(3);
    shell_program_ended();
}
