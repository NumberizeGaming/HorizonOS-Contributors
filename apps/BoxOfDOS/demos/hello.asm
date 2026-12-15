; HELLO.COM - the smallest DOS program: say hello in colour, then quit.
        org 100h

        mov dx, title
        mov ah, 09h                 ; DOS: print a string ending in $
        int 21h

        ; a rainbow, one character at a time with the BIOS
        mov si, rainbow
        mov bl, 9                   ; the first colour
.next:  lodsb
        or al, al
        jz .done
        mov ah, 09h                 ; BIOS: write a character with a colour
        mov bh, 0
        mov cx, 1
        int 10h
        mov ah, 03h                 ; where is the cursor?
        int 10h
        inc dl                      ; one to the right
        mov ah, 02h
        int 10h
        inc bl
        cmp bl, 16
        jb .next
        mov bl, 9
        jmp .next
.done:  mov dx, bye
        mov ah, 09h
        int 21h
        mov ax, 4C00h               ; DOS: end, with exit code 0
        int 21h

title   db 13, 10, "Hello from inside the box!", 13, 10, "$"
rainbow db "This text was put on the screen by an 8086 program.", 0
bye     db 13, 10, "Try PLASMA, GUESS or CLOCK next.", 13, 10, "$"
