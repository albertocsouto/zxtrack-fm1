#include "ay.h"
#include "zxutil.h"

/* ayumi's AY DAC table (32 entries: the 16 levels, each twice), scaled to Q15. */
static const uint16_t AY_DAC[32] = {
    0,     0,     327,   327,   473,   473,   690,   690,
    1006,  1006,  1492,  1492,  2113,  2113,  3518,  3518,
    4148,  4148,  6717,  6717,  9575,  9575,  12217, 12217,
    16139, 16139, 20818, 20818, 26397, 26397, 32767, 32767,
};

enum { SLIDE_DOWN, SLIDE_UP, HOLD_TOP, HOLD_BOTTOM };

/* The 16 envelope shapes: what each of the two segments does (ayumi's table). */
static const uint8_t ENV_SEG[16][2] = {
    {SLIDE_DOWN, HOLD_BOTTOM}, {SLIDE_DOWN, HOLD_BOTTOM}, {SLIDE_DOWN, HOLD_BOTTOM}, {SLIDE_DOWN, HOLD_BOTTOM},
    {SLIDE_UP, HOLD_BOTTOM},   {SLIDE_UP, HOLD_BOTTOM},   {SLIDE_UP, HOLD_BOTTOM},   {SLIDE_UP, HOLD_BOTTOM},
    {SLIDE_DOWN, SLIDE_DOWN},  {SLIDE_DOWN, HOLD_BOTTOM}, {SLIDE_DOWN, SLIDE_UP},    {SLIDE_DOWN, HOLD_TOP},
    {SLIDE_UP, SLIDE_UP},      {SLIDE_UP, HOLD_TOP},      {SLIDE_UP, SLIDE_DOWN},    {SLIDE_UP, HOLD_BOTTOM},
};

static void env_reset_segment(ay_t *ay)
{
    uint8_t s = ENV_SEG[ay->env_shape][ay->env_segment];
    ay->env = (s == SLIDE_DOWN || s == HOLD_TOP) ? 31 : 0;
}

static void env_tick(ay_t *ay)
{
    if (++ay->env_counter < ay->env_period)
        return;
    ay->env_counter = 0;
    switch (ENV_SEG[ay->env_shape][ay->env_segment]) {
    case SLIDE_DOWN:
        if (--ay->env < 0) { ay->env_segment ^= 1; env_reset_segment(ay); }
        break;
    case SLIDE_UP:
        if (++ay->env > 31) { ay->env_segment ^= 1; env_reset_segment(ay); }
        break;
    default:
        break;
    }
}

/* One generator step (clock/8): advances tone, noise and envelope and computes the mixer output. */
static void ay_step(ay_t *ay)
{
    uint32_t l = 0, r = 0;
    uint32_t noise;
    int c;

    if (++ay->noise_counter >= (uint8_t)(ay->noise_period << 1)) {
        uint32_t bit = (ay->lfsr ^ (ay->lfsr >> 3)) & 1u;
        ay->noise_counter = 0;
        ay->lfsr = (ay->lfsr >> 1) | (bit << 16);
    }
    noise = ay->lfsr & 1u;
    env_tick(ay);

    for (c = 0; c < 3; c++) {
        uint32_t out, lvl;
        if (++ay->tone_counter[c] >= ay->tone_period[c]) {
            ay->tone_counter[c] = 0;
            ay->tone[c] ^= 1;
        }
        out = (ay->tone[c] | ay->t_off[c]) & (noise | ay->n_off[c]);
        if (!out || (ay->mute >> c) & 1u)
            continue;
        lvl = ay->e_on[c] ? (uint32_t)ay->env : (uint32_t)ay->vol[c] * 2u + 1u;
        l += ay->lvl_l[c][lvl];
        r += ay->lvl_r[c][lvl];
    }
    ay->cur_l = l;
    ay->cur_r = r;
}

void ay_set_stereo(ay_t *ay, int stereo)
{
    /* Gains so that the loudest side never passes full scale: 1 + 1/2 for ABC/ACB, 3 x 1/3 for mono. */
    static const uint32_t FULL = 21845, HALF = 10923, THIRD = 10923;
    uint32_t gl[3], gr[3];
    int c, k;
    if (stereo == AY_MONO) {
        for (c = 0; c < 3; c++) gl[c] = gr[c] = THIRD;
    } else {
        int centre = stereo == AY_STEREO_ABC ? 1 : 2;   /* ABC: B in the middle; ACB: C in the middle */
        int right = stereo == AY_STEREO_ABC ? 2 : 1;
        gl[0] = FULL; gr[0] = 0;
        gl[centre] = HALF; gr[centre] = HALF;
        gl[right] = 0; gr[right] = FULL;
    }
    for (c = 0; c < 3; c++)
        for (k = 0; k < 32; k++) {   /* Q15 DAC x Q15 gain -> Q13 */
            ay->lvl_l[c][k] = (uint16_t)((AY_DAC[k] * gl[c]) >> 17);
            ay->lvl_r[c][k] = (uint16_t)((AY_DAC[k] * gr[c]) >> 17);
        }
}

void ay_init(ay_t *ay, uint32_t clock_hz, uint32_t sample_rate, int stereo)
{
    int c;
    zx_zero(ay, sizeof *ay);
    /* (clock / 8) * 65536 / rate, without 64-bit arithmetic: clock / 8 fits in 18 bits. */
    ay->step_q16 = (uint32_t)(((clock_hz / 8u) << 8) / sample_rate) << 8;
    ay->step_q16 += (uint32_t)((((clock_hz / 8u) << 8) % sample_rate) << 8) / sample_rate;
    ay->inv = ((4u << 24) + ay->step_q16 / 2u) / ay->step_q16;
    ay->lfsr = 1;
    ay->noise_period = 1;
    ay->env_period = 1;
    for (c = 0; c < 3; c++) {
        ay->tone_period[c] = 1;
        ay->t_off[c] = ay->n_off[c] = 1;
    }
    ay->reg[7] = 0x3F;
    env_reset_segment(ay);
    ay_set_stereo(ay, stereo);
}

void ay_write(ay_t *ay, uint8_t reg, uint8_t v)
{
    reg &= 15;
    ay->reg[reg] = v;
    switch (reg) {
    case 0: case 1: case 2: case 3: case 4: case 5: {
        int c = reg >> 1;
        uint16_t p = (uint16_t)(((ay->reg[c * 2 + 1] & 0x0F) << 8) | ay->reg[c * 2]);
        ay->tone_period[c] = p ? p : 1;
        break;
    }
    case 6:
        ay->noise_period = (v & 0x1F) ? (v & 0x1F) : 1;
        break;
    case 7: {
        int c;
        for (c = 0; c < 3; c++) {
            ay->t_off[c] = (v >> c) & 1u;
            ay->n_off[c] = (v >> (c + 3)) & 1u;
        }
        break;
    }
    case 8: case 9: case 10:
        ay->vol[reg - 8] = v & 0x0F;
        ay->e_on[reg - 8] = (v >> 4) & 1u;
        break;
    case 11: case 12: {
        uint16_t p = (uint16_t)((ay->reg[12] << 8) | ay->reg[11]);
        ay->env_period = p ? p : 1;
        break;
    }
    case 13:
        ay->env_shape = v & 0x0F;
        ay->env_counter = 0;
        ay->env_segment = 0;
        env_reset_segment(ay);
        break;
    default:
        break;
    }
}

static int16_t clip16(int32_t v)
{
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

void ay_render(ay_t *ay, int16_t *out, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        uint32_t need = ay->step_q16, acc_l = 0, acc_r = 0;
        int32_t yl, yr;
        /* Box filter: the average of the mixer output over this sample's span of generator steps
         * (about 5 steps at 44.1 kHz), each step weighted (Q16) by how much of it falls in the sample.
         * The weights add up to step_q16 exactly: Q13 x step_q16 stays under 2^32. */
        while (need) {
            uint32_t avail = 65536u - ay->pos_q16;
            uint32_t take = need < avail ? need : avail;
            acc_l += ay->cur_l * take;
            acc_r += ay->cur_r * take;
            ay->pos_q16 += take;
            need -= take;
            if (ay->pos_q16 >= 65536u) {
                ay->pos_q16 -= 65536u;
                ay_step(ay);
            }
        }
        yl = (int32_t)(((acc_l >> 8) * ay->inv) >> 16);   /* acc / step_q16, back to Q15 */
        yr = (int32_t)(((acc_r >> 8) * ay->inv) >> 16);
        /* DC blocker: the AY's output is all positive. One pole at about 7 Hz. */
        ay->dc_l += ((yl << 8) - ay->dc_l) >> 10;
        ay->dc_r += ((yr << 8) - ay->dc_r) >> 10;
        out[2 * i] = clip16(yl - (ay->dc_l >> 8));
        out[2 * i + 1] = clip16(yr - (ay->dc_r >> 8));
    }
}
