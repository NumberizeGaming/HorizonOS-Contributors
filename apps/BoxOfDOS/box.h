/* A Box of DOS - what the parts share.

   The box is a PC with 1 MB of memory: an 8086 (with the 80186's extra
   instructions), a text screen at B800:0000, VGA mode 13h at A000:0000 and
   a BIOS and DOS written in C ("high-level emulation"): every interrupt
   vector points at a tiny stub F1 nn CF in the ROM area, and the CPU calls
   hle(nn) when it meets the made-up opcode F1. */
#ifndef BOX_H
#define BOX_H
#define HZAPP_APP
#include "../../sdk/hzapp.h"

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;
typedef signed char    s8;
typedef short          s16;
typedef int            s32;

/* ---- the CPU (cpu.c) ---- */
enum { AX, CX, DX, BX, SP, BP, SI, DI };            /* r[] in the CPU's own order */
enum { ES, CS, SS, DS };
enum { CF = 1, PF = 4, AF = 16, ZF = 64, SF = 128, TF = 256, IF = 512, DF = 1024, OF = 2048 };
struct cpu { u16 r[8], sr[4], ip, flags; };
void cpu_run(u32 count);                            /* until count instructions, or B->yield */
void cpu_interrupt(int n);                          /* as if INT n ran here */
void push16(u16 v);
u16  pop16(void);
static inline u32 lin(u16 seg, u16 off) { return ((u32)seg << 4) + off; }

/* ---- the box's state ---- */
#define MEM_SIZE 0x100000
#define STUB_SEG 0xF000                             /* interrupt stubs: F000:n*4, and INT 8's at F000:0400 */
#define ENV_SEG  0x0700
#define PSP_SEG  0x0800
#define TOP_SEG  0xA000                             /* the end of conventional memory: 640 KB */
#define NFILES 20
#define NDRIVES 26
#define ZDRIVE 25                                    /* Z: is built in */

struct file { int used, dirty, readonly; char host[260]; u8 *data; u32 size, cap, pos; };
struct box {
    hz_window *win;
    u8 *mem;
    struct cpu c;
    /* running */
    int running;                                    /* a program is running (else the prompt has the keyboard) */
    int yield;                                      /* stop this slice: waiting for a key, HLT, retrace */
    u32 cycles;                                     /* instructions per tick */
    u32 next_timer;                                 /* when INT 8 is due (ms) */
    u32 ticks_base;                                 /* the BIOS tick count at ms() == 0 */
    int exit_code;
    char status[80];                                /* why the last program stopped, if not normally */
    /* keyboard: scan << 8 | ascii */
    u16 keys[32]; int khead, ktail;
    u8 port60; int mods;
    /* video */
    int mode;                                       /* 3: text 80x25, 0x13: 320x200x256 */
    u8 pal[256][3];                                 /* 6-bit VGA DAC values */
    int dac_write, dac_read, dac_comp;
    int dirty;                                      /* the screen needs painting */
    int retrace, polls;
    hz_u32 *pixels;                                 /* mode 13h, doubled to 640x400 */
    /* the PC speaker */
    u16 pit2; int pit2_hi, speaker; u8 port61;
    /* DOS */
    u16 dta_seg, dta_off, mem_end;
    char line[256]; int line_len; int line_started; /* INT 21h 0Ah / handle 0 input in progress */
    struct file files[NFILES];
    char mount[NDRIVES][200];                       /* the HorizonOS folder behind each letter; "" = none */
    char cwd[NDRIVES][200];                         /* the current folder on each drive, "GAMES\DOOM" style */
    int drive;                                      /* 0 = A: */
    char find_pattern[64], find_dir[260]; int find_index, find_drive;
};
extern struct box *B;

/* ---- the BIOS, DOS and the screen (dos.c) ---- */
void bios_init(void);
void hle(int n);                                    /* interrupt n, in C */
u8   port_in(u16 port);
void port_out(u16 port, u8 v);
void timer_check(void);
void key_push(u16 k);
int  key_avail(void);
u16  key_peek(void);
u16  key_pop(void);
void tty_putc(u8 ch, u8 attr);                      /* like INT 10h AH=0Eh, at the cursor */
void tty_puts(const char *s, u8 attr);
void set_mode(int mode);
void screen_clear(void);
int  cursor_x(void);
int  cursor_y(void);
void set_cursor(int x, int y);
/* files and drives */
int  dos_resolve(const char *dos, char *host, int size, int must_exist);   /* 1 ok */
int  host_read(const char *host, u8 **data, u32 *size);                     /* 1 ok; free with hz->free */
int  host_exists(const char *host);                                         /* 0, 1 file, 2 folder */
int  host_list(const char *host, int index, char *name, int size);
int  host_write(const char *host, const u8 *data, u32 size);
int  wild_match(const char *pattern, const char *name);
void drive_path(int d, char *out, int size);                                /* "C:\GAMES" */
/* programs */
int  prog_start(const char *host, const char *name, const char *args, char *err, int errsize);
void prog_exit(int code);

/* ---- the prompt (main.c) ---- */
void shell_prompt(void);
void shell_program_ended(void);

/* small helpers (dos.c) */
int  str_len(const char *s);
void str_copy(char *d, const char *s, int size);
void str_cat(char *d, const char *s, int size);
int  str_icmp(const char *a, const char *b);
int  to_upper(int c);
#endif
