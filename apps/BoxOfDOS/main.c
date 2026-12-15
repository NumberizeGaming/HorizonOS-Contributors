/* A Box of DOS - the window and the C:\> prompt.

   The prompt is written in C and draws on the same 80x25 text screen the
   programs use. Typing a program's name loads it into the box's 1 MB and
   the CPU runs it a slice at a time, about 100 slices a second. */
#include "box.h"

struct box *B;
#define W 640
#define H 400
#define BAR 22

static const hz_color vga[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF };

/* ---------------------------------------------------------------- the prompt */
static char cmd[128]; static int cmd_len, cmd_pos;
static char history[16][128]; static int nhist, hist_at;
static char running_name[16];
static u32 speaker_next; static int speaker_was;
static int int9_pending; static u32 key_release_at; static u8 last_scan;
static int window_closing, want_exit;
static int line_x, line_y;                          /* where the line being typed starts */

static void puts_(const char *s) { tty_puts(s, 0); }
static void printf_(const char *fmt, int a, int b, int c) { char t[256]; hz->format(t, sizeof t, fmt, a, b, c); puts_(t); }
static void putsf(const char *fmt, const char *s) { char t[400]; hz->format(t, sizeof t, fmt, s); puts_(t); }

void shell_prompt(void) {
    char p[220]; drive_path(B->drive, p, sizeof p);
    for (int i = 0; p[i]; i++) p[i] = (char)to_upper((u8)p[i]);
    puts_(p); puts_(">");
    cmd_len = cmd_pos = 0; cmd[0] = 0; hist_at = nhist;
    line_x = cursor_x(); line_y = cursor_y();
}
void shell_program_ended(void) {
    if (window_closing) return;
    if (cursor_x()) puts_("\n");
    puts_("\n");
    shell_prompt();
    hz->window_title(B->win, "A Box of DOS");
}

/* the line being typed, drawn again from where the prompt ends */
static void redraw_line(int old_len) {
    int longest = cmd_len > old_len ? cmd_len : old_len;
    while (line_y > 0 && line_y * 80 + line_x + longest >= 2000) {   /* make room first: scroll the screen up */
        set_cursor(0, 24); tty_putc(10, 0); line_y--;
    }
    set_cursor(line_x, line_y);
    for (int i = 0; i < longest && line_y * 80 + line_x + i < 1999; i++) tty_putc(i < cmd_len ? (u8)cmd[i] : ' ', 0);
    int pos = line_y * 80 + line_x + cmd_pos;
    if (pos > 1999) pos = 1999;
    set_cursor(pos % 80, pos / 80);
}
/* ---------------------------------------------------------------- commands */
static int split(char *s, char **argv, int max) {
    int n = 0;
    while (*s && n < max) {
        while (*s == ' ' || *s == '\t') s++;
        if (!*s) break;
        argv[n++] = s;
        while (*s && *s != ' ' && *s != '\t') s++;
        if (*s) *s++ = 0;
    }
    return n;
}
static void pad_left(char *t, int width) {
    int n = str_len(t); if (n >= width) return;
    for (int i = n; i >= 0; i--) t[i + width - n] = t[i];
    for (int i = 0; i < width - n; i++) t[i] = ' ';
}
static int has_wild(const char *s) { for (; *s; s++) if (*s == '*' || *s == '?') return 1; return 0; }

static void cmd_dir(const char *arg) {
    char spec[200]; str_copy(spec, arg && *arg ? arg : ".", sizeof spec);
    char host[260], pat[64] = "*.*";
    if (has_wild(spec)) {
        int cut = -1; for (int i = 0; spec[i]; i++) if (spec[i] == '\\' || spec[i] == '/' || spec[i] == ':') cut = i;
        str_copy(pat, spec + cut + 1, sizeof pat);
        spec[cut + 1] = 0; if (!spec[0]) str_copy(spec, ".", sizeof spec);
    }
    if (!dos_resolve(spec, host, sizeof host, 1)) { puts_("Path not found\n"); return; }
    int ex = host_exists(host);
    if (!ex) { puts_("File not found\n"); return; }
    char shown[220]; int d = B->drive;
    if (spec[0] && spec[1] == ':') d = to_upper((u8)spec[0]) - 'A';
    if (ex == 1) {                                  /* DIR on one file: show its folder, just that name */
        int cut = -1; for (int i = 0; host[i]; i++) if (host[i] == '/') cut = i;
        str_copy(pat, host + cut + 1, sizeof pat);
        host[cut > 2 || host[0] != 'Z' ? (cut ? cut : 1) : cut + 1] = 0;
    }
    drive_path(d, shown, sizeof shown);
    { char t[100]; hz->format(t, sizeof t, "\n Volume in drive %c is %s\n", 'A' + d, d == ZDRIVE ? "BOX OF DOS" : "HORIZONOS"); puts_(t); }
    putsf(" Directory of %s\n\n", shown);
    char name[128]; int files = 0, dirs = 0; u32 bytes = 0;
    for (int i = 0; host_list(host, i, name, sizeof name); i++) {
        if (!wild_match(pat, name)) continue;
        char full[400]; str_copy(full, host, sizeof full);
        int n = str_len(full); if (!n || full[n - 1] != '/') str_cat(full, "/", sizeof full);
        str_cat(full, name, sizeof full);
        int kind = host_exists(full);
        char base[64], ext[8]; int dot = -1;
        for (int k = 0; name[k]; k++) if (name[k] == '.') dot = k;
        if (dot <= 0) { str_copy(base, name, sizeof base); ext[0] = 0; }
        else { str_copy(base, name, sizeof base); base[dot] = 0; str_copy(ext, name + dot + 1, sizeof ext); }
        char line[120];
        if (str_len(base) <= 8 && str_len(ext) <= 3) {
            char b8[12], e3[6];
            hz->format(b8, sizeof b8, "%s        ", base); b8[8] = 0;
            hz->format(e3, sizeof e3, "%s   ", ext); e3[3] = 0;
            for (int k = 0; b8[k]; k++) b8[k] = (char)to_upper((u8)b8[k]);
            for (int k = 0; e3[k]; k++) e3[k] = (char)to_upper((u8)e3[k]);
            hz->format(line, sizeof line, "%s %s ", b8, e3);
        } else hz->format(line, sizeof line, "%s ", name);
        puts_(line);
        if (kind == 2) { puts_("   <DIR>\n"); dirs++; }
        else {
            u8 *data; u32 size = 0;
            if (host_read(full, &data, &size)) hz->free(data);
            char t[32]; hz->format(t, sizeof t, "%u", size); pad_left(t, 10);
            puts_(t); puts_("\n"); files++; bytes += size;
        }
    }
    { char t[80]; hz->format(t, sizeof t, "%d", files); pad_left(t, 9); puts_(t);
      hz->format(t, sizeof t, "%u", bytes); puts_(" file(s) "); pad_left(t, 12); puts_(t); puts_(" bytes\n");
      hz->format(t, sizeof t, "%d", dirs); pad_left(t, 9); puts_(t); puts_(" dir(s)\n"); }
}

static void cmd_type(const char *arg) {
    char host[260]; u8 *data; u32 size;
    if (!arg || !*arg) { puts_("Required parameter missing\n"); return; }
    if (!dos_resolve(arg, host, sizeof host, 1) || host_exists(host) != 1 || !host_read(host, &data, &size)) { puts_("File not found - "); puts_(arg); puts_("\n"); return; }
    for (u32 i = 0; i < size && data[i] != 26; i++) {
        if (data[i] == '\n' && (i == 0 || data[i - 1] != '\r')) tty_putc(13, 0);
        if (data[i] == 9) { do tty_putc(' ', 0); while (cursor_x() & 7); }
        else tty_putc(data[i], 0);
    }
    if (cursor_x()) puts_("\n");
    hz->free(data);
}

static void cmd_copy(const char *a, const char *b) {
    if (!a || !b) { puts_("Usage: COPY file destination\n"); return; }
    char src[260], dst[260];
    if (!dos_resolve(a, src, sizeof src, 1) || host_exists(src) != 1) { puts_("File not found - "); puts_(a); puts_("\n"); return; }
    if (!dos_resolve(b, dst, sizeof dst, 0)) { puts_("Path not found\n"); return; }
    if (host_exists(dst) == 2) {
        int cut = -1; for (int i = 0; src[i]; i++) if (src[i] == '/') cut = i;
        int n = str_len(dst); if (!n || dst[n - 1] != '/') str_cat(dst, "/", sizeof dst);
        str_cat(dst, src + cut + 1, sizeof dst);
    }
    u8 *data; u32 size;
    if (!host_read(src, &data, &size)) { puts_("Read error\n"); return; }
    int ok = host_write(dst, data, size);
    hz->free(data);
    puts_(ok ? "        1 file(s) copied\n" : "Access denied (Z: can't be written to)\n");
}

static void cmd_mount(int argc, char **argv) {
    if (argc < 2) {
        puts_("Drives in the box:\n");
        for (int d = 0; d < NDRIVES; d++) {
            if (d == ZDRIVE) { puts_("  Z:  the built-in programs\n"); continue; }
            if (!B->mount[d][0]) continue;
            char t[260]; hz->format(t, sizeof t, "  %c:  HorizonOS %s\n", 'A' + d, B->mount[d]); puts_(t);
        }
        puts_("To add one: MOUNT D /Documents\n");
        return;
    }
    int d = to_upper((u8)argv[1][0]) - 'A';
    if (d < 0 || d >= NDRIVES || d == ZDRIVE || (argv[1][1] && argv[1][1] != ':')) { puts_("Give a drive letter from A to Y.\n"); return; }
    if (argc < 3) {

        puts_("Usage: MOUNT D /Documents   (or MOUNT D -u to remove it)\n"); return;
    }
    if (!str_icmp(argv[2], "-u")) {
        B->mount[d][0] = 0; B->cwd[d][0] = 0;
        if (B->drive == d) B->drive = 2;
        printf_("Drive %c: is removed.\n", 'A' + d, 0, 0); return;
    }
    /* the folder may have spaces: take the rest of the words */
    char path[200] = "";
    for (int i = 2; i < argc; i++) { if (i > 2) str_cat(path, " ", sizeof path); str_cat(path, argv[i], sizeof path); }
    for (int i = 0; path[i]; i++) if (path[i] == '\\') path[i] = '/';
    if (path[0] != '/') { char t[200] = "/"; str_cat(t, path, sizeof t); str_copy(path, t, sizeof path); }
    if (hz->file_exists(path) != 2) { puts_("There is no folder "); puts_(path); puts_(" in HorizonOS.\n"); return; }
    str_copy(B->mount[d], path, sizeof B->mount[d]); B->cwd[d][0] = 0;
    char t[260]; hz->format(t, sizeof t, "Drive %c: is now HorizonOS %s\n", 'A' + d, path); puts_(t);
}

static const char *help_text =
    "A Box of DOS knows these commands:\n"
    "  DIR [what]     list the files here           CD folder     change folder\n"
    "  TYPE file      show a text file              C: Z: ...     change drive\n"
    "  COPY a b       copy a file                   MOUNT D /path give a folder a letter\n"
    "  CLS            clear the screen              CYCLES n      set the CPU speed\n"
    "  ECHO text      say something                 MEM           memory in the box\n"
    "  DATE  TIME     today's date and the time     VER           the box's version\n"
    "  EXIT           close the box\n"
    "Type a program's name to run it (.COM and small .EXE files). Z: has some to try.\n"
    "While a program runs: Ctrl+F9 stops it, Ctrl+F11 slower, Ctrl+F12 faster.\n";

static int try_run(const char *word, const char *args) {
    char name[80], host[260], err[80];
    const char *exts[] = { "", ".COM", ".EXE" };
    int has_dot = 0;
    for (const char *p = word; *p; p++) { if (*p == '.') has_dot = 1; if (*p == '\\' || *p == '/') has_dot = 0; }
    for (int pass = 0; pass < 2; pass++) {
        for (int e = has_dot ? 0 : 1; e < (has_dot ? 1 : 3); e++) {
            str_copy(name, pass ? "Z:\\" : "", sizeof name);
            str_cat(name, word, sizeof name); str_cat(name, exts[e], sizeof name);
            if (!dos_resolve(name, host, sizeof host, 1) || host_exists(host) != 1) continue;
            int n = str_len(host);
            if (n > 4 && !str_icmp(host + n - 4, ".BAT")) { puts_("Batch files can't run in this box yet.\n"); return 1; }
            if (!(n > 4 && (!str_icmp(host + n - 4, ".COM") || !str_icmp(host + n - 4, ".EXE")))) continue;
            int cut = -1; for (int i = 0; host[i]; i++) if (host[i] == '/') cut = i;
            str_copy(running_name, host + cut + 1, sizeof running_name);
            for (int i = 0; running_name[i]; i++) running_name[i] = (char)to_upper((u8)running_name[i]);
            if (!prog_start(host, running_name, args, err, sizeof err)) { puts_(err); puts_("\n"); return 1; }
            char t[80]; hz->format(t, sizeof t, "A Box of DOS - %s", running_name); hz->window_title(B->win, t);
            return 1;
        }
        if (word[0] && word[1] == ':') break;                       /* a drive was given: don't look on Z: */
        for (const char *p = word; *p; p++) if (*p == '\\') pass = 1;
    }
    return 0;
}

static void run_command(char *line) {
    char copy[128]; str_copy(copy, line, sizeof copy);
    char *argv[12]; int argc = split(line, argv, 12);
    if (!argc) { shell_prompt(); return; }
    char *c = argv[0];
    /* "cd.." and "cd\" work in DOS without a space */
    char tmp[128];
    if ((to_upper((u8)c[0]) == 'C' && to_upper((u8)c[1]) == 'D' && (c[2] == '.' || c[2] == '\\'))) {
        str_copy(tmp, c + 2, sizeof tmp); argv[1] = tmp; argc = argc < 2 ? 2 : argc; c[2] = 0;
    }
    const char *rest = copy;                                         /* everything after the first word, for ECHO */
    while (*rest == ' ') rest++;
    while (*rest && *rest != ' ') rest++;
    if (*rest) rest++;

    if (c[1] == ':' && !c[2]) {
        int d = to_upper((u8)c[0]) - 'A';
        if (d >= 0 && d < NDRIVES && (B->mount[d][0] || d == ZDRIVE)) B->drive = d;
        else puts_("Invalid drive specification\n");
    } else if (!str_icmp(c, "dir")) cmd_dir(argc > 1 ? argv[1] : 0);
    else if (!str_icmp(c, "cd") || !str_icmp(c, "chdir")) {
        if (argc < 2) { char p[220]; drive_path(B->drive, p, sizeof p); for (int i = 0; p[i]; i++) p[i] = (char)to_upper((u8)p[i]); puts_(p); puts_("\n"); }
        else {
            char host[260]; int d = B->drive; char *a = argv[1];
            if (a[0] && a[1] == ':') d = to_upper((u8)a[0]) - 'A';
            if (dos_resolve(a, host, sizeof host, 1) && host_exists(host) == 2) {
                /* work out the new folder by walking it, as resolve() does */
                int old = B->drive; B->drive = d >= 0 && d < NDRIVES ? d : old;
                char path[200]; str_copy(path, a[0] && a[1] == ':' ? a + 2 : a, sizeof path);
                char saved[200]; str_copy(saved, B->cwd[B->drive], sizeof saved);
                char *s = path;
                if (*s == '\\' || *s == '/') { B->cwd[B->drive][0] = 0; s++; }
                char *part = s; int ok = 1;
                for (char *p = s;; p++) {
                    if (*p == '\\' || *p == '/' || !*p) {
                        char end = *p; *p = 0;
                        if (!part[0] || !str_icmp(part, ".")) {}
                        else if (!str_icmp(part, "..")) {
                            char *cw = B->cwd[B->drive]; int cut = -1;
                            for (int i = 0; cw[i]; i++) if (cw[i] == '\\') cut = i;
                            if (cut >= 0) cw[cut] = 0; else cw[0] = 0;
                        } else {
                            /* the real name, with its case */
                            char dir[260], name[128]; int found = 0;
                            dos_resolve(".", dir, sizeof dir, 1);
                            for (int i = 0; host_list(dir, i, name, sizeof name); i++) if (!str_icmp(name, part)) { found = 1; break; }
                            if (!found) { ok = 0; break; }
                            char *cw = B->cwd[B->drive];
                            if (cw[0]) str_cat(cw, "\\", 200);
                            str_cat(cw, name, 200);
                        }
                        if (!end) break;
                        part = p + 1;
                    }
                }
                if (!ok) str_copy(B->cwd[B->drive], saved, sizeof saved);
                B->drive = old;
            } else puts_("Invalid directory\n");
        }
    }
    else if (!str_icmp(c, "cls")) screen_clear();
    else if (!str_icmp(c, "type")) cmd_type(argc > 1 ? argv[1] : 0);
    else if (!str_icmp(c, "copy")) cmd_copy(argc > 1 ? argv[1] : 0, argc > 2 ? argv[2] : 0);
    else if (!str_icmp(c, "echo")) { if (argc < 2) puts_("ECHO is on\n"); else { puts_(rest); puts_("\n"); } }
    else if (!str_icmp(c, "echo.")) puts_("\n");
    else if (!str_icmp(c, "ver")) { puts_("\nA Box of DOS 1.0 on "); puts_(hz->os_name); puts_(" (programs see MS-DOS 5.00 on an 80186)\n"); }
    else if (!str_icmp(c, "mem")) {
        printf_("\n  655360 bytes total conventional memory\n  %u bytes available to programs\n  %u instructions per tick (CYCLES)\n",
                (TOP_SEG - PSP_SEG) * 16, (int)B->cycles, 0);
    }
    else if (!str_icmp(c, "date") || !str_icmp(c, "time")) {
        int y, mo, d, h, mi, s; hz->clock(&y, &mo, &d, &h, &mi, &s);
        static const char *days[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
        static const int k[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 }; int yy = mo < 3 ? y - 1 : y;
        int wd = (yy + yy / 4 - yy / 100 + yy / 400 + k[(mo - 1) % 12] + d) % 7;
        char t[80];
        if (!str_icmp(c, "date")) hz->format(t, sizeof t, "Current date is %s %c%c-%c%c-%d\n", days[wd], '0' + mo / 10, '0' + mo % 10, '0' + d / 10, '0' + d % 10, y);
        else hz->format(t, sizeof t, "Current time is %d:%c%c:%c%c\n", h, '0' + mi / 10, '0' + mi % 10, '0' + s / 10, '0' + s % 10);
        puts_(t);
    }
    else if (!str_icmp(c, "help") || !str_icmp(c, "?")) puts_(help_text);
    else if (!str_icmp(c, "mount")) cmd_mount(argc, argv);
    else if (!str_icmp(c, "cycles")) {
        if (argc > 1) { int n = 0; for (char *p = argv[1]; *p >= '0' && *p <= '9'; p++) n = n * 10 + *p - '0';
            if (n >= 100 && n <= 2000000) B->cycles = (u32)n; else puts_("Give a number from 100 to 2000000.\n"); }
        printf_("CYCLES is %u instructions per tick (about %u a second).\n", (int)B->cycles, (int)B->cycles * 100, 0);
    }
    else if (!str_icmp(c, "exit")) { want_exit = 1; return; }
    else if (!str_icmp(c, "del") || !str_icmp(c, "erase") || !str_icmp(c, "md") || !str_icmp(c, "mkdir") ||
             !str_icmp(c, "rd") || !str_icmp(c, "rmdir") || !str_icmp(c, "ren") || !str_icmp(c, "rename"))
        puts_("That needs a newer HorizonOS: apps can't delete, rename or make folders yet.\n");
    else if (!str_icmp(c, "rem")) {}
    else {
        /* a program: everything after its name is its command line */
        if (try_run(c, rest)) return;
        puts_("Bad command or file name\n");
    }
    if (!B->running) { if (cursor_x()) puts_("\n"); puts_("\n"); shell_prompt(); }
}

/* ---------------------------------------------------------------- keys */
static const u8 scan_of[128] = {
    /* control characters: Ctrl+letter has the letter's scan code */
    0, 0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x0E, 0x0F, 0x24, 0x25, 0x26, 0x1C, 0x31, 0x18,
    0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C, 0x01, 0x2B, 0x1B, 0x07, 0x0C,
    /* ' ' ! " # $ % & ' ( ) * + , - . / */
    0x39, 0x02, 0x28, 0x04, 0x05, 0x06, 0x08, 0x28, 0x0A, 0x0B, 0x09, 0x0D, 0x33, 0x0C, 0x34, 0x35,
    /* 0-9 : ; < = > ? */
    0x0B, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x27, 0x27, 0x33, 0x0D, 0x34, 0x35,
    /* @ A-O */
    0x03, 0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32, 0x31, 0x18,
    /* P-Z [ \ ] ^ _ */
    0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C, 0x1A, 0x2B, 0x1B, 0x07, 0x0C,
    /* ` a-o */
    0x29, 0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32, 0x31, 0x18,
    /* p-z { | } ~ */
    0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C, 0x1A, 0x2B, 0x1B, 0x29, 0x0E };

/* a HorizonOS key as the BIOS would give it: scan << 8 | ascii */
static u16 bios_key(int key, int mods) {
    int ctrl = mods & 2, alt = mods & 4, shift = mods & 1;
    switch (key) {
    case HZ_KEY_ENTER: return ctrl ? 0x1C0A : 0x1C0D;
    case HZ_KEY_ESC: return 0x011B;
    case HZ_KEY_BACKSPACE: return ctrl ? 0x0E7F : 0x0E08;
    case HZ_KEY_TAB: return shift ? 0x0F00 : 0x0F09;
    case HZ_KEY_UP: return ctrl ? 0x8D00 : 0x48E0;
    case HZ_KEY_DOWN: return ctrl ? 0x9100 : 0x50E0;
    case HZ_KEY_LEFT: return ctrl ? 0x7300 : 0x4BE0;
    case HZ_KEY_RIGHT: return ctrl ? 0x7400 : 0x4DE0;
    case HZ_KEY_HOME: return ctrl ? 0x7700 : 0x47E0;
    case HZ_KEY_END: return ctrl ? 0x7500 : 0x4FE0;
    case HZ_KEY_PGUP: return ctrl ? 0x8400 : 0x49E0;
    case HZ_KEY_PGDN: return ctrl ? 0x7600 : 0x51E0;
    case HZ_KEY_DELETE: return 0x53E0;
    case 0x109: return 0x52E0;                                      /* Insert */
    }
    if (key >= 0x10A && key <= 0x113) {                             /* F1-F10 */
        int n = key - 0x10A;
        return (u16)((alt ? 0x68 + n : ctrl ? 0x5E + n : shift ? 0x54 + n : 0x3B + n) << 8);
    }
    if (key == 0x114) return (u16)((alt ? 0x8B : ctrl ? 0x89 : shift ? 0x87 : 0x85) << 8);
    if (key == 0x115) return (u16)((alt ? 0x8C : ctrl ? 0x8A : shift ? 0x88 : 0x86) << 8);
    if (key < 0 || key > 126) return 0;
    u8 scan = scan_of[key];
    if (alt) return (u16)(scan << 8);
    if (ctrl && key >= 'a' && key <= 'z') return (u16)(scan << 8 | (key - 'a' + 1));
    if (ctrl && key >= 'A' && key <= 'Z') return (u16)(scan << 8 | (key - 'A' + 1));
    if (key == '\n') return 0x1C0D;
    return (u16)(scan << 8 | key);
}

static void shell_key(int key, int mods) {
    int old = cmd_len;
    if (key == HZ_KEY_ENTER) {
        cmd[cmd_len] = 0;
        set_cursor((line_y * 80 + line_x + cmd_len) % 80, (line_y * 80 + line_x + cmd_len) / 80 > 24 ? 24 : (line_y * 80 + line_x + cmd_len) / 80);
        puts_("\n");
        if (cmd_len && (nhist == 0 || str_icmp(history[(nhist - 1) & 15], cmd))) { str_copy(history[nhist & 15], cmd, 128); nhist++; }
        char line[128]; str_copy(line, cmd, sizeof line);
        run_command(line);
        line_x = cursor_x(); line_y = cursor_y();
        return;
    }
    if (key == HZ_KEY_UP || key == HZ_KEY_DOWN) {
        int lowest = nhist > 16 ? nhist - 16 : 0;
        if (key == HZ_KEY_UP && hist_at > lowest) hist_at--;
        else if (key == HZ_KEY_DOWN && hist_at < nhist) hist_at++;
        else return;
        str_copy(cmd, hist_at < nhist ? history[hist_at & 15] : "", 128);
        cmd_len = cmd_pos = str_len(cmd);
    } else if (key == HZ_KEY_LEFT) { if (cmd_pos) cmd_pos--; }
    else if (key == HZ_KEY_RIGHT) { if (cmd_pos < cmd_len) cmd_pos++; }
    else if (key == HZ_KEY_HOME) cmd_pos = 0;
    else if (key == HZ_KEY_END) cmd_pos = cmd_len;
    else if (key == HZ_KEY_ESC) { cmd_len = cmd_pos = 0; }
    else if (key == HZ_KEY_BACKSPACE) { if (cmd_pos) { for (int i = cmd_pos - 1; i < cmd_len - 1; i++) cmd[i] = cmd[i + 1]; cmd_len--; cmd_pos--; } }
    else if (key == HZ_KEY_DELETE) { if (cmd_pos < cmd_len) { for (int i = cmd_pos; i < cmd_len - 1; i++) cmd[i] = cmd[i + 1]; cmd_len--; } }
    else if ((mods & 2) && (key == 'c' || key == 'C')) { puts_("^C\n\n"); shell_prompt(); line_x = cursor_x(); line_y = cursor_y(); return; }
    else if (key >= 32 && key < 127 && !(mods & 6) && cmd_len < 120) {
        for (int i = cmd_len; i > cmd_pos; i--) cmd[i] = cmd[i - 1];
        cmd[cmd_pos++] = (char)key; cmd_len++;
    } else return;
    cmd[cmd_len] = 0;
    redraw_line(old);
}

static void on_key(hz_window *w, int key, int mods) {
    if (key == 0x112 && (mods & 2)) {                               /* Ctrl+F9: stop the program */
        if (B->running) { tty_puts("\n", 0x07); tty_puts("Stopped (Ctrl+F9)", 0x0E); prog_exit(0); }
        return;
    }
    if ((key == 0x114 || key == 0x115) && (mods & 2)) {             /* Ctrl+F11 / Ctrl+F12: speed */
        if (key == 0x114) B->cycles = B->cycles > 1000 ? B->cycles * 4 / 5 : 800;
        else B->cycles = B->cycles < 1500000 ? B->cycles * 5 / 4 : 2000000;
        hz->redraw();
        return;
    }
    if (!B->running) { shell_key(key, mods); hz->redraw(); return; }
    u16 k = bios_key(key, mods);
    if (!k) return;

    key_push(k);
    last_scan = (u8)(k >> 8);
    B->port60 = last_scan; int9_pending = 1;
    key_release_at = hz->ms() + 120;
}

/* ---------------------------------------------------------------- painting */
static void paint(hz_window *w) {
    if (B->mode == 0x13) {
        hz_u32 pal[256];
        for (int i = 0; i < 256; i++) {
            int r = B->pal[i][0], g = B->pal[i][1], b = B->pal[i][2];
            pal[i] = (hz_u32)((r << 2 | r >> 4) << 16 | (g << 2 | g >> 4) << 8 | (b << 2 | b >> 4));
        }
        const u8 *v = B->mem + 0xA0000;
        for (int y = 0; y < 200; y++) {
            hz_u32 *row = B->pixels + y * 2 * W;
            for (int x = 0; x < 320; x++) { hz_u32 c = pal[v[y * 320 + x]]; row[x * 2] = c; row[x * 2 + 1] = c; }
            for (int x = 0; x < W; x++) row[W + x] = row[x];
        }
        hz->pixels(w, 0, 0, W, H, B->pixels, W);
    } else {
        const u8 *t = B->mem + 0xB8000;
        int blink_on = (hz->ms() / 270) & 1;
        for (int y = 0; y < 25; y++) {
            /* backgrounds, in runs of one colour */
            for (int x = 0; x < 80;) {
                int bg = (t[(y * 80 + x) * 2 + 1] >> 4) & 7, e = x + 1;
                while (e < 80 && ((t[(y * 80 + e) * 2 + 1] >> 4) & 7) == bg) e++;
                hz->fill(w, x * 8, y * 16, (e - x) * 8, 16, vga[bg]);
                x = e;
            }
            /* characters, in runs of one colour */
            for (int x = 0; x < 80;) {
                u8 at = t[(y * 80 + x) * 2 + 1];
                int fg = at & 15, e = x;
                char run[81]; int n = 0;
                while (e < 80 && (t[(y * 80 + e) * 2 + 1] & 0x8F) == (at & 0x8F)) {
                    u8 ch = t[(y * 80 + e) * 2];
                    run[n++] = (char)(ch ? ch : ' ');
                    e++;
                }
                run[n] = 0;
                int hidden = (at & 0x80) && !blink_on;
                int blank = 1; for (int i = 0; i < n; i++) if (run[i] != ' ') { blank = 0; break; }
                if (!blank && !hidden) hz->text(w, x * 8, y * 16, run, vga[fg], 1);
                x = e;
            }
        }
        /* the cursor */
        int start = B->mem[0x461] & 0x1F, end = B->mem[0x460] & 0x1F;
        if (blink_on && !(B->mem[0x461] & 0x20) && start <= end) {
            int cx = cursor_x(), cy = cursor_y();
            u8 at = t[(cy * 80 + cx) * 2 + 1];
            int top = start * 16 / 14, bottom = (end + 1) * 16 / 14;
            if (bottom > 16) bottom = 16;
            if (top < bottom) hz->fill(w, cx * 8, cy * 16 + top, 8, bottom - top, vga[at & 15 ? at & 15 : 7]);
        }
    }
    /* the bar under the screen */
    hz->fill(w, 0, H, W, BAR, 0x202428);
    char s[120];
    if (B->running) hz->format(s, sizeof s, "Running %s   %u cycles   Ctrl+F9 stop   Ctrl+F11/F12 speed", running_name, B->cycles);
    else hz->format(s, sizeof s, "Ready   Type HELP for the commands, or Z: then DIR for the programs to try");
    hz->text(w, 8, H + 3, s, 0xC8CCD0, 1);
}

/* ---------------------------------------------------------------- time */
static int last_blink;
static void tick(hz_window *w) {
    if (want_exit) { want_exit = 0; hz->window_close(w); return; }
    /* keys typed while a program was ending go to the prompt, as in DOS */
    while (!B->running && key_avail() && !want_exit) {
        u16 k = key_pop(); int c = k & 0xFF;
        if (c == 13) shell_key(HZ_KEY_ENTER, 0);
        else if (c == 8) shell_key(HZ_KEY_BACKSPACE, 0);
        else if (c == 27) shell_key(HZ_KEY_ESC, 0);
        else if (c >= 32 && c < 127) shell_key(c, 0);
        B->dirty = 1;
    }
    int blink = (int)((hz->ms() / 270) & 1);
    if (blink != last_blink) { last_blink = blink; if (B->mode == 3) B->dirty = 1; }
    if (B->running) {
        u32 start = hz->ms();
        if (int9_pending && (B->c.flags & IF)) { int9_pending = 0; cpu_interrupt(9); }
        if (key_release_at && (s32)(hz->ms() - key_release_at) >= 0) {
            key_release_at = 0; B->port60 = last_scan | 0x80;
            if (B->c.flags & IF) cpu_interrupt(9);
        }
        B->retrace = 1;
        /* run in pieces, so a slow machine still gets its screen drawn */
        u32 left = B->cycles;
        while (left && B->running) {
            u32 n = left < 4000 ? left : 4000;
            cpu_run(n);
            left -= n;
            if (B->yield) {
                if (!B->running) break;
                /* waiting for a key or for the retrace: try once more, then let the time go */
                if (key_avail() && left) { B->yield = 0; continue; }
                break;
            }
            if (hz->ms() - start > 7) break;     /* leave HorizonOS time to draw */
        }
        timer_check();
        /* the PC speaker, as short tones */
        if (B->speaker) {
            if (B->speaker != speaker_was || (s32)(hz->ms() - speaker_next) >= 0) {
                if (B->speaker >= 20 && B->speaker < 20000) hz->tone((hz_u32)B->speaker, 90, HZ_SQUARE, 0);
                speaker_next = hz->ms() + 80;
            }
        }
        speaker_was = B->speaker;
        B->dirty = 1;                                                   /* the bar shows the speed */
    }
    if (B->dirty) { B->dirty = 0; hz->redraw(); }
}

static void on_close(hz_window *w) {
    window_closing = 1;
    if (B->running) prog_exit(0);                                      /* saves files the program wrote */
    hz->free(B->pixels);
    hz->free(B->mem);
    hz->free(B);
}

static void mouse(hz_window *w, int x, int y, int buttons, int kind) {}

static const struct hz_handlers handlers = { paint, on_key, mouse, tick, on_close };

HZ_MAIN {
    B = hz->alloc(sizeof *B);
    if (!B) return 1;
    B->mem = hz->alloc(MEM_SIZE);
    B->pixels = hz->alloc(W * H * 4);
    if (!B->mem || !B->pixels) { hz->message("A Box of DOS", "There isn't enough memory for the box (it needs about 2 MB)."); hz->free(B->mem); hz->free(B->pixels); hz->free(B); return 1; }
    B->cycles = 100000;
    str_copy(B->mount[2], "/", sizeof B->mount[2]);                  /* C: is all of HorizonOS */
    if (hz->file_exists("/Documents") == 2) str_copy(B->mount[3], "/Documents", sizeof B->mount[3]);
    B->drive = ZDRIVE;
    bios_init();
    tty_puts("A Box of DOS 1.0", 0x0F);
    tty_puts(" - a DOS prompt for ", 0x07); tty_puts(hz->os_name, 0x07); tty_puts(", by the HorizonOS Contributors\n\n", 0x07);
    tty_puts("  C: is all of HorizonOS, D: is your Documents folder, and Z: holds\n", 0x07);
    tty_puts("  some little programs to try. Type ", 0x07); tty_puts("DIR", 0x0E); tty_puts(" to see them, or ", 0x07);
    tty_puts("HELP", 0x0E); tty_puts(" for the commands.\n\n", 0x07);
    shell_prompt();
    line_x = cursor_x(); line_y = cursor_y();
    B->win = hz->window_open("A Box of DOS", W, H + BAR, &handlers, B);
    if (!B->win) { hz->free(B->mem); hz->free(B->pixels); hz->free(B); return 1; }
    return 0;
}
