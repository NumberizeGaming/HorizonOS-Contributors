/* mkhzapp - turn linked app ELF files into one .hzapp file.

   mkhzapp -o App.hzapp -name "Name" [-author A] [-version V] [-desc D]
           [-icon icon.bmp] [-i386 app32.elf] [-x86_64 app64.elf]

   The ELF files must be linked at address 0 with hos/sdk/app.ld and with
   relocations kept (-Wl,-q / --emit-relocs). Built for the build machine:
       zig cc -O2 -o mkhzapp.exe mkhzapp.c                                  */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "hzapp.h"

static void die(const char *m, const char *a) { fprintf(stderr, "mkhzapp: %s%s\n", m, a ? a : ""); exit(1); }
static uint8_t *load(const char *path, uint32_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) die("cannot open ", path);
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(n + 1);
    if (!b || fread(b, 1, n, f) != (size_t)n) die("cannot read ", path);
    fclose(f); *len = (uint32_t)n; return b;
}
static uint16_t r16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t r32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t r64(const uint8_t *p) { return r32(p) | (uint64_t)r32(p + 4) << 32; }

struct built { uint8_t *img; uint32_t size, bss, entry; uint32_t *rel; uint32_t nrel; };

static struct built convert(const char *path, int want64) {
    uint32_t len; uint8_t *e = load(path, &len);
    struct built b = { 0 };
    if (len < 52 || memcmp(e, "\177ELF", 4)) die("not an ELF file: ", path);
    int is64 = e[4] == 2;
    if (is64 != want64) die(want64 ? "expected a 64-bit ELF: " : "expected a 32-bit ELF: ", path);
    uint16_t mach = r16(e + 18);
    if ((!is64 && mach != 3) || (is64 && mach != 62)) die("wrong CPU type in ", path);
    uint64_t shoff = is64 ? r64(e + 40) : r32(e + 32);
    uint16_t shentsize = r16(e + (is64 ? 58 : 46)), shnum = r16(e + (is64 ? 60 : 48));
    b.entry = (uint32_t)(is64 ? r64(e + 24) : r32(e + 24));
#define SH(i) (e + shoff + (uint64_t)(i) * shentsize)
#define S_TYPE(s) r32((s) + 4)
#define S_FLAGS(s) (is64 ? r64((s) + 8) : r32((s) + 8))
#define S_ADDR(s) (is64 ? r64((s) + 16) : r32((s) + 12))
#define S_OFF(s) (is64 ? r64((s) + 24) : r32((s) + 16))
#define S_SIZE(s) (is64 ? r64((s) + 32) : r32((s) + 20))
#define S_INFO(s) r32((s) + (is64 ? 44 : 28))
#define S_ENTSZ(s) (is64 ? r64((s) + 56) : r32((s) + 36))
    uint64_t img_end = 0, all_end = 0;
    for (int i = 0; i < shnum; i++) {
        const uint8_t *s = SH(i);
        if (!(S_FLAGS(s) & 2)) continue;                      /* SHF_ALLOC */
        uint64_t end = S_ADDR(s) + S_SIZE(s);
        if (end > all_end) all_end = end;
        if (S_TYPE(s) != 8 && end > img_end) img_end = end;   /* not NOBITS */
    }
    if (!img_end || img_end > (64u << 20)) die("no code found (or too big) in ", path);
    b.size = (uint32_t)img_end; b.bss = (uint32_t)(all_end - img_end);
    b.img = calloc(1, b.size);
    for (int i = 0; i < shnum; i++) {
        const uint8_t *s = SH(i);
        if (!(S_FLAGS(s) & 2) || S_TYPE(s) == 8) continue;
        memcpy(b.img + S_ADDR(s), e + S_OFF(s), S_SIZE(s));
    }
    uint32_t cap = 1024; b.rel = malloc(cap * 4);
    int found_rel = 0;
    for (int i = 0; i < shnum; i++) {
        const uint8_t *s = SH(i);
        uint32_t t = S_TYPE(s);
        if (t != 4 && t != 9) continue;                       /* SHT_RELA / SHT_REL */
        const uint8_t *target = SH(S_INFO(s));
        if (!(S_FLAGS(target) & 2)) continue;                 /* relocations for debug info etc. */
        found_rel = 1;
        uint64_t n = S_SIZE(s) / S_ENTSZ(s);
        for (uint64_t k = 0; k < n; k++) {
            const uint8_t *r = e + S_OFF(s) + k * S_ENTSZ(s);
            uint64_t off = is64 ? r64(r) : r32(r);
            uint32_t type = is64 ? (uint32_t)r64(r + 8) : (r32(r + 4) & 0xFF);
            uint64_t at = r16(e + 16) == 1 ? S_ADDR(target) + off : off;   /* linked files hold addresses, objects hold section offsets */
            int absolute;
            if (!is64) {
                if (type == 1) absolute = 1;                          /* R_386_32 */
                else if (type == 2 || type == 4) absolute = 0;        /* PC32, PLT32 */
                else { fprintf(stderr, "mkhzapp: %s: relocation type %u not supported (build with -fno-pic)\n", path, type); exit(1); }
            } else {
                if (type == 1) absolute = 1;                          /* R_X86_64_64 */
                else if (type == 2 || type == 4 || type == 24) absolute = 0;   /* PC32, PLT32, PC64 */
                else { fprintf(stderr, "mkhzapp: %s: relocation type %u not supported (build with -fno-pic -mcmodel=large)\n", path, type); exit(1); }
            }
            if (!absolute) continue;
            if (S_TYPE(target) == 8) continue;
            if (at + (is64 ? 8 : 4) > b.size) { fprintf(stderr, "mkhzapp: %s: relocation at %llx is outside the image\n", path, (unsigned long long)at); exit(1); }
            if (b.nrel == cap) { cap *= 2; b.rel = realloc(b.rel, cap * 4); }
            b.rel[b.nrel++] = (uint32_t)at;
        }
    }
    if (!found_rel) die("no relocations kept: link with -Wl,-q ", path);
    if (b.entry >= b.size) die("entry point outside the image in ", path);
    free(e);
    return b;
}

static uint32_t crc32(const uint8_t *p, uint32_t n) {
    uint32_t c = 0xFFFFFFFF;
    for (uint32_t i = 0; i < n; i++) { c ^= p[i]; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320 & -(c & 1)); }
    return ~c;
}

/* 32x32 icon from a 24/32-bit uncompressed BMP */
static uint32_t *icon_from_bmp(const char *path) {
    uint32_t len; uint8_t *d = load(path, &len);
    if (len < 54 || d[0] != 'B' || d[1] != 'M') die("icon must be a BMP: ", path);
    int w = (int)r32(d + 18), h = (int)r32(d + 22), bpp = r16(d + 28);
    uint32_t off = r32(d + 10);
    if (w != 32 || (h != 32 && h != -32) || (bpp != 24 && bpp != 32)) die("icon must be 32x32, 24 or 32 bits: ", path);
    uint32_t *px = malloc(32 * 32 * 4);
    int stride = (32 * bpp / 8 + 3) & ~3;
    for (int y = 0; y < 32; y++) {
        int sy = h > 0 ? 31 - y : y;
        const uint8_t *row = d + off + sy * stride;
        for (int x = 0; x < 32; x++) {
            const uint8_t *p = row + x * bpp / 8;
            uint32_t a = bpp == 32 ? p[3] : 255;
            px[y * 32 + x] = a << 24 | p[2] << 16 | p[1] << 8 | p[0];
        }
    }
    free(d);
    return px;
}

int main(int argc, char **argv) {
    const char *out = NULL, *name = NULL, *author = "", *version = "1.0", *desc = "", *icon = NULL, *e32 = NULL, *e64 = NULL;
    for (int i = 1; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "-o")) out = argv[i + 1];
        else if (!strcmp(argv[i], "-name")) name = argv[i + 1];
        else if (!strcmp(argv[i], "-author")) author = argv[i + 1];
        else if (!strcmp(argv[i], "-version")) version = argv[i + 1];
        else if (!strcmp(argv[i], "-desc")) desc = argv[i + 1];
        else if (!strcmp(argv[i], "-icon")) icon = argv[i + 1];
        else if (!strcmp(argv[i], "-i386")) e32 = argv[i + 1];
        else if (!strcmp(argv[i], "-x86_64")) e64 = argv[i + 1];
        else die("unknown option ", argv[i]);
    }
    if (!out || !name || (!e32 && !e64)) {
        fprintf(stderr, "usage: mkhzapp -o App.hzapp -name \"Name\" [-author A] [-version V] [-desc D] [-icon 32x32.bmp] [-i386 a.elf] [-x86_64 b.elf]\n");
        return 1;
    }
    struct hzapp_header h; memset(&h, 0, sizeof h);
    memcpy(h.magic, HZAPP_MAGIC, 8);
    h.header_size = sizeof h; h.api_version = HZAPP_API_VERSION;
    strncpy(h.name, name, sizeof h.name - 1); strncpy(h.author, author, sizeof h.author - 1);
    strncpy(h.version, version, sizeof h.version - 1); strncpy(h.description, desc, sizeof h.description - 1);
    struct built bs[2]; int arch[2]; int nb = 0;
    if (e32) { bs[nb] = convert(e32, 0); arch[nb++] = HZAPP_ARCH_I386; }
    if (e64) { bs[nb] = convert(e64, 1); arch[nb++] = HZAPP_ARCH_X86_64; }
    uint32_t total = sizeof h;
    for (int i = 0; i < nb; i++) total += ((bs[i].size + 15) & ~15u) + bs[i].nrel * 4 + 16;
    uint32_t *ic = icon ? icon_from_bmp(icon) : NULL;
    if (ic) total += 32 * 32 * 4;
    uint8_t *f = calloc(1, total);
    uint32_t pos = sizeof h;
    h.image_count = nb;
    for (int i = 0; i < nb; i++) {
        struct hzapp_image *im = &h.images[i];
        im->arch = arch[i]; im->offset = pos; im->size = bs[i].size; im->bss = bs[i].bss; im->entry = bs[i].entry;
        memcpy(f + pos, bs[i].img, bs[i].size); pos += (bs[i].size + 15) & ~15u;
        im->reloc_offset = pos; im->reloc_count = bs[i].nrel;
        memcpy(f + pos, bs[i].rel, bs[i].nrel * 4); pos += bs[i].nrel * 4;
        pos = (pos + 15) & ~15u;
        printf("  %s: %u bytes code+data, %u bss, %u relocations\n", arch[i] == 1 ? "i386" : "x86_64", bs[i].size, bs[i].bss, bs[i].nrel);
    }
    if (ic) { h.icon_offset = pos; memcpy(f + pos, ic, 32 * 32 * 4); pos += 32 * 32 * 4; }
    h.file_size = pos;
    memcpy(f, &h, sizeof h);
    uint32_t c = crc32(f, pos);
    ((struct hzapp_header *)f)->checksum = c;
    FILE *o = fopen(out, "wb");
    if (!o || fwrite(f, 1, pos, o) != pos) die("cannot write ", out);
    fclose(o);
    printf("  wrote %s (%u bytes)\n", out, pos);
    return 0;
}
