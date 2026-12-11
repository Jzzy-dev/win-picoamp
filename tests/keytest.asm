; a test ROM for the game link: the backdrop colour shows what is pressed
; A key (row 2 bit 6): red (8); joystick 1 up: green (12); joystick 1 button A: blue (4); nothing: magenta (13)
        output keytest.rom      ; (sjasmplus keytest.asm)
        org #4000
        db "AB"
        dw start
        ds 12,0
start:  di
        ld sp,#F380
        ei
loop:   halt
        ld a,2
        call #0141              ; SNSMAT row 2
        bit 6,a
        ld e,8
        jr z,.set
        ld a,1
        call #00D5              ; GTSTCK joystick 1
        cp 1
        ld e,12
        jr z,.set
        ld a,1
        call #00D8              ; GTTRIG joystick 1 button A
        or a
        ld e,4
        jr nz,.set
        ld e,13
.set:   ld a,e
        di
        out (#99),a
        ld a,#87
        out (#99),a
        ei
        jr loop
        ds #8000-$,#FF
