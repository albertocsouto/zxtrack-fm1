/* A minimal Spectrum for music: Z80, 64 KiB of RAM, the 50 Hz interrupt, the speaker (port 0xFE bit 4) and,
 * on the 128, the AY on ports 0xFFFD/0xBFFD. No screen, no ROM, no paging, no contention: enough to run a
 * music player exactly as the real machine would. The 48K and the 128 differ in clock and frame (the
 * beeper's pitch follows the clock) and in having the AY.
 *
 * The ROM area (0x0000-0x3FFF) is write-protected and holds only an IM 1 stub at 0x0038 (ei; ret), so a
 * player that works here and keeps IY intact also works under the real ROM's interrupt handler.
 */
#ifndef ZXM_H
#define ZXM_H

#include <stdint.h>
#include "ay.h"
#ifndef Z80_STATIC
#define Z80_STATIC
#endif
#ifndef Z80_EXTERNAL_HEADER
#define Z80_EXTERNAL_HEADER "z80_zeta.h"   /* no Zeta library: see z80_zeta.h */
#endif
#include <Z80.h>

enum { ZXM_128K, ZXM_48K };
#define ZXM_CPU_HZ   3546900u   /* Spectrum 128 */
#define ZXM_FRAME_T  70908u     /* T-states per frame (50.02 Hz) */
#define ZXM_INT_T    36u        /* length of the INT pulse */
#define ZXM_CPU_HZ_48   3500000u
#define ZXM_FRAME_T_48  69888u
#define ZXM_INT_T_48    32u
#define ZXM_MAX_FRAME_SAMPLES 1024u

#define ZXM_QUEUE    64u        /* AY writes waiting for their sample (a power of 2) */

typedef void (*zxm_ay_hook_t)(void *ctx, uint32_t frame, uint32_t t, uint8_t reg, uint8_t value);

typedef struct {
    uint16_t sample;         /* the frame's sample the write takes effect at */
    uint8_t reg, value;
} zxm_write_t;

/* The CPU runs ahead of the sound only as far as the samples asked for: zxm_render() can be called with
 * any count (a 256-frame audio block) and the work of a frame spreads over the blocks that play it. The
 * output is the same whatever the counts: AY writes wait in a queue for the sample their T-state falls in. */
typedef struct zxm {
    Z80 cpu;
    uint8_t mem[65536];
    ay_t ay;
    uint8_t ay_sel;
    uint8_t ay_shadow[16];   /* the registers as the CPU last wrote them (the AY applies them later) */
    uint8_t port_fe;
    uint32_t frame;          /* frames completed */
    uint32_t cpu_hz, frame_t, int_t;   /* the model's clock, frame and INT pulse */
    uint8_t ay_on;           /* the 128's AY (a 48K has none) */
    uint8_t beep_level;      /* the speaker now */
    uint32_t beep_t;         /* T-state of the frame up to which the speaker is counted */
    int32_t beep_dc;         /* its DC blocker, Q8 */
    int32_t beep_lp1, beep_lp2;   /* the speaker's own low pass (two poles at ~6 kHz), Q8 */
    int32_t beep_amp;        /* the speaker's level when on, Q15 */
    uint8_t beep_acc[ZXM_MAX_FRAME_SAMPLES];   /* T-states the speaker was on, per sample of the frame */
    uint32_t sample_rate;
    uint32_t t_base;         /* T-state, within the frame, at which the current z80_run started */
    uint32_t t_carry;        /* T-states the last frame overran into this one */
    uint32_t smp_rem;        /* remainder of samples per frame */
    uint32_t f_n, f_pos;     /* the frame under way: its samples, and those rendered */
    uint32_t f_t;            /* ... and the T-states the CPU has run of it */
    uint8_t f_started;
    zxm_write_t queue[ZXM_QUEUE];
    uint32_t q_head, q_n;
    uint32_t busy_t;         /* T-states the CPU worked in the last frame (until it halted) */
    uint8_t halted;
    zxm_ay_hook_t ay_hook;   /* optional: sees every AY register write */
    void *hook_ctx;
} zxm_t;

void zxm_init(zxm_t *m, uint32_t sample_rate, int stereo);
/* ZXM_128K (the default) or ZXM_48K: before zxm_start. */
void zxm_set_model(zxm_t *m, int model);
void zxm_load(zxm_t *m, uint16_t addr, const uint8_t *data, uint32_t len);
/* Jumps to pc with the given stack, interrupts disabled, IM 1 (as after RANDOMIZE USR). */
void zxm_start(zxm_t *m, uint16_t pc, uint16_t sp);
/* The samples left in the frame under way, or the next frame's (881 or 882 at 44.1 kHz). */
uint32_t zxm_next_frame_samples(const zxm_t *m);
/* Writes n stereo frames (L, R) into out, running the CPU as far as they need. Returns n. */
uint32_t zxm_render(zxm_t *m, int16_t *out, uint32_t n);
/* The rest of the frame under way (a whole frame when called between frames). Returns the count. */
uint32_t zxm_run_frame(zxm_t *m, int16_t *out);

#endif
