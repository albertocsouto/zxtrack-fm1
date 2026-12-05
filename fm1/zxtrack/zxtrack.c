/* ZX TRACK: a Spectrum 128 music tracker on the FM-1, as a fm1-dock module (PLAN.md, phases 3 and 4).
 *
 * The song is edited here and played by the real Z80 player (player/player.asm) on the emulated
 * Spectrum 128 (core/zxm.c): what it plays is what a real Spectrum plays, and SAVE held sends it there.
 * The controls follow the conventions of the FM-1's popular firmwares (docs/UI-STUDY.md): the four knobs
 * labelled along the bottom, a page per button (HOME pattern, SEQ song, EDIT instrument, GLO options),
 * SELECT rows / ALGORITHM channel / PRESETS position, REC in red, OCT for the octave and OCT+ as "yes",
 * EDIT held + OCT for undo / redo, autosave when stopped, GLO held for the page's help.
 *
 * One song, three players: the 128's AY (player/player.asm); the 128 with both chips when an instrument is
 * marked BEEPER (player/hybrid.asm: that instrument's notes on the speaker, the rest on the AY); or a 48K's
 * speaker for all of it (player/beeper.asm), chosen on OPTIONS (K3 OUT). The tape carries the player used.
 *
 * The screen keeps to the Spectrum's 15 colours, with its FLASH while editing, the stripe of its case, the
 * loading border on the way to tape and help as a BASIC listing. Sprites are this project's own. */
#include "hb_module.h"
#include "zxm.h"
#include "tape.h"
#include "song.h"
#include "zxutil.h"
#include "song_image.h"
#include "beeper_image.h"
#include "hybrid_image.h"

#define RATE 44100u
#define CODE_ADDR 0x8000u
#define TICKS_PER_FRAME_X100 54422u    /* 24 MHz / 44.1 kHz, x 100 */
#define BANK_SONG 1u
#define HOLD_MS 450u                   /* longer than this is a hold, not a tap */
#define TAPE_HOLD_MS 700u
#define AUTOSAVE_MS 3000u
#define KEY0_MIDI 53u                  /* key 0 is F3 at octave +0 */

/* ------------------------------------------------------------------ the Spectrum's palette */

static const uint16_t ZXC[16] = {
    HB_RGB(0, 0, 0),   HB_RGB(0, 0, 215),   HB_RGB(215, 0, 0),   HB_RGB(215, 0, 215),
    HB_RGB(0, 215, 0), HB_RGB(0, 215, 215), HB_RGB(215, 215, 0), HB_RGB(215, 215, 215),
    HB_RGB(0, 0, 0),   HB_RGB(0, 0, 255),   HB_RGB(255, 0, 0),   HB_RGB(255, 0, 255),
    HB_RGB(0, 255, 0), HB_RGB(0, 255, 255), HB_RGB(255, 255, 0), HB_RGB(255, 255, 255)};
enum { BLACK, BLUE, RED, MAGENTA, GREEN, CYAN, YELLOW, WHITE,
       B_BLACK, B_BLUE, B_RED, B_MAGENTA, B_GREEN, B_CYAN, B_YELLOW, B_WHITE };
static const uint8_t CH_INK[3] = {B_YELLOW, B_GREEN, B_MAGENTA};
static const uint8_t KNOB_INK[4] = {B_RED, B_YELLOW, B_GREEN, B_CYAN};   /* the stripe's colours */
static const int32_t CH_X[3] = {32, 100, 168};

/* ------------------------------------------------------------------ sprites (this project's own) */

static const char *const BIT[2][16] = {          /* "Bit", who dances while the song plays */
    {"................", "......####......", ".....######.....", ".....#.##.#.....",
     ".....######.....", "......#..#......", ".......##.......", "....########....",
     "...#.######.#...", "...#.######.#...", ".....######.....", ".....##..##.....",
     ".....##..##.....", "....###..###....", "................", "................"},
    {"................", "..#...####...#..", "..#..######..#..", "...#.#.##.#.#...",
     "....########....", "......#..#......", ".......##.......", ".....######.....",
     ".....######.....", ".....######.....", ".....######.....", "....##....##....",
     "...##......##...", "..###......###..", "................", "................"}};
static const char *const TAPE_SPR[2][16] = {     /* a cassette, its reels turning */
    {"################", "#..............#", "#.############.#", "#.#..........#.#",
     "#.#.###..###.#.#", "#.#.#.#..#.#.#.#", "#.#.###..###.#.#", "#.#..........#.#",
     "#.############.#", "#..............#", "#..##########..#", "#..#.#....#.#..#",
     "#..##########..#", "################", "................", "................"},
    {"################", "#..............#", "#.############.#", "#.#..........#.#",
     "#.#..#....#..#.#", "#.#.###..###.#.#", "#.#..#....#..#.#", "#.#..........#.#",
     "#.############.#", "#..............#", "#..##########..#", "#..#.#....#.#..#",
     "#..##########..#", "################", "................", "................"}};

static const hb_host_t *H;

/* Into the canvas at (x, y), each pixel 2 x 2; the ink by 8 x 8 cell, as the Spectrum's attributes. */
static void sprite(const char *const *rows, int32_t x, int32_t y, const uint8_t ink[4])
{
    int32_t r, c;
    for (r = 0; r < 16; r++)
        for (c = 0; c < 16; c++)
            if (rows[r][c] == '#')
                H->cv_rect(x + 2 * c, y + 2 * r, 2, 2, ZXC[ink[(r >> 3) * 2 + (c >> 3)]]);
}

static void rainbow(int32_t x, int32_t h)        /* the stripe on the Spectrum's case */
{
    int32_t y, b;
    for (y = 0; y < h; y++)
        for (b = 0; b < 4; b++)
            H->cv_rect(x + b * 7 + (h - 1 - y) / 2, y, 7, 1, ZXC[KNOB_INK[b]]);
}

/* ------------------------------------------------------------------ state */

enum { PG_PAT, PG_SONG, PG_INS, PG_OPT };

static zxm_t M;
static song_t S;                       /* the song being edited: the one source of truth */
static song_t undo_s, redo_s;
static uint32_t has_undo, has_redo, undo_ms;
static uint16_t song_at;               /* the player's song label: where the song goes in Z80 memory */
static uint32_t player_len;
static int16_t block[2 * 256];

static volatile uint32_t playing;
static uint32_t editing, page = PG_PAT, asking;
static uint32_t cur_pos, cur_row, cur_ch, pen_ins = 1, step = 1, last_note = 49;
static int32_t octave;                 /* -3 .. +3 */
static uint32_t loop_mode, stereo = AY_STEREO_ABC, mute;
static uint32_t out_mode;              /* 0 AY ABC, 1 AY ACB, 2 AY MONO, 3 BEEPER (48K) */
static const uint8_t *PLY = SONG_IMAGE;   /* the player of the chip chosen */
static uint32_t ply_size = sizeof SONG_IMAGE;
#define BEEP (out_mode == 3u)
static uint32_t hybrid_on;              /* the 128's player for both chips */
static uint32_t ins_cur = 1, ins_step;
static uint32_t dirty, change_ms;
static uint32_t gen;                   /* bumped by every change: the screen redraws */

static uint8_t btn_down[18], btn_combo[18];
static uint32_t btn_ms[18];

static uint8_t imgbuf[16384];          /* player + compact song: tape, flash, uploads */
static uint8_t tapebuf[16384 + 160];
static uint32_t tape_len, tape_total, tape_done;
static tape_t TP;
static volatile uint32_t taping;
static uint32_t tape_page;
static int16_t tape_mono[256];

static uint8_t upload[16384];
static uint32_t up_size, up_got;
static song_t loaded;

static struct {                        /* a note heard when nothing plays: the AY driven directly */
    volatile uint32_t on;
    uint32_t key, ch, ins, pos, smp, period, beep;
} AUD;

static volatile uint32_t cost_peak;
static uint32_t cost_shown_pm, cost_ms;
static char msg[24];
static uint32_t msg_until;

static uint16_t img16(uint32_t a) { return (uint16_t)(PLY[a - CODE_ADDR] | PLY[a - CODE_ADDR + 1u] << 8); }
static uint16_t rd_img(const uint8_t *im, uint32_t a) { return (uint16_t)(im[a - CODE_ADDR] | im[a - CODE_ADDR + 1u] << 8); }
/* the AY's tone period, and the speaker loop's step on a 48K or a 128, from the players' own tables */
static uint16_t note_period(uint32_t n) { return rd_img(SONG_IMAGE, rd_img(SONG_IMAGE, CODE_ADDR + 0x18u) + 2u * (n - 1u)); }
static uint16_t note_step48(uint32_t n) { return rd_img(BEEPER_IMAGE, rd_img(BEEPER_IMAGE, CODE_ADDR + 0x18u) + 2u * (n - 1u)); }
static uint16_t note_step128(uint32_t n) { return rd_img(HYBRID_IMAGE, rd_img(HYBRID_IMAGE, CODE_ADDR + 0x20u) + 2u * (n - 1u)); }
static uint32_t clampu(int32_t v, uint32_t lo, uint32_t hi) { return v < (int32_t)lo ? lo : v > (int32_t)hi ? hi : (uint32_t)v; }

static void say(const char *s)
{
    uint32_t k;
    for (k = 0; k < sizeof msg - 1u && s[k]; k++) msg[k] = s[k];
    msg[k] = 0;
    msg_until = H->ms() + 1500u;
    gen++;
}

/* ------------------------------------------------------------------ the machine and the song in it */

static void machine_load(void)        /* main loop, with playing = 0 */
{
    AUD.on = 0;
    AUD.smp = 0;
    zxm_init(&M, RATE, (int)stereo);
    if (BEEP) zxm_set_model(&M, ZXM_48K);
    M.ay.mute = (uint8_t)mute;
    zxm_load(&M, CODE_ADDR, PLY, player_len);
    song_encode(&S, M.mem + song_at, 65536u - song_at, song_at, 1);   /* the live layout */
    M.mem[img16(CODE_ADDR + 0x1Au)] = (uint8_t)cur_pos;              /* start where the cursor is */
    M.mem[img16(CODE_ADDR + 0x1Cu)] = (uint8_t)loop_mode;
    zxm_start(&M, CODE_ADDR, 0x7FFE);
}

static int song_has_beeper(void)
{
    uint32_t n;
    for (n = 1; n <= SONG_MAX_INS; n++)
        if (S.ins[n].used && S.ins[n].beeper) return 1;
    return 0;
}

static void set_player(void)          /* the chip's player: where its song goes, and how long it is */
{
    hybrid_on = !BEEP && song_has_beeper();
    PLY = BEEP ? BEEPER_IMAGE : hybrid_on ? HYBRID_IMAGE : SONG_IMAGE;
    ply_size = BEEP ? sizeof BEEPER_IMAGE : hybrid_on ? sizeof HYBRID_IMAGE : sizeof SONG_IMAGE;
    song_at = img16(CODE_ADDR + 0x10u);
    player_len = song_at - CODE_ADDR;
    stereo = out_mode == 1u ? AY_STEREO_ACB : out_mode == 2u ? AY_MONO : AY_STEREO_ABC;
}

typedef struct { uint8_t magic, out_mode, loop_mode, octave; } settings_t;
static void settings_save(void)
{
    settings_t st = {0x5A, (uint8_t)out_mode, (uint8_t)loop_mode, (uint8_t)(octave + 3)};
    H->save(&st, sizeof st);
}

static void changed(void)              /* the song changed: unsaved, and the screen redraws */
{
    dirty = 1;
    change_ms = H->ms();
    gen++;
}

static void commit_all(void)           /* the whole song into the running machine (fixed addresses) */
{
    song_encode(&S, M.mem + song_at, 65536u - song_at, song_at, 1);
    M.mem[img16(CODE_ADDR + 0x1Cu)] = (uint8_t)loop_mode;
    changed();
}

static void undo_push_g(int grouped)   /* a knob's clicks within 0.8 s undo together; anything else alone */
{
    uint32_t now = H->ms();
    if (!grouped || !has_undo || now - undo_ms > 800u) {
        undo_s = S;
        has_undo = 1;
        has_redo = 0;
    }
    undo_ms = now;
}
#define undo_push() undo_push_g(0)
#define undo_knob() undo_push_g(1)

static song_cell_t *cell(uint32_t pos, uint32_t row, uint32_t ch) { return &S.pat[S.order[pos]][row][ch]; }

static void poke_cell(uint32_t pos, uint32_t row, uint32_t ch)
{
    const song_cell_t *c = cell(pos, row, ch);
    uint16_t a = song_live_cell(song_at, S.order[pos], row, ch);
    M.mem[a] = c->note;
    M.mem[a + 1u] = song_cell_iv(c);
    changed();
}

static void poke_song(void)            /* speed, rows, order and loop: the player reads them as it goes */
{
    uint32_t n;
    uint16_t o = song_live_order(song_at);
    for (n = 0; n < S.norder; n++) M.mem[o + n] = S.order[n];
    M.mem[song_at + 0u] = S.speed;
    M.mem[song_at + 1u] = S.rows;
    M.mem[song_at + 3u] = S.loop;
    M.mem[song_at + 2u] = S.norder;
    changed();
}

static void poke_ins(uint32_t n)
{
    song_ins_bytes(&S.ins[n], M.mem + song_live_ins(song_at, n));
    changed();
}

static uint32_t compact_image(void)    /* player + compact song into imgbuf; its length, 0 if too big */
{
    uint32_t n;
    for (n = 0; n < player_len; n++) imgbuf[n] = PLY[n];
    n = song_encode(&S, imgbuf + player_len, sizeof imgbuf - player_len, song_at, 0);
    return n ? player_len + n : 0;
}

/* ------------------------------------------------------------------ audio */

static struct { uint32_t phase, inc, duty, noise_left, lfsr; int32_t lp; } BA;

static void beeper_audition(int32_t *out, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        int32_t y;
        if (AUD.smp == 0) {             /* a frame: the instrument's next volume, as the player's width */
            const song_ins_t *in = &S.ins[AUD.ins];
            uint32_t v = in->len ? in->vols[AUD.pos] : 0;
            if (AUD.pos == 0 && in->noise_on) BA.noise_left = (in->len > 15u ? 15u : in->len) * 130u;
            BA.duty = (AUD.on && in->tone) ? v * 8u : 0u;
            if (++AUD.pos >= in->len) AUD.pos = in->loop != 0xFF ? in->loop : (in->len ? in->len - 1u : 0u);
        }
        if (BA.noise_left) {            /* the drum's burst */
            BA.noise_left--;
            BA.lfsr = BA.lfsr * 1103515245u + 12345u;
            y = (BA.lfsr >> 16) & 1u ? 9000 : -9000;
        } else {
            BA.phase += BA.inc;
            y = ((BA.phase >> 24) & 0xFFu) < BA.duty ? 9000 : -9000;
            if (!BA.duty) y = 0;
        }
        BA.lp += ((y << 8) - BA.lp) >> 2;   /* (the speaker's softness) */
        out[2u * i] += BA.lp >> 8;
        out[2u * i + 1u] += BA.lp >> 8;
        AUD.smp = (AUD.smp + 1u) % 882u;
    }
}

static void audition_render(int32_t *out, uint32_t n)
{
    uint32_t i, k = 0;
    while (k < n) {
        uint32_t left = 882u - AUD.smp, run = n - k < left ? n - k : left;
        if (AUD.smp == 0) {             /* a frame of the instrument's volume table */
            const song_ins_t *in = &S.ins[AUD.ins];
            uint32_t c = AUD.ch, v = in->len ? in->vols[AUD.pos] : 0, o;
            uint8_t mix = 0x3F;
            for (o = 0; o < 3u; o++)    /* what the song left on the other channels stays quiet */
                if (o != c) ay_write(&M.ay, (uint8_t)(8u + o), 0);
            if (in->tone) mix = (uint8_t)(mix & ~(1u << c));
            if (in->noise_on) { mix = (uint8_t)(mix & ~(8u << c)); ay_write(&M.ay, 6, in->noise); }
            ay_write(&M.ay, (uint8_t)(2u * c), (uint8_t)(AUD.period & 0xFF));
            ay_write(&M.ay, (uint8_t)(2u * c + 1u), (uint8_t)(AUD.period >> 8));
            ay_write(&M.ay, 7, mix);
            ay_write(&M.ay, (uint8_t)(8u + c), (uint8_t)(AUD.on ? v : 0u));
            if (++AUD.pos >= in->len) AUD.pos = in->loop != 0xFF ? in->loop : (in->len ? in->len - 1u : 0u);
        }
        ay_render(&M.ay, block, run);
        for (i = 0; i < 2u * run; i++) out[2u * k + i] += block[i];
        k += run;
        AUD.smp = (AUD.smp + run) % 882u;
    }
}

static void render(int32_t *out, uint32_t n)
{
    uint32_t i, t0, dt, pm, total = 0;
    if (taping) {                      /* the tape: the same signal on both sides */
        uint32_t k = 0;
        while (k < n) {
            uint32_t want = n - k > 256u ? 256u : n - k, got = tape_render(&TP, tape_mono, want);
            for (i = 0; i < got; i++) { out[2u * (k + i)] += tape_mono[i]; out[2u * (k + i) + 1u] += tape_mono[i]; }
            k += got;
            tape_done += got;
            if (got < want) { taping = 0; break; }
        }
        return;
    }
    if (!playing) {
        if (AUD.on || AUD.smp)
            (AUD.beep ? beeper_audition : audition_render)(out, n);
        return;
    }
    t0 = H->ticks();
    while (n) {                        /* the CPU and the AY advance as far as this block needs */
        uint32_t k = n > 256u ? 256u : n;
        zxm_render(&M, block, k);
        for (i = 0; i < 2u * k; i++)
            out[i] += block[i];
        out += 2u * k;
        n -= k;
        total += k;
    }
    dt = H->ticks() - t0;
    pm = dt * 1000u / (total * TICKS_PER_FRAME_X100 / 100u);   /* per mille of the block's time */
    if (pm > cost_peak)
        cost_peak = pm;
}

/* ------------------------------------------------------------------ text helpers */

static char hexd(uint32_t v) { return (char)(v < 10u ? '0' + v : 'A' + v - 10u); }
static void put_num(char *s, uint32_t v, uint32_t digits) { while (digits--) { s[digits] = (char)('0' + v % 10u); v /= 10u; } }
static void copy(char *d, const char *s) { while ((*d++ = *s++) != 0) {} }
static void cat(char *d, const char *s) { while (*d) d++; copy(d, s); }

static void note_name(char *s, uint32_t note)
{
    static const char NAMES[] = "C-C#D-D#E-F-F#G-G#A-A#B-";
    if (note == 0) { s[0] = s[1] = s[2] = '.'; }
    else if (note == SONG_NOTE_OFF) { s[0] = s[1] = s[2] = '='; }
    else {
        uint32_t k = note - 1u;
        s[0] = NAMES[2u * (k % 12u)];
        s[1] = NAMES[2u * (k % 12u) + 1u];
        s[2] = (char)('1' + k / 12u);
    }
    s[3] = 0;
}

static void cell_text(char *s, const song_cell_t *c)
{
    note_name(s, c->note);
    s[3] = ' ';
    s[4] = c->ins ? hexd(c->ins) : '.';
    s[5] = c->vol ? hexd(c->vol) : '.';
    s[6] = 0;
}

/* ------------------------------------------------------------------ screen regions */

#define Y_HEAD 24
#define Y_BODY 56
#define BODY_H 128
#define Y_BAND 184
#define Y_FOOT 216
#define ROWS_SHOWN 8u
#define ROW_CUR 3u                     /* the row playing / under the cursor: the 4th line */

static uint32_t view_pos, view_row, flash_on;

static void draw_head(void)
{
    static const char *const TAB[4] = {"PAT", "SONG", "INS", "OPT"};
    static const int32_t TAB_X[4] = {0, 36, 80, 116};
    char s[32];
    uint32_t k, paper, ink;
    const char *mode;
    H->cv_begin(240, 32, ZXC[BLACK]);
    for (k = 0; k < 4u; k++) {         /* the pages, the one shown in inverse */
        int32_t w = (int32_t)(8u * (k == 1u ? 4u : 3u)) + 4;
        if (k == page) H->cv_rect(TAB_X[k], 0, w, 16, ZXC[B_WHITE]);
        H->cv_text(TAB_X[k] + 2, 0, 0, TAB[k], ZXC[k == page ? BLACK : B_BLUE]);
    }
    rainbow(198, 32);
    if (editing) {
        mode = playing ? " REC  " : " EDIT ";
        paper = flash_on ? B_WHITE : B_RED;
        ink = flash_on ? B_RED : B_WHITE;
    } else if (playing) { mode = loop_mode ? " LOOP " : " PLAY "; paper = B_GREEN; ink = BLACK; }
    else { mode = " STOP "; paper = WHITE; ink = BLACK; }
    H->cv_rect(0, 16, 48, 16, ZXC[paper]);
    H->cv_text(0, 16, 0, mode, ZXC[ink]);
    copy(s, "P00/00 #00 O+0 S0");
    put_num(s + 1, view_pos + 1u, 2); put_num(s + 4, S.norder, 2); put_num(s + 8, S.order[view_pos], 2);
    s[12] = octave < 0 ? '-' : '+';
    s[13] = (char)('0' + (octave < 0 ? -octave : octave));
    if (step > 9u) { s[16] = (char)('0' + step / 10u); s[17] = (char)('0' + step % 10u); s[18] = 0; }
    else s[16] = (char)('0' + step);
    H->cv_text(52, 16, 0, s, ZXC[CYAN]);
    if (dirty) H->cv_text(152, 0, 0, "*", ZXC[B_RED]);   /* unsaved */
    H->cv_text(164, 0, 0, BEEP ? "48K" : hybrid_on ? "128+B" : "128", ZXC[BEEP ? B_YELLOW : hybrid_on ? B_WHITE : B_CYAN]);
    H->cv_blit(0, Y_HEAD);
}

static void foot_cell(uint32_t k, const char *label, const char *value)
{
    char s[12];
    int32_t x = (int32_t)k * 60;
    copy(s, label);
    if (value) { cat(s, " "); cat(s, value); }
    H->cv_rect(x, 4, 3, 16, ZXC[KNOB_INK[k]]);
    H->cv_text(x + 5, 4, 0, s, ZXC[KNOB_INK[k]]);
}

static void draw_foot(void)
{
    char a[8], b[8], c[8], d[8];
    const song_cell_t *cl = cell(cur_pos, cur_row, cur_ch);
    const song_ins_t *in = &S.ins[ins_cur];
    static const char *const ST[4] = {"ABC", "ACB", "MONO", "BEEP"};
    H->cv_begin(240, 24, ZXC[BLACK]);
    switch (page) {
    case PG_PAT:
        note_name(a, cl->note ? cl->note : 0);
        b[0] = hexd(pen_ins); b[1] = 0;
        c[0] = cl->vol ? hexd(cl->vol) : '.'; c[1] = 0;
        put_num(d, S.order[cur_pos], 2); d[2] = 0;
        foot_cell(0, "", a); foot_cell(1, "INS", b); foot_cell(2, "VOL", c); foot_cell(3, "PAT", d);
        break;
    case PG_SONG:
        put_num(a, S.order[cur_pos], 2); a[2] = 0;
        put_num(b, S.loop + 1u, 2); b[2] = 0;
        foot_cell(0, "PAT", a); foot_cell(1, "LOOP", b); foot_cell(2, "-", 0); foot_cell(3, "-", 0);
        break;
    case PG_INS:
        put_num(a, in->used ? in->vols[ins_step < in->len ? ins_step : 0] : 0, 2); a[2] = 0;
        put_num(b, in->len, 2); b[2] = 0;
        if (in->loop == 0xFF) copy(c, "--"); else { put_num(c, in->loop + 1u, 2); c[2] = 0; }
        put_num(d, in->noise, 2); d[2] = 0;
        foot_cell(0, "VOL", a); foot_cell(1, "LEN", b); foot_cell(2, "LP", c); foot_cell(3, "NS", d);
        break;
    default:
        put_num(a, S.speed, 2); a[2] = 0;
        put_num(b, S.rows, 2); b[2] = 0;
        foot_cell(0, "SPD", a); foot_cell(1, "ROW", b);
        foot_cell(2, "", ST[out_mode]); foot_cell(3, "", loop_mode ? "LOOP" : "SONG");
        break;
    }
    H->cv_blit(0, Y_FOOT);
}

static void draw_band(uint32_t vols, uint32_t frame)   /* meters, messages and Bit */
{
    static const uint8_t INK_BIT[4] = {B_WHITE, B_WHITE, B_CYAN, B_CYAN};
    uint32_t c, k;
    H->cv_begin(240, 32, ZXC[BLACK]);
    for (c = 0; c < 3u; c++) {         /* A B C meters, 15 cells: green / yellow / red; a muted one red M */
        uint32_t v = (vols >> (4u * c)) & 15u;
        int32_t x = 4 + (int32_t)c * 64;
        char l[2] = {(char)((mute >> c) & 1u ? 'M' : 'A' + c), 0};
        H->cv_text(x, 0, 0, l, ZXC[(mute >> c) & 1u ? B_RED : CH_INK[c]]);
        for (k = 0; k < 15u; k++) {
            uint32_t col = k < v ? (k < 10u ? B_GREEN : k < 13u ? B_YELLOW : B_RED) : BLUE;
            H->cv_rect(x + 10 + (int32_t)k * 3, 4, 2, 8, ZXC[col]);
        }
    }
    if (msg_until)
        H->cv_text(4, 16, 0, msg, ZXC[B_YELLOW]);
    else if (!editing && page == PG_PAT)
        H->cv_text(4, 16, 0, "REC: EDIT  GLO held: HELP", ZXC[BLUE]);
    sprite(BIT[frame & 1u], 204, 0, INK_BIT);
    H->cv_blit(0, Y_BAND);
}

static void draw_pattern(void)
{
    char s[8];
    uint32_t k, c;
    uint32_t part;
    for (part = 0; part < 2u; part++) {        /* two canvases of four rows */
        H->cv_begin(240, 64, ZXC[BLACK]);
        for (k = 0; k < 4u; k++) {
            uint32_t line = part * 4u + k;
            int32_t r = (int32_t)view_row + (int32_t)line - (int32_t)ROW_CUR, y = (int32_t)k * 16;
            int cur = line == ROW_CUR;
            if (r < 0 || r >= (int32_t)S.rows) continue;
            if (cur) H->cv_rect(0, y, 240, 16, ZXC[BLUE]);
            s[0] = (char)('0' + r / 10); s[1] = (char)('0' + r % 10); s[2] = 0;
            H->cv_text(4, y, 0, s, ZXC[cur ? B_WHITE : (r % 4 == 0 ? B_CYAN : CYAN)]);
            for (c = 0; c < 3u; c++) {
                const song_cell_t *cl = cell(view_pos, (uint32_t)r, c);
                uint32_t ink = (mute >> c) & 1u ? BLUE : cl->note ? CH_INK[c] : (cur ? CYAN : BLUE);
                if (cl->note && cl->ins && S.ins[cl->ins].beeper && !BEEP) ink = B_WHITE;   /* on the speaker */
                if (cur && c == cur_ch && (editing || !playing)) {   /* the cursor: inverse, FLASH while editing */
                    H->cv_rect(CH_X[c] - 2, y, 52, 16, ZXC[(editing && flash_on) ? B_RED : B_WHITE]);
                    ink = (editing && flash_on) ? B_WHITE : BLACK;
                }
                cell_text(s, cl);
                H->cv_text(CH_X[c], y, 0, s, ZXC[ink]);
            }
        }
        H->cv_blit(0, Y_BODY + (int32_t)part * 64);
    }
}

static void draw_song(void)
{
    char s[24];
    uint32_t k, part, play_pos = playing ? M.mem[img16(CODE_ADDR + 0x12u)] : 0xFFu;
    for (part = 0; part < 2u; part++) {
        H->cv_begin(240, 64, ZXC[BLACK]);
        for (k = 0; k < 4u; k++) {
            uint32_t line = part * 4u + k;
            int32_t p = (int32_t)cur_pos + (int32_t)line - (int32_t)ROW_CUR, y = (int32_t)k * 16;
            int cur = line == ROW_CUR;
            if (p < 0 || p >= (int32_t)S.norder) continue;
            if (cur) H->cv_rect(0, y, 240, 16, ZXC[B_WHITE]);
            copy(s, "  00  PAT 00");
            s[0] = (uint32_t)p == play_pos ? '>' : ' ';
            put_num(s + 2, (uint32_t)p + 1u, 2);
            put_num(s + 10, S.order[p], 2);
            H->cv_text(4, y, 0, s, ZXC[cur ? BLACK : B_WHITE]);
            if ((uint32_t)p == S.loop) H->cv_text(120, y, 0, "<LOOP", ZXC[cur ? RED : B_RED]);
            {   /* a glimpse of the pattern: which channels have notes */
                uint32_t c, r, used[3] = {0, 0, 0};
                for (r = 0; r < S.rows; r++)
                    for (c = 0; c < 3u; c++)
                        if (S.pat[S.order[p]][r][c].note) used[c]++;
                for (c = 0; c < 3u; c++)
                    H->cv_rect(176 + (int32_t)c * 20, y + 4, used[c] ? 2 + (int32_t)(used[c] > 16u ? 16u : used[c]) : 1, 8,
                               ZXC[used[c] ? CH_INK[c] : BLUE]);
            }
        }
        H->cv_blit(0, Y_BODY + (int32_t)part * 64);
    }
}

/* fm1-dock's canvas is at most 240 x 96: a body page is drawn in two bands of 64, each drawing all of it
 * shifted up by its offset (the canvas clips) */
static void draw_ins_part(int32_t oy)
{
    const song_ins_t *in = &S.ins[ins_cur];
    char s[32];
    uint32_t k;
    copy(s, "INS 0  ");
    s[4] = hexd(ins_cur);
    if (!in->used) cat(s, "(empty: edit it)");
    else {
        cat(s, in->tone ? "TONE " : "tone ");
        cat(s, in->noise_on ? "NOISE" : "noise");
    }
    H->cv_text(4, 0 - oy, 0, s, ZXC[B_WHITE]);
    if (in->used) H->cv_text(4, 16 - oy, 0, in->beeper ? "on the speaker (BEEPER)" : "on the AY", ZXC[in->beeper ? B_YELLOW : CYAN]);
    for (k = 0; k < SONG_MAX_VOLS; k++) {   /* the volume table, frame by frame; the looping part magenta */
        int32_t x = 8 + (int32_t)k * 7;
        uint32_t v = k < in->len ? in->vols[k] : 0;
        uint32_t col = k == ins_step ? B_WHITE : (in->loop != 0xFF && k >= in->loop) ? B_MAGENTA : B_CYAN;
        if (k >= in->len) { H->cv_rect(x, BODY_H - 4 - oy, 5, 2, ZXC[BLUE]); continue; }
        H->cv_rect(x, BODY_H - 4 - (int32_t)v * 6 - oy, 5, (int32_t)v * 6 + 2, ZXC[col]);
    }
    if (ins_step < SONG_MAX_VOLS) H->cv_rect(8 + (int32_t)ins_step * 7, 20 - oy, 5, 2, ZXC[B_WHITE]);
}

static void draw_opt_part(int32_t oy, uint32_t n)
{
    char s[32];
    static const char *const ST[4] = {"AY, ABC stereo", "AY, ACB stereo", "AY, MONO (128)", "BEEPER (48K)"};
    copy(s, "SPEED    00 frames a row");
    put_num(s + 9, S.speed, 2);
    H->cv_text(4, 0 - oy, 0, s, ZXC[KNOB_INK[0]]);
    copy(s, "ROWS     00 a pattern");
    put_num(s + 9, S.rows, 2);
    H->cv_text(4, 16 - oy, 0, s, ZXC[KNOB_INK[1]]);
    copy(s, "OUT      ");
    cat(s, ST[out_mode]);
    H->cv_text(4, 32 - oy, 0, s, ZXC[KNOB_INK[2]]);
    copy(s, "PLAY     ");
    cat(s, loop_mode ? "the pattern" : "the song");
    H->cv_text(4, 48 - oy, 0, s, ZXC[KNOB_INK[3]]);
    copy(s, "song 00000 bytes  ");
    put_num(s + 5, n, 5);
    cat(s, dirty ? "unsaved" : "saved");
    H->cv_text(4, 80 - oy, 0, s, ZXC[CYAN]);
    H->cv_text(4, 104 - oy, 0, "ARP: NEW SONG", ZXC[BLUE]);
}

static void draw_ins(void)
{
    int32_t part;
    for (part = 0; part < 2; part++) {
        H->cv_begin(240, 64, ZXC[BLACK]);
        draw_ins_part(part * 64);
        H->cv_blit(0, Y_BODY + part * 64);
    }
}

static void draw_opt(void)
{
    uint32_t n = song_encode(&S, imgbuf, sizeof imgbuf, song_at, 0);
    int32_t part;
    for (part = 0; part < 2; part++) {
        H->cv_begin(240, 64, ZXC[BLACK]);
        draw_opt_part(part * 64, n);
        H->cv_blit(0, Y_BODY + part * 64);
    }
}

/* help as a BASIC listing: the page's controls, on the Spectrum's paper */
static const char *const HELP[4][12] = {
    {"10 REM PATTERN", "20 SELECT row ALGO channel", "30 PRESETS position", "40 keys: note (REC: write)",
     "50 REC + SELECT: step", "60 ARP: clear ENV: note off", "70 ARP + SELECT: ins/del row", "80 LFO: mute channel",
     "90 EDIT + OCT-/+: undo/redo", "100 SAVE: keep, held: tape", "110 SEQ song EDIT ins", "120 GLO options"},
    {"10 REM SONG", "20 SELECT/PRESETS position", "30 K1 pattern K2 loop", "40 SCL: insert position",
     "50 ARP: delete position", "60 ENV: clone the pattern", "70 PLAY: from the cursor", "80 SEQ/HOME: pattern",
     0, 0, 0, 0},
    {"10 REM INSTRUMENT", "20 PRESETS: which one", "30 SELECT: frame", "40 K1 vol K2 length",
     "50 K3 loop K4 noise", "60 SCL: tone ENV: noise", "70 ARP: AY or BEEPER", "80   (a 128 has both)",
     "90 keys: hear it", "100 HOME: pattern", 0, 0},
    {"10 REM OPTIONS", "20 K1 speed K2 rows", "30 K3 out: AY ABC/ACB/MONO", "40    or BEEPER (48K)",
     "50 K4 play song/pattern", "60 ARP: new song", "70 OCT+: yes OCT-: no", "80 a 128 plays the AY MONO",
     "90 BEEPER: vol = width,", "100   noise = a drum", 0, 0}};

static void draw_help(void)             /* from the top of the module's screen down, over everything */
{
    uint32_t k, part;
    for (part = 0; part < 2u; part++) {
        H->cv_begin(240, 96, ZXC[WHITE]);
        for (k = 0; k < 6u; k++) {
            const char *l = HELP[page][part * 6u + k];
            if (l) H->cv_text(4, 4 + (int32_t)k * 16, 0, l, ZXC[BLACK]);
        }
        H->cv_blit(0, Y_HEAD + (int32_t)part * 96);
    }
    H->cv_begin(240, 24, ZXC[WHITE]);
    H->cv_text(4, 4, 0, "0 OK, 0:1", ZXC[BLACK]);
    H->cv_blit(0, Y_HEAD + 192);
}

static void draw_question(void)
{
    H->cv_begin(200, 56, ZXC[B_WHITE]);
    H->cv_rect(0, 0, 200, 2, ZXC[B_RED]);
    H->cv_rect(0, 54, 200, 2, ZXC[B_RED]);
    H->cv_text(48, 8, 0, "NEW SONG?", ZXC[BLACK]);
    H->cv_text(28, 30, 0, "OCT+ yes  OCT- no", ZXC[RED]);
    H->cv_blit(20, 100);
}

/* ------------------------------------------------------------------ the loading page */

static uint32_t shown_tape_blk = ~0u, shown_tape_pct = ~0u, shown_tape_spr = ~0u;

static void border_stripes(uint8_t *col, uint32_t n)
{
    uint32_t y = 0, phase = taping ? TP.phase : TAPE_END;
    if (phase == TAPE_PILOT || phase == TAPE_SYNC1 || phase == TAPE_SYNC2) {   /* the leader: red and cyan */
        uint32_t off = (H->ms() / 7u) % 12u;
        for (y = 0; y < n; y++) col[y] = ((y + off) / 6u) & 1u ? CYAN : RED;
    } else if (phase == TAPE_DATA) {   /* the data: blue and yellow, as thin as the bits */
        while (y < n) {
            uint32_t h = 1u + H->rand() % 3u, k;
            uint8_t cc = (H->rand() & 1u) ? BLUE : YELLOW;
            for (k = 0; k < h && y < n; k++) col[y++] = cc;
        }
    } else {
        for (y = 0; y < n; y++) col[y] = WHITE;
    }
}

static uint32_t tape_block_index(void)
{
    uint32_t blk = 0, o = 0;
    if (!taping) return 4u;
    while (o + 2u <= tape_len) {
        o += 2u + (uint32_t)(tapebuf[o] | tapebuf[o + 1] << 8);
        if (o >= TP.at) break;
        blk++;
    }
    return blk;
}

static void draw_tape(uint32_t full)
{
    static const uint8_t INK_TAPE[4] = {BLACK, BLACK, BLACK, BLACK};
    uint8_t col[216];
    uint32_t y, blk = tape_block_index(), pct, spr;
    border_stripes(col, 216);
    H->cv_begin(240, 16, 0);
    for (y = 0; y < 16u; y++) H->cv_rect(0, (int32_t)y, 240, 1, ZXC[col[y]]);
    H->cv_blit(0, 24);
    H->cv_begin(16, 184, 0);
    for (y = 0; y < 184u; y++) H->cv_rect(0, (int32_t)y, 16, 1, ZXC[col[16 + y]]);
    H->cv_blit(0, 40);
    H->cv_blit(224, 40);
    H->cv_begin(240, 16, 0);
    for (y = 0; y < 16u; y++) H->cv_rect(0, (int32_t)y, 240, 1, ZXC[col[200 + y]]);
    H->cv_blit(0, 224);
    spr = taping ? (H->ms() / 180u) & 1u : 0u;
    if (full || blk != shown_tape_blk || spr != shown_tape_spr) {   /* the paper: what the ROM prints */
        H->cv_begin(208, 92, ZXC[WHITE]);
        if (blk >= 1u) H->cv_text(4, 4, 0, "Program: zxtrack", ZXC[BLACK]);
        if (blk >= 3u) H->cv_text(4, 22, 0, "Bytes: zxtrack", ZXC[BLACK]);
        sprite(TAPE_SPR[spr], 88, 50, INK_TAPE);
        H->cv_blit(16, 40);
        shown_tape_blk = blk;
        shown_tape_spr = spr;
    }
    pct = taping ? tape_done / (tape_total / 100u + 1u) : 100u;
    if (taping && pct > 99u) pct = 99u;
    if (full || pct != shown_tape_pct) {
        H->cv_begin(208, 92, ZXC[WHITE]);
        H->cv_rect(23, 6, 162, 12, ZXC[BLACK]);
        H->cv_rect(24, 7, 160, 10, ZXC[WHITE]);
        H->cv_rect(24, 7, (int32_t)(pct * 160u / 100u), 10, ZXC[BLUE]);
        H->cv_text(36, 28, 0, "audio out > EAR", ZXC[BLACK]);
        H->cv_text(28, 48, 0, taping ? "LOAD \"\" on the 128" : " it plays there now", ZXC[BLACK]);
        H->cv_text(12, 70, 0, taping ? "SAVE: stop" : "any button: back", ZXC[BLUE]);
        H->cv_blit(16, 132);
        shown_tape_pct = pct;
    }
}

/* ------------------------------------------------------------------ LEDs */

static uint8_t led_now[14];

static void led(uint32_t id, uint32_t v)
{
    if (led_now[id] != v + 1u) { led_now[id] = (uint8_t)(v + 1u); H->led(id, v); }
}

static void leds(void)
{
    uint32_t here_arp = 1, here_env = page != PG_OPT, here_scl = page == PG_SONG || page == PG_INS;
    led(HB_BTN_PLAY, playing ? ((view_row % 4u) == 0u ? 1u : 2u) : 2u);    /* flashes on the beat */
    led(HB_BTN_REC, editing ? 1u : 2u);
    led(HB_BTN_SAVE, dirty ? 1u : 2u);                                     /* lit: unsaved changes */
    led(HB_BTN_HOME, page == PG_PAT ? 1u : 2u);
    led(HB_BTN_SEQ, page == PG_SONG ? 1u : 2u);
    led(HB_BTN_EDIT, page == PG_INS ? 1u : 2u);
    led(HB_BTN_GLO, page == PG_OPT ? 1u : 2u);
    led(HB_BTN_ARP, here_arp ? 2u : 0u);
    led(HB_BTN_ENV, here_env ? 2u : 0u);
    led(HB_BTN_SEL, here_scl ? 2u : 0u);
    led(HB_BTN_LFO, page == PG_PAT ? 2u : 0u);
    led(HB_BTN_FX, 0);
    led(HB_BTN_OCT_DOWN, 2u);
    led(HB_BTN_OCT_UP, 2u);
}

/* ------------------------------------------------------------------ draw */

static void save_flash(int quiet);

static void draw(uint32_t full)
{
    static uint32_t shown_head = ~0u, shown_body = ~0u, shown_band = ~0u, shown_foot = ~0u, overlay;
    uint32_t now = H->ms(), vols = 0, c, key, frame, help;
    if (taping || tape_page) {
        draw_tape(full || overlay != 3u);
        overlay = 3;
        return;
    }
    help = btn_down[HB_BTN_GLO] && !btn_combo[HB_BTN_GLO] && now - btn_ms[HB_BTN_GLO] >= HOLD_MS;
    if (help) {
        if (overlay != 1u) { draw_help(); overlay = 1; }
        return;
    }
    if (overlay) { overlay = 0; full = 1; }
    if (full) H->fill(0, HB_TOP, 240, 240 - HB_TOP, ZXC[BLACK]);
    hb_key0(H, (int32_t)KEY0_MIDI + 12 * octave);

    flash_on = editing ? (now / 320u) & 1u : 0u;       /* the Spectrum's FLASH: 16 frames each way */
    if (playing) {
        view_pos = M.mem[img16(CODE_ADDR + 0x12u)];
        view_row = M.mem[img16(CODE_ADDR + 0x16u)];
        if (view_pos >= S.norder) view_pos = 0;
        if (view_row >= S.rows) view_row = 0;
        cur_pos = view_pos;
        cur_row = view_row;
        for (c = 0; c < 3u; c++) {
            uint8_t r = M.ay.reg[8 + c];
            uint32_t ay = (r & 0x10u) ? 15u : (r & 15u);
            uint32_t sp = (BEEP || hybrid_on) ? (uint32_t)M.mem[(uint16_t)(img16(CODE_ADDR + 0x1Eu) + c)] / 8u : 0u;
            uint32_t v = BEEP ? sp : ay > sp ? ay : sp;
            vols |= (v > 15u ? 15u : v) << (4u * c);
        }
    } else {
        view_pos = cur_pos;
        view_row = cur_row;
        if (AUD.on) vols = (uint32_t)(M.ay.reg[8 + AUD.ch] & 15u) << (4u * AUD.ch);
    }
    if (now - cost_ms >= 1000u) { cost_ms = now; cost_shown_pm = cost_peak; cost_peak = 0; }
    if (msg_until && now >= msg_until) { msg_until = 0; gen++; }
    if (dirty && !playing && !taping && now - change_ms >= AUTOSAVE_MS)   /* autosave, stopped only */
        save_flash(1);

    key = gen * 2654435761u ^ (view_pos << 24) ^ (playing << 20) ^ (editing << 21) ^ (flash_on << 22) ^ (page << 26);
    if (full || key != shown_head) { draw_head(); shown_head = key; }
    key ^= view_row << 8 ^ cur_ch << 4 ^ ins_step << 12;
    if (full || key != shown_body) {
        if (page == PG_PAT) draw_pattern();
        else if (page == PG_SONG) draw_song();
        else if (page == PG_INS) draw_ins();
        else draw_opt();
        shown_body = key;
    }
    frame = playing ? view_row & 1u : 0u;
    key = vols ^ (frame << 12) ^ (editing << 13) ^ (page << 14) ^ gen * 2654435761u;
    if (full || key != shown_band) { draw_band(vols, frame); shown_band = key; }
    key = gen * 2654435761u ^ (page << 3) ^ (cur_row << 8) ^ (cur_ch << 16) ^ (cur_pos << 20) ^ ins_step << 26;
    if (full || key != shown_foot) { draw_foot(); shown_foot = key; }
    if (asking) draw_question();
    leds();
}

/* ------------------------------------------------------------------ actions */

static uint32_t edit_row(void)         /* where a note goes: the cursor, or the next row while it plays */
{
    return playing ? (cur_row + 1u) % S.rows : cur_row;
}

static void next_ins(int32_t d)
{
    uint32_t n = pen_ins, k;
    for (k = 0; k < SONG_MAX_INS; k++) {
        n = (uint32_t)(((int32_t)n - 1 + d + (int32_t)SONG_MAX_INS * 4) % (int32_t)SONG_MAX_INS) + 1u;
        if (S.ins[n].used) break;
    }
    if (S.ins[n].used) pen_ins = n;
}

static void play_toggle(void)
{
    AUD.on = 0;
    if (playing) {
        playing = 0;
    } else {
        machine_load();
        playing = 1;
    }
    gen++;
}

static void tape_start(void)
{
    uint32_t n = compact_image();
    if (!n) { say("SONG TOO BIG"); return; }
    playing = 0;
    AUD.on = 0;
    tape_len = tap_build(tapebuf, "zxtrack", imgbuf, (uint16_t)n, CODE_ADDR);
    tape_init(&TP, tapebuf, tape_len, RATE);
    tape_total = tape_total_samples(tapebuf, tape_len, RATE);
    tape_done = 0;
    tape_page = 1;
    taping = 1;
}

static void save_flash(int quiet)
{
    uint32_t n = song_encode(&S, imgbuf, sizeof imgbuf, song_at, 0);
    int r;
    if (!HB_HOST_HAS(H, bank_save_n)) { if (!quiet) say("NO FLASH HERE"); dirty = 0; return; }
    if (!n || n > HB_BANK_MAX) { say("SONG TOO BIG"); dirty = 0; return; }
    r = H->bank_save_n(BANK_SONG, imgbuf, n);
    dirty = r != 0;
    if (!quiet || r) say(r == 0 ? "SONG SAVED" : "NOT SAVED");
    gen++;
}

static void insert_position(uint32_t pat)
{
    uint32_t k;
    if (S.norder >= SONG_MAX_ORDER) { say("SONG FULL"); return; }
    undo_push();
    for (k = S.norder; k > cur_pos + 1u; k--) S.order[k] = S.order[k - 1u];
    S.order[cur_pos + 1u] = (uint8_t)pat;
    S.norder++;
    cur_pos++;
    poke_song();
}

static void clone_position(void)       /* the pattern copied into a new one, right after */
{
    uint32_t r, c, src = S.order[cur_pos];
    if (S.npat >= SONG_MAX_PAT) { say("NO FREE PATTERN"); return; }
    undo_push();
    for (r = 0; r < SONG_MAX_ROWS; r++)
        for (c = 0; c < 3u; c++) S.pat[S.npat][r][c] = S.pat[src][r][c];
    S.npat++;
    commit_all();
    insert_position(S.npat - 1u);
    say("CLONED");
}

static void delete_position(void)
{
    uint32_t k;
    if (S.norder <= 1u) return;
    undo_push();
    for (k = cur_pos; k + 1u < S.norder; k++) S.order[k] = S.order[k + 1u];
    S.norder--;
    if (S.loop >= S.norder) S.loop = 0;
    if (cur_pos >= S.norder) cur_pos = S.norder - 1u;
    poke_song();
}

static void shift_rows(int32_t dir, int all)   /* insert (+) or delete (-) a row at the cursor */
{
    uint32_t p = S.order[cur_pos], r, c, c0 = all ? 0u : cur_ch, c1 = all ? 3u : cur_ch + 1u;
    undo_push();
    for (c = c0; c < c1; c++) {
        if (dir > 0) {
            for (r = S.rows - 1u; r > cur_row; r--) S.pat[p][r][c] = S.pat[p][r - 1u][c];
            S.pat[p][cur_row][c].note = S.pat[p][cur_row][c].ins = S.pat[p][cur_row][c].vol = 0;
        } else {
            for (r = cur_row; r + 1u < S.rows; r++) S.pat[p][r][c] = S.pat[p][r + 1u][c];
            S.pat[p][S.rows - 1u][c].note = S.pat[p][S.rows - 1u][c].ins = S.pat[p][S.rows - 1u][c].vol = 0;
        }
    }
    commit_all();
}

static void undo(int redo)
{
    if (redo ? !has_redo : !has_undo) { say(redo ? "NOTHING TO REDO" : "NOTHING TO UNDO"); return; }
    if (redo) { undo_s = S; S = redo_s; has_redo = 0; has_undo = 1; }
    else { redo_s = S; S = undo_s; has_undo = 0; has_redo = 1; }
    if (cur_pos >= S.norder) cur_pos = S.norder - 1u;
    {
        uint32_t was = hybrid_on, was_playing = playing;
        set_player();
        if (was != hybrid_on) { playing = 0; machine_load(); playing = was_playing; }
    }
    commit_all();
    say(redo ? "REDO" : "UNDO");
}

static void new_song(void)
{
    uint32_t keep_n = 0;
    undo_push();
    {   /* the instruments stay, the notes go */
        static song_t fresh;
        uint32_t n;
        zx_zero(&fresh, sizeof fresh);
        for (n = 1; n <= SONG_MAX_INS; n++) fresh.ins[n] = S.ins[n];
        fresh.speed = S.speed; fresh.rows = S.rows; fresh.norder = 1; fresh.npat = 1;
        S = fresh;
        (void)keep_n;
    }
    cur_pos = cur_row = 0;
    commit_all();
    say("NEW SONG");
}

static void ins_touch(void)            /* an empty instrument comes to life when edited */
{
    song_ins_t *in = &S.ins[ins_cur];
    if (!in->used) {
        in->used = 1; in->tone = 1; in->noise_on = 0; in->noise = 1;
        in->len = 1; in->loop = 0xFF; in->vols[0] = 15;
    }
}

static void hear(uint32_t key_midi, uint32_t ins)
{
    uint32_t n = key_midi - 23u;
    AUD.on = 0;
    AUD.key = key_midi;
    AUD.ch = cur_ch;
    AUD.ins = S.ins[ins].used ? ins : 1u;
    AUD.pos = 0;
    AUD.smp = 0;
    AUD.period = note_period(n);
    AUD.beep = BEEP || S.ins[AUD.ins].beeper;
    /* a step a pass (182 T) -> Q32 phase a sample: x CPU clock / 182 / 44.1 kHz (3.5 MHz or 3.5469 MHz) */
    BA.inc = BEEP ? (uint32_t)note_step48(n) * 28578u : (uint32_t)note_step128(n) * 28961u;
    AUD.on = 1;
}

static void key_note(uint32_t midi, uint32_t on)
{
    uint32_t n;
    if (midi < 24u || midi > 119u) return;
    n = midi - 23u;                     /* MIDI 24 = C1 = note 1 */
    if (!on) { if (AUD.key == midi) AUD.on = 0; return; }
    if (asking) return;
    last_note = n;
    if (editing && page == PG_PAT) {
        uint32_t row = edit_row();
        song_cell_t *c = cell(cur_pos, row, cur_ch);
        undo_push();
        c->note = (uint8_t)n;
        c->ins = (uint8_t)pen_ins;
        poke_cell(cur_pos, row, cur_ch);
        if (!playing) cur_row = (cur_row + step) % S.rows;   /* on by the step */
    }
    if (!playing) hear(midi, page == PG_INS ? ins_cur : pen_ins);
}

/* ------------------------------------------------------------------ controls */

static void enc(uint32_t id, int32_t arg)
{
    song_cell_t *c = cell(cur_pos, cur_row, cur_ch);
    song_ins_t *in = &S.ins[ins_cur];
    if (asking) return;
    if (page == PG_PAT) {
        switch (id) {
        case HB_ENC_SELECT:
            if (btn_down[HB_BTN_REC]) { step = clampu((int32_t)step + arg, 0, 16); btn_combo[HB_BTN_REC] = 1; }
            else if (btn_down[HB_BTN_ARP]) { shift_rows(arg, 0); btn_combo[HB_BTN_ARP] = 1; }
            else if (!playing) cur_row = (uint32_t)(((int32_t)cur_row + arg % (int32_t)S.rows + (int32_t)S.rows) % (int32_t)S.rows);
            break;
        case HB_ENC_ALGORITHM:
            if (btn_down[HB_BTN_ARP]) { shift_rows(arg, 1); btn_combo[HB_BTN_ARP] = 1; }
            else cur_ch = clampu((int32_t)cur_ch + arg, 0, 2);
            break;
        case HB_ENC_PRESETS:
            if (!playing) cur_pos = clampu((int32_t)cur_pos + arg, 0, S.norder - 1u);
            break;
        case HB_ENC_KNOB1:                 /* the cell's note */
            if (!editing) { say("REC: EDIT"); break; }
            undo_knob();
            if (!c->note || c->note == SONG_NOTE_OFF) { c->note = (uint8_t)last_note; c->ins = (uint8_t)pen_ins; }
            else c->note = (uint8_t)clampu((int32_t)c->note + arg, 1, 96);
            last_note = c->note;
            poke_cell(cur_pos, cur_row, cur_ch);
            break;
        case HB_ENC_KNOB2:                 /* the instrument: the pen, and the cell's when editing */
            next_ins(arg > 0 ? 1 : -1);
            if (editing && c->note && c->note != SONG_NOTE_OFF) { undo_knob(); c->ins = (uint8_t)pen_ins; poke_cell(cur_pos, cur_row, cur_ch); }
            break;
        case HB_ENC_KNOB3:
            if (!editing) { say("REC: EDIT"); break; }
            undo_knob();
            c->vol = (uint8_t)clampu((int32_t)c->vol + arg, 0, 15);
            poke_cell(cur_pos, cur_row, cur_ch);
            break;
        case HB_ENC_KNOB4: {
            uint32_t p;
            if (!editing) { say("REC: EDIT"); break; }
            undo_knob();
            p = clampu((int32_t)S.order[cur_pos] + arg, 0, SONG_MAX_PAT - 1u);
            if (p >= S.npat) S.npat = (uint8_t)(p + 1u);
            S.order[cur_pos] = (uint8_t)p;
            poke_song();
            break;
        }
        default: break;
        }
    } else if (page == PG_SONG) {
        switch (id) {
        case HB_ENC_SELECT:
        case HB_ENC_PRESETS:
            if (!playing) cur_pos = clampu((int32_t)cur_pos + arg, 0, S.norder - 1u);
            break;
        case HB_ENC_KNOB1: {
            uint32_t p = clampu((int32_t)S.order[cur_pos] + arg, 0, SONG_MAX_PAT - 1u);
            undo_knob();
            if (p >= S.npat) S.npat = (uint8_t)(p + 1u);
            S.order[cur_pos] = (uint8_t)p;
            poke_song();
            break;
        }
        case HB_ENC_KNOB2:
            undo_knob();
            S.loop = (uint8_t)clampu((int32_t)S.loop + arg, 0, S.norder - 1u);
            poke_song();
            break;
        default: break;
        }
    } else if (page == PG_INS) {
        switch (id) {
        case HB_ENC_PRESETS:
            ins_cur = (uint32_t)(((int32_t)ins_cur - 1 + arg % 15 + 15) % 15) + 1u;
            ins_step = 0;
            break;
        case HB_ENC_SELECT:
            ins_step = clampu((int32_t)ins_step + arg, 0, (in->used ? in->len : 1u) - 1u);
            break;
        case HB_ENC_KNOB1:
            undo_knob(); ins_touch();
            if (ins_step >= in->len) ins_step = in->len - 1u;
            in->vols[ins_step] = (uint8_t)clampu((int32_t)in->vols[ins_step] + arg, 0, 15);
            poke_ins(ins_cur);
            break;
        case HB_ENC_KNOB2: {
            uint32_t old;
            undo_knob(); ins_touch();
            old = in->len;
            in->len = (uint8_t)clampu((int32_t)in->len + arg, 1, SONG_MAX_VOLS);
            while (old < in->len) { in->vols[old] = in->vols[old - 1u]; old++; }   /* new frames hold the last */
            if (in->loop != 0xFF && in->loop >= in->len) in->loop = (uint8_t)(in->len - 1u);
            if (ins_step >= in->len) ins_step = in->len - 1u;
            poke_ins(ins_cur);
            break;
        }
        case HB_ENC_KNOB3: {               /* the loop: off, then frame 1 .. len */
            int32_t l = in->loop == 0xFF ? -1 : (int32_t)in->loop;
            undo_knob(); ins_touch();
            l += arg;
            in->loop = l < 0 ? 0xFF : (uint8_t)clampu(l, 0, in->len - 1u);
            poke_ins(ins_cur);
            break;
        }
        case HB_ENC_KNOB4:
            undo_knob(); ins_touch();
            in->noise = (uint8_t)clampu((int32_t)in->noise + arg, 0, 31);
            poke_ins(ins_cur);
            break;
        default: break;
        }
    } else {
        switch (id) {
        case HB_ENC_KNOB1: undo_knob(); S.speed = (uint8_t)clampu((int32_t)S.speed + arg, 1, 31); poke_song(); break;
        case HB_ENC_KNOB2:
            undo_knob();
            S.rows = (uint8_t)clampu((int32_t)S.rows + arg, 1, SONG_MAX_ROWS);
            if (cur_row >= S.rows) cur_row = S.rows - 1u;
            poke_song();
            break;
        case HB_ENC_KNOB3: {           /* OUT: the AY's three stereo choices, or the 48K's speaker */
            uint32_t was_beep = BEEP;
            out_mode = (uint32_t)(((int32_t)out_mode + arg % 4 + 4) % 4);
            set_player();
            if (was_beep != BEEP) {    /* another chip: another player in the machine */
                playing = 0;
                machine_load();
            } else {
                ay_set_stereo(&M.ay, (int)stereo);
            }
            settings_save();
            break;
        }
        case HB_ENC_KNOB4:
            loop_mode = !loop_mode;
            M.mem[img16(CODE_ADDR + 0x1Cu)] = (uint8_t)loop_mode;
            settings_save();
            break;
        default: break;
        }
    }
    gen++;
}

static void tap(uint32_t id)           /* a button let go before HOLD_MS, nothing else touched meanwhile */
{
    song_cell_t *c;
    switch (id) {
    case HB_BTN_HOME: page = PG_PAT; break;
    case HB_BTN_SEQ: page = page == PG_SONG ? PG_PAT : PG_SONG; break;
    case HB_BTN_EDIT:
        if (page != PG_INS) { ins_cur = pen_ins; ins_step = 0; }
        page = page == PG_INS ? PG_PAT : PG_INS;
        break;
    case HB_BTN_GLO: page = page == PG_OPT ? PG_PAT : PG_OPT; break;
    case HB_BTN_REC: editing = !editing; break;
    case HB_BTN_SAVE: save_flash(0); break;
    case HB_BTN_ARP:
        if (page == PG_PAT && editing) {
            c = cell(cur_pos, edit_row(), cur_ch);
            undo_push();
            c->note = c->ins = c->vol = 0;
            poke_cell(cur_pos, edit_row(), cur_ch);
        } else if (page == PG_SONG) delete_position();
        else if (page == PG_OPT) asking = 1;
        else if (page == PG_INS) {     /* the instrument to the speaker, or back to the AY */
            uint32_t was = hybrid_on, was_playing = playing;
            undo_push(); ins_touch();
            S.ins[ins_cur].beeper ^= 1u;
            poke_ins(ins_cur);
            set_player();
            if (was != hybrid_on) {    /* another player: the machine again, playing on if it played */
                playing = 0;
                machine_load();
                playing = was_playing;
            }
        }
        break;
    default: break;
    }
    gen++;
}

static void press(uint32_t id)         /* buttons that act at once */
{
    song_cell_t *c;
    if (asking) {
        if (id == HB_BTN_OCT_UP) { asking = 0; new_song(); }
        else if (id == HB_BTN_OCT_DOWN) asking = 0;
        gen++;
        return;
    }
    if ((id == HB_BTN_OCT_DOWN || id == HB_BTN_OCT_UP) && btn_down[HB_BTN_EDIT]) {
        btn_combo[HB_BTN_EDIT] = 1;
        undo(id == HB_BTN_OCT_UP);
        return;
    }
    switch (id) {
    case HB_BTN_PLAY: play_toggle(); break;
    case HB_BTN_OCT_DOWN: if (octave > -3) octave--; break;
    case HB_BTN_OCT_UP: if (octave < 3) octave++; break;
    case HB_BTN_LFO:
        if (page == PG_PAT) { mute ^= 1u << cur_ch; M.ay.mute = (uint8_t)mute; }
        break;
    case HB_BTN_ENV:
        if (page == PG_PAT && editing) {
            c = cell(cur_pos, edit_row(), cur_ch);
            undo_push();
            c->note = SONG_NOTE_OFF; c->ins = c->vol = 0;
            poke_cell(cur_pos, edit_row(), cur_ch);
        } else if (page == PG_SONG) clone_position();
        else if (page == PG_INS) { undo_push(); ins_touch(); S.ins[ins_cur].noise_on ^= 1u; poke_ins(ins_cur); }
        break;
    case HB_BTN_SEL:
        if (page == PG_SONG) insert_position(S.order[cur_pos]);
        else if (page == PG_INS) { undo_push(); ins_touch(); S.ins[ins_cur].tone ^= 1u; poke_ins(ins_cur); }
        break;
    default: break;
    }
    gen++;
}

static int has_hold(uint32_t id)       /* buttons whose meaning waits for the release */
{
    return id == HB_BTN_HOME || id == HB_BTN_SEQ || id == HB_BTN_EDIT || id == HB_BTN_GLO || id == HB_BTN_REC ||
           id == HB_BTN_SAVE || id == HB_BTN_ARP;
}

static void ui(uint32_t ev, int32_t arg)
{
    uint32_t kind = HB_EV_KIND(ev), id = HB_EV_ID(ev), now = H->ms();
    if (tape_page) {                   /* the loading page: SAVE stops the tape, a button after it goes back */
        if (kind == HB_EV_BTN_DOWN) {
            if (taping && id == HB_BTN_SAVE) taping = 0;
            else if (!taping) tape_page = 0;
            btn_down[HB_BTN_SAVE] = 0;
            gen++;
        }
        return;
    }
    if (kind == HB_EV_KEY_DOWN || kind == HB_EV_KEY_UP) {
        int32_t midi = (int32_t)KEY0_MIDI + (int32_t)id + 12 * octave;
        if (midi > 0) key_note((uint32_t)midi, kind == HB_EV_KEY_DOWN);
        return;
    }
    if (kind == HB_EV_ENC) { enc(id, arg); return; }
    if (id >= 18u) return;
    if (kind == HB_EV_BTN_DOWN) {
        uint32_t k;
        for (k = 0; k < 18u; k++) if (btn_down[k]) btn_combo[k] = 1;   /* a second button: a combination */
        btn_down[id] = 1;
        btn_combo[id] = 0;
        btn_ms[id] = now;
        if (!has_hold(id)) press(id);
        return;
    }
    if (kind == HB_EV_BTN_UP && btn_down[id]) {
        uint32_t held = now - btn_ms[id], combo = btn_combo[id];
        btn_down[id] = 0;
        if (!has_hold(id) || combo) { gen++; return; }
        if (id == HB_BTN_SAVE && held >= TAPE_HOLD_MS) tape_start();
        else if (held < HOLD_MS || id == HB_BTN_REC || id == HB_BTN_HOME) tap(id);
        gen++;
    }
}

static void note(uint32_t ch, uint32_t key, uint32_t vel) { (void)ch; key_note(key, vel != 0); }   /* MIDI in */
static void cc(uint32_t ch, uint32_t num, uint32_t val) { (void)ch; (void)num; (void)val; }

/* ------------------------------------------------------------------ files from the computer */

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static int image_ok(const uint8_t *p, uint32_t n)
{
    return n > 0x20 && n <= 0x8000 && p[0] == 0xC3 && p[0x0C] == 'Z' && p[0x0D] == 'X' &&
           (p[0x0E] == 'S' || p[0x0E] == 'B' || p[0x0E] == 'H') && p[0x0F] == '0';
}

static int data(const uint8_t *p, uint32_t n)
{
    uint32_t at, len, k;
    if (!n) return 1;
    switch (p[0]) {
    case HB_FILE_BEGIN:
        if (n < 9) return 2;
        up_size = rd32(p + 1);
        up_got = 0;
        return up_size > sizeof upload ? 3 : 0;
    case HB_FILE_DATA:
        if (n < 5) return 2;
        at = rd32(p + 1);
        len = n - 5u;
        if (at + len > up_size) return 4;
        for (k = 0; k < len; k++) upload[at + k] = p[5 + k];
        if (at + len > up_got) up_got = at + len;
        return 0;
    case HB_FILE_END:
        if (up_got != up_size) return 5;
        if (!image_ok(upload, up_size)) return 6;
        if (song_decode(&loaded, upload, up_size, CODE_ADDR, (uint16_t)(upload[0x10] | upload[0x11] << 8))) return 8;
        if (!loaded.ins[1].used) return 9;
        playing = 0;
        AUD.on = 0;
        S = loaded;
        cur_pos = cur_row = 0;
        if (!S.ins[pen_ins].used) pen_ins = 1;
        set_player();
        machine_load();
        playing = 1;
        changed();
        H->log("zxtrack: song received");
        return 0;
    default:
        return 7;
    }
}

/* ------------------------------------------------------------------ life */

static int init(const hb_host_t *h)
{
    int n;
    H = h;
    if (!image_ok(SONG_IMAGE, sizeof SONG_IMAGE)) {
        H->log("zxtrack: bad built-in image");
        return 1;
    }
    {
        settings_t st;
        if (H->load(&st, sizeof st) == 0 && st.magic == 0x5A) {
            out_mode = st.out_mode < 4u ? st.out_mode : 0u;
            loop_mode = st.loop_mode ? 1u : 0u;
            octave = st.octave <= 6u ? (int32_t)st.octave - 3 : 0;
        }
    }
    PLY = SONG_IMAGE;
    song_at = img16(CODE_ADDR + 0x10u);    /* (the built-in song is in the AY image) */
    player_len = song_at - CODE_ADDR;
    playing = taping = tape_page = 0;
    editing = asking = 0;
    page = PG_PAT;
    AUD.on = 0;
    n = HB_HOST_HAS(H, bank_load_n) ? H->bank_load_n(BANK_SONG, imgbuf, sizeof imgbuf) : -1;
    if (n <= 0 || song_decode(&S, imgbuf, (uint32_t)n, song_at, song_at) || !S.ins[1].used) {
        if (song_decode(&S, SONG_IMAGE, sizeof SONG_IMAGE, CODE_ADDR, song_at)) {
            H->log("zxtrack: bad built-in song");
            return 1;
        }
    }
    set_player();
    machine_load();
    dirty = 0;
    H->log("zxtrack: ready");
    return 0;
}

static void release(void)
{
    playing = 0;
    taping = 0;
    AUD.on = 0;
}

HB_DESC = {HB_ABI, "ZX TRACK", init, release, note, cc, render, ui, draw, 0, 0, HB_F_PANEL | HB_F_DATA, 0, data};
