/* fakedock: runs a fm1-dock module on the computer through the real hb_module.h interface, as fm1-dock
 * calls it on the FM-1 (render() in 256-frame blocks, draw() in the main loop, ui() events, data() for
 * files), so the module can be tested without the chip or its toolchain.
 *
 *   fakedock [--seconds S] [--wav OUT.wav] [--screen OUT.txt] [--shot MS]... [--send FILE] [--no-play]
 *            [--stop MS] [--save MS] [--compare REF.wav] [--compare-mono REF.wav [--compare-from MS]] [--banks FILE]
 *            [--events MS:KIND:ID[:ARG],...]   KIND: btn (press), hold (press ARG ms), key (MIDI note ID,
 *                                              released after 120 ms), enc (encoder ID, ARG clicks)
 *
 * The screen is kept as text (8 x 16 px cells), the way the module's text() calls lay it out. Timing on
 * the computer says nothing of the FM-1's: the module's own CPU line is for the real chip.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "hb_module.h"

extern const hb_module_t hb_module;

#define RATE 44100u
#define BLOCK 256u
#define COLS 30
#define LINES 15

static uint64_t sim_frames;                 /* audio frames rendered: the simulated clock */
static char grid[LINES][COLS + 1];
static uint8_t leds[64];
static uint8_t settings[240];
static uint32_t settings_n;
static uint32_t rng = 12345;

static uint32_t h_ms(void) { return (uint32_t)(sim_frames * 1000u / RATE); }
static uint32_t h_ticks(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 24000000u + (uint64_t)ts.tv_nsec * 24u / 1000u);
}
static void h_log(const char *s) { fprintf(stderr, "[%6u ms] log: %s\n", h_ms(), s); }
static void h_log_u32(const char *s, uint32_t v) { fprintf(stderr, "[%6u ms] log: %s%08X\n", h_ms(), s, v); }

static void h_fill(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c)
{
    int32_t r, col;
    (void)c;
    for (r = 0; r < LINES; r++)
        for (col = 0; col < COLS; col++) {
            int32_t cx = col * 8, cy = r * 16 + 8;   /* a cell's sample point */
            if (cx >= x && cx < x + w && cy >= y && cy < y + h)
                grid[r][col] = ' ';
        }
}

static void h_text(int32_t x, int32_t y, int32_t w, uint32_t big, const char *s, uint16_t fg, uint32_t center)
{
    int32_t cw = big ? 16 : 8, len = (int32_t)strlen(s), r = (y + 7) / 16, col, i;   /* the line whose sample point (16 r + 8) the text covers */
    (void)fg;
    if (center) x += (w - len * cw) / 2;
    col = (x + 4) / 8;
    if (r < 0 || r >= LINES) return;
    for (i = 0; i < len && col + i * (cw / 8) < COLS; i++)
        if (col + i * (cw / 8) >= 0) grid[r][col + i * (cw / 8)] = s[i];
}

/* The canvas: its texts are kept and laid on the grid where it is blitted. */
static int32_t cv_w, cv_h, cv_n;
static struct { int32_t x, y; char s[32]; } cv_ops[96];
static void h_cv_begin(int32_t w, int32_t h, uint16_t bg) { (void)bg; cv_w = w; cv_h = h; cv_n = 0; }
static void h_cv_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
static void h_cv_line(int32_t a, int32_t b, int32_t c, int32_t d, uint16_t e) { (void)a; (void)b; (void)c; (void)d; (void)e; }
static void h_cv_pixel(int32_t x, int32_t y, uint16_t c) { (void)x; (void)y; (void)c; }
static void h_cv_text(int32_t x, int32_t y, uint32_t big, const char *s, uint16_t fg)
{
    (void)big; (void)fg;
    if (cv_n < 96) { cv_ops[cv_n].x = x; cv_ops[cv_n].y = y; snprintf(cv_ops[cv_n].s, 32, "%s", s); cv_n++; }
}
static void h_cv_blit(int32_t x, int32_t y)
{
    int32_t k;
    h_fill(x, y, cv_w, cv_h, 0);
    for (k = 0; k < cv_n; k++) h_text(x + cv_ops[k].x, y + cv_ops[k].y, 240, 0, cv_ops[k].s, 0, 0);
}
static void h_led(uint32_t id, uint32_t on)
{
    if (id < sizeof leds && leds[id] != on) {
        leds[id] = (uint8_t)on;
        if (getenv("FAKEDOCK_LEDS")) fprintf(stderr, "[%6u ms] LED %u -> %u\n", h_ms(), id, on);
    }
}
static uint32_t h_rand(void) { rng = rng * 1103515245u + 12345u; return rng; }
static int h_load(void *p, uint32_t n) { if (!settings_n || n > settings_n) return -1; memcpy(p, settings, n); return 0; }
static void h_save(const void *p, uint32_t n) { if (n <= sizeof settings) { memcpy(settings, p, n); settings_n = n; } }
static void h_midi_send(uint32_t st, uint32_t d1, uint32_t d2) { (void)st; (void)d1; (void)d2; }
static uint32_t h_master(void) { return 4096u; }
static void h_blit(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t *px) { (void)x; (void)y; (void)w; (void)h; (void)px; }
static int32_t h_text_w(uint32_t big, const char *s) { return (int32_t)strlen(s) * (big ? 16 : 8); }
static int h_bank_load(void *p, uint32_t n) { (void)p; (void)n; return -1; }
static int h_bank_save(const void *p, uint32_t n) { (void)p; (void)n; return -1; }
static uint32_t h_sense_keys(void) { return 0; }
static int h_key_sense(uint32_t k, hb_key_sense_t *o) { (void)k; (void)o; return -1; }
static void h_sense_set(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { (void)a; (void)b; (void)c; (void)d; }
static uint8_t bank_mem[16][HB_BANK_MAX];
static int32_t bank_len[16] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
static int h_bank_load_n(uint32_t i, void *p, uint32_t n)
{
    if (i >= 16 || bank_len[i] < 0) return -1;
    if (n) memcpy(p, bank_mem[i], n < (uint32_t)bank_len[i] ? n : (uint32_t)bank_len[i]);
    return bank_len[i];
}
static int h_bank_save_n(uint32_t i, const void *p, uint32_t n)
{
    if (i >= 16 || n > HB_BANK_MAX) return -1;
    memcpy(bank_mem[i], p, n); bank_len[i] = (int32_t)n;
    fprintf(stderr, "[%6u ms] bank %u saved: %u bytes\n", h_ms(), i, n);
    return 0;
}
static uint32_t h_bank_free(void) { return 8; }
static int h_c1_run(void (*fn)(uint32_t), uint32_t arg) { (void)fn; (void)arg; return 0; }
static int h_c1_wait(void) { return 0; }
static void h_key_base(uint32_t n) { (void)n; }
static const void *h_pack_find(const char *name, uint32_t *size) { (void)name; (void)size; return 0; }

static const hb_host_t HOST = {
    HB_ABI, sizeof(hb_host_t), h_ms, h_ticks, h_log, h_log_u32, h_fill, h_text, h_cv_begin, h_cv_rect,
    h_cv_line, h_cv_pixel, h_cv_text, h_cv_blit, h_led, h_rand, h_load, h_save, h_midi_send, h_master,
    h_blit, h_text_w, h_bank_load, h_bank_save, h_sense_keys, h_key_sense, h_sense_set, h_bank_load_n,
    h_bank_save_n, h_bank_free, h_c1_run, h_c1_wait, HB_BOARD_FM1, h_key_base, h_pack_find,
};

/* ------------------------------------------------------------------ files */

static void put16(FILE *f, uint32_t v) { fputc((int)(v & 0xFF), f); fputc((int)((v >> 8) & 0xFF), f); }
static void put32(FILE *f, uint32_t v) { put16(f, v & 0xFFFF); put16(f, v >> 16); }

static void write_wav(const char *path, const int16_t *s, uint32_t frames)
{
    FILE *f = fopen(path, "wb");
    uint32_t bytes = frames * 4u, i;
    if (!f) { perror(path); exit(1); }
    fwrite("RIFF", 1, 4, f); put32(f, 36 + bytes); fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16); put16(f, 1); put16(f, 2); put32(f, RATE); put32(f, RATE * 4u); put16(f, 4); put16(f, 16);
    fwrite("data", 1, 4, f); put32(f, bytes);
    for (i = 0; i < frames * 2u; i++) put16(f, (uint16_t)s[i]);
    fclose(f);
}

static uint8_t *read_file(const char *path, uint32_t *len)
{
    FILE *f = fopen(path, "rb");
    uint8_t *b;
    long n;
    if (!f) { perror(path); exit(1); }
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    b = malloc((size_t)n + 1);
    if (fread(b, 1, (size_t)n, f) != (size_t)n) { fprintf(stderr, "%s: read error\n", path); exit(1); }
    fclose(f);
    *len = (uint32_t)n;
    return b;
}

static void le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

/* As tools/dock.py send does: BEGIN, DATA chunks, END, each one data() call of at most HB_DATA_MAX bytes. */
static int send_file(const char *path)
{
    uint32_t len, at = 0;
    uint8_t *b = read_file(path, &len), frame[HB_DATA_MAX];
    int r;
    if (!(hb_module.flags & HB_F_DATA) || !hb_module.data) { fprintf(stderr, "the module takes no files\n"); return -1; }
    frame[0] = HB_FILE_BEGIN; le32(frame + 1, len); le32(frame + 5, 0);
    if ((r = hb_module.data(frame, 9))) return r;
    while (at < len) {
        uint32_t n = len - at > HB_DATA_MAX - 5u ? HB_DATA_MAX - 5u : len - at;
        frame[0] = HB_FILE_DATA; le32(frame + 1, at);
        memcpy(frame + 5, b + at, n);
        if ((r = hb_module.data(frame, 5 + n))) return r;
        at += n;
    }
    frame[0] = HB_FILE_END;
    r = hb_module.data(frame, 1);
    free(b);
    return r;
}

/* scripted events */
typedef struct { uint32_t ms; char kind; uint32_t id; int32_t arg; int done; } event_t;
static event_t events[256];
static int nevents;
static void parse_events(const char *s)
{
    while (s && *s && nevents < 256) {
        event_t *e = &events[nevents];
        char kind[8] = {0};
        int got = sscanf(s, "%u:%7[a-z]:%u:%d", &e->ms, kind, &e->id, &e->arg);
        if (got < 3) { fprintf(stderr, "bad event near: %s\n", s); exit(2); }
        if (got < 4) e->arg = 0;
        e->kind = kind[0] == 'h' ? 'h' : kind[0];
        nevents++;
        s = strchr(s, ',');
        if (s) s++;
    }
}
static void run_events(void)
{
    int k;
    uint32_t now = h_ms();
    for (k = 0; k < nevents; k++) {
        event_t *e = &events[k];
        if (e->done == 2 || now < e->ms) continue;
        if (e->done == 1) {                     /* the release of a hold or a key */
            uint32_t up = e->ms + (e->kind == 'k' ? 120u : (uint32_t)e->arg);
            if (now < up) continue;
            if (e->kind == 'k' && (hb_module.flags & HB_F_PANEL)) hb_module.ui(HB_EV_KEY_UP | (e->id - 53u), 0);
            else if (e->kind == 'k') hb_module.note(0, e->id, 0);
            else hb_module.ui(HB_EV_BTN_UP | e->id, 0);
            e->done = 2;
            continue;
        }
        switch (e->kind) {
        case 'b': hb_module.ui(HB_EV_BTN_DOWN | e->id, 0); hb_module.ui(HB_EV_BTN_UP | e->id, 0); e->done = 2; break;
        case 'h': hb_module.ui(HB_EV_BTN_DOWN | e->id, 0); e->done = 1; break;
        case 'k':                               /* a panel module gets keys k = 0 (F3) .. 26; else note() */
            if (hb_module.flags & HB_F_PANEL) hb_module.ui(HB_EV_KEY_DOWN | (e->id - 53u), 100);
            else hb_module.note(0, e->id, 100);
            e->done = 1;
            break;
        case 'e': hb_module.ui(HB_EV_ENC | e->id, e->arg); e->done = 2; break;
        default: e->done = 2; break;
        }
    }
}

static void dump_screen(FILE *f)
{
    int r;
    fprintf(f, "---- %u ms ----\n", h_ms());
    for (r = 0; r < LINES; r++) {
        int end = COLS;
        while (end > 0 && grid[r][end - 1] == ' ') end--;
        fprintf(f, "|%.*s%*s|\n", end, grid[r], COLS - end, "");
    }
}

static const char *arg(int argc, char **argv, const char *name, const char *def)
{
    int i;
    for (i = 1; i < argc - 1; i++) if (!strcmp(argv[i], name)) return argv[i + 1];
    return def;
}
static int flag(int argc, char **argv, const char *name)
{
    int i;
    for (i = 1; i < argc; i++) if (!strcmp(argv[i], name)) return 1;
    return 0;
}

int main(int argc, char **argv)
{
    double seconds = atof(arg(argc, argv, "--seconds", "5"));
    const char *wav = arg(argc, argv, "--wav", NULL), *screen = arg(argc, argv, "--screen", NULL);
    const char *send = arg(argc, argv, "--send", NULL), *ref = arg(argc, argv, "--compare", NULL);
    long stop_ms = atol(arg(argc, argv, "--stop", "-1")), save_ms = atol(arg(argc, argv, "--save", "-1"));
    const char *ref_mono = arg(argc, argv, "--compare-mono", NULL);
    uint32_t total = (uint32_t)(seconds * RATE) / BLOCK * BLOCK, blocks = total / BLOCK, b, i;
    int16_t *audio = calloc((size_t)total * 2u, sizeof(int16_t));
    long shots[16];
    int nshots = 0, k, stopped = 0;
    FILE *sf = NULL;
    uint32_t next_draw = 0, worst = 0;
    uint64_t sum = 0;

    for (k = 1; k < argc - 1 && nshots < 16; k++)
        if (!strcmp(argv[k], "--shot")) shots[nshots++] = atol(argv[k + 1]);
    for (k = 0; k < LINES; k++) { memset(grid[k], ' ', COLS); grid[k][COLS] = 0; }
    if (screen && !(sf = fopen(screen, "w"))) { perror(screen); return 1; }
    parse_events(arg(argc, argv, "--events", NULL));
    {   /* --banks FILE: the flash banks, kept between runs */
        const char *bf = arg(argc, argv, "--banks", NULL);
        FILE *f = bf ? fopen(bf, "rb") : NULL;
        if (f) { if (fread(bank_len, sizeof bank_len, 1, f) != 1 || fread(bank_mem, sizeof bank_mem, 1, f) != 1) fprintf(stderr, "%s: short\n", bf); fclose(f); }
    }

    if (hb_module.abi != HB_ABI) { fprintf(stderr, "module ABI %u, host %u\n", hb_module.abi, HB_ABI); return 1; }
    fprintf(stderr, "module %s, flags %#x\n", hb_module.name, hb_module.flags);
    if (hb_module.init(&HOST)) { fprintf(stderr, "init failed\n"); return 1; }
    hb_module.draw(1);
    if (sf && nshots == 0) dump_screen(sf);
    if (send) {
        int r = send_file(send);
        fprintf(stderr, "send %s: %s (%d)\n", send, r ? "refused" : "taken", r);
        if (r) return 1;
    } else if (!flag(argc, argv, "--no-play")) {
        hb_module.ui(HB_EV_BTN_DOWN | HB_BTN_PLAY, 0);
        hb_module.ui(HB_EV_BTN_UP | HB_BTN_PLAY, 0);
    }

    for (b = 0; b < blocks; b++) {
        int32_t buf[2 * BLOCK];
        struct timespec t0, t1;
        uint32_t us;
        /* the scripted presses, before the block they start in */
        run_events();
        if (!stopped && stop_ms >= 0 && h_ms() >= (uint32_t)stop_ms) {
            hb_module.ui(HB_EV_BTN_DOWN | HB_BTN_PLAY, 0);
            hb_module.ui(HB_EV_BTN_UP | HB_BTN_PLAY, 0);
            stopped = 1;
        }
        if (save_ms >= 0 && h_ms() >= (uint32_t)save_ms) {
            hb_module.ui(HB_EV_BTN_DOWN | HB_BTN_SAVE, 0);
            hb_module.ui(HB_EV_BTN_UP | HB_BTN_SAVE, 0);
            save_ms = -1;
        }
        memset(buf, 0, sizeof buf);
        clock_gettime(CLOCK_MONOTONIC, &t0);
        hb_module.render(buf, BLOCK);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        us = (uint32_t)((t1.tv_sec - t0.tv_sec) * 1000000 + (t1.tv_nsec - t0.tv_nsec) / 1000);
        sum += us;
        if (us > worst) worst = us;
        for (i = 0; i < 2u * BLOCK; i++) {
            int32_t v = (int32_t)((int64_t)buf[i] * (int32_t)h_master() >> 12);
            audio[2u * b * BLOCK + i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
        sim_frames += BLOCK;
        if (h_ms() >= next_draw) {          /* the main loop draws about 30 times a second */
            hb_module.draw(0);
            next_draw = h_ms() + 33u;
        }
        for (k = 0; k < nshots; k++)
            if (shots[k] >= 0 && h_ms() >= (uint32_t)shots[k]) {
                hb_module.draw(0);
                if (sf) dump_screen(sf);
                shots[k] = -1;
            }
    }
    hb_module.release();
    {
        const char *bf = arg(argc, argv, "--banks", NULL);
        FILE *f = bf ? fopen(bf, "wb") : NULL;
        if (f) { fwrite(bank_len, sizeof bank_len, 1, f); fwrite(bank_mem, sizeof bank_mem, 1, f); fclose(f); }
    }
    if (sf) fclose(sf);
    fprintf(stderr, "%u blocks of %u frames: render %.1f us average, %u us worst on this computer "
            "(a block lasts %.0f us)\n", blocks, BLOCK, blocks ? (double)sum / blocks : 0.0, worst, BLOCK * 1e6 / RATE);
    if (wav) write_wav(wav, audio, total);

    if (ref_mono) {                     /* a mono reference against both sides, from where SAVE started */
        uint32_t rlen, n, diff = 0, start, from = (uint32_t)atol(arg(argc, argv, "--compare-from", "0")), bk = 0;
        uint8_t *r = read_file(ref_mono, &rlen);
        while ((uint32_t)((uint64_t)bk * BLOCK * 1000u / RATE) < from) bk++;   /* the block an event at `from` lands in */
        start = bk * BLOCK;
        const int16_t *rs = (const int16_t *)(r + 44);
        n = (rlen - 44) / 2u;
        if (n > total - start) n = total - start;
        for (i = 0; i < n; i++)
            if (rs[i] != audio[2u * (start + i)] || rs[i] != audio[2u * (start + i) + 1u]) diff++;
        printf("compare with %s: %u frames from %u, %s\n", ref_mono, n, start, diff ? "DIFFERENT" : "identical");
        if (diff) return 1;
    }
    if (ref) {
        uint32_t rlen, n, diff = 0, first = 0;
        uint8_t *r = read_file(ref, &rlen);
        const int16_t *rs = (const int16_t *)(r + 44);
        n = (rlen - 44) / 4u;
        if (n > total) n = total;
        for (i = 0; i < 2u * n; i++)
            if (rs[i] != audio[i]) { if (!diff++) first = i / 2u; }
        printf("compare with %s: %u frames, %s", ref, n, diff ? "DIFFERENT" : "identical\n");
        if (diff) printf(" (%u samples differ, the first at frame %u)\n", diff, first);
        return diff ? 1 : 0;
    }
    return 0;
}
