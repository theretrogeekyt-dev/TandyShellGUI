; mbr.asm - master boot record: starts the active partition.
; Always uses drive 80h, because DOSBox passes 0 in DL when it boots a hard
; drive image.

        cpu     8086
        bits    16
        org     600h

start:  cli
        xor     ax, ax
        mov     ss, ax
        mov     sp, 7C00h
        mov     ds, ax
        mov     es, ax
        sti
        cld
        mov     si, 7C00h               ; move out of the boot sector's way
        mov     di, 600h
        mov     cx, 256
        rep     movsw
        jmp     0:main

main:   mov     si, table
        mov     cx, 4
.find:  test    byte [si], 80h
        jnz     .load
        add     si, 16
        loop    .find
        mov     si, nopart
        jmp     fail

.load:  mov     di, 5                   ; tries
.read:  mov     ax, 0201h
        mov     bx, 7C00h
        mov     cx, [si+2]
        mov     dh, [si+1]
        mov     dl, 80h
        int     13h
        jnc     .check
        xor     ax, ax
        int     13h
        dec     di
        jnz     .read
        mov     si, badread
        jmp     fail
.check: cmp     word [7DFEh], 0AA55h
        mov     bx, si
        mov     si, nosys
        jne     fail
        mov     si, bx
        mov     dl, 80h
        jmp     0:7C00h

fail:   lodsb
        or      al, al
        jz      $
        mov     ah, 0Eh
        mov     bx, 7
        int     10h
        jmp     fail

nopart  db      "No active partition", 0
badread db      "Cannot read the hard drive", 0
nosys   db      "No operating system on the hard drive", 0

        times   1BEh-($-$$) db 0
table   times   64 db 0
        dw      0AA55h
