; ZX FM-1 beeper player ("ZXB0"): the same songs as player.asm (the ZXS0 song data), for any 48K Spectrum.
;
; Three channels of pulse waves on the speaker, mixed by time: one pass of the sound loop is 182 T-states
; and gives each channel a slot (60, 64 and 58 T) in which the speaker follows that channel's wave. A
; channel adds its 16-bit step to its counter each pass and is high while the counter's top byte is below
; its pulse width, so the width (patched into the loop's compares) is its loudness: an instrument's volume
; table, frame by frame, gives width = volume x 8 (15: almost a square, 0: silence). A note on an
; instrument with noise starts with a drum: a burst of noise that holds the other channels for its length
; (length x 64 noise steps; the noise period slows the steps), as the classic beeper engines do. An
; instrument without tone is silent after its drum.
;
; Interrupts are off while it plays: the timing is the code's. HL' and IY are kept (for BASIC), any key
; stops it. A frame is 2 x PASSES passes plus the frame's own work, about a 48K's 69888 T-states.

        org 0x8000

        jp start                ; 0x8000: from BASIC (RANDOMIZE USR 32768)
        jp start                ; 0x8003
        jp start                ; 0x8006
        jp start                ; 0x8009
        db "ZXB0"               ; 0x800C: what a host finds here: the beeper player...
        dw song                 ; 0x8010: the song (ZXS0 data, as player.asm's)
        dw show_pos             ; 0x8012: the order position, pattern and row being played
        dw show_pat             ; 0x8014
        dw show_row             ; 0x8016
        dw notetab              ; 0x8018: note 1..96 -> loop step (dw each)
        dw start_pos            ; 0x801A: the order position it starts at (a host sets it; 0 on tape)
        dw loop_pat             ; 0x801C: not 0: the pattern repeats (a host sets it; 0 on tape)
        dw duty_now             ; 0x801E: the three channels' pulse widths now

CH_ACTIVE equ 0
CH_INS    equ 1                 ; 2 bytes
CH_POS    equ 3
CH_VOL    equ 4
CH_STEP   equ 5                 ; 2 bytes: added to the counter each pass
CH_CNT    equ 7                 ; 2 bytes: the wave's counter
CH_NEW    equ 9                 ; a note started: its drum, if any, is due
CH_SIZE   equ 12
PASSES    equ 184               ; sound-loop passes a half frame: 2 x 184 x 182 T + the frame's work (~3k T) ~ 69888 T

start:
        di
        exx
        push hl                 ; HL' is BASIC's
        exx
        push ix
        call init
frame_loop:
        call frame              ; rows and volume tables: steps and widths for this frame
        call drums              ; a burst, if a note asked for one
        call sound              ; a frame of the three waves
        xor a
        in a,(0xFE)             ; all keyboard half-rows
        cpl
        and 0x1F
        jr z,frame_loop
        xor a
        out (0xFE),a
        pop ix
        exx
        pop hl
        exx
        ei
        ret                     ; back to BASIC

; ---------------------------------------------------------------- init
init:
        ld a,(start_pos)
        ld (order_idx),a
        xor a
        ld (row_count),a
        ld (drum_len),a
        ld hl,chans
        ld b,CH_SIZE*3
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
        ld b,3
init_ch:
        push hl
        inc hl
        ld (hl),e               ; CH_INS
        inc hl
        ld (hl),d
        inc hl
        inc hl
        ld (hl),15              ; CH_VOL
        pop hl
        push de
        ld de,CH_SIZE
        add hl,de
        pop de
        djnz init_ch
        ld a,1
        ld (tick),a
        jp load_pattern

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

; ---------------------------------------------------------------- frame: rows and volume tables
frame:
        ld a,(tick)
        dec a
        jr nz,frame_notick
        call read_row
        ld a,(song+0)
frame_notick:
        ld (tick),a
        ld hl,chans
        ld de,duty_now
        ld b,3
fr_ch:
        push bc
        push de
        call chan_frame         ; A = the pulse width
        pop de
        ld (de),a
        inc de
        ld bc,CH_SIZE
        add hl,bc
        pop bc
        djnz fr_ch
        ld a,(duty_now)         ; into the sound loop's compares
        ld (d1+1),a
        ld a,(duty_now+1)
        ld (d2+1),a
        ld a,(duty_now+2)
        ld (d3+1),a
        ret

; HL = channel (kept). Returns A = the pulse width; asks for a drum when a note starts on a noisy instrument.
chan_frame:
        ld a,(hl)
        or a
        ret z                   ; off: silent
        push hl
        ld bc,CH_NEW
        add hl,bc
        ld a,(hl)
        ld (hl),0
        ld (tmpn),a             ; a note started this frame
        pop hl
        push hl
        inc hl
        ld e,(hl)
        inc hl
        ld d,(hl)               ; DE = instrument
        inc hl                  ; HL -> CH_POS
        ld a,(de)
        ld (tmpf),a             ; its flags: bit 0 tone, bit 1 noise
        and 2
        jr z,cf_nodrum
        ld a,(tmpn)
        or a
        jr z,cf_nodrum
        push de
        inc de
        ld a,(de)               ; the noise period: the drum's pitch
        ld (drum_pitch),a
        inc de
        ld a,(de)               ; the instrument's length: the drum's
        ld (drum_len),a
        pop de
cf_nodrum:
        ld c,(hl)               ; C = position in the volume table
        push hl
        ex de,hl                ; HL = instrument
        inc hl
        inc hl
        ld b,(hl)               ; B = length
        inc hl
        ld a,(hl)
        ld (tmp),a              ; loop
        inc hl
        ld e,c
        ld d,0
        add hl,de
        ld a,(hl)
        ld (tmpv),a             ; this frame's instrument volume
        inc c
        ld a,c
        cp b
        jr c,cf_posok
        ld a,(tmp)
        cp 0xFF
        jr nz,cf_posok
        ld a,b
        dec a
cf_posok:
        pop hl                  ; HL -> CH_POS
        ld (hl),a
        inc hl                  ; HL -> CH_VOL
        ld a,(tmpf)
        and 1
        jr z,cf_silent          ; no tone: only its drum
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
        ld a,(hl)               ; 0..15
        add a,a
        add a,a
        add a,a                 ; x 8: the width, 0..120 of 256
        pop hl
        ret
cf_silent:
        xor a
        pop hl
        ret

; ---------------------------------------------------------------- read_row (as player.asm's, a step stored)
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
        ld l,a                  ; HL = step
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
        ld (de),a               ; CH_STEP
        inc de
        ld a,h
        ld (de),a
        inc de
        inc de
        inc de
        ld a,1
        ld (de),a               ; CH_NEW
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

; ---------------------------------------------------------------- drums: a burst of noise
; length x 32 steps of 92 T whichever way the code goes (two steps are a pass of the sound loop: the frame's
; passes are cut by length x 16, so a drum keeps the tempo). A new noise value every (period + 1) steps:
; the period is the drum's pitch.
drums:
        ld a,(drum_len)
        or a
        ret z
        cp 16
        jr c,dr_short
        ld a,15                 ; at most 15 x 32 steps (22 ms)
dr_short:
        ld b,a
        add a,a
        add a,a
        add a,a
        add a,a
        ld (drum_skip),a        ; length x 16 passes (length <= 15 here)
        xor a
        ld (drum_len),a
        ld a,(drum_pitch)
        inc a
        ld e,a                  ; E: steps a noise value holds
        ld c,1
        ld hl,(noise)
dr_len:
        ld d,32
dr_step:
        dec c                   ;  4
        jr z,dr_new             ;  7 / 12
        ld a,0                  ;  7   the value held: 4 + 7 + 7 + 20 + 12 = 50 T, as a new one's
        nop                     ;  4
        nop                     ;  4
        nop                     ;  4
        nop                     ;  4
        nop                     ;  4
        jr dr_out               ; 12
dr_new: ld c,e                  ;  4   4 + 12 + 4 + 11 + 4 + 7 + 4 + 4 = 50 T
        add hl,hl               ; 11  a 16-bit Galois shift register, without a branch
        sbc a,a                 ;  4
        and 0x2D                ;  7
        xor l                   ;  4
        ld l,a                  ;  4
dr_out: ld a,l                  ;  4   then 42 T: a step is 92 T
        and 16                  ;  7
        out (0xFE),a            ; 11
        nop                     ;  4
        dec d                   ;  4
        jr nz,dr_step           ; 12
        djnz dr_len
        ld (noise),hl
        ret

; ---------------------------------------------------------------- sound: a frame of the three waves
sound:
        ld hl,chans+CH_STEP     ; the waves stood still while the frame's work ran (~15 passes, ~2.7k T):
        ld b,3                  ; their counters go on by step x 15, so the phase runs on: the pitch is the loop's
snd_comp:
        ld e,(hl)
        inc hl
        ld d,(hl)               ; DE = step
        inc hl                  ; HL -> CH_CNT
        push hl
        ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a                  ; HL = counter
        add hl,de               ; + step
        ex de,hl                ; DE = counter + step, HL = step
        add hl,hl               ; step x 2
        add hl,de
        ex de,hl                ; DE = counter + step x 3, HL = step x 2
        add hl,hl               ; step x 4
        add hl,de
        ex de,hl                ; DE = counter + step x 7, HL = step x 4
        add hl,hl               ; step x 8
        add hl,de
        ex de,hl                ; DE = counter + step x 15
        pop hl
        ld (hl),e
        inc hl
        ld (hl),d               ; HL -> CH_CNT + 1
        ld de,CH_SIZE-CH_CNT-1+CH_STEP
        add hl,de               ; the next channel's CH_STEP
        djnz snd_comp
        ld a,2
        ld (halves),a
snd_half:
        ld a,(drum_skip)        ; a drum took this many passes' time: fewer passes (one at least)
        cp PASSES
        jr c,sh_some
        sub PASSES-1
        ld (drum_skip),a
        ld a,PASSES-1
        jr sh_take
sh_some:
        ld c,a
        xor a
        ld (drum_skip),a
        ld a,c
sh_take:
        neg
        add a,PASSES
        exx
        ld hl,(chans+1*CH_SIZE+CH_CNT)   ; channel B: HL', DE'; B' counts the passes
        ld de,(chans+1*CH_SIZE+CH_STEP)
        ld b,a
        exx
        ld hl,(chans+0*CH_SIZE+CH_CNT)   ; channel A: HL, DE
        ld de,(chans+0*CH_SIZE+CH_STEP)
        ld ix,(chans+2*CH_SIZE+CH_CNT)   ; channel C: IX, BC
        ld bc,(chans+2*CH_SIZE+CH_STEP)
snd_loop:                       ; 182 T: slots of 60 (A), 64 (B) and 58 (C) T between the OUTs
        add hl,de               ; 11  A
        ld a,h                  ;  4
d1:     cp 0                    ;  7  (its width, patched)
        sbc a,a                 ;  4
        and 16                  ;  7
        out (0xFE),a            ; 11
        nop                     ;  4  (the slots' balance)
        nop                     ;  4
        nop                     ;  4
        exx                     ;  4
        add hl,de               ; 11  B
        ld a,h                  ;  4
d2:     cp 0                    ;  7
        sbc a,a                 ;  4
        and 16                  ;  7
        out (0xFE),a            ; 11
        dec b                   ;  4  the passes
        exx                     ;  4
        ex af,af'               ;  4  (keeps the Z of dec b)
        add ix,bc               ; 15  C
        ld a,ixh                ;  8
d3:     cp 0                    ;  7
        sbc a,a                 ;  4
        and 16                  ;  7
        out (0xFE),a            ; 11
        ex af,af'               ;  4
        jp nz,snd_loop          ; 10
        ld (chans+0*CH_SIZE+CH_CNT),hl   ; the waves go on where they were
        ld (chans+2*CH_SIZE+CH_CNT),ix
        exx
        ld (chans+1*CH_SIZE+CH_CNT),hl
        exx
        ld a,(halves)
        dec a
        ld (halves),a
        jr nz,snd_half
        ret

; ---------------------------------------------------------------- state
tick:      db 0
row_count: db 0
order_idx: db 0
row_ptr:   dw 0
tmp:       db 0
tmpv:      db 0
tmpf:      db 0
tmpn:      db 0
pat_cur:   db 0
show_pos:  db 0
show_pat:  db 0
show_row:  db 0
start_pos: db 0
loop_pat:  db 0
halves:    db 0
drum_len:  db 0
drum_pitch: db 0
drum_skip: db 0
noise:     dw 0xACE1
duty_now:  ds 3
chans:     ds CH_SIZE*3

        include "beeper_tables.inc"

song:                           ; the song is appended here
