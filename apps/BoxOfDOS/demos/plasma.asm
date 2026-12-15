; PLASMA.COM - the classic demo effect in VGA mode 13h (320x200, 256 colours).
; Every pixel is sin(x) + sin(y) + sin(x+y+t) looked up in a table, and the
; palette is a smooth loop of colours. Press any key to stop.
        org 100h
        cpu 186

        mov ax, 0013h               ; BIOS: graphics mode 13h
        int 10h

        ; the palette: 256 colours going round red, green and blue
        mov dx, 3C8h
        xor al, al
        out dx, al
        inc dx
        xor cx, cx
.pal:   mov bx, cx                  ; red = sin(i), green = sin(i + 85), blue = sin(i + 170)
        call palval
        out dx, al
        mov bx, cx
        add bl, 85
        call palval
        out dx, al
        mov bx, cx
        add bl, 170
        call palval
        out dx, al
        inc cx
        cmp cx, 256
        jb .pal

        mov ax, 0A000h
        mov es, ax
frame:  xor di, di
        xor dx, dx                  ; y
.row:   xor cx, cx                  ; x
        mov bl, dl
        add bl, [t]
        xor bh, bh
        mov al, [sine + bx]         ; sin(y + t)
        mov [rowpart], al
.col:   mov bl, cl
        add bl, cl                  ; sin(2x)
        mov al, [sine + bx]
        add al, [rowpart]
        mov bl, cl
        add bl, dl
        sub bl, [t]
        sub bl, [t]
        add al, [sine + bx]         ; sin(x + y - 2t)
        add al, [t]
        stosb
        inc cx
        cmp cx, 320
        jb .col
        inc dx
        cmp dx, 200
        jb .row
        inc byte [t]

        ; wait for the screen to be drawn, so it doesn't tear
        mov dx, 3DAh
.vr:    in al, dx
        test al, 8
        jz .vr

        mov ah, 01h                 ; BIOS: is a key waiting?
        int 16h
        jz frame
        xor ah, ah
        int 16h                     ; take it
        mov ax, 0003h               ; back to text
        int 10h
        mov dx, bye
        mov ah, 09h
        int 21h
        mov ax, 4C00h
        int 21h

; AL = 0..63 for the palette, from the sine table at BL
palval: xor bh, bh
        mov al, [sine + bx]
        shr al, 2
        ret

t       db 0
rowpart db 0
bye     db "Plasma: every pixel worked out by an emulated 8086.", 13, 10, "$"
; one full wave in 256 steps, 1..255 (two parabolas: close enough to a sine)
sine:
%assign i 0
%rep 256
        db 128 + ((i < 128) * (i * (128 - i)) - (i >= 128) * ((i - 128) * (256 - i))) * 127 // 4096
%assign i i + 1
%endrep
