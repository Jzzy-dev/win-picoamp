; a test ROM for the game link's mouse: a mouse in port 1 read each frame (pin 8 strobed, as the BIOS does);
; the backdrop shows what it did: moved right (the MSX's X negative): red (8); moved down (Y negative):
; green (12); its left button: blue (4); nothing for 20 frames: magenta (13)
        output mousetest.rom    ; (sjasmplus mousetest.asm)
        org #4000
        db "AB"
        dw start
        ds 12,0
start:  di
        ld sp,#F380
        ei
loop:   halt
        di
        ld a,15
        out (#A0),a
        in a,(#A2)
        and #8F
        or #03
        ld d,a                  ; port 1, pin 8 low
        or #10
        ld c,a                  ; pin 8 high
        ld b,30
        ld a,c
        call nib
        rlca
        rlca
        rlca
        rlca
        ld h,a
        ld b,10
        ld a,d
        call nib
        or h
        ld h,a                  ; X
        ld b,10
        ld a,c
        call nib
        rlca
        rlca
        rlca
        rlca
        ld l,a
        ld b,10
        ld a,d
        call nib
        or l
        ld l,a                  ; Y
        ld a,14
        out (#A0),a
        in a,(#A2)
        ld e,a                  ; (its buttons: bit 4 left, 0 pressed)
        ei
        bit 4,e
        ld e,4
        jr z,.set
        bit 7,h
        ld e,8
        jr nz,.set
        bit 7,l
        ld e,12
        jr nz,.set
        ld a,(hold)             ; (nothing: the last colour a while, then magenta)
        or a
        jr z,.none
        dec a
        ld (hold),a
        jr loop
.none:  ld e,13
        jr .out
.set:   ld a,20
        ld (hold),a
.out:   ld a,e
        di
        out (#99),a
        ld a,#87
        out (#99),a
        ei
        jr loop
nib:    push af
        ld a,15
        out (#A0),a
        pop af
        out (#A1),a
.w:     djnz .w
        ld a,14
        out (#A0),a
        in a,(#A2)
        and #0F
        ret
        ds #8000-$,#FF
hold    equ #E000
