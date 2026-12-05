/* SPDX-License-Identifier: GPL-3.0-only */
/* ZX TRACK as a firmware of its own, on Dinghy's platform (Felucca / SLOOP's): this file is the whole difference.
 *
 * The tracker itself is fm1/zxtrack/zxtrack.c, unchanged: the same source that runs as an fm1-dock module. It talks to
 * its host through fm1-dock's module interface (hb_module.h): hb_host_t for what it uses (the screen, the clock, the
 * LEDs, its settings and its song in flash), hb_module_t for what it offers (render, ui events, draw, MIDI notes).
 * Here that host is Dinghy's platform.c, as fm1-dock's own host is (fm1-dock is built on Dinghy):
 *
 *   render()       app_audio(), in the audio interrupt (the platform applies MASTER after it, as fm1-dock does)
 *   ui()           the panel's edges: every button (OCT-, OCT+ and HOME too: HB_F_PANEL), the encoders, the keys
 *   note(), cc()   MIDI in from USB and the TRS jack
 *   draw()         the main loop; rows 0..23 are the host's: the name and the load, as fm1-dock's top line
 *   save()/load()  Dinghy's settings sector, written once nothing sounds (fm1-dock: "kept when nothing plays")
 *   bank 1         the song: Dinghy's slot 0, as a fixed-size record (length + bytes), so a load is never short
 *
 * zxtrack.c and core/ are built as their own units (-O2: the Z80 and the AY are the hot path); their .bss goes in the
 * pool (app.ld: the Spectrum's 64 KiB and the song's copies do not fit the 96 KiB of RAM). The update loader, the USB
 * rescue (OCT- at power-on), the flash map and both flash chips are Dinghy's, untouched. */
#include <stdint.h>
#define APP_NAME "ZXTRACK"                      /* the rescue and the crash screens */
#define CV_MAX (240u * 96u)                     /* hb_host_t's canvas: up to 240 x 96 */
#include "platform.c"
#include "hb_module.h"

extern const hb_module_t hb_module;             /* zxtrack.c's descriptor (built with HB_DESC as a plain object) */

#define C_NAME RGB(0, 255, 255)                 /* the top line: the name in the loader screen's colour, bright cyan */
#define C_GREY RGB(120, 120, 120)

/* ---- time, log, random */
static uint32_t h_ms(void) { return fm1_ms; }
static uint32_t h_ticks(void) { return fm1_ticks(); }
static void h_log(const char *s) { (void)s; }
static void h_log_u32(const char *s, uint32_t v) { (void)s; (void)v; }
static uint32_t h_rng = 0x2545F491u;
static uint32_t h_rand(void) { h_rng ^= h_rng << 13; h_rng ^= h_rng >> 17; h_rng ^= h_rng << 5; return h_rng; }

/* ---- the screen (module coordinates are the panel's; ints, as hb_host_t has them) */
static uint32_t u(int32_t v) { return v < 0 ? 0u : (uint32_t)v; }
static void h_fill(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c) { if (w > 0 && h > 0) lcd_fill(u(x), u(y), u(w), u(h), c); }
static void h_text(int32_t x, int32_t y, int32_t w, uint32_t big, const char *s, uint16_t fg, uint32_t center)
{
    draw_text_box(u(x), u(y), u(w), big ? &FONT_L : &FONT_S, s, fg, center ? 1u : 0u);
}
static void h_cv_begin(int32_t w, int32_t h, uint16_t bg) { cv_begin(u(w), u(h), bg); }
static void h_cv_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c) { cv_rect(x, y, w, h, c); }
static void h_cv_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint16_t c) { cv_line(x0, y0, x1, y1, c); }
static void h_cv_pixel(int32_t x, int32_t y, uint16_t c) { cv_pset(x, y, c); }
static void h_cv_text(int32_t x, int32_t y, uint32_t big, const char *s, uint16_t fg) { cv_text(x, y, big ? &FONT_L : &FONT_S, s, fg); }
static void h_cv_blit(int32_t x, int32_t y) { cv_blit(u(x), u(y)); }
static void h_blit(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t *px) { (void)x; (void)y; (void)w; (void)h; (void)px; }
static int32_t h_text_w(uint32_t big, const char *s) { return text_w(big ? &FONT_L : &FONT_S, s); }

/* ---- LEDs: 0 off, 1 lit, 2 the glow; buttons by id, keys HB_LED_KEY(k) = 14 + k (Dinghy's KEY_LED, the same ids) */
static void h_led(uint32_t id, uint32_t on)
{
    fm1_led_key(id, on == 1u);
    fm1_led_key_glow(id, on == 2u);
}

/* ---- the settings record: kept in RAM, written once nothing has sounded for a while (an erase stalls the sound) */
static uint8_t set_buf[240];
static uint32_t set_n, set_pending, set_ms;
static volatile uint32_t sound_ms;              /* the last time the module's sound was not silent (audio ISR) */
static int h_load(void *p, uint32_t n)
{
    if (set_n && n == set_n) {                  /* (one not written yet) */
        uint32_t i;
        for (i = 0; i < n; i++) ((uint8_t *)p)[i] = set_buf[i];
        return 0;
    }
    return settings_load(p, n);
}
static void h_save(const void *p, uint32_t n)
{
    uint32_t i;
    if (n > sizeof set_buf) return;
    for (i = 0; i < n; i++) set_buf[i] = ((const uint8_t *)p)[i];
    set_n = n;
    set_pending = 1;
    set_ms = fm1_ms;
}
static void settings_poll(void)
{
    if (set_pending && fm1_ms - set_ms > 2000u && (fm1_ms - sound_ms > 500u || fm1_ms - set_ms > 30000u)) {
        settings_save(set_buf, set_n);
        set_pending = 0;
    }
}

/* ---- the song (bank 1): Dinghy's slot 0, one fixed-size record */
static struct { uint32_t len; uint8_t data[HB_BANK_MAX]; } song_rec __attribute__((section(".pool")));
static int h_bank_load_n(uint32_t idx, void *p, uint32_t n)
{
    uint32_t i, k;
    if (idx != 1u || slot_load(0, &song_rec, sizeof song_rec) || song_rec.len > HB_BANK_MAX) return -1;
    k = song_rec.len < n ? song_rec.len : n;
    for (i = 0; i < k; i++) ((uint8_t *)p)[i] = song_rec.data[i];
    return (int)song_rec.len;
}
static int h_bank_save_n(uint32_t idx, const void *p, uint32_t n)
{
    uint32_t i;
    if (idx != 1u || n > HB_BANK_MAX) return -1;
    song_rec.len = n;
    for (i = 0; i < n; i++) song_rec.data[i] = ((const uint8_t *)p)[i];
    for (; i < HB_BANK_MAX; i++) song_rec.data[i] = 0;
    return slot_save(0, &song_rec, sizeof song_rec);
}
static int h_bank_load(void *p, uint32_t n) { return h_bank_load_n(1, p, n) < 0 ? -1 : 0; }
static int h_bank_save(const void *p, uint32_t n) { return h_bank_save_n(1, p, n); }
static uint32_t h_bank_free(void) { return 1; }

/* ---- what this host does not have (the module checks for each of them before it uses it) */
static void h_midi_send(uint32_t st, uint32_t d1, uint32_t d2) { midi_send(st, d1, d2); }
static uint32_t h_master(void) { return 4096u; }   /* (the platform applies MASTER after render) */
static uint32_t h_sense_keys(void) { return 0; }
static int h_key_sense(uint32_t k, hb_key_sense_t *o) { (void)k; (void)o; return -1; }
static void h_sense_set(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { (void)a; (void)b; (void)c; (void)d; }
static int h_c1_run(void (*fn)(uint32_t), uint32_t arg) { (void)fn; (void)arg; return 0; }
static int h_c1_wait(void) { return 0; }
static void h_key_base(uint32_t n) { (void)n; }
static const void *h_pack_find(const char *name, uint32_t *size) { (void)name; (void)size; return 0; }

static const hb_host_t HOST = {
    .abi = HB_ABI, .size = sizeof(hb_host_t),
    .ms = h_ms, .ticks = h_ticks, .log = h_log, .log_u32 = h_log_u32,
    .fill = h_fill, .text = h_text,
    .cv_begin = h_cv_begin, .cv_rect = h_cv_rect, .cv_line = h_cv_line, .cv_pixel = h_cv_pixel,
    .cv_text = h_cv_text, .cv_blit = h_cv_blit,
    .led = h_led, .rand = h_rand, .load = h_load, .save = h_save, .midi_send = h_midi_send, .master = h_master,
    .blit = h_blit, .text_w = h_text_w,
    .bank_load = h_bank_load, .bank_save = h_bank_save,
    .sense_keys = h_sense_keys, .key_sense = h_key_sense, .sense_set = h_sense_set,
    .bank_load_n = h_bank_load_n, .bank_save_n = h_bank_save_n, .bank_free = h_bank_free,
    .c1_run = h_c1_run, .c1_wait = h_c1_wait,
    .board = HB_BOARD_FM1, .key_base = h_key_base, .pack_find = h_pack_find,
};

/* ---- the sound: the module renders; the load, as fm1-dock's top line shows it */
static volatile uint32_t ready, load_peak;      /* load_peak: the worst block since the top line read it, per mille */
static void app_audio(int32_t *out, uint32_t n)
{
    uint32_t t0, us, i;
    if (!ready) return;
    t0 = fm1_ticks();
    hb_module.render(out, n);
    us = (fm1_ticks() - t0) / FM1_TICKS_PER_US;
    us = us * 1000u / 5805u;                    /* 256 frames at 44.1 kHz: 5805 us */
    if (us > load_peak) load_peak = us;
    for (i = 0; i < 2u * n; i += 16u)           /* (a coarse look: is anything sounding?) */
        if (out[i] > 8 || out[i] < -8) { sound_ms = fm1_ms; break; }
}

/* ---- the top line, the host's (HB_TOP rows): the name, the version, the load */
static void put_pm(char *s, uint32_t pm)        /* "LOAD 12%" */
{
    uint32_t pc = (pm + 5u) / 10u;
    const char *h = "LOAD ";
    while (*h) *s++ = *h++;
    if (pc > 999u) pc = 999u;
    if (pc >= 100u) *s++ = (char)('0' + pc / 100u);
    if (pc >= 10u) *s++ = (char)('0' + pc / 10u % 10u);
    *s++ = (char)('0' + pc % 10u);
    *s++ = '%';
    *s = 0;
}
static void draw_top(uint32_t pm)
{
    char s[16];
    cv_begin(240, HB_TOP, C_BLACK);
    cv_text(4, 2, &FONT_S, "ZXTRACK", C_NAME);
    cv_text(68, 2, &FONT_S, "v" APP_VER, C_GREY);
    put_pm(s, pm);
    cv_text(236 - text_w(&FONT_S, s), 2, &FONT_S, s, C_GREY);
    cv_rect(0, HB_TOP - 2, 240, 1, RGB(60, 60, 60));
    cv_blit(0, 0);
}

/* ---- the panel and MIDI in, as fm1-dock hands them to a panel module (HB_F_PANEL) */
static void panel(void)
{
    static uint32_t prev_keys;
    uint32_t rel, b = fm1_input_edges(&rel), now = fm1_in.buttons, id, k, e;
    uint32_t keys = fm1_in.notes, pressed = fm1_input_note_edges() | (keys & ~prev_keys), up = prev_keys & ~keys;
    for (id = 0; id < 14u; id++) {              /* a tap shorter than a pass: down, then up */
        uint32_t m = 1u << id;
        if ((b & m) && (rel & m) && (now & m)) { hb_module.ui(HB_EV_BTN_UP | id, 0); hb_module.ui(HB_EV_BTN_DOWN | id, 0); continue; }
        if (b & m) hb_module.ui(HB_EV_BTN_DOWN | id, 0);
        if (rel & m) hb_module.ui(HB_EV_BTN_UP | id, 0);
    }
    for (e = 0; e < 7u; e++) {
        int32_t d = fm1_enc_take(e);
        if (d) hb_module.ui(HB_EV_ENC | e, d);
    }
    for (k = 0; k < 27u; k++) {
        uint32_t m = 1u << k;
        if (pressed & m) hb_module.ui(HB_EV_KEY_DOWN | k, 0);   /* (no velocity on the FM-1's keys here: 0) */
        if ((up & m) || ((pressed & m) && !(keys & m))) hb_module.ui(HB_EV_KEY_UP | k, 0);
    }
    prev_keys = keys;
}

static void midi_in(void)
{
    uint8_t st, d1, d2;
    while (midi_get(&st, &d1, &d2)) {
        uint32_t kind = st & 0xF0u, ch = st & 0x0Fu;
        if (kind == 0x90u) hb_module.note(ch, d1, d2);   /* (velocity 0: a note off) */
        else if (kind == 0x80u) hb_module.note(ch, d1, 0);
        else if (kind == 0xB0u) hb_module.cc(ch, d1, d2);
    }
}

static void app_main(void)
{
    uint32_t top_ms = 0, top_pm = ~0u;
    lcd_fill(0, 0, 240, 240, C_BLACK);
    draw_top(0);
    if (hb_module.abi != HB_ABI || hb_module.init(&HOST)) {   /* (a broken built-in image or song: say so, keep USB) */
        draw_text_box(0, 112, 240, &FONT_S, "ZX TRACK DID NOT START", RGB(255, 80, 80), 1);
        for (;;) platform_poll();
    }
    ready = 1;
    hb_module.draw(1);
    for (;;) {
        platform_poll();
        midi_in();
        panel();
        hb_module.draw(0);
        settings_poll();
        if (fm1_ms - top_ms >= 1000u) {         /* the load: the worst block of the last second */
            uint32_t pm = load_peak;
            load_peak = 0;
            top_ms = fm1_ms;
            if (pm / 10u != top_pm / 10u) { top_pm = pm; draw_top(pm); }
        }
    }
}
