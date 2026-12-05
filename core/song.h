/* The editable song (format ZXS0, player/player.asm) and its two layouts in Z80 memory:
 *   compact  what goes to tape and to flash: the same bytes tools/zxsong.py writes
 *   live     fixed capacity, every cell at a fixed address: the editor pokes a change into the running
 *            machine and the Z80 player plays it at once
 * Integers only, no libc: it runs in the FM-1 module. */
#ifndef SONG_H
#define SONG_H

#include <stdint.h>

#define SONG_MAX_ORDER 64u
#define SONG_MAX_PAT   32u
#define SONG_MAX_ROWS  32u
#define SONG_MAX_INS   15u
#define SONG_MAX_VOLS  32u
#define SONG_NOTE_OFF  0xFFu

typedef struct {
    uint8_t note;              /* 0 none, 1..96 C1..B8, SONG_NOTE_OFF */
    uint8_t ins, vol;          /* 0 = keep */
} song_cell_t;

typedef struct {
    uint8_t used, tone, noise_on, noise;   /* noise period 0..31 */
    uint8_t beeper;                        /* on a 128: played on the speaker, not the AY (hybrid player) */
    uint8_t len, loop;                     /* loop 0xFF: hold the last volume */
    uint8_t vols[SONG_MAX_VOLS];
} song_ins_t;

typedef struct {
    uint8_t speed, rows, norder, loop, npat;
    uint8_t order[SONG_MAX_ORDER];
    song_ins_t ins[SONG_MAX_INS + 1u];     /* 1..15 */
    song_cell_t pat[SONG_MAX_PAT][SONG_MAX_ROWS][3];
} song_t;

/* The song at Z80 address `at` of an image loaded at `base`. 0: read; else what is wrong with it. */
int song_decode(song_t *s, const uint8_t *img, uint32_t len, uint16_t base, uint16_t at);
/* Writes the song for Z80 address `base` into out (cap bytes): compact or live. Returns its size, 0 if
 * it does not fit. */
uint32_t song_encode(const song_t *s, uint8_t *out, uint32_t cap, uint16_t base, int live);
#define SONG_LIVE_SIZE (10u + SONG_MAX_ORDER + 2u * SONG_MAX_PAT + 2u * (SONG_MAX_INS + 1u) + \
                        SONG_MAX_INS * (4u + SONG_MAX_VOLS) + SONG_MAX_PAT * SONG_MAX_ROWS * 6u)
/* In the live layout at `base`: where a cell's two bytes are, and where order[] starts. */
uint16_t song_live_cell(uint16_t base, uint32_t pat, uint32_t row, uint32_t ch);
uint16_t song_live_order(uint16_t base);
/* Instrument n's slot in the live layout, and its bytes as the player reads them (returns their count). */
uint16_t song_live_ins(uint16_t base, uint32_t n);
uint32_t song_ins_bytes(const song_ins_t *in, uint8_t *p);
/* A cell's two bytes as the player reads them. */
static inline uint8_t song_cell_iv(const song_cell_t *c) { return (uint8_t)((c->ins << 4) | (c->vol & 15u)); }

#endif
