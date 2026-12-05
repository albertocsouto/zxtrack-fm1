/* Spectrum tapes: building a .tap image, and playing it as the audio signal the ROM's loader reads
 * (standard ROM timings, in 3.5 MHz T-states, the same as a TZX "standard speed" block).
 *
 * tape_render() streams: it keeps no buffer of its own, so the FM-1 can send a tape to a real Spectrum's
 * EAR socket straight from its audio output.
 */
#ifndef TAPE_H
#define TAPE_H

#include <stdint.h>

enum { TAP_PROGRAM = 0, TAP_CODE = 3 };
/* tape_t.phase: what the signal is doing now (a loading screen's border shows it) */
enum { TAPE_NEXT_BLOCK, TAPE_PILOT, TAPE_SYNC1, TAPE_SYNC2, TAPE_DATA, TAPE_PAUSE, TAPE_END };

/* A whole block as it sits in a .tap file: [length u16][flag][data][checksum]. Returns its size. */
uint32_t tap_block(uint8_t *dst, uint8_t flag, const uint8_t *data, uint16_t len);
/* A header block (flag 0) for a program (p1 = autostart line, p2 = program length) or a code block
 * (p1 = start address, p2 = 32768). name is padded or cut to 10 characters. Returns its size. */
uint32_t tap_header(uint8_t *dst, uint8_t type, const char *name, uint16_t len, uint16_t p1, uint16_t p2);
/* The BASIC line 10 CLEAR clear_addr: LOAD "" CODE: RANDOMIZE USR usr_addr, tokenised. Returns its size. */
uint32_t tap_basic_loader(uint8_t *dst, uint16_t clear_addr, uint16_t usr_addr);
/* A complete .tap: the loader program, then the code block at code_addr. dst needs len + 128 bytes. */
uint32_t tap_build(uint8_t *dst, const char *name, const uint8_t *code, uint16_t len, uint16_t code_addr);

typedef struct {
    const uint8_t *tap;
    uint32_t len;
    uint32_t sample_rate;
    uint32_t at;              /* offset of the current block's length word */
    uint32_t data_pos;        /* byte being sent, inside the current block */
    uint32_t data_end;
    uint8_t phase;
    uint8_t mask;             /* bit being sent */
    uint8_t half;             /* which of the bit's two pulses */
    uint8_t level;
    uint32_t pulses;          /* pilot pulses left */
    int32_t left;             /* time left in this pulse, in units of 1 / (3.5 MHz * sample rate) */
    uint32_t pause;           /* samples of silence left */
    uint32_t step;            /* one sample's time in the same units (3.5 MHz): kept in memory, as an
                               * immediate -3500000 reads as a chip ROM address to fm1-dock's hbmod checks */
} tape_t;

void tape_init(tape_t *t, const uint8_t *tap, uint32_t len, uint32_t sample_rate);
/* How many samples tape_render() gives for the whole tape (to within a sample a pulse): for a progress bar. */
uint32_t tape_total_samples(const uint8_t *tap, uint32_t len, uint32_t sample_rate);
/* Writes up to n mono samples; returns how many (fewer than n only when the tape has ended). */
uint32_t tape_render(tape_t *t, int16_t *out, uint32_t n);

#endif
