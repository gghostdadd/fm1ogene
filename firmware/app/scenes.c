/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 GHOSTDAD */
/* What is kept in the flash (store.c): the settings in slot 0, scenes 1-8 in slots 1-8. The tape itself is not.
 * STORED FORMATS ARE APPEND-ONLY: new fields go at the end of these structs, a shorter old record leaves them at
 * their defaults, and from here on the HP_, SP_, TP_ and GP_ numbers, the presets and every option's number keep their
 * meaning. Every loaded value is clamped to its range. Main loop only. */
#define SLOT_SETTINGS 0u
#define SLOT_SCENE 1u            /* scene n (0 .. 7) in slot 1 + n */

typedef struct {
    int16_t head[3][16];         /* the playheads, HP_ order */
    int16_t input, length;       /* the record head */
    int16_t tape[4];
    int16_t synp[8][8];          /* every preset as edited */
    uint8_t preset, mute;        /* ALGORITHM; the playheads muted (bit h) */
    /* 238 bytes: 0.1 */
    int16_t revp[4];             /* the reverb, VP_ order (0.2); the first is spare */
} scene_t;
_Static_assert(sizeof(scene_t) == 246u && NHP == 16 && NSP == 8 && NPRESET == 8u, "the stored scene: no padding");

typedef struct {
    int16_t glob[4];
    uint8_t scene, snap;         /* the scene last saved or chosen before a save; SCL */
    int8_t oct;
    uint8_t zero;
} settings_t;
_Static_assert(sizeof(settings_t) == 12u, "the stored settings: no padding");

static scene_t scene_def;        /* the factory values (an older, shorter record is laid over them) */
static scene_t scene_kept;       /* the scene as loaded or saved: what differs now is unsaved */
static settings_t settings_kept; /* the settings record in the flash */
static uint8_t scene_used;       /* bit n: scene n holds a record */

static void scene_take(scene_t *s, uint32_t mute)          /* the instrument as it is now */
{
    memcpy(s->head, head, sizeof s->head);
    s->input = recp[RP_INPUT];
    s->length = recp[RP_LENGTH];
    memcpy(s->tape, tape, sizeof s->tape);
    memcpy(s->synp, synp, sizeof s->synp);
    s->preset = cur_preset;
    s->mute = (uint8_t)mute;
    memcpy(s->revp, revp, sizeof s->revp);
}

static int16_t in_range(const pdef_t *d, int32_t v) { return clamp16(v, d->lo, d->hi); }

static void scene_clean(scene_t *s)                        /* every value into its range */
{
    uint32_t h, i;
    for (h = 0; h < 3u; h++)
        for (i = 0; i < 16u; i++)
            s->head[h][i] = in_range(&HEAD_DEF[i], s->head[h][i]);
    s->input = in_range(&REC_DEF[RP_INPUT], s->input);
    s->length = in_range(&REC_DEF[RP_LENGTH], s->length);
    for (i = 0; i < 4u; i++) {
        s->tape[i] = in_range(&TAPE_DEF[i], s->tape[i]);
        s->revp[i] = in_range(&REV_DEF[i], s->revp[i]);
    }
    for (h = 0; h < NPRESET; h++)
        for (i = 0; i < NSP; i++)
            s->synp[h][i] = in_range(&SYN_DEF[i], s->synp[h][i]);
    s->preset = s->preset < NPRESET ? s->preset : 0u;
    s->mute &= 7u;
}

static void scene_put(const scene_t *s)                    /* a clean scene into the instrument; the tape plays on */
{
    memcpy(head, s->head, sizeof head);
    recp[RP_INPUT] = s->input;
    recp[RP_LENGTH] = s->length;
    memcpy(tape, s->tape, sizeof tape);
    memcpy(revp, s->revp, sizeof revp);
    memcpy(synp, s->synp, sizeof synp);
    cur_preset = s->preset;
    synth_apply_all();
    snd_preset = s->preset;
    tape_length((uint32_t)s->length);
}

static int scene_read(uint32_t n, scene_t *s)              /* scene n from the flash; 0: none, or damaged */
{
    *s = scene_def;
    if (store_load(SLOT_SCENE + n, APP_ID, s, sizeof *s) <= 0)
        return 0;
    scene_clean(s);
    return 1;
}
