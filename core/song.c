#include "song.h"
#include "zxutil.h"

#define LIVE_ORDER   10u
#define LIVE_PATTAB  (LIVE_ORDER + SONG_MAX_ORDER)
#define LIVE_INSTAB  (LIVE_PATTAB + 2u * SONG_MAX_PAT)
#define LIVE_INS     (LIVE_INSTAB + 2u * (SONG_MAX_INS + 1u))
#define LIVE_INS_SZ  (4u + SONG_MAX_VOLS)
#define LIVE_PATS    (LIVE_INS + SONG_MAX_INS * LIVE_INS_SZ)
#define LIVE_PAT_SZ  (SONG_MAX_ROWS * 6u)

uint16_t song_live_cell(uint16_t base, uint32_t pat, uint32_t row, uint32_t ch)
{
    return (uint16_t)(base + LIVE_PATS + pat * LIVE_PAT_SZ + (row * 3u + ch) * 2u);
}

uint16_t song_live_order(uint16_t base) { return (uint16_t)(base + LIVE_ORDER); }

uint16_t song_live_ins(uint16_t base, uint32_t n) { return (uint16_t)(base + LIVE_INS + (n - 1u) * LIVE_INS_SZ); }

static void w16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

int song_decode(song_t *s, const uint8_t *img, uint32_t len, uint16_t base, uint16_t at)
{
#define RD(a) (((uint32_t)(a) >= base && (uint32_t)(a) - base < len) ? img[(uint32_t)(a) - base] : 0u)
#define OK(a, n) ((uint32_t)(a) >= base && (uint32_t)(a) - base + (n) <= len)
    uint32_t order_at, pattab, instab, ins1, nins, npat, p, r, c, n;
    zx_zero(s, sizeof *s);
    if (!OK(at, 10u)) return 1;
    s->speed = (uint8_t)RD(at);
    s->rows = (uint8_t)RD(at + 1u);
    s->norder = (uint8_t)RD(at + 2u);
    s->loop = (uint8_t)RD(at + 3u);
    order_at = RD(at + 4u) | RD(at + 5u) << 8;
    pattab = RD(at + 6u) | RD(at + 7u) << 8;
    instab = RD(at + 8u) | RD(at + 9u) << 8;
    if (!s->speed || !s->rows || s->rows > SONG_MAX_ROWS || !s->norder || s->norder > SONG_MAX_ORDER) return 2;
    if (instab <= pattab || !OK(order_at, s->norder) || !OK(instab, 4u)) return 3;
    npat = (instab - pattab) / 2u;
    ins1 = RD(instab + 2u) | RD(instab + 3u) << 8;
    if (ins1 < instab + 4u) return 4;
    nins = (ins1 - instab) / 2u;
    if (!npat || npat > SONG_MAX_PAT || nins < 2u || nins > SONG_MAX_INS + 1u) return 5;
    s->npat = (uint8_t)npat;
    for (n = 0; n < s->norder; n++) {
        s->order[n] = (uint8_t)RD(order_at + n);
        if (s->order[n] >= npat) return 6;
    }
    if (s->loop >= s->norder) s->loop = 0;
    for (n = 1; n < nins; n++) {
        uint32_t a = RD(instab + 2u * n) | RD(instab + 2u * n + 1u) << 8, k;
        song_ins_t *in = &s->ins[n];
        if (n > 1u && a == ins1) continue;           /* an entry that stands in for a missing instrument */
        if (!OK(a, 4u)) return 7;
        in->used = 1;
        in->tone = (uint8_t)(RD(a) & 1u);
        in->noise_on = (uint8_t)((RD(a) >> 1) & 1u);
        in->beeper = (uint8_t)((RD(a) >> 2) & 1u);
        in->noise = (uint8_t)(RD(a + 1u) & 31u);
        in->len = (uint8_t)RD(a + 2u);
        in->loop = (uint8_t)RD(a + 3u);
        if (!in->len || in->len > SONG_MAX_VOLS || !OK(a + 4u, in->len)) return 8;
        for (k = 0; k < in->len; k++) in->vols[k] = (uint8_t)(RD(a + 4u + k) & 15u);
    }
    for (p = 0; p < npat; p++) {
        uint32_t pa = RD(pattab + 2u * p) | RD(pattab + 2u * p + 1u) << 8;
        if (!OK(pa, s->rows * 6u)) return 9;
        for (r = 0; r < s->rows; r++)
            for (c = 0; c < 3u; c++) {
                uint32_t iv = RD(pa + (r * 3u + c) * 2u + 1u);
                s->pat[p][r][c].note = (uint8_t)RD(pa + (r * 3u + c) * 2u);
                s->pat[p][r][c].ins = (uint8_t)(iv >> 4);
                s->pat[p][r][c].vol = (uint8_t)(iv & 15u);
            }
    }
    return 0;
#undef RD
#undef OK
}

uint32_t song_ins_bytes(const song_ins_t *in, uint8_t *p)
{
    uint32_t k;
    p[0] = (uint8_t)((in->tone ? 1u : 0u) | (in->noise_on ? 2u : 0u) | (in->beeper ? 4u : 0u));
    p[1] = in->noise_on ? in->noise : 0u;
    p[2] = in->len;
    p[3] = in->loop;
    for (k = 0; k < in->len; k++) p[4 + k] = in->vols[k];
    return 4u + in->len;
}

uint32_t song_encode(const song_t *s, uint8_t *out, uint32_t cap, uint16_t base, int live)
{
    uint32_t nins = 1, npat, order_at = 10u, pattab, instab, data, at, p, r, c, n, ins_at[SONG_MAX_INS + 1u];
    for (n = 1; n <= SONG_MAX_INS; n++)
        if (s->ins[n].used) nins = n + 1u;
    npat = live ? SONG_MAX_PAT : s->npat;
    pattab = order_at + (live ? SONG_MAX_ORDER : s->norder);
    instab = pattab + 2u * npat;
    data = instab + 2u * (live ? SONG_MAX_INS + 1u : nins);
    if (live && cap < SONG_LIVE_SIZE) return 0;
    if (live) zx_zero(out, SONG_LIVE_SIZE);

    at = data;                                       /* instruments, in number order */
    for (n = 1; n <= SONG_MAX_INS; n++) {
        if (live) {
            ins_at[n] = LIVE_INS + (n - 1u) * LIVE_INS_SZ;
            if (s->ins[n].used) song_ins_bytes(&s->ins[n], out + ins_at[n]);
            else { out[ins_at[n] + 2] = 1; out[ins_at[n] + 3] = 0xFF; }   /* a silent one-step instrument */
            continue;
        }
        if (!s->ins[n].used) continue;
        if (at + 4u + s->ins[n].len > cap) return 0;
        ins_at[n] = at;
        at += song_ins_bytes(&s->ins[n], out + at);
    }
    if (live) at = LIVE_PATS;
    for (p = 0; p < npat; p++) {                     /* patterns */
        uint32_t pa = live ? LIVE_PATS + p * LIVE_PAT_SZ : at;
        if (pa + s->rows * 6u > cap) return 0;
        for (r = 0; r < s->rows; r++)
            for (c = 0; c < 3u; c++) {
                const song_cell_t *cl = &s->pat[p][r][c];
                out[pa + (r * 3u + c) * 2u] = cl->note;
                out[pa + (r * 3u + c) * 2u + 1u] = song_cell_iv(cl);
            }
        w16(out + pattab + 2u * p, base + pa);
        if (!live) at += s->rows * 6u;
    }
    out[0] = s->speed;
    out[1] = s->rows;
    out[2] = s->norder;
    out[3] = s->loop;
    w16(out + 4, base + order_at);
    w16(out + 6, base + pattab);
    w16(out + 8, base + instab);
    for (n = 0; n < s->norder; n++) out[order_at + n] = s->order[n];
    for (n = 0; n < (live ? SONG_MAX_INS + 1u : nins); n++)
        w16(out + instab + 2u * n, base + ((n && (live || s->ins[n].used)) ? ins_at[n] : ins_at[1]));
    return live ? SONG_LIVE_SIZE : at;
}
