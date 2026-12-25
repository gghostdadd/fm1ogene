/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 GHOSTDAD */
/* The reverb (page REVERB): Dattorro's plate (J. Audio Eng. Soc. 45/9, 1997) at half the sample rate (22 050 Hz) in
 * 16-bit memory, after the playheads and the dry synth, before VOLUME. Both sides are summed (rumble cut) and blurred
 * by four allpass filters, then go round a tank: two halves, each a drifting allpass, a delay, a low-pass (TONE), a
 * second allpass and a delay, each feeding the other, turned down twice (DECAY). Seven taps a side, taken all over the
 * tank, make it stereo. The paper's lengths, scaled from its 29 761 Hz.
 * DECAY 100 freezes: the input shuts, nothing is filtered or turned down and the drift stops (reads at whole samples
 * lose nothing), so the tail stays: measured, 0.02 dB in 20 minutes. The rounding's own hiss adds up meanwhile, to
 * about -50 dB of full scale in 20 minutes: under any tail but one frozen nearly silent.
 * MIX 0 costs nothing and changes no sample: once the wet sound has faded the reverb stops (not while it is frozen)
 * and the main loop empties its memory, so no old tail comes back.
 * rev_apply (main loop, every frame) makes the coefficients; rev_block (audio ISR) runs whole blocks stage by stage:
 * every delay is longer than a block, so what a block reads was written before it. */

#define RB (CTL / 2u)            /* half-rate frames a block */
#define RFS (FS / 2u)
#define RDRIFT (6 * 4096)        /* the drift's half swing, Q12 samples */
#define RPAD 16u                 /* the drifting allpasses' room for it */
static const uint16_t RA[4] = {105, 79, 281, 205};
static const int16_t RAG[4] = {24576, 24576, 20480, 20480};      /* 0.75, 0.625 */
enum { RL_M, RL_D1, RL_A, RL_D2, NRL };                         /* a half's four lines */
static const uint16_t RL[2 * NRL] = {498 + RPAD, 3299, 1334, 2756, 673 + RPAD, 3124, 1968, 2343};
static const uint32_t RLFO[2] = {2212732u, 2586715u};            /* 0.71, 0.83 Hz: a block's step */
static const struct { uint8_t line; uint16_t n; int8_t sign; } RTAP[2][7] = {
    {{5, 197, 1}, {5, 2203, 1}, {6, 1417, -1}, {7, 1479, 1}, {1, 1474, -1}, {2, 139, -1}, {3, 790, -1}},
    {{1, 262, 1}, {1, 2687, 1}, {2, 910, -1}, {3, 1980, 1}, {5, 1564, -1}, {6, 248, -1}, {7, 90, -1}},
};
#define RHALF 7997u              /* once round is two of these */
#define RMEM 13573u              /* the input's allpasses and the tank but for the second half's first delay, */
#define RMEM_D1 3124u           /* .. which is in the pool: neither has room for all 33 KB */
static int16_t rev_mem[RMEM];
static int16_t rev_d1[RMEM_D1] __attribute__((section(".pool")));

static struct {
    /* made by rev_apply */
    int32_t g_to, d_to;          /* the decay and the second allpass's gain, Q15 (32768: frozen) */
    int32_t a;                   /* TONE's one pole, Q12 (4096: open) */
    int32_t in_to, wet_to, dry_to;   /* Q15, Q14, Q15 (32768: the dry sound untouched) */
    uint8_t frozen;
    /* the ISR's */
    int16_t *b[2 * NRL];         /* the lines */
    uint32_t w[2 * NRL], ai[4];  /* write positions */
    uint32_t ph[2];
    int32_t mod[2], lp[2];       /* the drift now, Q12; the low-passes, Q2 */
    int32_t g, d, depth, in, wet, dry;
    int32_t hp;                  /* the rumble filter, Q8 */
    int32_t dn[6], up[2][3];     /* the half-band filters' last samples */
    /* run: the ISR is using the memory. clean: it is empty and nobody uses it. Only the ISR sets run (and takes
     * clean away), only the main loop sets clean, and only when neither is set */
    volatile uint8_t run, clean;
} rev;

/* ---------------------------------------------------------- main loop side --- */
static uint32_t exp2_neg(uint32_t x)     /* 2^(-x), x Q16 -> Q30 */
{
    static const uint32_t R[8] = {759250125u, 902905651u, 984625594u, 1028218693u,     /* 2^-(1/2), 2^-(1/4) .. , Q30 */
                                  1050733751u, 1062175491u, 1067942999u, 1070838486u};
    uint32_t i, v = 1u << 30, f = x & 0xFFFFu;
    if (x >> 16 > 29u)
        return 0;
    for (i = 0; i < 8u; i++)
        if (f >> (15u - i) & 1u)
            v = (uint32_t)((uint64_t)v * R[i] >> 30);
    f &= 255u;                                         /* the rest: 1 - x ln 2 */
    v -= (uint32_t)((uint64_t)v * f * 45426u >> 32);
    return v >> (x >> 16);
}

static uint32_t rev_ms(int32_t d)        /* DECAY 0 .. 99: the time to -60 dB, 0.4 .. 30 s in even steps, ms */
{
    uint32_t f = 400u << 8;                            /* 75^(d / 99), Q8 */
    int32_t i;
    for (i = 0; i < d; i++)
        f = (uint32_t)((uint64_t)f * 68457u >> 16);
    return f >> 8;
}

static uint32_t isqrt32(uint32_t v)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > v)
        b >>= 2;
    for (; b; b >>= 2) {
        if (v >= r + b) {
            v -= r + b;
            r = (r >> 1) + b;
        } else
            r >>= 1;
    }
    return r;
}

static void rev_apply(void)              /* the REVERB page -> the ISR's form */
{
    uint32_t i, ms = rev_ms(revp[VP_DECAY]), hz = 700u << 8, frozen = revp[VP_DECAY] >= 100;
    int32_t m = revp[VP_MIX], g, d;
    for (i = 0; i < (uint32_t)revp[VP_TONE]; i++)      /* TONE: 700 Hz .. 9.8 kHz (14^(t / 100)) */
        hz = (uint32_t)((uint64_t)hz * 67289u >> 16);
    hz >>= 8;
    rev.a = frozen ? 4096 : 4096 - (int32_t)(exp2_neg(hz * 26942u / 1000u) >> 18);
    g = frozen ? 32768 : (int32_t)(exp2_neg(RHALF * 14810u / ms) >> 15);   /* 10^(-1.5 RHALF / (T x 22050)), used
                                                                       * twice a half */
    d = g + 4915;                                      /* the paper: DECAY + 0.15, 0.25 .. 0.5 */
    rev.d_to = d > 16384 ? 16384 : d < 8192 ? 8192 : d;
    rev.g_to = g;
    i = isqrt32((2500u << 20) / ms);                   /* long tails pile up: less goes in, Q10 */
    rev.in_to = frozen ? 0 : (int32_t)(16384u * (i > 1024u ? 1024u : i) >> 10);
    rev.wet_to = m >= 50 ? 16384 : m * 16384 / 50;     /* MIX: the reverb comes in to 50, then the dry sound goes */
    rev.dry_to = m <= 50 ? 32768 : (100 - m) * 32768 / 50;
    rev.frozen = (uint8_t)frozen;
    if (!rev.run && !rev.clean) {
        memset(rev_mem, 0, sizeof rev_mem);
        memset(rev_d1, 0, sizeof rev_d1);
        __asm__ volatile("" ::: "memory");             /* (emptied before the ISR hears of it) */
        rev.clean = 1;
    }
}

/* -------------------------------------------------------------- the ISR --- */
static __attribute__((noinline)) void rev_start(void)    /* from silence, the memory empty */
{
    uint32_t i;
    int16_t *b = rev_mem + RA[0] + RA[1] + RA[2] + RA[3], *b1 = rev_d1;
    for (i = 0; i < 2u * NRL; i++) {
        int16_t **p = i == NRL + RL_D1 ? &b1 : &b;
        rev.b[i] = *p;
        *p += RL[i];
        rev.w[i] = 0;
        rev.ai[i & 3u] = 0;
    }
    rev.g = rev.g_to;
    rev.d = rev.d_to;
    rev.ph[0] = 0;
    rev.ph[1] = 1u << 30;
    rev.mod[0] = rev.mod[1] = rev.lp[0] = rev.lp[1] = 0;
    memset(rev.dn, 0, sizeof rev.dn);
    memset(rev.up, 0, sizeof rev.up);
    rev.hp = rev.in = rev.wet = rev.depth = 0;
    rev.dry = 32768;
    rev.clean = 0;
    rev.run = 1;
}

static inline int32_t sat16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
/* a x g (Q15) towards zero, so a tail ends in silence (rounded to the nearest, its last few steps go round for ever) */
static inline int32_t mulz(int32_t a, int32_t g)
{
    int32_t p = a * g;
    return (p + ((p >> 31) & 32767)) >> 15;
}
static inline int32_t rev_to(int32_t v, int32_t to, int32_t most)   /* a step towards it, at most `most` */
{
    return to > v + most ? v + most : to < v - most ? v - most : to;
}

/* the way in: both sides summed, half rate, level, rumble, the four allpasses. x: RB samples for the tank */
static __attribute__((noinline)) void rev_in(const int32_t *out, int32_t in0, int32_t din, int32_t *x)
{
    int32_t t[6u + CTL], hp = rev.hp;
    uint32_t j, k;
    int16_t *b = rev_mem;
    for (j = 0; j < 6u; j++)
        t[j] = rev.dn[j];
    for (j = 0; j < CTL; j++) {
        int32_t s = (out[2u * j] + out[2u * j + 1u]) >> 1;
        t[6u + j] = s > 131071 ? 131071 : s < -131071 ? -131071 : s;
    }
    for (j = 0; j < 6u; j++)
        rev.dn[j] = t[CTL + j];
    for (j = 0; j < RB; j++) {                         /* 7-tap half-band */
        const int32_t *h = &t[2u * j];
        int32_t s = (9 * (h[2] + h[4]) + 16 * h[3] - h[0] - h[6]) >> 5;
        s = s > 131071 ? 131071 : s < -131071 ? -131071 : s;
        s = (s * (in0 >> 4) + 16384) >> 15;            /* (in0: Q19) */
        in0 += din;
        hp += (s * 256 - hp) >> 5;                     /* ~110 Hz */
        x[j] = s - ((hp + 128) >> 8);
    }
    rev.hp = hp;
    for (k = 0; k < 4u; k++) {
        uint32_t i = rev.ai[k], n = RA[k];
        int32_t g = RAG[k];
        for (j = 0; j < RB; j++) {
            int32_t d = b[i], v = sat16(x[j] - mulz(d, g));
            b[i] = (int16_t)v;
            i = i + 1u == n ? 0u : i + 1u;
            x[j] = d + mulz(v, g);
        }
        rev.ai[k] = i;
        b += n;
    }
}

/* one half of the tank. in: the way in; last: the other half's end */
static __attribute__((noinline)) void rev_half(uint32_t h, const int32_t *in, const int32_t *last)
{
    int32_t q[RB], g = rev.g, dd = rev.d, a = rev.a, lp = rev.lp[h], len, dl;
    int16_t *const *b = &rev.b[h * NRL];
    uint32_t *w = &rev.w[h * NRL], j, i, e;
    const uint16_t *cap = &RL[h * NRL];
    {                                                  /* the drift: a rounded triangle */
        int32_t t = (int32_t)(rev.ph[h] += RLFO[h]) >> 16, s = t * (32768 - (t < 0 ? -t : t)) >> 13;
        len = (int32_t)(cap[RL_M] - RPAD) * 4096 + rev.mod[h];
        rev.mod[h] = (int32_t)((int64_t)s * rev.depth >> 15);
        dl = ((int32_t)(cap[RL_M] - RPAD) * 4096 + rev.mod[h] - len) >> 4;   /* (/ RB) */
    }
    i = w[RL_M];
    for (j = 0; j < RB; j++) {                         /* the first allpass, 0.7, reading where the drift is */
        int32_t f = len & 4095, r = (int32_t)i - (len >> 12), d, v;
        if (r < 0)
            r += cap[RL_M];
        d = b[RL_M][r];
        if (f)
            d += ((b[RL_M][r ? r - 1 : cap[RL_M] - 1] - d) * f + 2048) >> 12;
        v = sat16(in[j] + mulz(last[j], g) + mulz(d, 22938));
        b[RL_M][i] = (int16_t)v;
        i = i + 1u == cap[RL_M] ? 0u : i + 1u;
        q[j] = d - mulz(v, 22938);
        len += dl;
    }
    w[RL_M] = i;
    i = w[RL_D1];
    for (j = 0; j < RB; j++) {                         /* the first delay, TONE */
        int32_t z = b[RL_D1][i];
        b[RL_D1][i] = (int16_t)sat16(q[j]);
        i = i + 1u == cap[RL_D1] ? 0u : i + 1u;
        lp += ((z * 4 - lp) * a + 2048) >> 12;
        q[j] = (lp + 2) >> 2;
    }
    w[RL_D1] = i;
    rev.lp[h] = lp;
    i = w[RL_A];
    e = w[RL_D2];
    for (j = 0; j < RB; j++) {                         /* DECAY, the second allpass, the second delay */
        int32_t d = b[RL_A][i], v = sat16(mulz(q[j], g) - mulz(d, dd));
        b[RL_A][i] = (int16_t)v;
        i = i + 1u == cap[RL_A] ? 0u : i + 1u;
        b[RL_D2][e] = (int16_t)sat16(d + mulz(v, dd));
        e = e + 1u == cap[RL_D2] ? 0u : e + 1u;
    }
    w[RL_A] = i;
    w[RL_D2] = e;
}

static __attribute__((noinline)) void rev_block(int32_t *out)   /* CTL frames of out: + the reverb, as MIX says */
{
    int32_t x[RB], last[2][RB], y[2][3u + RB], in0 = rev.in, wet0 = rev.wet, dry0 = rev.dry, dw, dd;
    uint32_t j, k, c;
    if (!rev.run) {
        if (!rev.clean)
            return;                                    /* (the main loop empties it first) */
        rev_start();
        in0 = wet0 = 0;
        dry0 = 32768;
    }
    rev.in = rev_to(in0, rev.in_to, 384);              /* the levels glide: ~25 ms */
    rev_in(out, in0 * 16, rev.in - in0, x);            /* (x 16 over RB steps: Q19) */
    rev.g = rev_to(rev.g, rev.g_to, 256);              /* DECAY: ~0.1 s end to end */
    rev.d = rev_to(rev.d, rev.d_to, 128);
    rev.depth = rev_to(rev.depth, rev.frozen ? 0 : RDRIFT, 32);
    for (c = 0; c < 2u; c++) {                         /* each half's end, before either moves */
        uint32_t l = c * NRL + RL_D2, i = rev.w[l];
        for (j = 0; j < RB; j++) {
            last[c][j] = rev.b[l][i];
            i = i + 1u == RL[l] ? 0u : i + 1u;
        }
    }
    rev_half(0, x, last[1]);
    rev_half(1, x, last[0]);
    for (c = 0; c < 2u; c++) {                         /* the taps */
        int32_t *o = &y[c][3];
        for (j = 0; j < RB; j++)
            o[j] = 0;
        for (k = 0; k < 7u; k++) {
            uint32_t l = RTAP[c][k].line, cap = RL[l];
            const int16_t *b = rev.b[l];
            int32_t i = (int32_t)rev.w[l] - (int32_t)RB + 1 - RTAP[c][k].n, sg = RTAP[c][k].sign;
            if (i < 0)
                i += (int32_t)cap;
            for (j = 0; j < RB; j++) {
                o[j] += b[i] * sg;
                i = i + 1 == (int32_t)cap ? 0 : i + 1;
            }
        }
    }

    rev.wet = rev_to(wet0, rev.wet_to, 512);
    rev.dry = rev_to(dry0, rev.dry_to, 1024);
    dw = rev.wet - wet0;                               /* (/ 32 a step: Q19 of Q14, Q20 of Q15) */
    dd = rev.dry - dry0;
    if (dry0 != 32768 || dd)
        for (j = 0; j < CTL; j++) {
            int32_t d = dry0 + (dd * (int32_t)j >> 5);
            out[2u * j] = (out[2u * j] >> 2) * (d >> 1) >> 12;
            out[2u * j + 1u] = (out[2u * j + 1u] >> 2) * (d >> 1) >> 12;
        }
    for (c = 0; c < 2u; c++) {                         /* full rate again: a 4-tap half-band */
        int32_t *h = y[c];
        for (j = 0; j < 3u; j++)
            h[j] = rev.up[c][j];
        for (j = 0; j < RB; j++) {
            int32_t v = h[3u + j] * 21 >> 4;           /* (loudness: like the dry sound at MIX 50) */
            h[3u + j] = v > 65535 ? 65535 : v < -65535 ? -65535 : v;
        }
        for (j = 0; j < 3u; j++)
            rev.up[c][j] = h[RB + j];
        for (j = 0; j < RB; j++, h++) {
            int32_t m = (9 * (h[1] + h[2]) - h[0] - h[3]) >> 4, e = wet0 + (dw * (int32_t)j >> 4);
            m = m > 65535 ? 65535 : m < -65535 ? -65535 : m;
            out[4u * j + c] += h[1] * e >> 14;
            out[4u * j + 2u + c] += m * e >> 14;
        }
    }
    if (!rev.wet && !rev.wet_to && rev.dry == 32768 && !rev.frozen)        /* MIX 0, faded out: off, its memory to be emptied */
        rev.run = 0;
}
