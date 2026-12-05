; ZX FM-1 song player, prototype v0 (song format "ZXS0").
;
; Loaded with its song at 0x8000 (BASIC: CLEAR 32767: LOAD "" CODE: RANDOMIZE USR 32768).
; Runs from the 50 Hz interrupt loop; any key stops it and returns to BASIC.
; Rules for the real machine: IY and HL' are never touched (the ROM's interrupt handler and the return
; to BASIC need them), and nothing is written below 0x8000.
;
; Song (at label song, right after the player; pointers are absolute):
;   +0 speed (frames per row)   +1 rows per pattern   +2 order length   +3 loop position
;   +4 dw order   +6 dw pattern table   +8 dw instrument table (entry 0 unused)
; Pattern: rows x 3 cells (channels A, B, C), each cell 2 bytes:
;   note: 0 = none, 1..96 = C1..B8, 0xFF = off;   then (instrument << 4) | volume, 0 = keep.
; Instrument: flags (bit 0 tone, bit 1 noise), noise period, length, loop (0xFF = hold the last), volumes...

        org 0x8000

        jp start                ; 0x8000: from BASIC
        jp init                 ; 0x8003: for a host: set the song up
        jp play                 ; 0x8006: for a host: one frame
        jp mute                 ; 0x8009: silence
        db "ZXS0"               ; 0x800C: what a host finds here: the format...
        dw song                 ; 0x8010: the song
        dw show_pos             ; 0x8012: the order position, pattern and row being played
        dw show_pat             ; 0x8014
        dw show_row             ; 0x8016
        dw notetab              ; 0x8018: note 1..96 -> tone period (dw each)
        dw start_pos            ; 0x801A: the order position init starts at (a host sets it; 0 on tape)
        dw loop_pat             ; 0x801C: not 0: the pattern repeats (a host sets it; 0 on tape)

CH_ACTIVE equ 0
CH_INS    equ 1                 ; 2 bytes
CH_POS    equ 3
CH_VOL    equ 4
CH_PER    equ 5                 ; 2 bytes
CH_TBIT   equ 7                 ; this channel's tone-enable bit in the mixer
CH_NBIT   equ 8                 ; ... and its noise-enable bit
CH_SIZE   equ 10

start:
        di
        call init
        ei
main_loop:
        halt
        call play
        xor a
        in a,(0xFE)             ; all keyboard half-rows
        cpl
        and 0x1F
        jr z,main_loop
        call mute
        ret                     ; back to BASIC

; ---------------------------------------------------------------- init
init:
        ld a,(start_pos)
        ld (order_idx),a
        xor a
        ld (row_count),a
        ld hl,regs              ; clears regs and the channels
        ld b,14+CH_SIZE*3
init_clr:
        ld (hl),a
        inc hl
        djnz init_clr
        ld hl,(song+8)          ; every channel starts on instrument 1, volume 15
        inc hl
        inc hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        ld hl,chans
        ld bc,0x0108            ; B = tone bit, C = noise bit, channel A
init_ch:
        push hl
        inc hl
        ld (hl),e               ; CH_INS
        inc hl
        ld (hl),d
        inc hl                  ; CH_POS stays 0
        inc hl
        ld (hl),15              ; CH_VOL
        inc hl
        inc hl
        inc hl
        ld (hl),b               ; CH_TBIT
        inc hl
        ld (hl),c               ; CH_NBIT
        pop hl
        push de
        ld de,CH_SIZE
        add hl,de
        pop de
        sla b
        sla c
        ld a,b
        cp 8
        jr nz,init_ch
        ld a,1
        ld (tick),a             ; the first play reads row 0
        call load_pattern
        ld a,0x3F
        ld (regs+7),a
        jp ay_out

; HL = the pattern of order[order_idx]; sets row_ptr.
load_pattern:
        ld hl,(song+4)
        ld a,(order_idx)
        ld e,a
        ld d,0
        add hl,de
        ld a,(hl)
        ld (pat_cur),a
        ld hl,(song+6)
        ld e,a
        ld d,0
        add hl,de
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)
        ld (row_ptr),de
        ret

; ---------------------------------------------------------------- play: one frame
play:
        ld a,(tick)
        dec a
        jr nz,play_notick
        call read_row
        ld a,(song+0)
play_notick:
        ld (tick),a
        xor a
        ld (mixen),a
        ld hl,chans
        ld de,regs+8
        ld b,3
play_ch:
        push bc
        push de
        call chan_frame
        pop de
        ld (de),a               ; the channel's volume register
        inc de
        ld bc,CH_SIZE
        add hl,bc
        pop bc
        djnz play_ch
        ld hl,(chans+0*CH_SIZE+CH_PER)
        ld (regs+0),hl
        ld hl,(chans+1*CH_SIZE+CH_PER)
        ld (regs+2),hl
        ld hl,(chans+2*CH_SIZE+CH_PER)
        ld (regs+4),hl
        ld a,(mixen)
        cpl
        and 0x3F
        ld (regs+7),a
        jp ay_out

; HL = channel (kept). Returns A = the AY volume; adds the channel's bits to mixen.
chan_frame:
        ld a,(hl)
        or a
        ret z                   ; off: volume 0, its mixer bits stay off
        push hl
        inc hl
        ld e,(hl)
        inc hl
        ld d,(hl)               ; DE = instrument
        inc hl                  ; HL -> CH_POS
        push hl
        ld a,(de)
        ld c,a                  ; C = flags
        inc hl
        inc hl
        inc hl
        inc hl                  ; HL -> CH_TBIT
        ld a,(mixen)
        bit 0,c
        jr z,cf_notone
        or (hl)
cf_notone:
        inc hl                  ; HL -> CH_NBIT
        bit 1,c
        jr z,cf_nonoise
        or (hl)
cf_nonoise:
        ld (mixen),a
        bit 1,c
        jr z,cf_env
        inc de
        ld a,(de)               ; the instrument's noise period
        ld (regs+6),a
        dec de
cf_env:
        pop hl                  ; HL -> CH_POS
        ld c,(hl)               ; C = position in the volume table
        push hl
        ex de,hl                ; HL = instrument
        inc hl
        inc hl
        ld b,(hl)               ; B = length
        inc hl
        ld a,(hl)
        ld (tmp),a              ; loop
        inc hl                  ; HL -> volumes
        ld e,c
        ld d,0
        add hl,de
        ld a,(hl)
        ld (tmpv),a             ; this frame's instrument volume
        inc c
        ld a,c
        cp b
        jr c,cf_posok           ; still inside the table
        ld a,(tmp)
        cp 0xFF
        jr nz,cf_posok          ; jump back to the loop point
        ld a,b
        dec a                   ; or hold the last value
cf_posok:
        pop hl                  ; HL -> CH_POS
        ld (hl),a
        inc hl                  ; HL -> CH_VOL
        ld a,(tmpv)
        add a,a
        add a,a
        add a,a
        add a,a
        or (hl)
        ld e,a
        ld d,0
        ld hl,voltab
        add hl,de
        ld a,(hl)
        pop hl
        ret

; ---------------------------------------------------------------- read_row
read_row:
        ld a,(order_idx)        ; for a host's display: what this row is
        ld (show_pos),a
        ld a,(pat_cur)
        ld (show_pat),a
        ld a,(row_count)
        ld (show_row),a
        ld hl,(row_ptr)
        ld de,chans
        ld b,3
rr_loop:
        push bc
        ld a,(hl)               ; note
        inc hl
        ld c,(hl)               ; instrument << 4 | volume
        inc hl
        push hl
        or a
        jr z,rr_nonote
        cp 0xFF
        jr nz,rr_note
        xor a
        ld (de),a               ; note off
        jr rr_nonote
rr_note:
        dec a
        ld l,a
        ld h,0
        add hl,hl
        push de
        ld de,notetab
        add hl,de
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a                  ; HL = tone period
        pop de
        push de
        ld a,1
        ld (de),a               ; CH_ACTIVE
        inc de
        inc de
        inc de
        xor a
        ld (de),a               ; CH_POS = 0
        inc de
        inc de
        ld a,l
        ld (de),a               ; CH_PER
        inc de
        ld a,h
        ld (de),a
        pop de
rr_nonote:
        ld a,c
        rrca
        rrca
        rrca
        rrca
        and 0x0F
        jr z,rr_noins
        ld l,a
        ld h,0
        add hl,hl
        push de
        ld de,(song+8)
        add hl,de
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a                  ; HL = instrument
        pop de
        push de
        inc de
        ld a,l
        ld (de),a               ; CH_INS
        inc de
        ld a,h
        ld (de),a
        inc de
        xor a
        ld (de),a               ; CH_POS = 0
        pop de
rr_noins:
        ld a,c
        and 0x0F
        jr z,rr_novol
        push de
        inc de
        inc de
        inc de
        inc de
        ld (de),a               ; CH_VOL
        pop de
rr_novol:
        ld hl,CH_SIZE
        add hl,de
        ex de,hl                ; DE = next channel
        pop hl                  ; HL = row pointer
        pop bc
        djnz rr_loop
        ld (row_ptr),hl
        ld a,(row_count)
        inc a
        ld hl,song+1
        cp (hl)
        jr c,rr_samepat
        ld a,(loop_pat)         ; looping the pattern: the same position again
        or a
        ld a,(order_idx)
        jr nz,rr_ordok
        inc a
        ld hl,song+2
        cp (hl)
        jr c,rr_ordok
        ld a,(song+3)
rr_ordok:
        ld (order_idx),a
        call load_pattern
        xor a
rr_samepat:
        ld (row_count),a
        ret

; ---------------------------------------------------------------- the AY
mute:
        xor a
        ld (regs+8),a
        ld (regs+9),a
        ld (regs+10),a
        ld a,0x3F
        ld (regs+7),a
ay_out:                         ; registers 0..10 from regs
        ld hl,regs
        ld d,0
        ld e,11
ao_loop:
        ld bc,0xFFFD
        out (c),d
        ld b,0xBF
        ld a,(hl)
        out (c),a
        inc hl
        inc d
        dec e
        jr nz,ao_loop
        ret

; ---------------------------------------------------------------- state
tick:      db 0
row_count: db 0
order_idx: db 0
row_ptr:   dw 0
mixen:     db 0
tmp:       db 0
tmpv:      db 0
pat_cur:   db 0
show_pos:  db 0
show_pat:  db 0
show_row:  db 0
start_pos: db 0
loop_pat:  db 0
regs:      ds 14
chans:     ds CH_SIZE*3

        include "tables.inc"

song:                           ; the song is appended here
