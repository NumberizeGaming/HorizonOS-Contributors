# 🤝 HorizonOS Contributors

The official showcase and directory for community-built projects, forks, and add-ons for **HorizonOS**.

---

## 🧩 Apps

Five apps to start the collection. Each one is a single `.hzapp` file that runs on both **HorizonOS 1.4** (32-bit) and **ParadiseOS** (64-bit).

> **What's ParadiseOS?** It's the HorizonOS desktop running on a 64-bit Linux kernel instead of HorizonOS's own. It isn't released yet, but every app here already carries a 64-bit version, so they'll work on it from day one.

| App | What it does |
| --- | --- |
| **[A Box of DOS](bin/A%20Box%20of%20DOS.hzapp)** | A DOS prompt in a window, with an 8086 emulator inside that runs real `.COM` programs. (A box of DOS. Get it?) |
| **[Checkmate](bin/Checkmate.hzapp)** | Chess against the computer (Easy, Okay or Hard) or against a friend. |
| **[Piano](bin/Piano.hzapp)** | Two octaves to play with the mouse or the keyboard. Record a tune and play it back. |
| **[Stopwatch & Timer](bin/Stopwatch%20%26%20Timer.hzapp)** | A stopwatch with laps, and a countdown timer that rings. |
| **[Sticky Notes](bin/Sticky%20Notes.hzapp)** | Coloured notes on a board, saved in your Documents folder. |

### How to install one

1. Download the `.hzapp` file from the [`bin`](bin) folder (open it, then click **Download raw file**).
2. Copy it onto a USB stick, or into the HorizonOS disk.
3. In HorizonOS, open **Files**, find the app and double-click it. To keep it, put it in the **Apps** folder.

### A Box of DOS

![A Box of DOS running the PLASMA demo](screenshots/box-of-dos-plasma.png)

A `C:\>` prompt in a HorizonOS window. Inside is an emulated PC: an 8086 processor (with the 80186's extra instructions), 640 KB of memory, a colour text screen, VGA graphics (mode 13h) and a PC speaker. The BIOS and DOS are written in C right into the app, so there's nothing else to install.

- **Drives:** `C:` is all of HorizonOS, `D:` is your Documents folder, and `Z:` holds the built-in demos. `MOUNT E /Drives/...` gives any folder its own letter.
- **Commands:** `DIR`, `CD`, `TYPE`, `COPY`, `CLS`, `ECHO`, `VER`, `MEM`, `DATE`, `TIME`, `MOUNT`, `CYCLES`, `HELP` and `EXIT`. ↑/↓ bring back earlier commands.
- **Programs:** type a name to run it. `.COM` files work, and so do small `.EXE` files. Programs can read and write files on any drive you've mounted.
- **Demos on Z:** `HELLO`, `GUESS` (guess the number), `PLASMA` (the classic demo effect in 256 colours) and `CLOCK` (big digits that beep each minute).
- **Keys:** `Ctrl+F9` stops a program; `Ctrl+F11` / `Ctrl+F12` make the CPU slower / faster.
- **Not yet:** no sound card, mouse driver, EMS/XMS memory or 386 instructions, and no batch files. Deleting, renaming and making folders wait for a newer HorizonOS app API.

![The CLOCK demo](screenshots/box-of-dos-clock.png)

### Checkmate

![Checkmate](screenshots/checkmate.png)

The full rules: castling, en passant, promotion (you choose the piece), check, checkmate, stalemate, threefold repetition, the fifty-move rule and insufficient material. Play White or Black against the computer, or two players on one screen. There's **Undo** and **Flip**, and the moves are listed in standard notation.

### Piano

![Piano](screenshots/piano.png)

25 keys from C4 to C6. Play with the mouse, or with the bottom row of letters (`Z S X D C ...`) and the top row (`Q 2 W 3 E ...`). There are three sounds (Square, Saw and Soft), three note lengths, and the octave goes up or down two steps. **Record** a tune, **Play** it back, and **Save** it to `Documents/Piano tune.txt`.

### Stopwatch & Timer

![Stopwatch & Timer](screenshots/stopwatch.png)

A stopwatch with up to 50 laps, and a timer with quick 1, 3, 5 and 10-minute presets. `Space` starts and stops, `L` marks a lap, `R` resets and `Tab` switches between the two.

### Sticky Notes

![Sticky Notes](screenshots/sticky-notes.png)

Up to 16 notes in 6 colours. Drag a note by its top strip, click the dot to change its colour, and click the × twice to throw it away. `Ctrl+N` or a double-click on the board makes a new note. Everything is saved to `Documents/Sticky Notes.txt` as you type.

---

## 🛠️ Building the apps yourself

You need [Zig](https://ziglang.org/) (it's used as the C compiler) and [NASM](https://www.nasm.us/) (for A Box of DOS's demo programs). Then, in PowerShell:

```powershell
./build.ps1 -Zig C:\path\to\zig.exe -Nasm C:\path\to\nasm.exe
```

This builds `mkhzapp`, compiles every app for both i386 and x86_64, and writes the `.hzapp` files to `bin/`. Add `-Only Checkmate` to build just one app.

**Making your own app:** create a folder in `apps/` with your `.c` files, add a line for it to the `$apps` list in `build.ps1`, and build. Everything an app can use (windows, drawing, files, sound and more) is described in [`sdk/hzapp.h`](sdk/hzapp.h), and [`sdk/README.txt`](sdk/README.txt) explains the `.hzapp` format.

---

## 🌟 Featured Repositories

*No community repositories have been added yet! Yours could be the first.*

---

## 🚀 How to Get Featured

Want to build something cool for HorizonOS and see it listed here?

1. **Build your project:** Create your own repository, fork, or tool for HorizonOS or HorizonOS Mini.
2. **Share it:** Reach out or open an issue/PR to show off what you made.
3. **Get listed:** If I find it fascinating enough, I'll add it right here to the official contributors list. *(Prefer to keep your repo unlisted? Just let me know!)*

---

## 💡 Reminder

Both **vibe-coded** and **human-made** projects are welcome and can get featured—just try not to copy each other!
