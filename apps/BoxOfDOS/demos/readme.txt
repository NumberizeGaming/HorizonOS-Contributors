A BOX OF DOS
============

A DOS prompt in a HorizonOS window. Inside the box is an emulated 8086
PC with 640 KB of memory, a colour text screen, VGA graphics (mode 13h)
and a PC speaker. The BIOS and DOS are written in C, so there's nothing
to install: type a program's name and it runs.

Drives
  C:  all of HorizonOS ("/")
  D:  your Documents folder
  Z:  this drive: the demo programs, built into the app

  MOUNT E /Drives/USB drive   gives any HorizonOS folder its own letter.

Programs on Z:
  HELLO    says hello in colour
  GUESS    guess the number from 1 to 100
  PLASMA   the classic demo effect in 256 colours
  CLOCK    a big clock that beeps each minute

Keys
  Ctrl+F9           stop the program that's running
  Ctrl+F11 / F12    run the CPU slower / faster (or type CYCLES 50000)

What works
  .COM programs, and small .EXE programs that fit in 640 KB.
  Text mode 80x25 and graphics mode 13h, the BIOS keyboard and clock,
  and DOS's console, file, folder and memory functions.
  Programs can read and write files anywhere you've mounted.

What doesn't (yet)
  No sound card, mouse or EMS/XMS memory; no 386 instructions.
  Deleting and renaming files, and making folders, wait for a newer
  HorizonOS app API.
  Batch files (.BAT) don't run.

Write your own: assemble with NASM ("nasm -f bin prog.asm -o PROG.COM"),
copy PROG.COM into Documents, and type D: then PROG.
