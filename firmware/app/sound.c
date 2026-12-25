/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors, GHOSTDAD */
/* FM1ogene's sound (audio ISR), milestone 1b (docs/SPEC.md):
 *  - the synth: 4 voices of two-operator FM (a sine modulating one or two detuned sines) with an amplitude and an
 *    index envelope and filtered noise; 8 presets (ALGORITHM), each editable on the SYNTH pages (synth_apply). Keys and MIDI notes play it, the oldest voice is stolen; HOLD
 *    latches released notes until HOLD goes off.
 *  - the tape: one loop of mono audio in the pool. HI 16-bit at FS/2 (~7 s), MID 8-bit mu-law at FS/2 (~14 s), LO
 *    mu-law at FS/4 (~28 s); LENGTH shortens the loop. The record head writes synth x INPUT + old x FEEDBACK while
 *    REC is on (REC off: the tape is frozen).
 *  - the playheads (3): each travels along the tape at SCAN in its DIRECTION and plays grains from where it is: up
 *    to 4 overlapping slices (SIZE, DENSITY) read at SPEED (the pitch; FINE, JITTER), each under a window (SHAPE),
 *    from around the head (SPRAY), some backwards (REVERSE); at its LEVEL and PAN. PLAY stops them.
 *  - out: synth x DRY + the playheads, the reverb (reverb.c), x VOLUME, through a soft knee (three loud heads bend, not crack).
 * The main loop writes the snd_* fields and the parameters (data.c, aligned int16: no torn reads) and calls
 * tape_clear / tape_mode / tape_length (never the ISR). Fixed point: Q15 samples, phases in 2^32, no divides in the
 * sample loops. */

#define NOTE_KEY0 53u            /* note key 0 is F3 (hal/fm1_input.h fm1_in.notes) */
#define NV 4u                    /* voices */
#define SIN_BITS 11u
#define SIN_N (1u << SIN_BITS)
#define KNEE 16384               /* the output's soft knee starts here (-6 dB); full scale is reached 32768 above */
#define VGAIN 9000               /* one voice's share of full scale, Q15 (4 voices at once can pass it: clamped) */
#define FULL (1 << 24)           /* the amplitude envelope's top, Q24 */
#define BLK_PER_S 1378u          /* blocks per 1000 s: FS / CTL = 1378.1 a second */

/* -------------------------------------------------------------- presets --- */
/* the ISR's form of a preset (per-block steps and coefficients), made in the main loop from the SYNTH pages' values
 * (data.c synp) by synth_apply: no divide at audio time */
typedef struct {
    uint32_t ratio;              /* modulator / carrier, Q8 */
    int32_t att, dec, sus, rel;  /* linear rise a block (Q24); decay and release coefficients (Q16); sustain (Q24) */
    int32_t k0, k1, kc;          /* the FM index: starts at k0, glides to k1 (kc, Q16) */
    int32_t noise;               /* Q15 */
    uint32_t dt;                 /* DETUNE: the second carrier's extra increment, Q16 of the first (0: none) */
} preset_t;

/* each preset's FM shape at BRIGHT 50: the index's start and end (x100, radians) and its glide (ms) */
static const uint16_t SHAPE[NPRESET][3] = {
    {90, 40, 1200}, {160, 25, 300}, {220, 180, 200}, {60, 140, 500},
    {30, 15, 800},  {250, 10, 900}, {120, 30, 150},  {70, 30, 300},
};

static preset_t pre[NPRESET];

static uint32_t blks(uint32_t ms) { return ms * BLK_PER_S / 1000u + 1u; }
static int32_t coef(uint32_t ms) { return (int32_t)(65536u - 65536u / blks(ms)); }   /* exp(-1/T) ~ 1 - 1/T */

static void synth_apply(uint32_t p)    /* main loop: preset p's values -> the ISR's form */
{
    const int16_t *v = synp[p];
    preset_t t;
    int32_t k0 = (int32_t)SHAPE[p][0] * 211 * v[SP_BRIGHT] / 50, k1 = (int32_t)SHAPE[p][1] * 211 * v[SP_BRIGHT] / 50;
    t.ratio = COLOUR_X100[v[SP_COLOUR]] * 256u / 100u;
    t.att = FULL / (int32_t)blks((uint32_t)v[SP_ATTACK]);
    t.dec = coef((uint32_t)v[SP_DECAY] / 5u);                  /* ~ -43 dB after the time (5 time constants) */
    t.sus = v[SP_SUSTAIN] * (FULL / 100);
    t.rel = coef((uint32_t)v[SP_RELEASE] / 5u);
    t.k0 = k0 > 65535 ? 65535 : k0;                            /* (m x k must stay inside 2^31) */
    t.k1 = k1 > 65535 ? 65535 : k1;
    t.kc = coef(SHAPE[p][2]);
    t.noise = v[SP_NOISE] * 327;
    t.dt = (uint32_t)v[SP_DETUNE] * 38u;                       /* cents: 2^(c / 1200) - 1 ~ c x 0.000578 */
    pre[p] = t;                                                /* (one copy: a block sees old or new) */
}

static void synth_apply_all(void)
{
    uint32_t p;
    for (p = 0; p < NPRESET; p++)
        synth_apply(p);
}

/* phase increments of C4 .. B4 (2^32 f / FS); other octaves shift */
static const uint32_t OCT4_INC[12] = {25480119u, 26995246u, 28600467u, 30301139u, 32102938u, 34011878u,
                                      36034330u, 38177043u, 40447168u, 42852281u, 45400411u, 48100060u};

enum { E_OFF, E_ATT, E_DEC, E_REL };

typedef struct {
    uint32_t cph, cinc, mph, minc, c2ph, c2inc;   /* c2: the detuned second carrier */
    int32_t a, k;                /* amplitude Q24, index */
    uint8_t st, note, key, down; /* key: the note key that plays it (0xFF: MIDI); down: still held */
    uint32_t age;
} voice_t;

/* ----------------------------------------------------------------- tape --- */
#define TAPE_BYTES 307200u       /* the pool (~382 KB) less the canvas (59.5 KB) and headroom */
#define PEAK_SH 9u               /* a peak (for the screen) per 512 tape samples */
#define NPEAK (TAPE_BYTES >> PEAK_SH)
static uint8_t tape_mem[TAPE_BYTES] __attribute__((section(".pool"), aligned(4)));

static int16_t SIN[SIN_N];       /* Q15, made at init (sin_init) */
static int16_t ULAW[256];        /* mu-law byte -> Q15 */

/* ---------------------------------------------------------------- grains --- */
#define BAR_W_SND 224u      /* the screen's tape strip, columns (ui.c's BAR_W) */
#define NGR 4u                   /* grains per playhead (DENSITY 1 .. 4 overlap) */

typedef struct {                 /* one grain: a slice of tape read at the head's pitch under a window */
    uint32_t pos, inc;           /* Q12 tape samples; the step a sample */
    int32_t age, len, fl, finc;  /* samples played, its length, its fades' length, 2^24 / fl */
    uint8_t rev;                 /* read backwards */
} grain_t;

typedef struct {                 /* a playhead's grain settings, made in the main loop (grains_apply): no divides in
                                  * the ISR. A grain takes them when it starts. */
    int32_t len, fl, finc, every;    /* samples; fades; 2^24 / fl (fades that cross add up to 1); a grain each `every` */
    int32_t gain;                    /* Q15: the overlapping windows' sum brought back to ~1 */
    uint32_t spray;                  /* the largest random offset from the head, tape samples */
    uint32_t jitter, reverse;        /* % */
    uint32_t fine;                   /* FINE as a factor of the pitch, Q16 */
} gset_t;

static struct {
    voice_t v[NV];
    uint32_t keys, age, noise;   /* the note keys last block; the voice counter; the noise generator */
    int32_t nlp;                 /* the noise, low-passed */
    uint8_t hold_was, preset;
    /* the tape (the main loop sets these with busy set: tape_mode, tape_length) */
    uint32_t cap, len;           /* capacity and loop length in tape samples */
    uint8_t div_sh, hi;          /* output samples per tape sample (1 << div_sh: 2 or 4); 16-bit tape */
    volatile uint8_t busy;       /* the main loop is clearing or switching: no tape work */
    uint32_t rp;                 /* the record head, tape samples */
    int32_t in_acc;              /* the synth summed over the tape sample being made */
    uint32_t tick;               /* output samples into it */
    uint32_t hp[3];              /* the playheads (where their grains start), Q12 tape samples */
    int8_t way[3];               /* PING: the way now */
    grain_t gr[3][NGR];
    int32_t next[3];             /* samples to the head's next grain */
    gset_t gs[3];
    uint32_t rnd;                /* the grains' random numbers */
    int32_t hl[3];               /* each head's level now, Q15: it glides to LEVEL (or 0, muted) so nothing clicks */
    uint32_t kraw, kmask;        /* the keys as pressed; those pressed while HOME was held (no notes: they mute) */
    int32_t sat_c, sat_t, sat_k, sat_in; /* SATURATE (tape_apply): the ceiling, the knee, the curve, the new input's
                                      * drive (Q8) */
    int32_t wow_d;                   /* WOW: the wobble's depth, Q16 of the pitch at full swing */
    uint32_t wph1, wph2;             /* WOW: the slow wobble's and the flutter's phases */
    int32_t tone_q, tlp[2];          /* TONE: -32767 (dark) .. 32767 (bright); the low-pass's state, per side */
    uint32_t lph[3], linc[3];        /* DRIFT: each head's LFO phase, its step a block (32 samples) */
    int32_t lk[3], lrv[3], ltg[3];   /* WANDER: the glide's rate (Q16), the random value now, where it glides to */
    int32_t dspan[3];                /* POS: the furthest the read point sways (DEPTH 100: half the loop), samples */
    int32_t poff[3];                 /* POS: the read point's offset from the head now, Q12 */
    uint8_t peak[NPEAK];         /* the tape's level per 512 samples, 0..255 */
    volatile uint8_t stop_req;
} eng;

static volatile int8_t snd_oct;          /* main loop -> ISR: the keys' octave, -2 .. 2 */
static volatile uint8_t snd_play, snd_rec, snd_hold, snd_preset;
/* MIDI CC, ISR -> main loop: the value, then its count goes up; the main loop acts when a count has moved (cc_poll) */
#define NCC 7u                           /* CC 20-23: KNOB 1-4 on the page shown; 24-26: playhead 1-3 LEVEL */
static volatile uint8_t cc_val[NCC], cc_n[NCC], cc_hold_n;   /* (CC 64, HOLD, acts here: snd_hold) */
static volatile uint8_t snd_heads = 7u;  /* main loop -> ISR: the heads heard (bit h), from mute and solo */

/* --------------------------------------------------------------- tables --- */
static void sin_init(void)       /* s(n+1) = 2 cos(w) s(n) - s(n-1) in Q30: integer only */
{
    const int64_t c = 1073736771;                    /* cos(2 pi / 2048), Q30 */
    int64_t s0 = 0, s1 = 3294193, s2;                /* sin(0), sin(2 pi / 2048) */
    uint32_t i;
    for (i = 0; i < SIN_N; i++) {
        int32_t q = (int32_t)((s0 * 32767 + (s0 < 0 ? -(1 << 29) : (1 << 29))) >> 30);
        SIN[i] = (int16_t)(q > 32767 ? 32767 : q < -32767 ? -32767 : q);
        s2 = ((2 * c * s1) >> 30) - s0;
        s0 = s1;
        s1 = s2;
    }
    for (i = 0; i < 256u; i++) {                     /* G.711 mu-law decoding (16-bit) */
        uint32_t x = ~i & 0xFFu, e = (x >> 4) & 7u, m = x & 15u;
        int32_t s = (int32_t)((((m << 3) + 0x84u) << e) - 0x84u);
        ULAW[i] = (int16_t)(x & 0x80u ? -s : s);
    }
}

static inline uint8_t ulaw_enc(int32_t s)   /* towards zero (never louder than s): fed-back loops fade to 0 */
{
    uint32_t sign = 0, x, e, mag;
    if (s < 0) {
        sign = 0x80u;
        s = -s;
    }
    x = (uint32_t)(s > 32635 ? 32635 : s) + 0x84u;
    e = 31u - (uint32_t)__builtin_clz(x >> 7);
    mag = e << 4 | ((x >> (e + 3u)) & 15u);
    if (mag && ULAW[(uint8_t)~(sign | mag)] * (sign ? -1 : 1) > s)
        mag--;
    return (uint8_t)~(sign | mag);
}

static inline int32_t tape_rd(uint32_t i)
{
    return eng.hi ? ((const int16_t *)(const void *)tape_mem)[i] : ULAW[tape_mem[i]];
}

static inline void tape_wr(uint32_t i, int32_t s)
{
    if (eng.hi)
        ((int16_t *)(void *)tape_mem)[i] = (int16_t)s;
    else
        tape_mem[i] = ulaw_enc(s);
}

/* ---------------------------------------------------------- main loop side --- */
static void grains_reset(void)   /* every grain gone, each head starts a new one at once (main loop, PLAY off) */
{
    memset(eng.gr, 0, sizeof eng.gr);
    eng.next[0] = eng.next[1] = eng.next[2] = 0;
}

static void tape_apply(void)     /* main loop, every frame: the TAPE page -> the ISR's form */
{
    int32_t s = tape[TP_SATURATE], i;
    uint32_t f = 65536u;                               /* 6^(s / 100), Q16: even steps in dB */
    for (i = 0; i < s; i++)
        f = (uint32_t)((uint64_t)f * 66721u >> 16);   /* (6^(1/100) = 1.01808; 64-bit: f x 66721 > 2^32) */
    eng.sat_c = s ? (int32_t)(2147418112u / f) : 32767;   /* the ceiling: full scale / f (down to -15.6 dB) */
    eng.sat_t = eng.sat_c / 2;                         /* the knee, 6 dB under it */
    eng.sat_k = s ? (1 << 30) / (4 * (eng.sat_c - eng.sat_t)) : 0;   /* 0: off */
    eng.sat_in = s ? (int32_t)(f >> 8) : 256;          /* the new input driven x f into it (Q8) */
    eng.wow_d = tape[TP_WOW] * 33;                     /* +-5 % at 100 */
    eng.tone_q = tape[TP_TONE] * 655;
}

static void grains_apply(void)   /* main loop, every frame: the GRAINS / PLAYHEAD 2 values -> the ISR's form */
{
    uint32_t h;
    for (h = 0; h < 3u; h++) {
        const int16_t *p = head[h];
        gset_t g;
        int32_t shape = p[HP_SHAPE], d = p[HP_DENS];
        g.len = p[HP_SIZE] * (FS / 10) / 100;                          /* ms -> samples */
        g.fl = g.len * (102 - shape) / 204;                            /* SHAPE 0: all fade (Hann); 100: ~1 % */
        g.fl = g.fl < 16 ? 16 : g.fl;
        g.finc = (1 << 24) / g.fl;
        g.every = d ? g.len / d : 0;                                   /* 0: DENSITY OFF, the head plays as tape */
        g.gain = d ? 32767 * 204 / (d * (102 + shape)) : 32767;        /* 1 / (d x the window's mean) */
        g.gain = g.gain > 32767 ? 32767 : g.gain;
        g.spray = (eng.len / 2u) * (uint32_t)(p[HP_SPRAY] * p[HP_SPRAY]) / 10000u;   /* curved: 100 % reaches half
                                                                                * the loop either way, all of it */
        g.jitter = (uint32_t)p[HP_JITTER];
        g.reverse = (uint32_t)p[HP_REVERSE];
        g.fine = (uint32_t)(65536 + p[HP_FINE] * 38);                  /* cents: 2^(c / 1200) ~ 1 + c x 0.000578 */
        eng.gs[h] = g;
    }
    for (h = 0; h < 3u; h++) {                                         /* DRIFT */
        uint32_t mhz = drift_mhz(head[h][HP_RATE]);
        uint32_t inc = (uint32_t)((uint64_t)mhz * 3116544u / 1000u);   /* 2^32 / 1378.125 blocks a second, per Hz */
        eng.linc[h] = inc;
        eng.lk[h] = (int32_t)(inc >> 14 > 65535u ? 65535u : inc >> 14);   /* WANDER glides in ~1/4 of a cycle */
        eng.dspan[h] = (int32_t)(eng.len / 2u * (uint32_t)head[h][HP_DEPTH] / 100u);
    }
    tape_apply();
    rev_apply();
}

static void tape_clear(void)     /* erase the tape (CLEAR, a new quality) */
{
    uint8_t was = eng.busy;
    eng.busy = 1;                /* (the ISR preempts us: from here no block touches the tape) */
    memset(tape_mem, eng.hi ? 0 : 0xFF, sizeof tape_mem);   /* silence (mu-law 0xFF) */
    memset(eng.peak, 0, sizeof eng.peak);
    eng.in_acc = 0;
    eng.tick = 0;
    eng.busy = was;
}

static void tape_length(uint32_t pc)    /* LENGTH, % of the tape */
{
    uint32_t l = eng.cap * pc / 100u;
    eng.len = l < 1024u ? 1024u : l;
}

static void tape_mode(uint32_t q, uint32_t length_pc)    /* GLOBAL TAPE: 0 HI, 1 MID, 2 LO; clears the tape */
{
    eng.busy = 1;
    eng.hi = q == 0u;
    eng.div_sh = q == 2u ? 2u : 1u;
    eng.cap = eng.hi ? TAPE_BYTES / 2u : TAPE_BYTES;
    eng.rp = 0;
    tape_length(length_pc);
    grains_reset();
    eng.hp[0] = 0;                                   /* playhead 1 where recording starts; 2 and 3 spread */
    eng.hp[1] = (eng.len / 3u) << 12;
    eng.hp[2] = (eng.len * 2u / 3u) << 12;
    tape_clear();
    eng.busy = 0;
}

static uint32_t tape_ms(void) { return (uint32_t)((uint64_t)eng.len * 1000u << eng.div_sh) / FS; }

static inline uint32_t wrap_q(uint32_t c, int32_t off, uint32_t lq)   /* c + off round the loop (Q12) */
{
    int32_t e = (int32_t)c + off;            /* (|off| < half the loop: fits) */
    return e < 0 ? (uint32_t)e + lq : (uint32_t)e >= lq ? (uint32_t)e - lq : (uint32_t)e;
}

static __attribute__((noinline)) int32_t drift(uint32_t h, uint32_t n)
{                                            /* DRIFT: head h's LFO this block, -32767 .. 32767: a sine, WANDER of
                                              * the way to a value gliding to a new random one each half cycle */
    uint32_t ph0 = eng.lph[h], ph = ph0 + (eng.linc[h] * n >> 5);
    int32_t w = head[h][HP_WANDER];
    eng.lph[h] = ph;
    if ((ph ^ ph0) >> 31) {                  /* half a cycle on: somewhere new to glide to */
        uint32_t r = eng.rnd = eng.rnd * 1664525u + 1013904223u;
        eng.ltg[h] = (int32_t)(r >> 16) - 32768;
    }
    eng.lrv[h] += (int32_t)((int64_t)(eng.ltg[h] - eng.lrv[h]) * eng.lk[h] >> 16);
    return (SIN[ph >> 21] * (100 - w) + eng.lrv[h] * w) * 327 >> 15;   /* (/ 100: never past +-32767) */
}

static uint32_t tape_q16(uint32_t s)     /* tape sample s as Q16 of the loop (the screen) */
{
    uint32_t l = eng.len ? eng.len : 1u;
    return s >= l ? 0u : (uint32_t)((uint64_t)s * 65536u / l);
}

typedef struct {                 /* a grain as the screen draws it */
    uint32_t at;                 /* where it reads now, Q16 of the loop */
    int32_t span;                /* the tape it plays, in columns of the strip */
    uint32_t bright, rev;        /* its window now, 0..255; backwards */
} grain_view_t;

static int grain_view(uint32_t h, uint32_t g, grain_view_t *v)   /* main loop: grain g of head h, 0 if none */
{
    grain_t q = eng.gr[h][g];    /* (a copy: the ISR moves it; a torn read only draws one frame wrong) */
    int32_t t;
    if (!q.len || !eng.len || !snd_play)
        return 0;
    v->at = tape_q16(q.pos >> 12);
    v->span = (int32_t)((uint64_t)q.len * q.inc / 4096u * (uint32_t)BAR_W_SND / eng.len);
    t = q.age < q.len - q.age ? q.age : q.len - q.age;
    t = q.fl ? t * 256 / q.fl : 256;
    v->bright = (uint32_t)(t > 255 ? 255 : t < 0 ? 0 : t);
    v->bright = 60u + v->bright * 196u / 256u;
    v->rev = q.rev;
    return 1;
}

static uint32_t head_q16(uint32_t h)        /* where a head is, Q16 of the loop (h 3: the record head) */
{
    uint32_t l = eng.len ? eng.len : 1u, p = h < 3u ? wrap_q(eng.hp[h], eng.poff[h], l << 12) >> 12 : eng.rp;
                                             /* (a playhead: where it reads, DRIFT POS included) */
    return p >= l ? 0u : (uint32_t)((uint64_t)p * 65536u / l);
}

static uint32_t tape_peak(uint32_t x, uint32_t w)   /* the screen: the tape's level under column x of w, 0..255 */
{
    uint32_t a = (uint32_t)((uint64_t)eng.len * x / w) >> PEAK_SH;
    uint32_t b = (uint32_t)((uint64_t)eng.len * (x + 1u) / w) >> PEAK_SH, m = 0;
    if (eng.busy)
        return 0;
    for (; a <= b && a < NPEAK; a++)
        m = eng.peak[a] > m ? eng.peak[a] : m;
    return m;
}

static void snd_init(void)
{
    uint32_t h;
    sin_init();
    synth_apply_all();
    eng.rnd = 12345u;
    for (h = 0; h < 3u; h++)
        eng.way[h] = 1;
    eng.noise = 22222u;
}

/* -------------------------------------------------------------- the ISR --- */
static __attribute__((noinline)) void note_on(uint32_t note, uint32_t key)
{
    const preset_t *p = &pre[eng.preset];
    voice_t *v = &eng.v[0];
    uint32_t i, oct = note / 12u, inc;
    for (i = 0; i < NV; i++) {                       /* a free voice, else the oldest */
        if (eng.v[i].st == E_OFF) {
            v = &eng.v[i];
            break;
        }
        if (eng.v[i].age < v->age)
            v = &eng.v[i];
    }
    inc = OCT4_INC[note % 12u];
    inc = oct >= 5u ? inc << (oct - 5u) : inc >> (5u - oct);
    v->cinc = inc;
    v->minc = (uint32_t)((uint64_t)inc * p->ratio >> 8);
    v->c2inc = inc + (uint32_t)((uint64_t)inc * p->dt >> 16);
    if (v->st == E_OFF) {                            /* a stolen voice goes on from where it is: no click */
        v->cph = v->mph = 0;
        v->c2ph = 0x40000000u;                       /* (a quarter turn apart: no doubled attack) */
        v->a = 0;
    }
    v->k = p->k0;
    v->st = E_ATT;
    v->note = (uint8_t)note;
    v->key = (uint8_t)key;
    v->down = 1;
    v->age = ++eng.age;
}

static void note_off(uint32_t note, uint32_t key)
{
    uint32_t i;
    for (i = 0; i < NV; i++) {
        voice_t *v = &eng.v[i];
        if (v->st != E_OFF && v->down && (key != 0xFFu ? v->key == key : v->key == 0xFFu && v->note == note)) {
            v->down = 0;
            if (!snd_hold)
                v->st = E_REL;
        }
    }
}

static __attribute__((noinline)) void midi_msg(uint32_t pkt)
{
    uint32_t st = (pkt >> 8) & 0xF0u, ch = (pkt >> 8) & 0x0Fu, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu, i;
    int lost = pkt == MIDI_LOST;                     /* a broken stream: every MIDI note released */
    if (!lost && glob[GP_MIDICH] && ch + 1u != (uint32_t)glob[GP_MIDICH])
        return;
    if (lost || (st == 0xB0u && (d1 == 120u || d1 == 123u))) {   /* (so do ALL SOUND OFF, ALL NOTES OFF) */
        for (i = 0; i < NV; i++)
            if (eng.v[i].key == 0xFFu && eng.v[i].st != E_OFF) {
                eng.v[i].down = 0;
                eng.v[i].st = E_REL;
            }
        return;
    }
    if (st == 0xB0u) {
        if (d1 - 20u < NCC) {
            cc_val[d1 - 20u] = (uint8_t)d2;
            cc_n[d1 - 20u]++;
        } else if (d1 == 64u) {                      /* (here, in order with the notes around it) */
            snd_hold = d2 >= 64u;
            cc_hold_n++;
        }
        return;
    }
    if (st == 0x90u && d2)
        note_on(d1, 0xFFu);
    else if (st == 0x80u || st == 0x90u)
        note_off(d1, 0xFFu);
}

static __attribute__((noinline)) void keys_changed(uint32_t now)
{
    uint32_t ch = now ^ eng.keys, k;
    eng.keys = now;
    for (k = 0; k < 27u; k++)
        if ((ch >> k) & 1u) {
            if ((now >> k) & 1u) {
                int32_t n = (int32_t)(NOTE_KEY0 + k) + 12 * snd_oct;
                note_on((uint32_t)(n < 0 ? 0 : n > 127 ? 127 : n), k);
            } else
                note_off(0, k);
        }
}

static void env_block(voice_t *v, const preset_t *p)   /* one block of a voice's envelopes */
{
    switch (v->st) {
    case E_ATT:
        v->a += p->att;
        if (v->a >= FULL) {
            v->a = FULL;
            v->st = E_DEC;
        }
        break;
    case E_DEC:
        v->a = p->sus + (int32_t)((int64_t)(v->a - p->sus) * p->dec >> 16);
        break;
    case E_REL:
        v->a = (int32_t)((int64_t)v->a * p->rel >> 16);
        if (v->a < 1 << 14)                          /* -60 dB: done */
            v->a = 0;
        break;
    }
    v->k = p->k1 + (int32_t)((int64_t)(v->k - p->k1) * p->kc >> 16);
}

static __attribute__((noinline)) void heads_wrap(uint32_t lq)   /* LENGTH got shorter: the heads back inside */
{
    uint32_t h;
    for (h = 0; h < 3u; h++) {
        uint32_t g;
        eng.hp[h] %= lq;
        for (g = 0; g < NGR; g++)
            eng.gr[h][g].pos %= lq;
    }
}

static __attribute__((noinline)) uint32_t grain_start(uint32_t h, uint32_t centre, uint32_t inc, uint32_t lq)
{
    const gset_t *s = &eng.gs[h];
    grain_t *g = &eng.gr[h][0];
    uint32_t i, r, back;
    for (i = 0; i < NGR; i++) {                      /* a free slot, else the oldest grain */
        if (!eng.gr[h][i].len) {
            g = &eng.gr[h][i];
            break;
        }
        if (eng.gr[h][i].age > g->age)
            g = &eng.gr[h][i];
    }
    r = eng.rnd = eng.rnd * 1664525u + 1013904223u;
    if (s->spray) {                                  /* SPRAY: somewhere around the head */
        int32_t off = ((int32_t)(r >> 16) - 32768) * (int32_t)(s->spray >> 4) >> 11;   /* (fits 32 bits) */
        int32_t l = (int32_t)(lq >> 12), p = ((int32_t)(centre >> 12) + off) % l;
        centre = (uint32_t)(p < 0 ? p + l : p) << 12 | (centre & 4095u);
    }
    inc = (uint32_t)((uint64_t)inc * s->fine >> 16);
    if (s->jitter) {                                 /* JITTER: this grain's pitch, up to +-half */
        int32_t j = (int32_t)((r >> 4) & 0xFFFu) - 2048;   /* -2048 .. 2047 */
        inc = (uint32_t)((int64_t)inc * (65536 + j * (int32_t)s->jitter * 16 / 100) >> 16);
    }
    back = head[h][HP_DIR] == 1 || (head[h][HP_DIR] == 2 && eng.way[h] < 0);
    if (s->reverse && ((r >> 8) & 127u) * 100u / 128u < s->reverse)   /* REVERSE: this grain the other way */
        back = !back;
    g->pos = centre >= lq ? 0u : centre;
    g->inc = inc ? inc : 1u;
    g->age = 0;
    g->len = s->len;
    g->fl = s->fl;
    g->finc = s->finc;
    g->rev = (uint8_t)back;
    return (uint32_t)(g - eng.gr[h]);
}

static inline uint32_t head_step(uint32_t h, uint32_t pos, uint32_t inc, uint32_t lq)  /* one move of a playhead */
{
    uint32_t dir = (uint32_t)head[h][HP_DIR], ping = dir == 2u;
    if (ping)
        dir = eng.way[h] > 0 ? 0u : 1u;
    if (dir == 0u) {
        pos += inc;
        if (pos >= lq) {
            if (ping) {
                eng.way[h] = -1;
                pos = 2u * lq - pos - 1u;
            } else
                pos -= lq;
        }
    } else if (pos >= inc)
        pos -= inc;
    else if (ping) {
        eng.way[h] = 1;
        pos = inc - pos;
    } else
        pos += lq - inc;
    return pos;
}

static __attribute__((noinline)) void tone(int32_t *b, uint32_t n)
{                                            /* TONE: the heads' sum through a tilt at ~800 Hz. Dark (< 0) takes
                                              * away the highs, bright (> 0) the lows, up to all of them at +-50;
                                              * never louder */
    uint32_t j, c;
    int32_t t = eng.tone_q < 0 ? -eng.tone_q : eng.tone_q;
    for (c = 0; c < 2u; c++) {
        int32_t lp = eng.tlp[c];
        for (j = 0; j < n; j++) {
            int32_t x = b[2u * j + c];
            x = x > 131071 ? 131071 : x < -131071 ? -131071 : x;
            lp += (x - lp) * 3530 >> 15;     /* one pole at ~800 Hz */
            b[2u * j + c] = x - ((eng.tone_q < 0 ? x - lp : lp) * t >> 15);
        }
        eng.tlp[c] = lp;
    }
}

static inline int32_t saturate(int32_t x)    /* SATURATE: straight below the knee, then bending smoothly to the
                                             * ceiling (never louder: a loop with FEEDBACK < 100 still fades) */
{
    int32_t a = x < 0 ? -x : x, d = a - eng.sat_t;
    if (d <= 0)
        return x;
    if (d >= 2 * (eng.sat_c - eng.sat_t))
        a = eng.sat_c;
    else                                     /* t + d - d^2 / 4r: slope 1 at the knee, 0 at the ceiling */
    {
        a = eng.sat_t + d - (int32_t)((uint64_t)((uint32_t)d * (uint32_t)d) * (uint32_t)eng.sat_k >> 30);
        a = a > eng.sat_c ? eng.sat_c : a;   /* (rising and <= the ceiling at every SATURATE: checked) */
    }
    return x < 0 ? -a : a;
}

static void snd_audio(int32_t *out, uint32_t n)
{
    int32_t syn[CTL], hb[2u * CTL];
    uint32_t pkt, i, j, keys = fm1_in.notes, tape_on = !eng.busy && eng.len;
    const preset_t *p;
    int32_t dry = glob[GP_DRY] * 327, vol = glob[GP_VOLUME] * 327;   /* % -> Q15 */

    if (eng.stop_req) {                              /* app_audio_stop: every voice silent at once */
        eng.stop_req = 0;
        for (i = 0; i < NV; i++) {
            eng.v[i].st = E_OFF;
            eng.v[i].a = 0;
        }
        rev.run = 0;                                 /* (and the reverb's tail) */
        while (midi_in_take(&pkt, 0))
            ;
    }
    eng.preset = snd_preset < NPRESET ? snd_preset : 0u;
    p = &pre[eng.preset];
    while (midi_in_take(&pkt, 0))
        midi_msg(pkt);
    if (fm1_in.buttons & panel_mask(B_HOME))        /* HOME held: the keys pressed now mute heads, play no note */
        eng.kmask |= keys & ~eng.kraw;
    eng.kraw = keys;
    eng.kmask &= keys;                               /* (until let go) */
    keys &= ~eng.kmask;
    if (keys != eng.keys)
        keys_changed(keys);
    if (eng.hold_was && !snd_hold)                   /* HOLD off: the latched notes go */
        for (i = 0; i < NV; i++)
            if (!eng.v[i].down && eng.v[i].st != E_OFF)
                eng.v[i].st = E_REL;
    eng.hold_was = snd_hold;

    /* the synth */
    for (j = 0; j < n; j++)
        syn[j] = 0;
    for (i = 0; i < NV; i++) {
        voice_t *v = &eng.v[i];
        int32_t a0, acc, da, k;
        uint32_t cph, mph, c2ph, ns = eng.noise, dual = p->dt != 0u;
        if (v->st == E_OFF)
            continue;
        a0 = v->a >> 9;
        env_block(v, p);
        if (v->st == E_REL && !v->a)
            v->st = E_OFF;
        acc = a0 << 5;
        da = (v->a >> 9) - a0;                       /* linear across the block (n = CTL = 32) */
        k = v->k;
        cph = v->cph;
        mph = v->mph;
        c2ph = v->c2ph;
        for (j = 0; j < n; j++) {
            int32_t m, s;
            uint32_t pm;
            mph += v->minc;
            m = SIN[mph >> (32u - SIN_BITS)];
            pm = (uint32_t)(m * k);
            cph += v->cinc;
            s = SIN[(cph + pm) >> (32u - SIN_BITS)];
            if (dual) {                              /* DETUNE: a quieter second carrier, a shimmer (3/4 + 1/4) */
                c2ph += v->c2inc;
                s = (3 * s + SIN[(c2ph + pm) >> (32u - SIN_BITS)]) >> 2;
            }
            if (p->noise) {
                ns = ns * 1664525u + 1013904223u;
                eng.nlp += ((int32_t)(ns >> 16) - 32768 - eng.nlp) >> 2;
                s += eng.nlp * p->noise >> 15;
            }
            syn[j] += (s * (acc >> 5) >> 15) * VGAIN >> 15;
            acc += da;
        }
        eng.noise = ns;
        v->cph = cph;
        v->mph = mph;
        v->c2ph = c2ph;
    }

    /* the tape and the playheads */
    for (j = 0; j < n; j++)                          /* the synth, dry */
        out[2u * j] = out[2u * j + 1u] = syn[j] * dry >> 15;
    if (tape_on) {
        uint32_t lq = eng.len << 12, h, sh = eng.div_sh;
        if (eng.rp >= eng.len)
            eng.rp = 0;
        if (eng.hp[0] >= lq || eng.hp[1] >= lq || eng.hp[2] >= lq)
            heads_wrap(lq);
        if (snd_rec) {                               /* the record head */
            int32_t in_g = recp[RP_INPUT] * 327, fb = tape[TP_FEEDBACK] * 327;
            for (j = 0; j < n; j++) {
                eng.in_acc += syn[j];
                if (++eng.tick >> sh) {
                    uint32_t r = eng.rp;
                    int32_t old = tape_rd(r), x, ax, o;
                    x = ((eng.in_acc >> sh) * in_g >> 15) * eng.sat_in >> 8;   /* (SATURATE drives it) */
                    o = old * fb;
                    x += (o + (o < 0 ? 32767 : 0)) >> 15;     /* towards zero: a frozen loop fades to silence */
                    if (eng.sat_k)
                        x = saturate(x);
                    x = x > 32767 ? 32767 : x < -32767 ? -32767 : x;
                    tape_wr(r, x);
                    ax = x < 0 ? -x : x;
                    if ((r & ((1u << PEAK_SH) - 1u)) == 0u)
                        eng.peak[r >> PEAK_SH] = 0;
                    if ((uint32_t)(ax >> 7) > eng.peak[r >> PEAK_SH])
                        eng.peak[r >> PEAK_SH] = (uint8_t)(ax >> 7);
                    eng.rp = r + 1u >= eng.len ? 0u : r + 1u;
                    eng.tick = 0;
                    eng.in_acc = 0;
                }
            }
        }
        if (snd_play) {                              /* the three playheads: grains, each into hb */
            memset(hb, 0, sizeof hb);
            int32_t wf = 65536;                      /* WOW: all heads' pitch x wf / 65536 this block */
            eng.wph1 += 2181800u * n >> 5;           /* 0.7 Hz */
            eng.wph2 += 16100000u * n >> 5;          /* 5.2 Hz: the flutter */
            if (eng.wow_d) {                         /* 0.8 the slow wobble + 0.2 the flutter */
                int32_t w = (SIN[eng.wph1 >> 21] * 26214 + SIN[eng.wph2 >> 21] * 6553) >> 15;
                wf += w * eng.wow_d >> 15;
            }
            for (h = 0; h < 3u; h++) {
                const gset_t *gs = &eng.gs[h];
                uint32_t centre = eng.hp[h], g;
                int32_t d = head[h][HP_DEPTH], v = d ? drift(h, n) : 0, tg = head[h][HP_TARGET];
                int32_t poff0 = eng.poff[h], dpoff, hwf = wf, dl = 32768;
                int32_t ipan = head[h][HP_PAN] + 50;
                uint32_t scan, pitch0, pitch, gi[NGR], pan;   /* (gi: its grains' steps this block: WOW, DRIFT) */
                int32_t lvl = (snd_heads >> h & 1u) ? head[h][HP_LEVEL] * 327 : 0, gl, gr, next = eng.next[h];
                if (tg == DT_SPEED)                  /* DRIFT: up to +-50 % of the pitch */
                    hwf = (int32_t)((int64_t)wf * (65536 + ((v * d >> 4) * 655 >> 12)) >> 16);
                {                                    /* POS: where the read point should be */
                    int32_t want = tg == DT_POS ? (int32_t)((int64_t)v * eng.dspan[h] >> 15) * 4096 : 0;
                    int32_t most = (int32_t)(n >> sh) << 12;   /* plain tape: it may not jump (a DEPTH
                                                      * turn, TARGET away from POS): +-1x the speed at most */
                    if (!gs->every)
                        want = want > poff0 + most ? poff0 + most : want < poff0 - most ? poff0 - most : want;
                    eng.poff[h] = want;
                }
                dpoff = (eng.poff[h] - poff0) >> 5;  /* (glides over the block) */
                if (tg == DT_LEVEL)                  /* down to 1 - DEPTH at the bottom of its swing */
                    dl = 32768 - ((d * (32767 - v) >> 3) * 41 >> 10);   /* (x 41 / 8192 ~ / 200) */
                if (tg == DT_PAN) {
                    ipan += v * d >> 16;             /* up to +-50 */
                    ipan = ipan < 0 ? 0 : ipan > 100 ? 100 : ipan;
                }
                pan = (uint32_t)ipan;
                scan = (((uint32_t)head[h][HP_SCAN] * 10486u >> 8) >> sh) * (uint32_t)hwf >> 16;   /* x 4096/100 */
                pitch0 = ((uint32_t)head[h][HP_SPEED] * 10486u >> 8) >> sh;   /* a new grain's step */
                pitch = pitch0 * (uint32_t)hwf >> 16;                         /* (WOW, DRIFT: per block) */
                int32_t cur = eng.hl[h];
                cur = lvl > cur + 1024 ? cur + 1024 : lvl < cur - 1024 ? cur - 1024 : lvl;   /* ~25 ms to glide */
                eng.hl[h] = cur;
                if (!gs->every)                      /* DENSITY OFF: tape, travelling at SPEED */
                    scan = pitch;
                if (!cur) {                          /* silent: it only travels, its grains end */
                    eng.hp[h] = head_step(h, centre, scan * n, lq);
                    for (g = 0; g < NGR; g++)
                        eng.gr[h][g].len = 0;
                    continue;
                }
                lvl = (cur * gs->gain >> 15) * dl >> 15;
                gl = SIN[(100u - pan) * 5243u >> 10] * lvl >> 15;        /* equal power: x 512 / 100 */
                gr = SIN[pan * 5243u >> 10] * lvl >> 15;
                if (!gs->every) {
                    for (g = 0; g < NGR; g++)
                        eng.gr[h][g].len = 0;
                    for (j = 0; j < n; j++) {        /* read where the head is (+ DRIFT POS), interpolated */
                        uint32_t e = wrap_q(centre, poff0 += dpoff, lq);
                        uint32_t a = e >> 12, b = a + 1u >= eng.len ? 0u : a + 1u;
                        int32_t s0 = tape_rd(a), x = s0 + ((tape_rd(b) - s0) * (int32_t)(e & 4095u) >> 12);
                        hb[2u * j] += (x >> 2) * gl >> 13;
                        hb[2u * j + 1u] += (x >> 2) * gr >> 13;
                        centre = head_step(h, centre, scan, lq);
                    }
                    eng.hp[h] = centre;
                    continue;
                }
                for (g = 0; g < NGR; g++)
                    gi[g] = (uint32_t)((uint64_t)eng.gr[h][g].inc * (uint32_t)hwf >> 16);
                for (j = 0; j < n; j++) {
                    int32_t acc = 0;
                    if (--next <= 0) {               /* a new grain where the head is now (WOW: from its start) */
                        g = grain_start(h, wrap_q(centre, eng.poff[h], lq), pitch0, lq);   /* (+ DRIFT POS) */
                        gi[g] = (uint32_t)((uint64_t)eng.gr[h][g].inc * (uint32_t)hwf >> 16);
                        next += gs->every;
                    }
                    for (g = 0; g < NGR; g++) {
                        grain_t *q = &eng.gr[h][g];
                        uint32_t a, b, pos = q->pos;
                        int32_t s0, x, t, w;
                        if (!q->len)
                            continue;
                        a = pos >> 12;
                        b = a + 1u >= eng.len ? 0u : a + 1u;
                        s0 = tape_rd(a);
                        x = s0 + ((tape_rd(b) - s0) * (int32_t)(pos & 4095u) >> 12);
                        t = q->age < q->fl ? q->age * q->finc >> 8
                            : q->age >= q->len - q->fl ? (q->len - q->age) * q->finc >> 8 : 65536;
                        if (t >= 65536)
                            w = 32767;
                        else {                       /* the fade: sin^2, a Hann half (two halves sum to 1) */
                            w = SIN[t >> 7];
                            w = w * w >> 15;
                        }
                        acc += x * w >> 15;
                        if (q->rev)
                            pos = pos >= gi[g] ? pos - gi[g] : pos + lq - gi[g];
                        else if ((pos += gi[g]) >= lq)
                            pos -= lq;
                        q->pos = pos;
                        if (++q->age >= q->len)
                            q->len = 0;
                    }
                    hb[2u * j] += (acc >> 2) * gl >> 13;
                    hb[2u * j + 1u] += (acc >> 2) * gr >> 13;
                    centre = head_step(h, centre, scan, lq);
                }
                eng.hp[h] = centre;
                eng.next[h] = next;
            }
            tone(hb, n);                             /* (always, so it never starts from an old state: TONE 0
                                                      * passes the heads through unchanged) */
            for (j = 0; j < 2u * n; j++)
                out[j] += hb[j];
        } else
            eng.tlp[0] = eng.tlp[1] = 0;
    }

    if (rev.run || rev.wet_to)                       /* (n is CTL, as platform calls it) */
        rev_block(out);

    for (j = 0; j < 2u * n; j++) {                  /* VOLUME, then a soft knee into Q15 */
        int32_t s = out[j], a;
        s = s > 131071 ? 131071 : s < -131071 ? -131071 : s;
        s = s * (vol >> 2) >> 13;
        a = s < 0 ? -s : s;
        if (a > KNEE) {                              /* above -6 dB: bends smoothly to full scale */
            int32_t d = a - KNEE;
            a = d >= 32768 ? 32767 : KNEE + d - (d * d >> 16);   /* slope 1 at the knee, 0 at full scale */
            a = a > 32767 ? 32767 : a;
            s = s < 0 ? -a : a;
        }
        out[j] = s;
    }
}
