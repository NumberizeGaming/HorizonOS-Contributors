HorizonOS app SDK - the .hzapp format
=====================================

A .hzapp file is one program that runs on both desktop editions:
HorizonOS (32-bit, i386) and ParadiseOS (64-bit, x86-64). Double-click it
in Files, or type `open /Apps/Name.hzapp` in the Terminal.

File layout (all numbers little-endian, see hzapp.h)
  header      magic "HZAPP1\r\n", header size, API version, flags, file size,
              CRC-32 of the whole file (computed with this field set to 0),
              icon offset, number of images, up to 4 image entries,
              name, author, version and a one-line description
  images      one per CPU: { arch (1 = i386, 2 = x86-64), offset, size,
              bss size, entry point, relocation table offset, count }
  relocations 32-bit offsets of the absolute addresses inside the image;
              the loader adds the load address to each (4-byte fields for
              i386, 8-byte fields for x86-64)

The system checks the magic, size, CRC and API version, picks the image
for its CPU, checks every relocation lies inside the image, copies the
image, clears the bss, applies the relocations and calls the entry point:

    int hz_entry(const struct hz_api *api);

Write `HZ_MAIN` once in your program and `int hz_app_main(void)`; the
`hz` pointer then gives you the API: windows with paint/key/mouse/tick/
close handlers, drawing (fill, rect, line, circle, text, buttons, pixels),
memory, formatting, time, random numbers, files and folders, sound
(`tone`), picture decoding (BMP/PNG/JPEG) and `open_path`. An app's code
stays loaded until its last window closes.

Building (see build.ps1, which builds examples/fireworks.c this way)
  zig cc -target x86-freestanding-none -ffreestanding -fno-pic -O2 -c app.c hzrt.c
  zig ld.lld -m elf_i386 --emit-relocs -static -nostdlib -T app.ld -o app32.elf app.o hzrt.o
  zig cc -target x86_64-freestanding-none -ffreestanding -fno-pic -mcmodel=large \
         -mno-red-zone -O2 -c app.c hzrt.c
  zig ld.lld -m elf_x86_64 --emit-relocs -static -nostdlib -T app.ld -o app64.elf app.o hzrt.o
  mkhzapp -o Name.hzapp -name "Name" -author "You" -version 1.0 \
          -desc "What it does" [-icon 32x32.bmp] -i386 app32.elf -x86_64 app64.elf

hzrt.c supplies memcpy, memmove, memset, memcmp and strlen, which the
compiler may call on its own. There is no C library: use the hz API.
