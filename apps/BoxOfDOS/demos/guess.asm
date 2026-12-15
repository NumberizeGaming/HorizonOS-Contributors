; GUESS.COM - guess the number from 1 to 100.
        org 100h

start:  ; a "random" number from the BIOS clock
        mov ah, 00h
        int 1Ah                     ; CX:DX = ticks since midnight
        mov ax, dx
        xor dx, dx
        mov bx, 100
        div bx
        inc dx
        mov [secret], dx
        mov word [tries], 0
        mov dx, intro
        call print

ask:    mov dx, prompt
        call print
        mov dx, buffer
        mov ah, 0Ah                 ; DOS: read a line
        int 21h
        mov dx, crlf
        call print
        ; turn the digits into a number
        xor ax, ax
        xor cx, cx
        mov cl, [buffer + 1]
        jcxz ask
        mov si, buffer + 2
.digit: mov bl, [si]
        sub bl, '0'
        cmp bl, 9
        ja .bad
        mov bh, 10
        mul bh
        add al, bl
        adc ah, 0
        inc si
        loop .digit
        inc word [tries]
        cmp ax, [secret]
        je .right
        mov dx, toolow
        jb .say
        mov dx, toohigh
.say:   call print
        jmp ask
.bad:   mov dx, notnum
        call print
        jmp ask

.right: mov dx, right1
        call print
        mov ax, [tries]
        call number
        mov dx, right2
        call print
        mov ah, 08h                 ; DOS: wait for a key, without showing it
        int 21h
        or al, 20h
        cmp al, 'y'
        jne .quit
        mov dx, crlf
        call print
        jmp start
.quit:  mov dx, crlf
        call print
        ret                         ; RET from a .COM ends it, through INT 20h

print:  mov ah, 09h
        int 21h
        ret

; print AX as a decimal number
number: mov bx, 10
        xor cx, cx
.div:   xor dx, dx
        div bx
        push dx
        inc cx
        or ax, ax
        jnz .div
.out:   pop dx
        add dl, '0'
        mov ah, 02h
        int 21h
        loop .out
        ret

intro   db "I'm thinking of a number from 1 to 100.", 13, 10, "$"
prompt  db "Your guess: $"
toolow  db "Higher than that.", 13, 10, "$"
toohigh db "Lower than that.", 13, 10, "$"
notnum  db "Digits only, please.", 13, 10, "$"
right1  db "That's it! You got it in $"
right2  db " tries. Play again (Y/N)? $"
crlf    db 13, 10, "$"
secret  dw 0
tries   dw 0
buffer  db 4, 0
        times 6 db 0
