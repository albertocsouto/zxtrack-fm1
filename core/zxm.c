#include "zxm.h"
#include "zxutil.h"

static zuint8 mem_read(void *ctx, zuint16 a)
{
    return ((zxm_t *)ctx)->mem[a];
}

static void mem_write(void *ctx, zuint16 a, zuint8 v)
{
    if (a >= 0x4000u)
        ((zxm_t *)ctx)->mem[a] = v;
}

static void on_halt(void *ctx, zuint8 signal)
{
    zxm_t *m = ctx;
    if (signal && !m->halted) {                /* entering HALT: the CPU's work for this frame ends here */
        m->halted = 1;
        m->busy_t = m->t_base + (uint32_t)m->cpu.cycles;
    }
}

static zuint8 port_in(void *ctx, zuint16 port)
{
    zxm_t *m = ctx;
    if ((port & 0xC002u) == 0xC000u)           /* 0xFFFD: read the selected AY register */
        return m->ay_shadow[m->ay_sel & 15];
    return 0xFF;                               /* no key pressed, no tape signal */
}

/* The speaker: T-states it was on, binned by output sample (bin s: T-states [ceil(s F / n), ceil((s+1) F / n))). */
static void beep_flush(zxm_t *m, uint32_t t)
{
    uint32_t a = m->beep_t;
    if (t > m->frame_t) t = m->frame_t;
    if (m->beep_level)
        while (a < t) {
            uint32_t s = a * m->f_n / m->frame_t, end = ((s + 1u) * m->frame_t + m->f_n - 1u) / m->f_n;
            uint32_t take = (t < end ? t : end) - a;
            m->beep_acc[s] = (uint8_t)(m->beep_acc[s] + take);
            a += take;
        }
    if (t > m->beep_t) m->beep_t = t;
}

static void port_out(void *ctx, zuint16 port, zuint8 v)
{
    zxm_t *m = ctx;
    if (!m->ay_on) {
        /* (no AY on a 48K) */
    } else if ((port & 0xC002u) == 0xC000u) {         /* 0xFFFD: select an AY register */
        m->ay_sel = v;
    } else if ((port & 0xC002u) == 0x8000u) {  /* 0xBFFD: write it, at the sample its T-state falls in */
        uint32_t t = m->t_base + (uint32_t)m->cpu.cycles;
        if (m->ay_sel < 16) {
            uint32_t tc = t > m->frame_t ? m->frame_t : t;
            m->ay_shadow[m->ay_sel] = v;
            if (m->q_n < ZXM_QUEUE) {
                zxm_write_t *w = &m->queue[(m->q_head + m->q_n) & (ZXM_QUEUE - 1u)];
                w->sample = tc * m->f_n / m->frame_t;
                w->reg = m->ay_sel;
                w->value = v;
                m->q_n++;
            } else {
                ay_write(&m->ay, m->ay_sel, v);   /* (a full queue: more writes in a frame than it holds) */
            }
            if (m->ay_hook) m->ay_hook(m->hook_ctx, m->frame, t, m->ay_sel, v);
        }
    }
    if (!(port & 1u)) {                        /* the ULA: bit 4 is the speaker, at the T-state the write happens */
        uint8_t level = (uint8_t)((v >> 4) & 1u);
        m->port_fe = v;
        if (level != m->beep_level) {
            beep_flush(m, m->t_base + (uint32_t)m->cpu.cycles + z80_out_cycle(&m->cpu));
            m->beep_level = level;
        }
    }
}

void zxm_init(zxm_t *m, uint32_t sample_rate, int stereo)
{
    zx_zero(m, sizeof *m);
    m->sample_rate = sample_rate;
    ay_init(&m->ay, AY_CLOCK_ZX128, sample_rate, stereo);

    m->cpu.context = m;
    m->cpu.fetch_opcode = mem_read;
    m->cpu.fetch = mem_read;
    m->cpu.read = mem_read;
    m->cpu.write = mem_write;
    m->cpu.in = port_in;
    m->cpu.out = port_out;
    m->cpu.halt = on_halt;
    m->cpu.nop = Z_NULL;                       /* HALT skips ahead (Z80_OPTION_HALT_SKIP) */
    m->cpu.nmia = Z_NULL;
    m->cpu.inta = Z_NULL;
    m->cpu.int_fetch = Z_NULL;
    m->cpu.ld_i_a = Z_NULL;
    m->cpu.ld_r_a = Z_NULL;
    m->cpu.reti = Z_NULL;
    m->cpu.retn = Z_NULL;
    m->cpu.hook = Z_NULL;
    m->cpu.illegal = Z_NULL;
    m->cpu.options = Z80_MODEL_ZILOG_NMOS;
    z80_power(&m->cpu, 1);

    m->mem[0x0038] = 0xFB;   /* ei  */
    m->mem[0x0039] = 0xC9;   /* ret */
    m->beep_amp = 14000;
    zxm_set_model(m, ZXM_128K);
}

void zxm_set_model(zxm_t *m, int model)
{
    m->cpu_hz = model == ZXM_48K ? ZXM_CPU_HZ_48 : ZXM_CPU_HZ;
    m->frame_t = model == ZXM_48K ? ZXM_FRAME_T_48 : ZXM_FRAME_T;
    m->int_t = model == ZXM_48K ? ZXM_INT_T_48 : ZXM_INT_T;
    m->ay_on = model != ZXM_48K;
    m->smp_rem = 0;
}

void zxm_load(zxm_t *m, uint16_t addr, const uint8_t *data, uint32_t len)
{
    uint32_t i;
    for (i = 0; i < len && (uint32_t)addr + i < 65536u; i++)
        m->mem[addr + i] = data[i];
}

void zxm_start(zxm_t *m, uint16_t pc, uint16_t sp)
{
    Z80_PC(m->cpu) = pc;
    Z80_SP(m->cpu) = sp;
    m->cpu.im = 1;
    m->cpu.iff1 = m->cpu.iff2 = 0;
    /* IY as the ROM leaves it (ERR_NR): the player must not change it. */
    m->cpu.ix_iy[1].uint16_value = 0x5C3A;
}

uint32_t zxm_next_frame_samples(const zxm_t *m)
{
    if (m->f_started && m->f_pos < m->f_n)
        return m->f_n - m->f_pos;              /* what is left of the frame under way */
    /* sample_rate * FRAME_T / CPU_HZ, carried exactly from frame to frame. 44100 * 70908 fits in 32 bits. */
    return (m->smp_rem + m->sample_rate * m->frame_t) / m->cpu_hz;
}

static void frame_begin(zxm_t *m)
{
    uint32_t k;
    m->f_n = (m->smp_rem + m->sample_rate * m->frame_t) / m->cpu_hz;
    m->smp_rem = (m->smp_rem + m->sample_rate * m->frame_t) % m->cpu_hz;
    if (m->f_n > ZXM_MAX_FRAME_SAMPLES) m->f_n = ZXM_MAX_FRAME_SAMPLES;
    for (k = 0; k < m->f_n; k++) m->beep_acc[k] = 0;
    m->beep_t = 0;
    m->f_pos = 0;
    m->f_t = m->t_carry;
    m->halted = 0;
    m->busy_t = m->frame_t;
    m->f_started = 1;
}

/* Runs the Z80 up to T-state `target` of the frame, the INT line held for the first ZXM_INT_T. */
static void run_until(zxm_t *m, uint32_t target)
{
    while (m->f_t < target) {
        uint32_t lim = target;
        int irq = m->f_t < m->int_t;
        if (irq && lim > m->int_t) lim = m->int_t;
        m->t_base = m->f_t;
        if (irq) z80_int(&m->cpu, 1);
        m->f_t += (uint32_t)z80_run(&m->cpu, lim - m->f_t);
        if (irq) z80_int(&m->cpu, 0);
    }
}

static void apply_write(zxm_t *m)
{
    const zxm_write_t *w = &m->queue[m->q_head];
    ay_write(&m->ay, w->reg, w->value);
    m->q_head = (m->q_head + 1u) & (ZXM_QUEUE - 1u);
    m->q_n--;
}

/* The AY's samples [f_pos, upto) of the frame into frame_out (indexed from the frame's sample 0), the queued
 * writes applied at their samples. */
static void render_ay(zxm_t *m, int16_t *frame_out, uint32_t upto)
{
    while (m->f_pos < upto) {
        uint32_t end = upto;
        while (m->q_n && m->queue[m->q_head].sample <= m->f_pos)
            apply_write(m);
        if (m->q_n && m->queue[m->q_head].sample < end)
            end = m->queue[m->q_head].sample;
        ay_render(&m->ay, frame_out + 2u * m->f_pos, end - m->f_pos);
        m->f_pos = end;
    }
}

/* The speaker into samples [from, to) of the frame (added to what the AY wrote): unipolar, then DC-blocked. */
static void beep_mix(zxm_t *m, int16_t *frame_out, uint32_t from, uint32_t to)
{
    uint32_t s;
    for (s = from; s < to; s++) {
        uint32_t start = (s * m->frame_t + m->f_n - 1u) / m->f_n, end = ((s + 1u) * m->frame_t + m->f_n - 1u) / m->f_n;
        int32_t y = (int32_t)((uint32_t)m->beep_acc[s] * (uint32_t)m->beep_amp / (end - start)), v;
        /* the speaker and its circuit: a low pass that also takes away the beeper engines' time-slicing
         * (a 19 kHz carrier for three channels), then the DC blocker */
        m->beep_lp1 += (((y << 8) - m->beep_lp1) * 146) >> 8;
        m->beep_lp2 += ((m->beep_lp1 - m->beep_lp2) * 146) >> 8;
        y = m->beep_lp2 >> 8;
        m->beep_dc += ((y << 8) - m->beep_dc) >> 10;
        y -= m->beep_dc >> 8;
        v = frame_out[2u * s] + y;
        frame_out[2u * s] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        v = frame_out[2u * s + 1u] + y;
        frame_out[2u * s + 1u] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
}

uint32_t zxm_render(zxm_t *m, int16_t *out, uint32_t n)
{
    uint32_t done = 0;
    while (done < n) {
        uint32_t chunk, target_s, target_t;
        if (!m->f_started || m->f_pos >= m->f_n)
            frame_begin(m);
        chunk = n - done;
        if (chunk > m->f_n - m->f_pos) chunk = m->f_n - m->f_pos;
        target_s = m->f_pos + chunk;
        /* the first T-state whose writes land at sample target_s or later: run the CPU up to it */
        target_t = target_s >= m->f_n ? m->frame_t : (target_s * m->frame_t + m->f_n - 1u) / m->f_n;
        run_until(m, target_t);
        beep_flush(m, target_t);
        {
            int16_t *frame_out = out + 2u * done - 2u * m->f_pos;
            uint32_t from = m->f_pos, s;
            if (m->ay_on) {
                render_ay(m, frame_out, target_s);
            } else {
                for (s = from; s < target_s; s++) frame_out[2u * s] = frame_out[2u * s + 1u] = 0;
                m->f_pos = target_s;
            }
            beep_mix(m, frame_out, from, target_s);
        }
        done += chunk;
        if (m->f_pos >= m->f_n) {              /* the frame ends: writes at its very end apply now */
            while (m->q_n)
                apply_write(m);
            m->t_carry = m->f_t - m->frame_t;
            if (!m->halted) m->busy_t = m->frame_t;
            m->frame++;
        }
    }
    return n;
}

uint32_t zxm_run_frame(zxm_t *m, int16_t *out)
{
    return zxm_render(m, out, zxm_next_frame_samples(m));
}
