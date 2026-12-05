/* AY-3-8910 emulation in integer arithmetic (FM-1 rule: no floating point, no 64-bit division).
 *
 * The generators run at clock/8 (221.7 kHz for the Spectrum 128's 1.7734 MHz AY) and are box-filtered
 * down to the output rate. The logic of the tone, noise and envelope generators and the DAC table follow
 * ayumi by Peter Sovietov (MIT, https://github.com/true-grue/ayumi).
 */
#ifndef AY_H
#define AY_H

#include <stdint.h>

enum { AY_MONO = 0, AY_STEREO_ABC = 1, AY_STEREO_ACB = 2 };

#define AY_CLOCK_ZX128 1773400u   /* Spectrum 128/+2/+3: CPU clock 3.5469 MHz / 2 */

typedef struct {
    uint8_t reg[16];

    uint16_t tone_period[3], tone_counter[3];
    uint8_t tone[3];
    uint8_t t_off[3], n_off[3], e_on[3], vol[3];

    uint8_t noise_period, noise_counter;
    uint32_t lfsr;

    uint16_t env_period, env_counter;
    int8_t env;                   /* 0..31: 32 steps, the AY's 16 levels doubled (as in ayumi) */
    uint8_t env_shape, env_segment;

    uint32_t step_q16;            /* generator steps per output sample, Q16 */
    uint32_t pos_q16;             /* position inside the current step, Q16 */
    uint32_t cur_l, cur_r;        /* mixer output of the current step, Q13 */
    uint16_t lvl_l[3][32], lvl_r[3][32];   /* each channel's DAC level with its pan, Q13 */
    uint32_t inv;                 /* 4 * 2^24 / step_q16: the box filter's average without a division */
    int32_t dc_l, dc_r;           /* DC-blocker state, Q8 */
    uint8_t mute;                 /* bit c: channel c silent here (a listening state, not the song's) */
} ay_t;

void ay_init(ay_t *ay, uint32_t clock_hz, uint32_t sample_rate, int stereo);
void ay_set_stereo(ay_t *ay, int stereo);
void ay_write(ay_t *ay, uint8_t reg, uint8_t value);
/* Adds nothing: writes n stereo frames (L, R interleaved) into out. */
void ay_render(ay_t *ay, int16_t *out, uint32_t n);

#endif
