#include "tape.h"
#include "zxutil.h"

/* ROM loader timings, T-states at 3.5 MHz. */
#define T_PILOT  2168
#define T_SYNC1  667
#define T_SYNC2  735
#define T_BIT0   855
#define T_BIT1   1710
#define N_PILOT_HEADER 8063
#define N_PILOT_DATA   3223
#define PAUSE_MS 1000u
#define TAPE_HZ  3500000

#define LEVEL 24000

uint32_t tap_block(uint8_t *dst, uint8_t flag, const uint8_t *data, uint16_t len)
{
    uint8_t sum = flag;
    uint16_t i;
    uint16_t blen = (uint16_t)(len + 2);
    dst[0] = (uint8_t)(blen & 0xFF);
    dst[1] = (uint8_t)(blen >> 8);
    dst[2] = flag;
    for (i = 0; i < len; i++) {
        dst[3 + i] = data[i];
        sum ^= data[i];
    }
    dst[3 + len] = sum;
    return (uint32_t)len + 4u;
}

uint32_t tap_header(uint8_t *dst, uint8_t type, const char *name, uint16_t len, uint16_t p1, uint16_t p2)
{
    uint8_t h[17];
    int i, end = 0;
    h[0] = type;
    for (i = 0; i < 10; i++) {
        if (!end && name[i] == 0) end = 1;
        h[1 + i] = end ? ' ' : (uint8_t)name[i];
    }
    h[11] = (uint8_t)(len & 0xFF);  h[12] = (uint8_t)(len >> 8);
    h[13] = (uint8_t)(p1 & 0xFF);   h[14] = (uint8_t)(p1 >> 8);
    h[15] = (uint8_t)(p2 & 0xFF);   h[16] = (uint8_t)(p2 >> 8);
    return tap_block(dst, 0x00, h, 17);
}

/* A number in a BASIC line: its digits, then 0x0E and the integer in the ROM's 5-byte form. */
static uint32_t basic_number(uint8_t *p, uint16_t v)
{
    char digits[6];
    int n = 0, i;
    uint16_t x = v;
    do { digits[n++] = (char)('0' + x % 10); x /= 10; } while (x);
    for (i = 0; i < n; i++) p[i] = (uint8_t)digits[n - 1 - i];
    p[n] = 0x0E; p[n + 1] = 0; p[n + 2] = 0;
    p[n + 3] = (uint8_t)(v & 0xFF); p[n + 4] = (uint8_t)(v >> 8); p[n + 5] = 0;
    return (uint32_t)n + 6u;
}

uint32_t tap_basic_loader(uint8_t *dst, uint16_t clear_addr, uint16_t usr_addr)
{
    enum { T_CLEAR = 0xFD, T_LOAD = 0xEF, T_CODE = 0xAF, T_RANDOMIZE = 0xF9, T_USR = 0xC0 };
    uint8_t *b = dst + 4;   /* the line's body, after its number and length */
    uint32_t n = 0, body;
    b[n++] = T_CLEAR;
    n += basic_number(b + n, clear_addr);
    b[n++] = ':';
    b[n++] = T_LOAD; b[n++] = '"'; b[n++] = '"'; b[n++] = T_CODE;
    b[n++] = ':';
    b[n++] = T_RANDOMIZE; b[n++] = T_USR;
    n += basic_number(b + n, usr_addr);
    b[n++] = 0x0D;
    body = n;
    dst[0] = 0; dst[1] = 10;                                   /* line 10, big-endian */
    dst[2] = (uint8_t)(body & 0xFF); dst[3] = (uint8_t)(body >> 8);
    return body + 4u;
}

uint32_t tap_build(uint8_t *dst, const char *name, const uint8_t *code, uint16_t len, uint16_t code_addr)
{
    uint8_t prog[64];
    uint32_t plen = tap_basic_loader(prog, (uint16_t)(code_addr - 1u), code_addr);
    uint32_t n = 0;
    n += tap_header(dst + n, TAP_PROGRAM, name, (uint16_t)plen, 10, (uint16_t)plen);
    n += tap_block(dst + n, 0xFF, prog, (uint16_t)plen);
    n += tap_header(dst + n, TAP_CODE, name, len, code_addr, 32768u);
    n += tap_block(dst + n, 0xFF, code, len);
    return n;
}

/* ------------------------------------------------------------------ the signal */

enum { PH_NEXT_BLOCK = TAPE_NEXT_BLOCK, PH_PILOT = TAPE_PILOT, PH_SYNC1 = TAPE_SYNC1, PH_SYNC2 = TAPE_SYNC2,
       PH_DATA = TAPE_DATA, PH_PAUSE = TAPE_PAUSE, PH_END = TAPE_END };

static int32_t pulse_units(uint32_t t_states, uint32_t rate)
{
    return (int32_t)(t_states * rate);   /* at most 1710 * 48000: fits */
}

/* Moves to the next pulse; returns 0 when the block's pulses are done (the pause follows). */
static int next_pulse(tape_t *t)
{
    for (;;) {
        switch (t->phase) {
        case PH_PILOT:
            if (t->pulses) { t->pulses--; t->left += pulse_units(T_PILOT, t->sample_rate); return 1; }
            t->phase = PH_SYNC1;
            break;
        case PH_SYNC1:
            t->phase = PH_SYNC2;
            t->left += pulse_units(T_SYNC1, t->sample_rate);
            return 1;
        case PH_SYNC2:
            t->phase = PH_DATA;
            t->mask = 0x80; t->half = 0;
            t->left += pulse_units(T_SYNC2, t->sample_rate);
            return 1;
        case PH_DATA: {
            uint8_t byte;
            if (t->data_pos >= t->data_end) return 0;
            byte = t->tap[t->data_pos];
            t->left += pulse_units((byte & t->mask) ? T_BIT1 : T_BIT0, t->sample_rate);
            if (t->half) {
                t->half = 0;
                t->mask >>= 1;
                if (!t->mask) { t->mask = 0x80; t->data_pos++; }
            } else {
                t->half = 1;
            }
            return 1;
        }
        default:
            return 0;
        }
    }
}

static void start_block(tape_t *t)
{
    uint32_t blen;
    if (t->at + 2u > t->len) { t->phase = PH_END; return; }
    blen = (uint32_t)t->tap[t->at] | ((uint32_t)t->tap[t->at + 1] << 8);
    if (blen == 0 || t->at + 2u + blen > t->len) { t->phase = PH_END; return; }
    t->data_pos = t->at + 2u;
    t->data_end = t->data_pos + blen;
    t->pulses = t->tap[t->data_pos] < 0x80 ? N_PILOT_HEADER : N_PILOT_DATA;   /* the flag byte */
    t->at = t->data_end;
    t->phase = PH_PILOT;
    t->left = 0;
    next_pulse(t);
}

void tape_init(tape_t *t, const uint8_t *tap, uint32_t len, uint32_t sample_rate)
{
    zx_zero(t, sizeof *t);
    t->tap = tap;
    t->len = len;
    t->sample_rate = sample_rate;
    t->step = TAPE_HZ;
    t->phase = PH_NEXT_BLOCK;
}

uint32_t tape_total_samples(const uint8_t *tap, uint32_t len, uint32_t sample_rate)
{
    uint32_t at = 0, samples = 0;
    while (at + 2u <= len) {
        uint32_t blen = (uint32_t)tap[at] | ((uint32_t)tap[at + 1] << 8), k, t;
        if (!blen || at + 2u + blen > len) break;
        t = (tap[at + 2] < 0x80 ? N_PILOT_HEADER : N_PILOT_DATA) * T_PILOT + T_SYNC1 + T_SYNC2;
        for (k = 0; k < blen; k++) {
            uint8_t b = tap[at + 2 + k], m;
            for (m = 0x80; m; m >>= 1) t += 2u * ((b & m) ? T_BIT1 : T_BIT0);
        }
        /* T-states to samples without overflow: (t / 35) * (rate / 100) / 1000 */
        samples += (t / 35u) * (sample_rate / 100u) / 1000u + PAUSE_MS * sample_rate / 1000u;
        at += 2u + blen;
    }
    return samples;
}

uint32_t tape_render(tape_t *t, int16_t *out, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        if (t->phase == PH_NEXT_BLOCK) start_block(t);
        if (t->phase == PH_END) return i;
        if (t->phase == PH_PAUSE) {
            out[i] = 0;
            if (--t->pause == 0) t->phase = PH_NEXT_BLOCK;
            continue;
        }
        out[i] = t->level ? LEVEL : -LEVEL;
        t->left -= (int32_t)t->step;         /* one sample is 3.5 MHz / rate T-states */
        while (t->left <= 0) {
            t->level ^= 1;                   /* every pulse ends with an edge */
            if (!next_pulse(t)) {
                t->phase = PH_PAUSE;
                t->pause = PAUSE_MS * t->sample_rate / 1000u;
                t->level = 0;
                break;
            }
        }
    }
    return n;
}
