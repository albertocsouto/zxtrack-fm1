/* zxtool: the prototype's host side.
 *
 *   zxtool play CODE.bin [--frames N] [--wav OUT.wav] [--regs OUT.txt] [--stereo abc|acb|mono] [--chunk N]
 *       Loads the code block at 0x8000 and runs it from 0x8000 on the emulated Spectrum 128.
 *   zxtool tap CODE.bin -o OUT.tap [--name NAME]
 *       A .tap with a BASIC loader (CLEAR 32767: LOAD "" CODE: RANDOMIZE USR 32768) and the code.
 *   zxtool tapewav IN.tap -o OUT.wav
 *       The tape as audio, for a real Spectrum's EAR socket.
 *   zxtool tapecheck IN.tap IN.wav
 *       Decodes the audio back into blocks (by pulse widths, as the ROM does) and compares them.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/zxm.h"
#include "../core/tape.h"
#include "../core/song.h"

#define RATE 44100u
#define CODE_ADDR 0x8000u

static uint8_t *read_file(const char *path, uint32_t *len)
{
    FILE *f = fopen(path, "rb");
    uint8_t *buf;
    long n;
    if (!f) { perror(path); exit(1); }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = malloc((size_t)n + 1);
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) { fprintf(stderr, "%s: read error\n", path); exit(1); }
    fclose(f);
    *len = (uint32_t)n;
    return buf;
}

static void put16(FILE *f, uint32_t v) { fputc((int)(v & 0xFF), f); fputc((int)((v >> 8) & 0xFF), f); }
static void put32(FILE *f, uint32_t v) { put16(f, v & 0xFFFF); put16(f, v >> 16); }

static void write_wav(const char *path, const int16_t *s, uint32_t frames, uint32_t channels)
{
    FILE *f = fopen(path, "wb");
    uint32_t bytes = frames * channels * 2u, i;
    if (!f) { perror(path); exit(1); }
    fwrite("RIFF", 1, 4, f); put32(f, 36 + bytes); fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16); put16(f, 1); put16(f, channels); put32(f, RATE); put32(f, RATE * channels * 2u);
    put16(f, channels * 2u); put16(f, 16);
    fwrite("data", 1, 4, f); put32(f, bytes);
    for (i = 0; i < frames * channels; i++) put16(f, (uint16_t)s[i]);
    fclose(f);
}

static int16_t *read_wav_mono(const char *path, uint32_t *frames)
{
    uint32_t len, i, ch, n;
    uint8_t *b = read_file(path, &len);
    int16_t *out;
    if (len < 44 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) { fprintf(stderr, "%s: not a WAV\n", path); exit(1); }
    ch = b[22] | (b[23] << 8);
    n = (len - 44) / (2u * ch);
    out = malloc(n * sizeof *out);
    for (i = 0; i < n; i++) out[i] = (int16_t)(b[44 + 2 * ch * i] | (b[45 + 2 * ch * i] << 8));
    free(b);
    *frames = n;
    return out;
}

static const char *arg_value(int argc, char **argv, const char *name, const char *def)
{
    int i;
    for (i = 0; i < argc - 1; i++)
        if (!strcmp(argv[i], name)) return argv[i + 1];
    return def;
}

/* ------------------------------------------------------------------ play */

static FILE *regs_out;

static void log_ay(void *ctx, uint32_t frame, uint32_t t, uint8_t reg, uint8_t v)
{
    (void)ctx; (void)t;
    fprintf(regs_out, "%u %u %u\n", frame, reg, v);
}

static int cmd_play(int argc, char **argv)
{
    uint32_t len, frames = (uint32_t)atoi(arg_value(argc, argv, "--frames", "500")), f, total = 0;
    const char *wav = arg_value(argc, argv, "--wav", NULL);
    const char *regs = arg_value(argc, argv, "--regs", NULL);
    const char *st = arg_value(argc, argv, "--stereo", "abc");
    int stereo = !strcmp(st, "mono") ? AY_MONO : !strcmp(st, "acb") ? AY_STEREO_ACB : AY_STEREO_ABC;
    uint8_t *code = read_file(argv[2], &len);
    static zxm_t m;
    int16_t *audio = malloc((size_t)(frames + 1) * 900u * 2u * sizeof(int16_t));

    zxm_init(&m, RATE, stereo);
    if (regs) {
        regs_out = fopen(regs, "w");
        if (!regs_out) { perror(regs); return 1; }
        m.ay_hook = log_ay;
    }
    if (len > 0x10 && !memcmp(code + 0x0C, "ZXB0", 4)) zxm_set_model(&m, ZXM_48K);   /* the beeper player: a 48K */
    zxm_load(&m, CODE_ADDR, code, len);
    zxm_start(&m, CODE_ADDR, 0x7FFE);
    {
        uint32_t busy_max = 0, busy_max_at = 0, last_key = ~0u;
        const char *trace_path = arg_value(argc, argv, "--trace-rows", NULL);
        FILE *trace = trace_path ? fopen(trace_path, "w") : NULL;
        uint64_t busy_sum = 0;
        uint32_t chunk = (uint32_t)atoi(arg_value(argc, argv, "--chunk", "0"));   /* 0: frame by frame */
        for (f = 0; f < frames; f++) {
            if (chunk) {                    /* the same frames, in pieces of `chunk` samples */
                uint32_t left = zxm_next_frame_samples(&m);
                while (left) {
                    uint32_t k = left < chunk ? left : chunk;
                    zxm_render(&m, audio + 2 * total, k);
                    total += k;
                    left -= k;
                }
            } else {
                total += zxm_run_frame(&m, audio + 2 * total);
            }
            if (trace) {                    /* the row the player shows, when it changes */
                uint16_t ap = (uint16_t)(code[0x12] | code[0x13] << 8), ar = (uint16_t)(code[0x16] | code[0x17] << 8);
                uint32_t key = (uint32_t)m.mem[ap] << 8 | m.mem[ar];
                if (key != last_key) { fprintf(trace, "%u %u %u\n", f, m.mem[ap], m.mem[ar]); last_key = key; }
            }
            if (f > 0) {                    /* frame 0 is the init */
                busy_sum += m.busy_t;
                if (m.busy_t > busy_max) { busy_max = m.busy_t; busy_max_at = f; }
            }
        }
        if (trace) fclose(trace);
        if (frames > 1 && m.ay_on)
            printf("Z80 work per frame: average %llu T, max %u T (frame %u), %.1f%% of a %u T frame at most\n",
                   (unsigned long long)(busy_sum / (frames - 1)), busy_max, busy_max_at, 100.0 * busy_max / ZXM_FRAME_T, ZXM_FRAME_T);
    }
    if (regs_out) fclose(regs_out);
    if (wav) write_wav(wav, audio, total, 2);
    printf("played %u frames (%.2f s)%s%s\n", frames, total / (double)RATE, wav ? " -> " : "", wav ? wav : "");
    return 0;
}

/* ------------------------------------------------------------------ tap */

static int cmd_tap(int argc, char **argv)
{
    uint32_t len, n;
    const char *out = arg_value(argc, argv, "-o", NULL);
    const char *name = arg_value(argc, argv, "--name", "zxsong");
    uint8_t *code = read_file(argv[2], &len), *tap;
    FILE *f;
    if (!out) { fprintf(stderr, "tap: -o OUT.tap is required\n"); return 1; }
    if (len > 0x8000u) { fprintf(stderr, "tap: the code does not fit above 0x8000\n"); return 1; }
    tap = malloc(len + 128u);
    n = tap_build(tap, name, code, (uint16_t)len, CODE_ADDR);
    f = fopen(out, "wb");
    if (!f) { perror(out); return 1; }
    fwrite(tap, 1, n, f);
    fclose(f);
    printf("%s: %u bytes (loader + %u bytes of code at %u)\n", out, n, len, CODE_ADDR);
    return 0;
}

static int cmd_tapewav(int argc, char **argv)
{
    uint32_t len, cap, n = 0, got;
    const char *out = arg_value(argc, argv, "-o", NULL);
    uint8_t *tap = read_file(argv[2], &len);
    tape_t t;
    int16_t *audio;
    if (!out) { fprintf(stderr, "tapewav: -o OUT.wav is required\n"); return 1; }
    cap = RATE * 600u;
    audio = malloc(cap * sizeof *audio);
    tape_init(&t, tap, len, RATE);
    while ((got = tape_render(&t, audio + n, cap - n < 4096 ? cap - n : 4096)) > 0) {
        n += got;
        if (n >= cap) break;
    }
    write_wav(out, audio, n, 1);
    printf("%s: %.1f s of tape\n", out, n / (double)RATE);
    return 0;
}

/* Decodes pulses the way the ROM's LD-BYTES does (by length), independently of tape.c. */
static int cmd_tapecheck(int argc, char **argv)
{
    uint32_t len, nsmp, i, at = 0, blocks = 0, errors = 0;
    uint8_t *tap = read_file(argv[2], &len);
    int16_t *s = read_wav_mono(argv[3], &nsmp);
    uint32_t *pulse = malloc(nsmp * sizeof *pulse), np = 0, last = 0, p = 0;
    (void)argc;
    /* Pulse lengths in T-states (3.5 MHz), from edge to edge; silence ends a pulse train. */
    for (i = 1; i < nsmp; i++) {
        int edge = (s[i] > 0) != (s[i - 1] > 0) || (s[i] == 0) != (s[i - 1] == 0);
        if (edge) {
            pulse[np++] = (uint32_t)((uint64_t)(i - last) * 3500000u / RATE);
            last = i;
        }
    }
    while (p < np) {
        uint32_t pilots = 0, blen, k, bit, byte;
        uint8_t got[70000];
        uint32_t n = 0;
        while (p < np && pulse[p] > 1800 && pulse[p] < 2600) { pilots++; p++; }
        if (pilots < 1000) { p++; continue; }
        if (p + 1 >= np || pulse[p] > 1100 || pulse[p + 1] > 1100) { printf("block %u: no sync\n", blocks); errors++; break; }
        p += 2;
        for (;;) {
            byte = 0;
            for (bit = 0; bit < 8; bit++) {
                uint32_t a, b;
                if (p + 1 >= np) goto done;
                a = pulse[p]; b = pulse[p + 1];
                if (a > 2400 || b > 2400) goto done;
                byte = byte << 1 | (a + b > 2 * 1280 ? 1u : 0u);
                p += 2;
            }
            got[n++] = (uint8_t)byte;
        }
done:
        if (at + 2u > len) { printf("extra block %u in the audio\n", blocks); errors++; break; }
        blen = tap[at] | (tap[at + 1] << 8);
        if (n != blen) { printf("block %u: %u bytes decoded, %u expected\n", blocks, n, blen); errors++; }
        for (k = 0; k < n && k < blen; k++)
            if (got[k] != tap[at + 2 + k]) { printf("block %u: byte %u differs\n", blocks, k); errors++; break; }
        printf("block %u: %u pilot pulses, %u bytes, flag 0x%02X %s\n", blocks, pilots, n, n ? got[0] : 0,
               (n == blen && k == n) ? "ok" : "MISMATCH");
        at += 2u + blen;
        blocks++;
    }
    if (at != len) { printf("the audio ends before the tap does\n"); errors++; }
    printf("%s\n", errors ? "tapecheck FAILED" : "tapecheck ok");
    return errors ? 1 : 0;
}

/* The song of an image, decoded and encoded again: the same bytes as tools/zxsong.py wrote, else a bug. */
static int cmd_recode(int argc, char **argv)
{
    uint32_t len, n, k, at;
    uint8_t *img = read_file(argv[2], &len), out[65536];
    static song_t s;
    int r;
    (void)argc;
    at = img[0x10] | img[0x11] << 8;
    if ((r = song_decode(&s, img, len, CODE_ADDR, (uint16_t)at))) { printf("recode: decode failed (%d)\n", r); return 1; }
    n = song_encode(&s, out, sizeof out, (uint16_t)at, 0);
    if (n != len - (at - CODE_ADDR)) { printf("recode: %u bytes, the image has %u\n", n, len - (at - CODE_ADDR)); return 1; }
    for (k = 0; k < n; k++)
        if (out[k] != img[at - CODE_ADDR + k]) { printf("recode: byte %u differs\n", k); return 1; }
    n = song_encode(&s, out, sizeof out, (uint16_t)at, 1);
    printf("recode: the song decodes and encodes to the same %u bytes (live layout %u bytes)\n", len - (at - CODE_ADDR), n);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 3 && !strcmp(argv[1], "recode")) return cmd_recode(argc, argv);
    if (argc >= 3 && !strcmp(argv[1], "play")) return cmd_play(argc, argv);
    if (argc >= 3 && !strcmp(argv[1], "tap")) return cmd_tap(argc, argv);
    if (argc >= 3 && !strcmp(argv[1], "tapewav")) return cmd_tapewav(argc, argv);
    if (argc >= 4 && !strcmp(argv[1], "tapecheck")) return cmd_tapecheck(argc, argv);
    fprintf(stderr, "usage: zxtool play|tap|tapewav|tapecheck ... (see host/zxtool.c)\n");
    return 2;
}
