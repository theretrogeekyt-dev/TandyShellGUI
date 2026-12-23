; video.asm - drawing code for the Tandy 640x200 4-color mode (BIOS mode 0Ah).
;
; Screen layout: 32 KB at B800:0000 in four 8 KB banks. Line y is in bank y&3,
; 160 bytes per line. Each group of 8 pixels is one word: the low byte holds
; bit 0 of the eight colors and the high byte holds bit 1.
;
; Every routine is __cdecl, small model, and keeps all registers but AX.

        cpu     8086
        bits    16

VIDSEG  equ     0B800h
BANK    equ     2000h
WRAP    equ     4*BANK-160

; Move DI down one screen line.
%macro  NEXTLINE 0
        add     di, BANK
        cmp     di, 4*BANK
        jb      %%ok
        sub     di, WRAP
%%ok:
%endmacro

%macro  ENTER_ 0
        push    bp
        mov     bp, sp
        push    bx
        push    cx
        push    dx
        push    si
        push    di
        push    es
        push    ds
        cld
        mov     ax, VIDSEG
        mov     es, ax
%endmacro

%macro  LEAVE_ 0
        pop     ds
        pop     es
        pop     di
        pop     si
        pop     dx
        pop     cx
        pop     bx
        pop     bp
        ret
%endmacro

        segment _TEXT public align=2 class=CODE use16

        global  _v_fill, _v_xor, _v_glyph, _v_blit
        global  _v_ptr_draw, _v_ptr_restore, _v_retrace

; void v_fill(unsigned ofs, unsigned lmask, unsigned mid, unsigned rmask,
;             unsigned rows, unsigned pat)
; Fills rows of: one masked word, mid whole words, one masked word.
; A zero mask skips that word's pixels. If rmask is 0 the last word is untouched.
_v_fill:
        ENTER_
        mov     di, [bp+4]
        mov     dx, [bp+12]
.row:
        push    di
        mov     bx, [bp+6]
        or      bx, bx
        jz      .mid
        mov     ax, [bp+14]
        and     ax, bx
        not     bx
        and     bx, [es:di]
        or      ax, bx
        stosw
.mid:
        mov     cx, [bp+8]
        mov     ax, [bp+14]
        rep     stosw
        mov     bx, [bp+10]
        or      bx, bx
        jz      .done
        and     ax, bx
        not     bx
        and     bx, [es:di]
        or      ax, bx
        stosw
.done:
        pop     di
        NEXTLINE
        dec     dx
        jnz     .row
        LEAVE_

; void v_xor(unsigned ofs, unsigned lmask, unsigned mid, unsigned rmask,
;            unsigned rows)
_v_xor:
        ENTER_
        mov     di, [bp+4]
        mov     dx, [bp+12]
.row:
        push    di
        mov     ax, [bp+6]
        or      ax, ax
        jz      .mid
        xor     [es:di], ax
        inc     di
        inc     di
.mid:
        mov     cx, [bp+8]
        jcxz    .right
.word:
        xor     word [es:di], 0FFFFh
        inc     di
        inc     di
        loop    .word
.right:
        mov     ax, [bp+10]
        or      ax, ax
        jz      .done
        xor     [es:di], ax
.done:
        pop     di
        NEXTLINE
        dec     dx
        jnz     .row
        LEAVE_

; void v_glyph(unsigned ofs, unsigned fontofs, unsigned fontseg, unsigned rows,
;              unsigned bg, unsigned fgxorbg)
_v_glyph:
        ENTER_
        mov     di, [bp+4]
        mov     cx, [bp+10]
        mov     bx, [bp+12]
        mov     dx, [bp+14]
        lds     si, [bp+6]
.row:
        lodsb
        mov     ah, al
        and     ax, dx
        xor     ax, bx
        mov     [es:di], ax
        NEXTLINE
        loop    .row
        LEAVE_

; void v_blit(unsigned ofs, unsigned *src, unsigned words, unsigned rows,
;             unsigned srcskip)     srcskip = bytes to skip after each row
_v_blit:
        ENTER_
        mov     di, [bp+4]
        mov     si, [bp+6]
        mov     dx, [bp+10]
.row:
        push    di
        mov     cx, [bp+8]
        rep     movsw
        pop     di
        add     si, [bp+12]
        NEXTLINE
        dec     dx
        jnz     .row
        LEAVE_

; void v_ptr_draw(unsigned ofs, unsigned cols, unsigned rows,
;                 unsigned char *shape, unsigned *save)
; shape: per row, 3 pairs of bytes (keep mask, white bits). Saves what it covers.
_v_ptr_draw:
        ENTER_
        mov     di, [bp+4]
        mov     si, [bp+10]
        mov     bx, [bp+12]
        mov     dx, [bp+8]
.row:
        push    di
        push    si
        mov     cx, [bp+6]
.col:
        mov     ax, [es:di]
        mov     [bx], ax
        inc     bx
        inc     bx
        and     al, [si]
        and     ah, [si]
        or      al, [si+1]
        or      ah, [si+1]
        stosw
        inc     si
        inc     si
        loop    .col
        pop     si
        add     si, 6
        pop     di
        NEXTLINE
        dec     dx
        jnz     .row
        LEAVE_

; void v_ptr_restore(unsigned ofs, unsigned cols, unsigned rows, unsigned *save)
_v_ptr_restore:
        ENTER_
        mov     di, [bp+4]
        mov     si, [bp+10]
        mov     dx, [bp+8]
.row:
        push    di
        mov     cx, [bp+6]
        rep     movsw
        pop     di
        NEXTLINE
        dec     dx
        jnz     .row
        LEAVE_

; void v_retrace(void)
; Waits for the start of vertical retrace. The count stops a hang if the
; status bit never changes.
_v_retrace:
        push    cx
        push    dx
        mov     dx, 3DAh
        mov     cx, 8000
.in:    in      al, dx
        test    al, 8
        loopnz  .in
        mov     cx, 8000
.out:   in      al, dx
        test    al, 8
        loopz   .out
        pop     dx
        pop     cx
        ret
