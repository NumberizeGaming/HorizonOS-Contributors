; CLOCK.COM - a big clock in the middle of the text screen, written straight
; into video memory at B800:0000. It ticks with the time from DOS and
; beeps the PC speaker each minute. Press any key to stop.
        org 100h
        cpu 186

        mov ax, 0003h
        int 10h
        mov ah, 01h                 ; hide the cursor
        mov cx, 2000h
        int 10h
        mov ax, 0B800h
        mov es, ax
        mov si, help
        mov di, (23 * 80 + 24) * 2
        mov ah, 08h                 ; dark grey
.help:  lodsb
        or al, al
        jz loop_
        stosw
        jmp .help

loop_:  mov ah, 2Ch                 ; DOS: the time, CH:CL:DH
        int 21h
        cmp dh, [lastsec]
        je .wait
        mov [lastsec], dh
        cmp dh, 0
        jne .draw
        call beep
.draw:  mov al, ch
        call two                    ; hours into digits[0..1]
        mov [digits], ax
        mov al, cl
        call two
        mov [digits + 3], ax
        mov al, dh
        call two
        mov [small + 6], ax
        mov ax, [digits]
        mov [small], ax
        mov ax, [digits + 3]
        mov [small + 3], ax
        ; the time with seconds, small, under the big one
        mov si, small
        mov di, (16 * 80 + 36) * 2
        mov ah, 07h
.small: lodsb
        or al, al
        jz .big
        stosw
        jmp .small
        ; hours and minutes big: five characters, each 5x5 blocks 2 columns wide
.big:   mov si, digits
        mov word [x], 11
.char:  lodsb
        push si
        cmp al, ':'
        jne .num
        mov al, 10
        jmp .glyph
.num:   sub al, '0'
.glyph: mov ah, 5
        mul ah                      ; 5 rows a glyph
        mov bx, ax
        add bx, font
        mov dx, 0                   ; row
.grow:  mov al, [bx]
        inc bx
        mov di, dx
        add di, 9                   ; screen row 9 + row
        imul di, di, 160
        add di, [x]
        add di, [x]
        mov cx, 5
.gbit:  shl al, 1
        push ax
        mov ax, 0720h               ; a space
        jnc .off
        mov ax, 0BDBh               ; a full block, bright cyan
.off:   stosw
        stosw
        pop ax
        loop .gbit
        inc dx
        cmp dx, 5
        jb .grow
        pop si
        add word [x], 12
        cmp si, digits + 5
        jb .char
.wait:  mov ah, 01h
        int 16h
        jnz .quit
        hlt                          ; sleep until the next tick
        jmp loop_
.quit:  xor ah, ah
        int 16h
        mov ax, 0003h
        int 10h
        ret

; AL = 0..99 -> AX = two ASCII digits, the first in AL
two:    aam                          ; AH = AL / 10, AL = AL % 10
        xchg al, ah
        add ax, '00'
        ret

beep:   push cx                      ; CX holds the time
        mov al, 0B6h                 ; PIT channel 2, square wave
        out 43h, al
        mov ax, 1193                 ; 1 kHz
        out 42h, al
        mov al, ah
        out 42h, al
        in al, 61h
        or al, 3
        out 61h, al
        mov cx, 3                    ; about 3 ticks
.t:     hlt
        loop .t
        in al, 61h
        and al, 0FCh
        out 61h, al
        pop cx
        ret

lastsec db 0FFh
x       dw 0
digits  db "00:00"
small   db "00:00:00", 0
help    db "Press any key to stop", 0
; 0-9 and ':' as 5x5 bit patterns (the top 5 bits of each byte)
font    db 0F8h, 88h, 88h, 88h, 0F8h
        db 20h, 60h, 20h, 20h, 70h
        db 0F8h, 08h, 0F8h, 80h, 0F8h
        db 0F8h, 08h, 78h, 08h, 0F8h
        db 88h, 88h, 0F8h, 08h, 08h
        db 0F8h, 80h, 0F8h, 08h, 0F8h
        db 0F8h, 80h, 0F8h, 88h, 0F8h
        db 0F8h, 08h, 10h, 20h, 20h
        db 0F8h, 88h, 0F8h, 88h, 0F8h
        db 0F8h, 88h, 0F8h, 08h, 0F8h
        db 00h, 20h, 00h, 20h, 00h
