/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 GHOSTDAD */
/* FM1ogene's parameters (docs/SPEC.md): three playheads (pages PLAYHEAD 1 and 2, GRAINS, DRIFT each), the record
 * head, the shared TAPE page, GLOBAL and the SYNTH pages. Every value is an int16_t in its own range; a page is four
 * of them. The main loop writes them; sound.c reads them (aligned int16: no torn reads). */

enum { H_P1, H_P2, H_P3, H_REC, NHEAD };                      /* SELECT: the three playheads, then the record head */
enum { PG_HEAD, PG_GRAIN, PG_DRIFT, PG_HEAD2, PG_TAPE, PG_REV, PG_GLOBAL, PG_SYN1, PG_SYN2,
       NPG };                                                  /* EDIT ENV LFO EDIT FX FX GLO SEQ SEQ */
enum { F_NUM, F_PCT, F_SPEED, F_PAN, F_OPT, F_MS, F_SIGNED, F_CH, F_ACT, F_TIME, F_SCAN, F_HZ, F_RT };
enum { DT_SPEED, DT_POS, DT_LEVEL, DT_PAN };                    /* DRIFT's TARGET */
enum { SP_ATTACK, SP_RELEASE, SP_BRIGHT, SP_COLOUR, SP_DECAY, SP_SUSTAIN, SP_NOISE, SP_DETUNE, NSP }; /* SYNTH 1, 2 */
enum { SN_OCT, SN_FIFTH, SN_FREE, NSNAP };                     /* SCL: how SPEED snaps */
enum { HP_SPEED, HP_SCAN, HP_LEVEL, HP_PAN, HP_SIZE, HP_SPRAY, HP_SHAPE, HP_DENS,
       HP_RATE, HP_DEPTH, HP_TARGET, HP_WANDER, HP_DIR, HP_REVERSE, HP_JITTER, HP_FINE, NHP };
                                 /* a playhead's 16 values: page p (PG_HEAD .. PG_HEAD2), knob k = 4p + k */
enum { RP_INPUT, RP_FEEDBACK, RP_LENGTH, RP_CLEAR };            /* the record head's page (FEEDBACK is TAPE's) */
enum { TP_FEEDBACK, TP_SATURATE, TP_WOW, TP_TONE };
enum { VP_SPARE, VP_DECAY, VP_TONE, VP_MIX };                   /* the reverb as stored; the page: from VP_DECAY */
enum { GP_TAPE, GP_VOLUME, GP_DRY, GP_MIDICH };
#define NSCENE 8u
#define NPRESET 8u

static int16_t clamp16(int32_t v, int32_t lo, int32_t hi) { return (int16_t)(v < lo ? lo : v > hi ? hi : v); }

typedef struct {
    const char *label;
    int16_t lo, hi, def, step;   /* step: one detent; a fast turn moves 4 */
    uint8_t fmt;
    const char *const *opts;     /* F_OPT: the names, lo .. hi */
} pdef_t;

static const char *const DIR_OPT[] = {"FWD", "REV", "PING"};
static const char *const DENS_OPT[] = {"OFF", "1", "2", "3", "4"};   /* OFF: no grains, the head plays as tape */
static const char *const TARGET_OPT[] = {"SPEED", "POS", "LEVEL", "PAN"};
static const char *const TAPEQ_OPT[] = {"HI", "MID", "LO"};
static const char *const SNAP_NAME[NSNAP] = {"OCT", "5TH", "FREE"};
static const char *const PRESET_NAME[NPRESET] = {"PAD", "GLASS", "REED", "BOW", "AIR", "BELL", "DUST", "SUB"};
static const char *const PAGE_NAME[NPG] = {"PLAYHEAD", "GRAINS", "DRIFT", "PLAYHEAD", "TAPE", "REVERB", "GLOBAL",
                                          "SYNTH", "SYNTH"};
static const char *const HEAD_NAME[NHEAD] = {"1", "2", "3", "REC"};

/* the synth's pages (SEQ): the current ALGORITHM preset's sound. COLOUR is the FM modulator's ratio to the note */
static const char *const COLOUR_OPT[] = {"0.5", "1", "1.5", "2", "3", "3.5", "4", "5.4", "7"};
static const uint16_t COLOUR_X100[] = {50, 100, 150, 200, 300, 350, 400, 540, 700};
static const pdef_t SYN_DEF[NSP] = {
    {"ATTACK", 1, 4000, 10, 1, F_TIME, 0},    {"RELEASE", 10, 8000, 500, 1, F_TIME, 0},
    {"BRIGHT", 0, 100, 50, 1, F_NUM, 0},      {"COLOUR", 0, 8, 1, 1, F_OPT, COLOUR_OPT},
    {"DECAY", 10, 8000, 500, 1, F_TIME, 0},   {"SUSTAIN", 0, 100, 80, 1, F_PCT, 0},
    {"NOISE", 0, 100, 0, 1, F_PCT, 0},        {"DETUNE", 0, 50, 0, 1, F_NUM, 0},
};
/* each preset's own starting sound (BRIGHT 50: the FM depth as designed; DETUNE in cents) */
static const int16_t SYN_START[NPRESET][NSP] = {
    /* PAD   */ {600, 1800, 50, 1, 800, 80, 0, 0},
    /* GLASS */ {8, 1400, 50, 6, 600, 35, 0, 0},
    /* REED  */ {40, 250, 50, 1, 200, 85, 0, 0},
    /* BOW   */ {350, 700, 50, 1, 400, 90, 5, 0},
    /* AIR   */ {500, 1500, 50, 1, 600, 70, 35, 0},
    /* BELL  */ {2, 2500, 50, 5, 2500, 0, 0, 0},
    /* DUST  */ {3, 400, 50, 7, 250, 15, 20, 0},
    /* SUB   */ {15, 350, 50, 0, 400, 80, 0, 0},
};
static int16_t synp[NPRESET][NSP];  /* the presets as edited */
static uint8_t cur_preset;          /* the one ALGORITHM chose (the SYNTH pages edit it) */

static int16_t time_turn(int32_t v, int32_t steps, const pdef_t *d)   /* ms values: finer when short */
{
    int32_t st = v < 50 ? 1 : v < 200 ? 5 : v < 1000 ? 20 : 100;
    return clamp16(v + steps * st, d->lo, d->hi);
}

/* the playhead's pages. SPEED is the grains' pitch (hundredths, snapped by SCL), SCAN how fast the head travels
 * along the tape (0: frozen in place); both magnitudes, DIRECTION gives the way. SCAN = SPEED plays like tape. */
static const pdef_t HEAD_DEF[NHP] = {
    {"SPEED", 25, 800, 100, 1, F_SPEED, 0},   {"SCAN", 0, 800, 100, 1, F_SCAN, 0},
    {"LEVEL", 0, 100, 70, 1, F_PCT, 0},       {"PAN", -50, 50, 0, 1, F_PAN, 0},
    {"SIZE", 20, 800, 200, 1, F_TIME, 0},      {"SPRAY", 0, 100, 10, 1, F_PCT, 0},
    {"SHAPE", 0, 100, 40, 1, F_PCT, 0},       {"DENSITY", 0, 4, 0, 1, F_OPT, DENS_OPT},
    {"RATE", 0, 100, 40, 1, F_HZ, 0},         {"DEPTH", 0, 100, 0, 1, F_PCT, 0},
    {"TARGET", 0, 3, 1, 1, F_OPT, TARGET_OPT}, {"WANDER", 0, 100, 30, 1, F_PCT, 0},
    {"DIRECTION", 0, 2, 0, 1, F_OPT, DIR_OPT}, {"REVERSE", 0, 100, 0, 1, F_PCT, 0},
    {"JITTER", 0, 100, 0, 1, F_PCT, 0},       {"FINE", -50, 50, 0, 1, F_SIGNED, 0},
};
static const pdef_t REC_DEF[4] = {
    {"INPUT", 0, 100, 80, 1, F_PCT, 0},       {"FEEDBACK", 0, 100, 70, 1, F_PCT, 0},
    {"LENGTH", 10, 100, 100, 1, F_PCT, 0},    {"CLEAR", 0, 1, 0, 1, F_ACT, 0},
};
static const pdef_t TAPE_DEF[4] = {
    {"FEEDBACK", 0, 100, 70, 1, F_PCT, 0},    {"SATURATE", 0, 100, 0, 1, F_PCT, 0},
    {"WOW", 0, 100, 0, 1, F_PCT, 0},          {"TONE", -50, 50, 0, 1, F_SIGNED, 0},
};
static const pdef_t REV_DEF[4] = {      /* (DECAY 100: FREEZE; the first is stored, not used or shown) */
    {"-", 0, 100, 70, 1, F_NUM, 0},           {"DECAY", 0, 100, 60, 1, F_RT, 0},
    {"TONE", 0, 100, 50, 1, F_NUM, 0},        {"MIX", 0, 100, 0, 1, F_PCT, 0},
};
static const pdef_t GLOB_DEF[4] = {
    {"TAPE", 0, 2, 1, 1, F_OPT, TAPEQ_OPT},   {"VOLUME", 0, 100, 80, 1, F_PCT, 0},
    {"DRY", 0, 100, 30, 1, F_PCT, 0},         {"MIDI CH", 0, 16, 0, 1, F_CH, 0},
};
/* the three playheads' own starting points: different speeds, ways and places in the stereo field */
static const int16_t HEAD_START[3][4] = {{100, 100, 70, -30}, {50, 50, 60, 30}, {200, 200, 40, 0}};
static const int16_t DIR_START[3] = {0, 1, 2};    /* FWD, REV, PING */

static int16_t head[3][NHP];     /* the playheads */
static int16_t recp[4];          /* the record head: INPUT, (FEEDBACK: tape[0]), LENGTH, CLEAR */
static int16_t tape[4];
static int16_t revp[4];
static int16_t glob[4];

/* speed snapping (hundredths): the steps of each SCL mode; FREE moves by 1 */
static const int16_t SNAP_OCT[] = {25, 50, 100, 200, 400, 800};
static const int16_t SNAP_FIFTH[] = {25, 38, 50, 75, 100, 150, 200, 300, 400, 600, 800};


static const int16_t *snap_list(uint32_t mode, uint32_t *n)
{
    if (mode == SN_OCT) {
        *n = sizeof SNAP_OCT / sizeof SNAP_OCT[0];
        return SNAP_OCT;
    }
    if (mode == SN_FIFTH) {
        *n = sizeof SNAP_FIFTH / sizeof SNAP_FIFTH[0];
        return SNAP_FIFTH;
    }
    *n = 0;
    return 0;
}

static int16_t snap_speed(int32_t v, uint32_t mode)         /* the nearest step of the mode */
{
    uint32_t n, i, best = 0;
    const int16_t *l = snap_list(mode, &n);
    v = clamp16(v, 25, 800);
    if (!l)
        return (int16_t)v;
    for (i = 1; i < n; i++)
        if ((v > l[i] ? v - l[i] : l[i] - v) < (v > l[best] ? v - l[best] : l[best] - v))
            best = i;
    return l[best];
}

static uint32_t drift_mhz(int32_t r)      /* DRIFT RATE 0..100 -> 20 mHz .. 10 Hz, in even steps (500^(r/100)) */
{
    uint32_t f = 65536u * 20u;             /* Q16 mHz */
    int32_t i;
    for (i = 0; i < r; i++)
        f = (uint32_t)((uint64_t)f * 69739u >> 16);   /* (500^(1/100) = 1.06413) */
    return (f + 32768u) >> 16;
}

static int16_t scan_turn(int32_t v, int32_t steps)          /* SCAN: from 0 (frozen), finer when slow */
{
    return clamp16(v + steps * (v < 200 ? 1 : v < 400 ? 2 : 5), 0, 800);
}

static int16_t speed_turn(int32_t v, int32_t steps, uint32_t mode)   /* SPEED turned: whole steps of the mode */
{
    uint32_t n, i;
    int32_t at = 0;
    const int16_t *l = snap_list(mode, &n);
    if (!l)                                                   /* FREE: finer near 1x, quicker high up */
        return clamp16(v + steps * (v < 200 ? 1 : v < 400 ? 2 : 5), 25, 800);
    v = snap_speed(v, mode);
    for (i = 0; i < n; i++)
        if (l[i] == v)
            at = (int32_t)i;
    at += steps;
    return l[at < 0 ? 0 : at >= (int32_t)n ? (int32_t)n - 1 : at];
}

static void data_defaults(void)
{
    uint32_t h, i;
    for (h = 0; h < 3u; h++) {
        for (i = 0; i < NHP; i++)
            head[h][i] = HEAD_DEF[i].def;
        for (i = 0; i < 4u; i++)
            head[h][i] = HEAD_START[h][i];
    }
    for (h = 0; h < 3u; h++)
        head[h][HP_DIR] = DIR_START[h];
    head[H_P2][HP_SIZE] = 400;
    head[H_P3][HP_SIZE] = 120;
    head[H_P2][HP_SPRAY] = 30;
    head[H_P3][HP_SPRAY] = 20;
    for (h = 0; h < NPRESET; h++)
        for (i = 0; i < NSP; i++)
            synp[h][i] = SYN_START[h][i];
    for (i = 0; i < 4u; i++) {
        recp[i] = REC_DEF[i].def;
        tape[i] = TAPE_DEF[i].def;
        revp[i] = REV_DEF[i].def;
        glob[i] = GLOB_DEF[i].def;
    }
}

/* a MIDI CC's 0 .. 127 as a value of d: both ends reached; SPEED even in octaves and snapped, SCAN and the times finer
 * at the low end */
static int16_t cc_value(const pdef_t *d, uint32_t c, uint32_t snap)
{
    int32_t span = d->hi - d->lo, v = (int32_t)c;
    if (d->fmt == F_SPEED) {                                  /* 25 x 2^(5 c / 127), straight within an octave */
        int32_t o = v * 5 / 127, r = v * 5 % 127;
        return snap_speed((25 << o) * (127 + r) / 127, snap);
    }
    if (d->fmt == F_SCAN || d->fmt == F_TIME)
        return (int16_t)(d->lo + span * (v * v) / 16129);
    return (int16_t)(d->lo + (span * v + 63) / 127);
}

/* page pg's knob k for head h: its definition and its value (FEEDBACK on the record head's page is TAPE's) */
static const pdef_t *pdef(uint32_t h, uint32_t pg, uint32_t k)
{
    if (pg == PG_SYN1 || pg == PG_SYN2)
        return &SYN_DEF[(pg - PG_SYN1) * 4u + k];
    if (pg == PG_TAPE)
        return &TAPE_DEF[k];
    if (pg == PG_REV)
        return k < 3u ? &REV_DEF[VP_DECAY + k] : 0;
    if (pg == PG_GLOBAL)
        return &GLOB_DEF[k];
    if (h == H_REC)
        return pg == PG_HEAD ? &REC_DEF[k] : 0;              /* the record head has no grains or drift */
    return &HEAD_DEF[4u * pg + k];
}

static int16_t *pval(uint32_t h, uint32_t pg, uint32_t k)
{
    if (pg == PG_SYN1 || pg == PG_SYN2)
        return &synp[cur_preset][(pg - PG_SYN1) * 4u + k];
    if (pg == PG_TAPE)
        return &tape[k];
    if (pg == PG_REV)
        return k < 3u ? &revp[VP_DECAY + k] : 0;
    if (pg == PG_GLOBAL)
        return &glob[k];
    if (h == H_REC)
        return pg != PG_HEAD ? 0 : k == RP_FEEDBACK ? &tape[TP_FEEDBACK] : &recp[k];
    return &head[h][4u * pg + k];
}
