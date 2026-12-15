/* Linker script for HorizonOS apps: everything in one block at address 0.
   The loader moves it anywhere and fixes the addresses (link with -Wl,-q). */
ENTRY(hz_entry)
SECTIONS {
    . = 0;
    .text : { *(.text.hz_entry) *(.text .text.*) }
    .rodata : ALIGN(16) { *(.rodata .rodata.*) }
    .data : ALIGN(16) { *(.data .data.*) }
    .bss : ALIGN(16) { *(.bss .bss.*) *(COMMON) }
    /DISCARD/ : { *(.eh_frame*) *(.comment) *(.note*) *(.got*) *(.plt*) *(.dynamic) *(.interp) }
}