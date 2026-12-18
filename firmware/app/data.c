/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 GHOSTDAD */
/* FM1ogene's parameters (docs/SPEC.md): three playheads (page PLAYHEAD, GRAINS, DRIFT each), the record head, the
 * shared TAPE page and GLOBAL. Every value is an int16_t in its own range; a page is four of them. Main loop only
 * (milestone 1a: nothing here reaches the sound yet but VOLUME). */

enum { H_P1, H_P2, H_P3, H_REC, NHEAD };                      /* SELECT: the three playheads, then the record head */
enum { PG_HEAD, PG_GRAIN, PG_DRIFT, PG_TAPE, PG_GLOBAL, NPG }; /* EDIT ENV LFO FX GLO */
enum { F_NUM, F_PCT, F_SPEED, F_PAN, F_OPT, F_MS, F_SIGNED, F_CH, F_ACT };
enum { SN_OCT, SN_FIFTH, SN_FREE, NSNAP };                     /* SCL: how SPEED snaps */
enum { HP_SPEED, HP_DIR, HP_LEVEL, HP_PAN, HP_SIZE, HP_SPRAY, HP_SHAPE, HP_DENS,
       HP_RATE, HP_DEPTH, HP_TARGET, HP_WANDER, NHP };          /* a playhead's 12 values: page p, knob k = 4p + k */
enum { RP_INPUT, RP_FEEDBACK, RP_LENGTH, RP_CLEAR };            /* the record head's page (FEEDBACK is TAPE's) */
enum { TP_FEEDBACK, TP_SATURATE, TP_WOW, TP_TONE };
enum { GP_TAPE, GP_VOLUME, GP_DRY, GP_MIDICH };
#define NSCENE 8u
#define NPRESET 8u

typedef struct {
    const char *label;
    int16_t lo, hi, def, step;   /* step: one detent; a fast turn moves 4 */
    uint8_t fmt;
    const char *const *opts;     /* F_OPT: the names, lo .. hi */
} pdef_t;

static const char *const DIR_OPT[] = {"FWD", "REV", "PING"};
static const char *const TARGET_OPT[] = {"SPEED", "POS", "LEVEL", "PAN"};
static const char *const TAPEQ_OPT[] = {"HI", "MID", "LO"};
static const char *const SNAP_NAME[NSNAP] = {"OCT", "5TH", "FREE"};
static const char *const PRESET_NAME[NPRESET] = {"PAD", "GLASS", "REED", "BOW", "AIR", "BELL", "DUST", "SUB"};
static const char *const PAGE_NAME[NPG] = {"PLAYHEAD", "GRAINS", "DRIFT", "TAPE", "GLOBAL"};
static const char *const HEAD_NAME[NHEAD] = {"1", "2", "3", "REC"};

/* the playhead's pages; SPEED is a magnitude in hundredths (DIRECTION gives the way), snapped by SCL */
static const pdef_t HEAD_DEF[NHP] = {
    {"SPEED", 25, 200, 100, 1, F_SPEED, 0},   {"DIRECTION", 0, 2, 0, 1, F_OPT, DIR_OPT},
    {"LEVEL", 0, 100, 70, 1, F_PCT, 0},       {"PAN", -50, 50, 0, 1, F_PAN, 0},
    {"SIZE", 20, 800, 200, 10, F_MS, 0},      {"SPRAY", 0, 100, 10, 1, F_PCT, 0},
    {"SHAPE", 0, 100, 70, 1, F_PCT, 0},       {"DENSITY", 1, 4, 2, 1, F_NUM, 0},
    {"RATE", 0, 100, 20, 1, F_PCT, 0},        {"DEPTH", 0, 100, 15, 1, F_PCT, 0},
    {"TARGET", 0, 3, 1, 1, F_OPT, TARGET_OPT}, {"WANDER", 0, 100, 30, 1, F_PCT, 0},
};
static const pdef_t REC_DEF[4] = {
    {"INPUT", 0, 100, 80, 1, F_PCT, 0},       {"FEEDBACK", 0, 100, 70, 1, F_PCT, 0},
    {"LENGTH", 10, 100, 100, 1, F_PCT, 0},    {"CLEAR", 0, 1, 0, 1, F_ACT, 0},
};
static const pdef_t TAPE_DEF[4] = {
    {"FEEDBACK", 0, 100, 70, 1, F_PCT, 0},    {"SATURATE", 0, 100, 20, 1, F_PCT, 0},
    {"WOW", 0, 100, 10, 1, F_PCT, 0},         {"TONE", -50, 50, 0, 1, F_SIGNED, 0},
};
static const pdef_t GLOB_DEF[4] = {
    {"TAPE", 0, 2, 1, 1, F_OPT, TAPEQ_OPT},   {"VOLUME", 0, 100, 80, 1, F_PCT, 0},
    {"DRY", 0, 100, 30, 1, F_PCT, 0},         {"MIDI CH", 0, 16, 0, 1, F_CH, 0},
};
/* the three playheads' own starting points: different speeds, ways and places in the stereo field */
static const int16_t HEAD_START[3][4] = {{100, 0, 70, -30}, {50, 1, 60, 30}, {200, 2, 40, 0}};

static int16_t head[3][NHP];     /* the playheads */
static int16_t recp[4];          /* the record head: INPUT, (FEEDBACK: tape[0]), LENGTH, CLEAR */
static int16_t tape[4];
static int16_t glob[4];

/* speed snapping (hundredths): the steps of each SCL mode; FREE moves by 1 */
static const int16_t SNAP_OCT[] = {25, 50, 100, 200};
static const int16_t SNAP_FIFTH[] = {25, 38, 50, 75, 100, 150, 200};

static int16_t clamp16(int32_t v, int32_t lo, int32_t hi) { return (int16_t)(v < lo ? lo : v > hi ? hi : v); }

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
    v = clamp16(v, 25, 200);
    if (!l)
        return (int16_t)v;
    for (i = 1; i < n; i++)
        if ((v > l[i] ? v - l[i] : l[i] - v) < (v > l[best] ? v - l[best] : l[best] - v))
            best = i;
    return l[best];
}

static int16_t speed_turn(int32_t v, int32_t steps, uint32_t mode)   /* SPEED turned: whole steps of the mode */
{
    uint32_t n, i;
    int32_t at = 0;
    const int16_t *l = snap_list(mode, &n);
    if (!l)
        return clamp16(v + steps, 25, 200);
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
    head[H_P2][HP_SIZE] = 400;
    head[H_P3][HP_SIZE] = 120;
    for (i = 0; i < 4u; i++) {
        recp[i] = REC_DEF[i].def;
        tape[i] = TAPE_DEF[i].def;
        glob[i] = GLOB_DEF[i].def;
    }
}

/* page pg's knob k for head h: its definition and its value (FEEDBACK on the record head's page is TAPE's) */
static const pdef_t *pdef(uint32_t h, uint32_t pg, uint32_t k)
{
    if (pg == PG_TAPE)
        return &TAPE_DEF[k];
    if (pg == PG_GLOBAL)
        return &GLOB_DEF[k];
    if (h == H_REC)
        return pg == PG_HEAD ? &REC_DEF[k] : 0;              /* the record head has no grains or drift */
    return &HEAD_DEF[4u * pg + k];
}

static int16_t *pval(uint32_t h, uint32_t pg, uint32_t k)
{
    if (pg == PG_TAPE)
        return &tape[k];
    if (pg == PG_GLOBAL)
        return &glob[k];
    if (h == H_REC)
        return pg != PG_HEAD ? 0 : k == RP_FEEDBACK ? &tape[TP_FEEDBACK] : &recp[k];
    return &head[h][4u * pg + k];
}
