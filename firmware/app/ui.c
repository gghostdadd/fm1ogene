/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 GHOSTDAD */
/* FM1ogene's controls, screens and LEDs (main loop): every page and head can be chosen and edited; the tape strip
 * shows what is on the tape and where the heads are (sound.c moves them).
 * The look (docs/SPEC.md): the BB Sonic Suite tape deck. Near-black, cream text, thin rules, letter-spaced titles,
 * values as shaded bars; colour only for the heads (1 red, 2 yellow, 3 blue, the record head cream).
 * Drawing: lazy, one signature per region (header, tape strip, the page's two rows, hint line), redrawn when it
 * changes or app_redraw is set; nothing is drawn in app_init (the first frame draws all). */

#define FLASH_MS 1200u           /* a message on the hint line */
#define FAST_MS 40u              /* detents closer than this turn 4x */
#define POT_MOVE 12              /* the MASTER pot sets VOLUME once it moves this far (ADC counts) */

enum { V_PAGE, V_HOME };

/* the heads' colours (RGB565): primary red, yellow, blue; the record head is the text colour */
static const uint16_t HEAD_COL[3] = {0xE985u, 0xF643u, 0x335Eu};
static uint16_t head_col(uint32_t h) { return h < 3u ? HEAD_COL[h] : T_TEXT; }

static struct {
    uint8_t sel, page, view, snap, rec, play, hold, scene, preset;
    int8_t oct;
    uint8_t tape_q;              /* the tape quality the engine has (GLOBAL TAPE) */
    char flash[40];
    uint32_t flash_until;
    uint32_t enc_t[NE];          /* the last detent of each encoder (fast turns) */
    uint32_t last_buttons, last_ms;
    int32_t pot;                 /* the MASTER pot when it last set VOLUME (-1: not read yet) */
    uint32_t pos[NHEAD];         /* where each head is on the tape, Q16 of the loop (from sound.c) */
    uint32_t wave_sig;           /* the tape's picture (wave_read) */
    uint8_t mute;                /* the playheads muted (bit h) */
    int8_t solo;                 /* the playhead soloed, -1: none */
    uint8_t home_used;           /* a key was tapped while HOME was held: its release does not change the view */
    uint8_t tap_h;               /* the last head tapped (double tap: solo), 0xFF: none */
    uint32_t tap_ms, last_notes;
    uint8_t saving, save_to;     /* SAVE is held: where its release will save (PRESETS picks) */
    uint8_t loading;             /* a scene waits for the heads to fade out, since load_ms */
    uint8_t unsaved;             /* something differs from the scene as loaded or saved */
    uint8_t cc_n[NCC], cc_hold_n;    /* the MIDI CCs acted on (sound.c's counts) */
    uint32_t load_ms;
} ui;

#define LOAD_MS 40u      /* the heads' 25 ms fade and a frame to spare */

#define TAP2_MS 350u     /* two taps of one key within this: solo */
static const uint8_t MUTE_KEY[3] = {0, 2, 4};   /* HOME held: the first three white keys (F3 G3 A3) mute heads 1-3 */

static int head_on(uint32_t h) { return h < 3u && (ui.solo >= 0 ? (int)h == ui.solo : !(ui.mute >> h & 1u)); }
static int home_held(void) { return (fm1_in.buttons & panel_mask(B_HOME)) != 0; }

static uint16_t mix565(uint16_t a, uint16_t b, uint32_t t)   /* a over b, t/256 of a */
{
    uint32_t r = ((a >> 11) * t + (b >> 11) * (256u - t)) >> 8;
    uint32_t g = (((a >> 5) & 63u) * t + ((b >> 5) & 63u) * (256u - t)) >> 8;
    uint32_t bl = ((a & 31u) * t + (b & 31u) * (256u - t)) >> 8;
    return (uint16_t)(r << 11 | g << 5 | bl);
}

#define BAR_W 224        /* the tape strip's width */
static uint32_t sig_head, sig_tape, sig_row[2], sig_hint;

/* ------------------------------------------------------------ helpers --- */
static void num(char *b, int32_t v)              /* signed decimal */
{
    char t[12];
    uint32_t n = 0, u = v < 0 ? (uint32_t)-v : (uint32_t)v;
    if (v < 0)
        *b++ = '-';
    do
        t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < sizeof t);
    while (n)
        *b++ = t[--n];
    *b = 0;
}

static void cat(char *d, const char *s, uint32_t max)
{
    uint32_t n = str_len(d);
    str_cpy(d + n, s, max > n ? max - n : 0u);
}

static uint32_t fnv(uint32_t h, uint32_t v) { return (h ^ v) * 16777619u; }
static uint32_t fnv_s(uint32_t h, const char *s)
{
    while (*s)
        h = fnv(h, (uint8_t)*s++);
    return h;
}

/* letter-spaced text: each glyph followed by `extra` px (the tape deck's tracked titles) */
static int32_t track_w(const aafont_t *f, const char *s, int32_t extra)
{
    int32_t w = 0;
    char c[2] = {0, 0};
    for (; *s; s++) {
        c[0] = *s;
        w += text_w(f, c) + extra;
    }
    return w > 0 ? w - extra : 0;
}

static int32_t cv_track(int32_t x, int32_t y, const aafont_t *f, const char *s, int32_t extra, uint16_t fg)
{
    char c[2] = {0, 0};
    for (; *s; s++) {
        c[0] = *s;
        x = cv_text(x, y, f, c, fg) + extra;   /* (cv_text returns the pen x, not a width) */
    }
    return x;
}

/* a shaded bar (the deck's ░): the filled part a fine checker in colour c, the rest sparse dots */
static void cv_shade(int32_t x, int32_t y, int32_t w, int32_t h, int32_t fill, uint16_t c)
{
    int32_t i, j;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++)
            if (i < fill ? ((i + j) & 1) == 0 : ((i & 3) == 0 && (j & 3) == 0))
                cv_pset(x + i, y + j, i < fill ? c : T_DIM);
}

/* a value as the screen writes it (the large face has capitals, digits and + - . / only) */
static void fmt_value(char *b, const pdef_t *d, int32_t v)
{
    switch (d->fmt) {
    case F_SPEED:
    case F_SCAN:
    {
        uint32_t n;
        num(b, v / 100);
        n = str_len(b);
        b[n] = '.';
        b[n + 1u] = (char)('0' + v / 10 % 10);
        b[n + 2u] = (char)('0' + v % 10);
        b[n + 3u] = 'X';
        b[n + 4u] = 0;
        break;
    }
    case F_PAN:
        if (!v)
            str_cpy(b, "C", 16);
        else {
            str_cpy(b, v < 0 ? "L" : "R", 16);
            num(b + 1, v < 0 ? -v : v);
        }
        break;
    case F_OPT:
        str_cpy(b, d->opts[v - d->lo], 16);
        break;
    case F_HZ:                                   /* 0.02HZ .. 0.99HZ, 1.0HZ .. 9.9HZ, 10HZ */
    {
        uint32_t m = drift_mhz(v);
        if (m < 995u) {
            m = (m + 5u) / 10u;
            str_cpy(b, "0.", 16);
            b[2] = (char)('0' + m / 10u);
            b[3] = (char)('0' + m % 10u);
            b[4] = 0;
        } else if (m < 9950u) {
            m = (m + 50u) / 100u;
            num(b, (int32_t)(m / 10u));
            cat(b, ".", 16);
            b[str_len(b) + 1] = 0;
            b[str_len(b)] = (char)('0' + m % 10u);
        } else
            num(b, (int32_t)((m + 500u) / 1000u));
        cat(b, "HZ", 16);
        break;
    }
    case F_MS:
        num(b, v);
        break;
    case F_SIGNED:
        if (v > 0) {
            b[0] = '+';
            num(b + 1, v);
        } else
            num(b, v);
        break;
    case F_CH:
        if (v)
            num(b, v);
        else
            str_cpy(b, "OMNI", 16);
        break;
    case F_ACT:
        str_cpy(b, "TURN", 16);
        break;
    case F_RT:                                   /* DECAY: its time; 100 FREEZE */
        if (v >= 100) {
            str_cpy(b, "FREEZE", 16);
            break;
        }
        v = (int32_t)rev_ms(v);
        /* fall through */
    case F_TIME:                                 /* 850MS, 1.5S */
        if (v < 1000)
            num(b, v), cat(b, "MS", 16);
        else {
            num(b, v / 1000);
            cat(b, ".", 16);
            num(b + str_len(b), v / 100 % 10);
            cat(b, "S", 16);
        }
        break;
    default:
        num(b, v);
    }
}

static void flash(const char *s)
{
    str_cpy(ui.flash, s, sizeof ui.flash);
    ui.flash_until = fm1_ms + FLASH_MS;
}

static int flash_on(void) { return ui.flash[0] && (int32_t)(ui.flash_until - fm1_ms) > 0; }

/* -------------------------------------------------------- the tape (shown) --- */
static void heads_from_engine(void)              /* where the heads are (sound.c moves them) */
{
    uint32_t h;
    for (h = 0; h < NHEAD; h++)
        ui.pos[h] = head_q16(h);
}

static uint8_t wave[BAR_W];                       /* the tape's level per column of the strip, 0..14 px */

static uint32_t wave_read(void)                  /* the columns from the engine's peaks; returns their hash */
{
    uint32_t x, h = 2166136261u;
    for (x = 0; x < (uint32_t)BAR_W; x++) {
        uint32_t pk = tape_peak(x, BAR_W);
        wave[x] = (uint8_t)(pk ? 1u + pk * 14u / 256u : 0u);
        h = (h ^ wave[x]) * 16777619u;
    }
    return h;
}

/* ------------------------------------------------------------- screens --- */
#define HEAD_H 22
#define TAPE_Y 24
#define TAPE_H 60
#define ROW_Y0 86
#define ROW_H 66
#define HINT_Y 222
#define HINT_H 18
#define BAR_X 8

static int syn_page(void) { return ui.view == V_PAGE && (ui.page == PG_SYN1 || ui.page == PG_SYN2); }

static uint32_t page_shown(void) { return ui.view == V_HOME ? 99u : ui.page; }

static void draw_header(void)
{
    char t[32];
    int32_t x;
    cv_begin(240, HEAD_H, T_BG);
    cv_rect(4, 5, 8, 8, syn_page() ? T_TEXT : head_col(ui.sel));
    if (ui.view == V_HOME) {                    /* SCENE 3*: the overview is of the scene */
        str_cpy(t, "SCENE ", sizeof t);
        num(t + 6, ui.scene + 1);
        cat(t, ui.unsaved ? "*" : "", sizeof t);
    } else if (syn_page()) {                      /* SYNTH PAD */
        str_cpy(t, "SYNTH ", sizeof t);
        cat(t, PRESET_NAME[cur_preset], sizeof t);
    } else {
        str_cpy(t, ui.page == PG_HEAD && ui.sel == H_REC ? "RECORD" : PAGE_NAME[ui.page], sizeof t);
        if (ui.page < PG_TAPE && !(ui.page == PG_HEAD && ui.sel == H_REC)) {
            cat(t, " ", sizeof t);
            cat(t, HEAD_NAME[ui.sel], sizeof t);
        }
    }
    cv_track(18, 2, &AF_S, t, 3, T_TEXT);
    x = 236;
    if (ui.play) {                               /* ► */
        int32_t i;
        for (i = 0; i < 9; i++)
            cv_rect(x - 9, 5 + i, i < 5 ? i + 1 : 9 - i, 1, T_TEXT);
    } else
        cv_rect(x - 9, 5, 8, 8, T_DIM);          /* ■ */
    x -= 15;
    if (ui.rec)
        cv_rrect(x - 9, 5, 9, 9, 4, T_REC, T_BG); /* ● */
    else
        cv_frame(x - 9, 5, 9, 9, T_DIM);
    x -= 14;
    if (ui.hold)
        x = cv_text_r(x, 2, &AF_S, "HOLD", T_TEXT, T_BG) - 8;
    cv_text_r(x, 2, &AF_S, SNAP_NAME[ui.snap], T_MID, T_BG);
    cv_rect(0, HEAD_H - 3, 240, 1, T_LINE);     /* the deck's double rule */
    cv_rect(0, HEAD_H - 1, 240, 1, T_LINE);
    cv_blit(0, 0);
}

static int32_t pos_x(uint32_t q16) { return BAR_X + (int32_t)(q16 * (uint32_t)(BAR_W - 1) >> 16); }

static void draw_tape(void)
{
    uint32_t h, order[NHEAD] = {H_REC, H_P1, H_P2, H_P3};
    int32_t i;
    cv_begin(240, TAPE_H, T_BG);
    cv_frame(2, 0, 236, TAPE_H - 2, T_LINE);
    if (ui.play)                                 /* SPRAY: a faint band where each head's grains can start */
        for (h = 0; h < 3u; h++) {
            int32_t x0 = pos_x(ui.pos[h]) - BAR_X, x, w;
            if (!head_on(h) || !head[h][HP_LEVEL] || !eng.gs[h].every || !eng.len)
                continue;
            w = (int32_t)((uint64_t)eng.gs[h].spray * (uint32_t)BAR_W / eng.len);
            for (x = -w; x <= w; x++)            /* (round the loop's ends) */
                cv_rect(BAR_X + (x0 + x + BAR_W) % BAR_W, 6, 1, 30, mix565(head_col(h), T_BG, 40u));
        }
    {                                            /* the tape: its level as bars about the middle, or dots if empty */
        int32_t x, any = 0;
        cv_shade(BAR_X, 6, BAR_W, 30, 0, T_TEXT);
        for (x = 0; x < BAR_W; x++)
            if (wave[x]) {
                any = 1;
                cv_rect(BAR_X + x, 21 - wave[x], 1, 2 * wave[x], (x & 1) ? T_MID : T_TEXT);
            }
        if (!any)
            cv_text_in(BAR_X, 13, BAR_W, &AF_S, ui.rec ? "RECORDING" : "EMPTY TAPE", T_DIM, T_BG);
    }
    if (ui.play)                                 /* the grains sounding: each a bar over the tape it plays, in its
                                                  * head's lane, as bright as its window is open; a tick where it
                                                  * reads now (a chevron: backwards) */
        for (h = 0; h < 3u; h++) {
            uint32_t g;
            int32_t y = 9 + (int32_t)h * 10;
            for (g = 0; g < NGR; g++) {
                grain_view_t v;
                int32_t x, a, b;
                uint16_t c;
                if (!grain_view(h, g, &v))
                    continue;
                c = mix565(head_col(h), T_BG, v.bright);
                x = pos_x(v.at);
                a = v.span ? (v.rev ? x : x - v.span) : x;
                b = v.span ? (v.rev ? x + v.span : x) : x;
                for (; a <= b; a++)
                    cv_rect(BAR_X + (a - BAR_X + BAR_W) % BAR_W, y + 1, 1, 2, c);
                cv_rect(x, y - 1, 1, 6, c);
                if (v.rev) {
                    cv_rect(x - 1, y + 1, 1, 2, c);
                    cv_rect(x - 2, y + 2, 1, 1, c);
                }
            }
        }
    for (i = 0; i < 4; i++) {                    /* the selected head last: on top */
        uint32_t k = order[i];
        if (k == ui.sel)
            continue;
        order[i] = order[3];
        order[3] = k;
        break;
    }
    for (i = 0; i < 4; i++) {
        int32_t x;
        char b[4];
        uint16_t c;
        h = order[i];
        c = h < 3u && !head_on(h) ? T_DIM : head_col(h);    /* muted: dim */
        x = pos_x(ui.pos[h]);
        cv_rect(x - (h == ui.sel), 4, h == ui.sel ? 3 : 1, 34, c);
        str_cpy(b, h < 3u ? HEAD_NAME[h] : "R", sizeof b);
        x -= text_w(&AF_S, b) / 2;
        x = x < 4 ? 4 : x > 228 ? 228 : x;
        cv_text(x, 40, &AF_S, b, c);
    }
    cv_blit(0, TAPE_Y);
}

static void draw_box(int32_t x, uint32_t k)       /* knob k's value on the page shown, in a box at x of the row */
{
    const pdef_t *d = pdef(ui.sel, ui.page, k);
    const int16_t *v = pval(ui.sel, ui.page, k);
    char b[16];
    uint16_t c = ui.page < PG_TAPE ? head_col(ui.sel) : T_TEXT;
    cv_frame(x, 0, 116, ROW_H - 2, T_LINE);
    num(b, (int32_t)k + 1);
    cv_text_r(x + 110, 3, &AF_S, b, T_DIM, T_BG);
    if (!d) {
        cv_text_in(x, 24, 116, &AF_M, "-", T_DIM, T_BG);
        return;
    }
    cv_track(x + 6, 3, &AF_S, d->label, 1, T_MID);
    fmt_value(b, d, *v);
    cv_text_in(x, 20, 116, text_w(&AF_L, b) <= 104 ? &AF_L : &AF_M, b, c, T_BG);
    cv_shade(x + 6, 54, 104, 6, d->fmt == F_ACT ? 0 : (int32_t)(*v - d->lo) * 104 / (d->hi - d->lo), c);
}

static void draw_home_row(uint32_t r)            /* HOME: the playheads in two rows (1 2 / 3 REC) */
{
    uint32_t i;
    for (i = 0; i < 2u; i++) {
        uint32_t h = 2u * r + i;
        int32_t x = (int32_t)i * 120 + 2;
        char b[16];
        cv_frame(x, 0, 116, ROW_H - 2, h == ui.sel ? head_col(h) : T_LINE);
        cv_rect(x + 6, 6, 6, 6, head_col(h));
        str_cpy(b, h < 3u ? "PLAYHEAD " : "RECORD", sizeof b);
        if (h < 3u)
            cat(b, HEAD_NAME[h], sizeof b);
        cv_track(x + 18, 3, &AF_S, b, 1, T_MID);
        if (h < 3u) {
            fmt_value(b, &HEAD_DEF[HP_SPEED], head[h][HP_SPEED]);
            cv_text(x + 8, 20, &AF_M, b, head_col(h));
            cv_text_r(x + 110, 22, &AF_S, DIR_OPT[head[h][HP_DIR]], T_TEXT, T_BG);
            cv_shade(x + 6, 54, 104, 6, head[h][HP_LEVEL] * 104 / 100, head_on(h) ? head_col(h) : T_DIM);
            if ((int)h == ui.solo)
                cv_track(x + 8, 38, &AF_S, "SOLO", 1, head_col(h));
            else if (!head_on(h))
                cv_track(x + 8, 38, &AF_S, "MUTED", 1, T_DIM);
            if (!head[h][HP_DENS])
                cv_text_r(x + 110, 38, &AF_S, "TAPE", T_MID, T_BG);
        } else {
            cv_text(x + 8, 20, &AF_M, ui.rec ? "REC" : "FROZEN", ui.rec ? T_REC : T_TEXT);
            num(b, recp[RP_INPUT]);
            cv_text_r(x + 110, 22, &AF_S, b, T_TEXT, T_BG);
            cv_shade(x + 6, 54, 104, 6, recp[RP_INPUT] * 104 / 100, T_TEXT);
        }
        str_cpy(b, PRESET_NAME[ui.preset], sizeof b);
        if (h == H_REC)
            cv_text(x + 8, 38, &AF_S, b, T_MID);
    }
}

static void draw_row(uint32_t r)
{
    cv_begin(240, ROW_H, T_BG);
    if (ui.view == V_HOME)
        draw_home_row(r);
    else {
        draw_box(2, 2u * r);
        draw_box(122, 2u * r + 1u);
    }
    cv_blit(0, ROW_Y0 + r * ROW_H);
}

static const char *hint_text(void)
{
    static char b[40];
    if (ui.saving) {                             /* SAVE held */
        str_cpy(b, "SAVE TO ", sizeof b);
        num(b + 8, ui.save_to + 1);
        cat(b, scene_used >> ui.save_to & 1u ? " (USED)" : " (EMPTY)", sizeof b);
        cat(b, "  PRESETS: PICK", sizeof b);
        return b;
    }
    if (flash_on())
        return ui.flash;
    if (home_held())
        return "WHITE KEYS 1-3: MUTE  TWICE: SOLO";
    if (syn_page())
        return ui.page == PG_SYN1 ? "SYNTH 1 OF 2   SEQ: MORE" : "SYNTH 2 OF 2   SEQ: BACK";
    if (ui.view == V_HOME) {                     /* the loop's length and the audio load */
        str_cpy(b, "TAPE ", sizeof b);
        num(b + 5, (int32_t)(tape_ms() / 1000u));
        cat(b, ".", sizeof b);
        num(b + str_len(b), (int32_t)(tape_ms() / 100u % 10u));
        cat(b, " S   CPU ", sizeof b);
        num(b + str_len(b), (int32_t)(audio_cpu_q8 * 100u / 256u));
        cat(b, "%", sizeof b);
        return b;
    }
    if (ui.page == PG_TAPE || ui.page == PG_REV)
        return ui.page == PG_TAPE ? "TAPE   FX: REVERB" : revp[VP_DECAY] >= 100 ? "FROZEN: NEW SOUND STAYS DRY" :
                                                                                  "REVERB   FX: TAPE";
    if (ui.sel == H_REC && (ui.page == PG_GRAIN || ui.page == PG_DRIFT || ui.page == PG_HEAD2))
        return "PLAYHEADS ONLY: SELECT 1-3";
    if (ui.sel != H_REC && (ui.page == PG_HEAD || ui.page == PG_HEAD2))
        return ui.page == PG_HEAD ? "PLAYHEAD 1 OF 2   EDIT: MORE" : "PLAYHEAD 2 OF 2   EDIT: BACK";
    str_cpy(b, "SCENE ", sizeof b);
    num(b + 6, ui.scene + 1);
    cat(b, ui.unsaved ? "*  " : "   ", sizeof b);   /* *: changed since it was loaded or saved */
    cat(b, PRESET_NAME[ui.preset], sizeof b);
    cat(b, "   OCT ", sizeof b);
    if (ui.oct > 0)
        cat(b, "+", sizeof b);
    num(b + str_len(b), ui.oct);
    return b;
}

static void draw_hint(void)
{
    const char *s = hint_text();
    cv_begin(240, HINT_H, T_BG);
    cv_rect(0, 0, 240, 1, T_LINE);
    cv_text_in(0, 2, 240, &AF_S, s, flash_on() ? T_TEXT : T_MID, T_BG);
    cv_blit(0, HINT_Y);
}

/* the signatures: every value a region shows */
static uint32_t head_sig(void)
{
    uint32_t h = fnv(fnv(2166136261u, ui.sel), cur_preset);
    h = fnv(fnv(fnv(h, page_shown()), ui.snap), ui.rec | ui.play << 1 | ui.hold << 2 | ui.unsaved << 3 | ui.scene << 4);
    return h;
}

static uint32_t tape_sig(void)
{
    uint32_t h = fnv(2166136261u, ui.sel), i;
    for (i = 0; i < NHEAD; i++)
        h = fnv(h, (uint32_t)pos_x(ui.pos[i]));
    for (i = 0; i < 3u; i++) {
        uint32_t g;
        grain_view_t v;
        h = fnv(fnv(fnv(h, (uint32_t)head_on(i)), eng.gs[i].spray), (uint32_t)(eng.gs[i].every != 0));
        for (g = 0; g < NGR; g++)
            h = fnv(h, grain_view(i, g, &v) ? (uint32_t)pos_x(v.at) << 16 ^ (uint32_t)v.span << 8 ^ v.bright >> 4 ^
                                                 v.rev << 31 : 0xFFFFFFFFu);
    }
    return fnv(fnv(fnv(fnv(h, tape_ms()), ui.wave_sig), ui.rec), ui.play);
}

static uint32_t row_sig(uint32_t r)
{
    uint32_t h = fnv(fnv(fnv(2166136261u, page_shown()), ui.sel), cur_preset), k;
    if (ui.view == V_HOME) {
        for (k = 0; k < 2u; k++) {
            uint32_t hd = 2u * r + k;
            if (hd < 3u)
                h = fnv(fnv(fnv(fnv(fnv(h, (uint32_t)head[hd][HP_SPEED]), (uint32_t)head[hd][HP_DIR]),
                                (uint32_t)head[hd][HP_LEVEL]), (uint32_t)head_on(hd) | ((int)hd == ui.solo) << 1),
                        (uint32_t)head[hd][HP_DENS]);
        }
        return fnv(fnv(fnv(h, ui.rec), (uint32_t)recp[RP_INPUT]), ui.preset);
    }
    for (k = 2u * r; k < 2u * r + 2u; k++) {
        const int16_t *v = pval(ui.sel, ui.page, k);
        h = fnv(h, v ? (uint32_t)*v : 0xFFFFu);
    }
    return h;
}

static void screen(void)
{
    uint32_t s, r;
    if (app_redraw) {
        app_redraw = 0;
        lcd_fill(0, 0, 240, 240, T_BG);
        sig_head = sig_tape = sig_row[0] = sig_row[1] = sig_hint = 0;
    }
    if ((s = head_sig()) != sig_head) {
        sig_head = s;
        draw_header();
    }
    if ((s = tape_sig()) != sig_tape) {
        sig_tape = s;
        draw_tape();
    }
    for (r = 0; r < 2u; r++)
        if ((s = row_sig(r)) != sig_row[r]) {
            sig_row[r] = s;
            draw_row(r);
        }
    if ((s = fnv_s(fnv(2166136261u, (uint32_t)flash_on()), hint_text())) != sig_hint) {
        sig_hint = s;
        draw_hint();
    }
}

/* ------------------------------------------------------------ controls --- */
static void go_page(uint32_t pg)
{
    ui.page = (uint8_t)pg;
    ui.view = V_PAGE;
}

static void scene_load(void)                     /* the scene chosen, now (the heads are silent) */
{
    static scene_t s;
    char t[28];
    ui.loading = 0;
    if (!scene_read(ui.scene, &s)) {
        scene_used &= (uint8_t)~(1u << ui.scene);
        str_cpy(t, "SCENE ", sizeof t);
        num(t + 6, ui.scene + 1);
        cat(t, " DAMAGED: NOT LOADED", sizeof t);
        flash(t);
        return;
    }
    scene_put(&s);
    ui.preset = s.preset;
    ui.mute = s.mute;
    ui.solo = -1;
    scene_kept = s;
}

static void scene_turn(int32_t s)                /* PRESETS: the next scene; with SAVE held, where to save */
{
    uint8_t *at = ui.saving ? &ui.save_to : &ui.scene;
    char t[28];
    *at = (uint8_t)((*at + (s > 0 ? 1u : NSCENE - 1u)) % NSCENE);
    if (ui.saving)
        return;                                  /* (the hint line says which) */
    ui.loading = scene_used >> ui.scene & 1u;    /* an empty one keeps the sound: something to save there */
    ui.load_ms = fm1_ms;
    str_cpy(t, "SCENE ", sizeof t);
    num(t + 6, ui.scene + 1);
    cat(t, ui.loading ? "" : " EMPTY: SOUND KEPT", sizeof t);
    flash(t);
}

static void settings_take(settings_t *g)
{
    memcpy(g->glob, glob, sizeof g->glob);
    g->scene = ui.scene;
    g->snap = ui.snap;
    g->oct = ui.oct;
    g->zero = 0;
}

static void scene_save(void)                     /* SAVE let go: the scene, then the settings if they changed (the
                                                  * sound pauses ~50 ms for each: the flash) */
{
    static scene_t s;
    settings_t g;
    char t[28];
    ui.saving = 0;
    scene_take(&s, ui.mute);
    if (store_save(SLOT_SCENE + ui.save_to, APP_ID, &s, sizeof s)) {
        flash("SAVE FAILED: NOT SAVED");
        return;
    }
    ui.scene = ui.save_to;
    scene_used |= (uint8_t)(1u << ui.scene);
    scene_kept = s;
    settings_take(&g);
    if (memcmp(&g, &settings_kept, sizeof g)) {
        if (store_save(SLOT_SETTINGS, APP_ID, &g, sizeof g)) {
            flash("SCENE SAVED, SETTINGS NOT");
            return;
        }
        settings_kept = g;
    }
    str_cpy(t, "SCENE ", sizeof t);
    num(t + 6, ui.scene + 1);
    cat(t, " SAVED", sizeof t);
    flash(t);
}

static void ui_load(void)                        /* boot, before the audio: the settings, then their scene */
{
    static scene_t s;
    settings_t g;
    uint32_t i;
    scene_used = 0;
    for (i = 0; i < NSCENE; i++)
        scene_used |= (uint8_t)(scene_read(i, &s) << i);
    settings_take(&g);
    if (store_load(SLOT_SETTINGS, APP_ID, &g, sizeof g) > 0) {
        settings_kept = g;
        for (i = 0; i < 4u; i++)
            glob[i] = in_range(&GLOB_DEF[i], g.glob[i]);
        ui.scene = g.scene < NSCENE ? g.scene : 0u;
        ui.snap = g.snap < NSNAP ? g.snap : 0u;
        ui.oct = (int8_t)clamp16(g.oct, -2, 2);
        snd_oct = ui.oct;
    } else
        memset(&settings_kept, 0xFF, sizeof settings_kept);   /* (none: the first save writes them) */
    if (scene_used >> ui.scene & 1u)
        scene_load();
    ui.tape_q = (uint8_t)glob[GP_TAPE];
    tape_mode(ui.tape_q, (uint32_t)recp[RP_LENGTH]);
}

static void btn_down(uint32_t b)
{
    char t[28];
    uint32_t h;
    switch (b) {
    case B_EDIT:                                 /* PLAYHEAD 1, 2, 1 .. (the record head: its one page) */
        go_page(ui.view == V_PAGE && ui.page == PG_HEAD && ui.sel != H_REC ? PG_HEAD2 : PG_HEAD);
        break;
    case B_ENV: go_page(PG_GRAIN); break;
    case B_LFO: go_page(PG_DRIFT); break;
    case B_FX: go_page(ui.view == V_PAGE && ui.page == PG_TAPE ? PG_REV : PG_TAPE); break;   /* TAPE, REVERB, TAPE .. */
    case B_GLO: go_page(PG_GLOBAL); break;
    case B_HOME: ui.home_used = 0; break;        /* (it changes the view when let go: held, it mutes) */
    case B_SCL:
        ui.snap = (uint8_t)((ui.snap + 1u) % NSNAP);
        for (h = 0; h < 3u; h++)
            head[h][HP_SPEED] = snap_speed(head[h][HP_SPEED], ui.snap);
        str_cpy(t, "SNAP ", sizeof t);
        cat(t, SNAP_NAME[ui.snap], sizeof t);
        flash(t);
        break;
    case B_REC:
        ui.rec ^= 1u;
        snd_rec = ui.rec;
        flash(ui.rec ? "REC: PLAY KEYS ONTO THE TAPE" : "REC OFF: TAPE FROZEN");
        break;
    case B_PLAY:
        ui.play ^= 1u;
        snd_play = ui.play;
        break;
    case B_ARP:
        ui.hold ^= 1u;
        snd_hold = ui.hold;
        flash(ui.hold ? "HOLD ON" : "HOLD OFF");
        break;
    case B_SEQ: go_page(syn_page() && ui.page == PG_SYN1 ? PG_SYN2 : PG_SYN1); break;   /* SYNTH 1, 2, 1 .. */
    case B_SAVE:                                 /* (saves when let go: PRESETS may pick another scene first) */
        if (ui.loading)
            scene_load();                        /* (turned a moment ago: that one, not what it replaces) */
        ui.saving = 1;
        ui.save_to = ui.scene;
        break;
    case B_OCTDN:
    case B_OCTUP:
        if (panel_held(B_OCTDN) && panel_held(B_OCTUP))
            break;                               /* both: the platform's recovery gesture */
        ui.oct = (int8_t)(ui.oct + (b == B_OCTUP ? 1 : -1));
        ui.oct = ui.oct < -2 ? -2 : ui.oct > 2 ? 2 : ui.oct;
        snd_oct = ui.oct;
        str_cpy(t, "OCTAVE ", sizeof t);
        if (ui.oct > 0)
            cat(t, "+", sizeof t);
        num(t + str_len(t), ui.oct);
        flash(t);
        break;
    }
}

static void head_tap(uint32_t h)                 /* HOME held, white key h + 1: mute it; twice quickly: solo it */
{
    char t[28];
    ui.home_used = 1;
    if (ui.tap_h == h && fm1_ms - ui.tap_ms < TAP2_MS) {
        ui.mute ^= (uint8_t)(1u << h);           /* (the first tap's mute undone) */
        ui.solo = ui.solo == (int8_t)h ? -1 : (int8_t)h;
        ui.tap_h = 0xFFu;
        str_cpy(t, ui.solo < 0 ? "SOLO OFF" : "SOLO PLAYHEAD ", sizeof t);
        if (ui.solo >= 0)
            cat(t, HEAD_NAME[h], sizeof t);
    } else {
        ui.mute ^= (uint8_t)(1u << h);
        ui.tap_h = (uint8_t)h;
        ui.tap_ms = fm1_ms;
        str_cpy(t, "PLAYHEAD ", sizeof t);
        cat(t, HEAD_NAME[h], sizeof t);
        cat(t, ui.mute >> h & 1u ? " MUTED" : " ON", sizeof t);
    }
    flash(t);
}

static void home_keys(void)                      /* HOME: held with keys, mute and solo; let go alone, the view */
{
    uint32_t now = fm1_in.notes, down = now & ~ui.last_notes, k;
    ui.last_notes = now;
    if (home_held()) {
        if (down)
            ui.home_used = 1;
        for (k = 0; k < 3u; k++)
            if (down >> MUTE_KEY[k] & 1u)
                head_tap(k);
    }
}

static void knob_set(uint32_t k, int32_t v)      /* knob k of the page shown now holds v: what follows from it */
{
    if (syn_page())
        synth_apply(cur_preset);                 /* heard from the next block */
    if (ui.page == PG_GLOBAL && k == GP_TAPE && v != ui.tape_q) {
        char t[28];
        ui.tape_q = (uint8_t)v;
        tape_mode(ui.tape_q, (uint32_t)recp[RP_LENGTH]);
        str_cpy(t, "TAPE ", sizeof t);
        cat(t, TAPEQ_OPT[ui.tape_q], sizeof t);
        cat(t, ": NEW TAPE", sizeof t);
        flash(t);
    }
    if (ui.sel == H_REC && ui.page == PG_HEAD && k == RP_LENGTH)
        tape_length((uint32_t)v);
}

static void knob_turn(uint32_t k, int32_t s)
{
    const pdef_t *d = pdef(ui.sel, ui.page, k);
    int16_t *v = pval(ui.sel, ui.page, k);
    if (ui.view == V_HOME)
        return;
    if (ui.page == PG_REV && !d)                 /* (three knobs) */
        return;
    if (!d || !v) {
        flash("PLAYHEADS ONLY: SELECT 1-3");
        return;
    }
    if (d->fmt == F_ACT) {
        if (s > 0) {
            tape_clear();
            flash("TAPE CLEARED");
        }
        return;
    }
    if (d->fmt == F_SPEED)
        *v = speed_turn(*v, s, ui.snap);
    else if (d->fmt == F_SCAN)
        *v = scan_turn(*v, s);
    else if (d->fmt == F_TIME)
        *v = time_turn(*v, s, d);
    else
        *v = clamp16(*v + s * d->step, d->lo, d->hi);
    knob_set(k, *v);
}

static void cc_poll(void)                        /* the MIDI CCs that came (sound.c midi_msg) */
{
    uint32_t i;
    for (i = 0; i < NCC; i++) {
        uint32_t n = cc_n[i], c;
        const pdef_t *d;
        int16_t *v;
        if (n == ui.cc_n[i])
            continue;
        ui.cc_n[i] = (uint8_t)n;                 /* (the count first: a newer value is taken now or next frame) */
        c = cc_val[i];
        if (i >= 4u) {                           /* CC 24-26: the playheads' LEVEL, on any page */
            head[i - 4u][HP_LEVEL] = cc_value(&HEAD_DEF[HP_LEVEL], c, 0);
            continue;
        }
        d = pdef(ui.sel, ui.page, i);            /* CC 20-23: the knobs of the page shown */
        v = pval(ui.sel, ui.page, i);
        if (ui.view == V_HOME || !d || !v)
            continue;
        if (d->fmt == F_ACT || d->fmt == F_CH || (ui.page == PG_GLOBAL && i == GP_TAPE)) {
            flash("NOT OVER MIDI: USE THE KNOB");   /* a fader's sweep would wipe the tape or lose the channel */
            continue;
        }
        *v = cc_value(d, c, ui.snap);
        knob_set(i, *v);
    }
    if (cc_hold_n != ui.cc_hold_n) {             /* CC 64: the ISR has set HOLD, the screen follows */
        ui.cc_hold_n = cc_hold_n;
        ui.hold = snd_hold;
    }
}

static void encoders(void)
{
    uint32_t e;
    for (e = 0; e < NE; e++) {
        int32_t s = panel_enc(e);
        if (!s)
            continue;
        if (s > 1 || s < -1 || fm1_ms - ui.enc_t[e] < FAST_MS)
            s *= 4;                              /* a fast turn */
        ui.enc_t[e] = fm1_ms;
        if (e == EN_SELECT) {
            int32_t n = ((int32_t)ui.sel + (s > 0 ? 1 : -1)) % (int32_t)NHEAD;
            ui.sel = (uint8_t)(n < 0 ? n + (int32_t)NHEAD : n);
        } else if (e == EN_ALGO) {
            char t[28];
            int32_t n = ((int32_t)ui.preset + (s > 0 ? 1 : -1)) % (int32_t)NPRESET;
            ui.preset = (uint8_t)(n < 0 ? n + (int32_t)NPRESET : n);
            snd_preset = ui.preset;
            cur_preset = ui.preset;
            str_cpy(t, "PRESET ", sizeof t);
            cat(t, PRESET_NAME[ui.preset], sizeof t);
            flash(t);
        } else if (e == EN_PRESET) {
            scene_turn(s);
        } else
            knob_turn(e - EN_K1, s);
    }
}

static void master_pot(void)                     /* the MASTER pot sets VOLUME once it moves */
{
    int32_t a = fm1_adc_read(FM1_ADC_MASTER);
    if (ui.pot < 0)
        ui.pot = a;
    else if (a - ui.pot > POT_MOVE || ui.pot - a > POT_MOVE) {
        ui.pot = a;
        glob[GP_VOLUME] = clamp16(a * 100 / 1023, 0, 100);
    }
}

static void leds(void)
{
    static const uint8_t PAGE_BTN[NPG] = {B_EDIT, B_ENV, B_LFO, B_EDIT, B_FX, B_FX, B_GLO, B_SEQ, B_SEQ};
    uint32_t b, i;
    for (b = 0; b < NB; b++) {
        int on = 0;
        if (ui.view == V_PAGE)
            on = b == PAGE_BTN[ui.page];
        else
            on = b == B_HOME;
        on |= (b == B_REC && ui.rec) || (b == B_PLAY && ui.play) || (b == B_ARP && ui.hold) ||
              (b == B_SAVE && ui.saving);
        fm1_led_key(panel.btn[b], on);       /* active: fully lit */
        fm1_led_glow(panel.btn[b], 1);       /* every button glows faintly, so its label reads in the dark */
    }
    for (i = 0; i < 27u; i++)
        fm1_led_key(14u + i, (int)((fm1_in.notes >> i) & 1u));
    if (home_held())                             /* HOME held: the mute keys lit for the heads heard */
        for (i = 0; i < 3u; i++)
            fm1_led_key(14u + MUTE_KEY[i], head_on(i));
}

static void ui_init(void)
{
    uint32_t i;
    ui.pot = -1;
    ui.last_ms = fm1_ms;
    ui.tape_q = (uint8_t)glob[GP_TAPE];
    tape_mode(ui.tape_q, (uint32_t)recp[RP_LENGTH]);
    snd_play = snd_rec = snd_hold = 0;
    ui.mute = 0;
    ui.solo = -1;
    ui.tap_h = 0xFFu;
    snd_heads = 7u;
    snd_preset = 0;
    cur_preset = 0;
    snd_oct = 0;
    for (i = 0; i < NCC; i++)
        ui.cc_n[i] = cc_n[i];
    ui.cc_hold_n = cc_hold_n;
    scene_take(&scene_kept, 0);                  /* (nothing unsaved yet) */
    scene_def = scene_kept;                      /* (the defaults: ui_load comes after) */
    flash(APP_NAME " " APP_VERSION);
}

static void ui_frame(void)
{
    static scene_t now;
    uint32_t pressed = fm1_in.buttons & ~ui.last_buttons, b;
    uint32_t released = ui.last_buttons & ~fm1_in.buttons;
    ui.last_buttons = fm1_in.buttons;
    for (b = 0; b < NB; b++)
        if (pressed & panel_mask(b)) {
            if (ui.saving && b != B_SAVE) {      /* SAVE held, another button: it only calls the save off */
                ui.saving = 0;
                ui.home_used = 1;
                flash("SAVE CANCELLED");
            } else
                btn_down(b);
        }
    if ((released & panel_mask(B_SAVE)) && ui.saving)
        scene_save();
    if ((released & panel_mask(B_HOME)) && !ui.home_used)
        ui.view = ui.view == V_HOME ? V_PAGE : V_HOME;
    home_keys();
    encoders();
    cc_poll();
    master_pot();
    if (ui.loading && fm1_ms - ui.load_ms >= LOAD_MS)
        scene_load();
    scene_take(&now, ui.mute);
    ui.unsaved = memcmp(&now, &scene_kept, sizeof now) != 0;
    grains_apply();
    snd_heads = (uint8_t)(ui.loading ? 0u : ui.solo >= 0 ? 1u << ui.solo : 7u & ~ui.mute);   /* a scene comes: fade out first */
    heads_from_engine();
    ui.wave_sig = wave_read();
    ui.last_ms = fm1_ms;
    leds();
    screen();
}
