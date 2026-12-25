/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors, GHOSTDAD */
/* Host test of FM1ogene, milestone 1a (firmware/app/) on the host platform (tests/host_platform.h): the screens
 * (every page of every head, HOME, the layout lint at the widest values, lazy drawing, a full redraw, nothing drawn
 * in app_init), the controls (SELECT, the page buttons, the knobs with their ranges and the speed snapping, SCL,
 * REC, PLAY moving the heads, HOLD, OCT, the MASTER pot), the LEDs, and the sound (the kit's tone with OCT and
 * VOLUME; pitch, note-offs, MIDI, app_audio_stop, no clicks). Screens in build/shots/. Prove each new check can
 * fail (break the code once, watch it go red).
 *   cc -O1 -Ibuild/gen -Ifirmware/src -Ifirmware/app -Itests -o build/host/app_test tests/app_test.c -lm
 *   build/host/app_test */
#include "host_platform.h"
#include <math.h>

static int failed;

static void check(const char *what, int ok)
{
    printf("%-60s %s\n", what, ok ? "ok" : "FAIL");
    failed += !ok;
}

/* ---------------------------------------------------------------- screen --- */
static uint32_t ink_rows(uint32_t y0, uint32_t y1)   /* rows in y0..y1 with anything but the background */
{
    uint32_t x, y, n = 0;
    for (y = y0; y < y1; y++)
        for (x = 0; x < 240u; x++)
            if (host_fb[y * 240u + x] != T_BG) {
                n++;
                break;
            }
    return n;
}

static int has_colour(uint32_t y0, uint32_t y1, uint16_t c)
{
    uint32_t x, y;
    for (y = y0; y < y1; y++)
        for (x = 0; x < 240u; x++)
            if (host_fb[y * 240u + x] == c)
                return 1;
    return 0;
}

static int32_t fbuf[2u * 704u];

static void frames(uint32_t n)                          /* main-loop frames, each with its 16 ms of audio */
{
    while (n--) {
        host_render(fbuf, 704);
        host_frame();
    }
}

static void press(uint32_t b)                           /* a button pressed and let go */
{
    host_press(b, 1);
    host_frame();
    host_press(b, 0);
    host_frame();
}

static void detents(uint32_t e, int32_t dir, uint32_t n) /* n slow detents (not a fast turn) */
{
    while (n--) {
        host_turn(e, dir);
        frames(3);
    }
}

static void lint(const char *what)
{
    char t[96];
    snprintf(t, sizeof t, "layout: %s: nothing cut or outside its canvas", what);
    check(t, host_clipped == 0u);
    if (host_clipped)
        printf("  (%u, the last: %s)\n", host_clipped, host_clip_what);
    host_clipped = 0;
}

static void select_head(uint32_t h)
{
    while (ui.sel != h)
        detents(EN_SELECT, 1, 1);
}

static void reset_ui(void)
{
    data_defaults();
    synth_apply_all();
    memset(&ui, 0, sizeof ui);
    ui_init();
    snd_oct = 0;
    fm1_in.notes = fm1_in.buttons = 0;
    app_redraw = 1;
    frames(1);
    ui.flash_until = fm1_ms;                            /* the boot message gone */
    frames(1);
}

static void screens(void)
{
    static const char *const SHOT[NPG] = {"playhead", "grains", "drift", "playhead2", "tape", "reverb", "global", "synth1",
                                          "synth2"};
    uint32_t h, p, k;
    char t[96];
    host_boot();
    {
        uint32_t i, blank = 1;
        for (i = 0; i < 240u * 240u; i++)
            blank &= host_fb[i] == 0;
        check("app_init draws nothing (the first frame does)", host_blits == 0u && blank);
    }
    host_frame();
    check("boot: the header drawn", ink_rows(0, 22) > 8u);
    check("boot: the tape strip drawn, the heads in their colours",
          ink_rows(24, 84) > 30u && has_colour(28, 62, HEAD_COL[0]) && has_colour(28, 62, HEAD_COL[1]) &&
              has_colour(28, 62, HEAD_COL[2]));
    check("boot: the page's four boxes drawn", ink_rows(86, 220) > 100u);
    check("boot: the name and version on the hint line", str_eq(hint_text(), APP_NAME " " APP_VERSION));
    {
        const char *c = APP_NAME;
        int all = 1;
        for (; *c; c++)
            all &= glyph_at(&AF_L, (uint8_t)*c) >= 0;
        check("boot: every character of APP_NAME is in the large font", all);
    }
    host_png("build/shots/boot.png");
    host_frame();
    check("lazy: nothing changed, nothing sent to the panel", host_blits == 0u);
    reset_ui();
    check("PLAYHEAD 1: the value in red", has_colour(106, 140, HEAD_COL[0]));
    for (h = 0; h < NHEAD; h++) {                       /* every page of every head, at its widest values */
        select_head(h);
        for (p = 0; p < NPG; p++) {
            go_page(p);                         /* (the buttons' paging is tested in controls) */
            host_frame();
            for (k = 0; k < 4u; k++) {
                const pdef_t *d = pdef(h, p, k);
                int16_t *v = pval(h, p, k);
                if (d && v) {
                    *v = d->fmt == F_OPT ? d->lo : d->hi;
                    if (d->fmt == F_OPT) {      /* the longest name */
                        int16_t o, best = d->lo;
                        for (o = d->lo; o <= d->hi; o++)
                            if (text_w(&AF_L, d->opts[o - d->lo]) > text_w(&AF_L, d->opts[best - d->lo]))
                                best = o;
                        *v = best;
                    }
                }
            }
            app_redraw = 1;
            host_frame();
            snprintf(t, sizeof t, "%s %s", h < 3u ? HEAD_NAME[h] : "REC", PAGE_NAME[p]);
            lint(t);
            if (h == H_P1 || (h == H_REC && p == PG_HEAD)) {
                snprintf(t, sizeof t, "build/shots/%s_%s.png", SHOT[p], h == H_REC ? "rec" : "1");
                host_png(t);
            }
        }
    }
    check("every page: its button lit, the others dark (ending on SYNTH 2: SEQ)",
          host_led[panel.btn[B_SEQ]] && !host_led[panel.btn[B_GLO]] && !host_led[panel.btn[B_EDIT]]);
    {
        uint32_t b2, all = 1;
        for (b2 = 0; b2 < NB; b2++)
            all &= host_glow[panel.btn[b2]];
        check("every button glows (its label readable), the active one lit too", all && host_led[panel.btn[B_SEQ]]);
        all = 1;
        for (b2 = 14; b2 < 41u; b2++)
            all &= !host_glow[b2];
        check("the note keys do not glow", all);
    }
    reset_ui();
    press(B_HOME);
    check("HOME: the overview, HOME lit", ui.view == V_HOME && host_led[panel.btn[B_HOME]]);
    check("HOME: all three heads' colours in the rows",
          has_colour(86, 220, HEAD_COL[0]) && has_colour(86, 220, HEAD_COL[1]) && has_colour(86, 220, HEAD_COL[2]));
    lint("HOME");
    host_png("build/shots/home.png");
    press(B_HOME);
    check("HOME again: back to the page", ui.view == V_PAGE);
    memset(host_fb, 0, sizeof host_fb);                 /* the platform drew over the screen (UBOOT countdown) */
    app_redraw = 1;
    host_frame();
    check("app_redraw: the whole screen drawn again", ink_rows(0, 240) > 200u && !app_redraw);
    reset_ui();
}

static void controls(void)
{
    uint32_t pos0[3], h;
    int moved = 1;
    reset_ui();
    detents(EN_SELECT, 1, 1);
    check("SELECT: playhead 2, the header in yellow", ui.sel == H_P2 && has_colour(0, 20, HEAD_COL[1]));
    detents(EN_SELECT, 1, 2);
    check("SELECT: the record head after 3", ui.sel == H_REC);
    detents(EN_SELECT, 1, 1);
    check("SELECT wraps: playhead 1 after REC", ui.sel == H_P1);
    detents(EN_SELECT, -1, 1);
    check("SELECT back from 1: REC", ui.sel == H_REC);
    select_head(H_P1);
    press(B_ENV);
    press(B_EDIT);
    check("EDIT from another page: PLAYHEAD 1", ui.page == PG_HEAD);
    detents(EN_K1, 1, 1);
    check("SPEED (snap OCT): 1.00x -> 2.00x", head[0][HP_SPEED] == 200);
    detents(EN_K1, 1, 2);
    check("SPEED (snap OCT): on up to 8.00x", head[0][HP_SPEED] == 800);
    detents(EN_K1, 1, 1);
    check("SPEED: no further than 8.00x", head[0][HP_SPEED] == 800);
    detents(EN_K1, -1, 6);
    check("SPEED down: 0.25x, the slowest", head[0][HP_SPEED] == 25);
    press(B_SCL);
    check("SCL: fifths, said on the hint line", ui.snap == SN_FIFTH && str_eq(hint_text(), "SNAP 5TH"));
    detents(EN_K1, 1, 1);
    check("SPEED (snap 5TH): 0.25x -> 0.38x", head[0][HP_SPEED] == 38);
    press(B_SCL);
    detents(EN_K1, 1, 1);
    check("SPEED (FREE): one hundredth a detent", ui.snap == SN_FREE && head[0][HP_SPEED] == 39);
    host_turn(EN_K1, 3);                                /* a fast turn: x4 */
    host_frame();
    check("a fast turn moves 4 a detent", head[0][HP_SPEED] == 51);
    press(B_SCL);
    check("SCL back to OCT: every speed snapped", ui.snap == SN_OCT && head[0][HP_SPEED] == 50 &&
                                                         head[1][HP_SPEED] == 50 && head[2][HP_SPEED] == 200);
    press(B_EDIT);
    ui.flash_until = fm1_ms;
    frames(1);
    check("EDIT again: PLAYHEAD 2 (DIRECTION REVERSE JITTER FINE), EDIT lit",
          ui.page == PG_HEAD2 && host_led[panel.btn[B_EDIT]] && str_eq(hint_text(), "PLAYHEAD 2 OF 2   EDIT: BACK"));
    detents(EN_K1, 1, 5);
    check("DIRECTION: FWD REV PING, stops at PING", head[0][HP_DIR] == 2);
    detents(EN_K4, -1, 100);
    check("FINE: -50 cents at least", head[0][HP_FINE] == -50);
    press(B_EDIT);
    check("EDIT a third time: back to PLAYHEAD 1", ui.page == PG_HEAD);
    detents(EN_K2, -1, 200);
    check("SCAN: down to 0 (frozen), not snapped by SCL", head[0][HP_SCAN] == 0);
    detents(EN_K2, 1, 1);
    check("SCAN: up from 0 by 0.01x", head[0][HP_SCAN] == 1);
    detents(EN_K4, -1, 100);
    check("PAN clamped at L50", head[0][HP_PAN] == -50);
    press(B_ENV);
    detents(EN_K1, 1, 3);
    check("GRAINS SIZE: 20 ms a detent at 200 ms (finer when shorter)", head[0][HP_SIZE] == 260);
    select_head(H_REC);
    check("the record head on GRAINS: no values", pdef(ui.sel, ui.page, 0) == 0);
    detents(EN_K1, 1, 1);
    check("a knob there: says to pick a playhead", str_eq(hint_text(), "PLAYHEADS ONLY: SELECT 1-3"));
    press(B_EDIT);
    detents(EN_K2, -1, 10);
    check("RECORD FEEDBACK is the TAPE page's FEEDBACK",
          tape[TP_FEEDBACK] == 60 && pval(H_REC, PG_HEAD, RP_FEEDBACK) == &tape[TP_FEEDBACK]);
    detents(EN_K4, 1, 1);
    check("CLEAR turned: the tape cleared, said", str_eq(hint_text(), "TAPE CLEARED"));
    press(B_GLO);
    detents(EN_K2, -1, 30);
    check("GLOBAL VOLUME: 50", glob[GP_VOLUME] == 50);
    detents(EN_K4, 1, 20);
    check("MIDI CH: 16 at most", glob[GP_MIDICH] == 16);
    detents(EN_ALGO, 1, 9);
    check("ALGORITHM: the presets wrap (9 on: GLASS)", ui.preset == 1 && str_eq(hint_text(), "PRESET GLASS"));
    detents(EN_PRESET, -1, 1);
    check("PRESETS: scene 8 from 1", ui.scene == 7);

    reset_ui();
    for (h = 0; h < 3u; h++)
        pos0[h] = ui.pos[h];
    frames(30);
    check("stopped: the heads stay", ui.pos[0] == pos0[0] && ui.pos[2] == pos0[2]);
    press(B_PLAY);
    check("PLAY: lit, shown", ui.play && host_led[panel.btn[B_PLAY]]);
    pos0[0] = sig_tape;
    frames(10);                                         /* (2x on a 14 s tape: a pixel every ~2 frames) */
    moved = sig_tape != pos0[0];
    pos0[0] = ui.pos[0];
    frames(30);
    check("PLAY: the tape strip redrawn as they move", moved);
    moved = 1;
    for (h = 0; h < 3u; h++)
        moved &= ui.pos[h] != pos0[h];
    check("PLAY: every playhead moves", moved);
    check("PLAY: playhead 1 forward, 2 backward",
          (int32_t)(uint16_t)(ui.pos[0] - pos0[0]) < 32768 && (int32_t)(uint16_t)(pos0[1] - ui.pos[1]) < 32768);
    press(B_PLAY);
    press(B_REC);
    pos0[0] = ui.pos[H_REC];
    frames(20);
    check("REC: its message whole", str_eq(ui.flash, "REC: PLAY KEYS ONTO THE TAPE"));
    check("REC: lit, the record head moves", ui.rec && host_led[panel.btn[B_REC]] && ui.pos[H_REC] != pos0[0]);
    host_png("build/shots/rec.png");
    press(B_ARP);
    check("ARP: HOLD on, lit", ui.hold && host_led[panel.btn[B_ARP]]);
    lint("header with REC, PLAY and HOLD");
    press(B_OCTUP);
    press(B_OCTUP);
    press(B_OCTUP);
    check("OCT+: +2 at most", ui.oct == 2 && snd_oct == 2);
    host_press(B_OCTDN, 1);
    host_press(B_OCTUP, 1);
    frames(2);
    host_press(B_OCTDN, 0);
    host_press(B_OCTUP, 0);
    frames(2);
    check("OCT- and OCT+ together: nothing (the recovery gesture)", ui.oct == 2 || ui.oct == 1);
    host_adc[FM1_ADC_MASTER] = 1023;
    frames(1);
    check("the MASTER pot turned up: VOLUME 100", glob[GP_VOLUME] == 100);
    host_adc[FM1_ADC_MASTER] = 1020;
    glob[GP_VOLUME] = 40;
    frames(1);
    check("the pot's jitter does not move VOLUME", glob[GP_VOLUME] == 40);
    host_adc[FM1_ADC_MASTER] = 700;
    fm1_in.notes = 1u | 1u << 26;
    frames(1);
    check("a key held: its LED lit", host_led[14] && host_led[40] && !host_led[15]);
    reset_ui();
}

/* ---------------------------------------------------------------- sound --- */
#define SEC (FS / CTL * CTL)                            /* about a second, whole blocks */
#define BUF_SECS 4u
static int32_t buf[2u * BUF_SECS * SEC];

static double pitch(const int32_t *b, uint32_t frames)   /* rising zero crossings per second, left channel */
{
    uint32_t i, n = 0, first = 0, last = 0;
    for (i = 1; i < frames; i++)
        if (b[2u * (i - 1u)] < 0 && b[2u * i] >= 0) {
            if (!n)
                first = i;
            last = i;
            n++;
        }
    return n > 1u ? (double)(n - 1u) * FS / (double)(last - first) : 0.0;
}

static int32_t peak(const int32_t *b, uint32_t frames)
{
    int32_t m = 0;
    uint32_t i;
    for (i = 0; i < 2u * frames; i++)
        m = abs(b[i]) > m ? abs(b[i]) : m;
    return m;
}

static int32_t max_step(const int32_t *b, uint32_t frames)   /* the largest jump between two samples */
{
    int32_t m = 0;
    uint32_t i;
    for (i = 1; i < frames; i++)
        m = abs(b[2u * i] - b[2u * (i - 1u)]) > m ? abs(b[2u * i] - b[2u * (i - 1u)]) : m;
    return m;
}

static uint32_t voices_on(void)
{
    uint32_t i, n = 0;
    for (i = 0; i < NV; i++)
        n += eng.v[i].st != E_OFF;
    return n;
}

static int tape_like;                                   /* the tape tests: every head's SCAN follows its SPEED */

static void render(uint32_t frames_n)                   /* into buf (at most BUF_SECS); grains_apply as each frame */
{
    uint32_t h;
    if (tape_like)
        for (h = 0; h < 3u; h++)
            head[h][HP_SCAN] = head[h][HP_SPEED];
    grains_apply();
    if (frames_n > BUF_SECS * SEC) {
        check("render: fits buf", 0);
        frames_n = BUF_SECS * SEC;
    }
    host_render(buf, (frames_n + CTL - 1u) / CTL * CTL);    /* up to whole blocks: every frame asked for is new */
}

static void snd_reset(uint32_t preset)                  /* silence, an empty MID tape, dry only at full level */
{
    uint32_t pkt;
    fm1_in.notes = 0;
    app_audio_stop();
    render(64);
    while (host_midi_out(&pkt))
        ;
    data_defaults();
    synth_apply_all();
    glob[GP_VOLUME] = 100;
    glob[GP_DRY] = 100;
    snd_play = snd_rec = snd_hold = 0;
    snd_oct = 0;
    snd_preset = (uint8_t)preset;
    tape_mode(1, 100);
    tape_like = 0;
    render(64);
}

static void synth(void)
{
    char t[96];
    uint32_t p, pkt;
    snd_reset(0);
    render(1024);
    check("silence with nothing held", peak(buf, 1024) == 0);

    fm1_in.notes = 1u;                                  /* key 0: F3, 174.61 Hz (PAD) */
    render(2u * SEC);
    check("key F3 (PAD): 174.6 Hz (+-1 %)", fabs(pitch(buf + 2u * SEC, SEC) - 174.61) < 1.75);
    check("key F3: mono, left = right", buf[2u * 30000u] == buf[2u * 30000u + 1u]);
    fm1_in.notes = 0;
    render(2u * SEC);                                   /* PAD's release: ~1.8 s */
    render(2u * SEC);
    check("released: the tail ends in exact silence", peak(buf + 2u * SEC, SEC) == 0 && voices_on() == 0u);

    for (p = 0; p < NPRESET; p++) {                     /* every preset: a level, a soft start, silence after */
        int32_t pk, first;
        snd_reset(p);
        fm1_in.notes = 1u << 7;                         /* C4 */
        render(SEC);
        first = peak(buf, 16);
        pk = peak(buf, SEC);
        fm1_in.notes = 0;
        render(3u * SEC);
        render(SEC);
        snprintf(t, sizeof t, "preset %s: sounds (peak %d), starts softly, ends silent", PRESET_NAME[p], (int)pk);
        check(t, pk > 2500 && pk <= 32767 && first < 2500 && peak(buf, SEC) == 0);
    }

    snd_reset(7);                                       /* SUB: the modulator an octave down colours, C4 stays */
    fm1_in.notes = 1u << 7;
    render(SEC);
    check("SUB: the key's pitch (C4, 261.6 Hz +-1 %)", fabs(pitch(buf + SEC, SEC / 2u) - 261.63) < 2.62);

    snd_reset(0);                                       /* five keys: 4 voices, the oldest stolen */
    fm1_in.notes = 1u;
    render(256);
    fm1_in.notes |= 1u << 4;
    render(256);
    fm1_in.notes |= 1u << 7;
    render(256);
    fm1_in.notes |= 1u << 11;
    render(256);
    check("four keys: four voices", voices_on() == 4u);
    fm1_in.notes &= ~1u;                                /* key 0 again: it takes its own (oldest) voice 0 */
    render(256);
    fm1_in.notes |= 1u;
    render(256);
    fm1_in.notes |= 1u << 14;                           /* now the oldest is key 4's voice 1 */
    render(256);
    {
        uint32_t i, has0 = 0, has4 = 0, has14 = 0;
        for (i = 0; i < NV; i++) {
            has0 |= eng.v[i].key == 0u;
            has4 |= eng.v[i].key == 4u;
            has14 |= eng.v[i].key == 14u;
        }
        check("a fifth key: steals the oldest voice (key 4's), not voice 0", voices_on() == 4u && has0 && !has4 && has14);
    }
    fm1_in.notes = 0;
    render(256);
    {
        uint32_t i, all = 1;
        for (i = 0; i < NV; i++)
            all &= eng.v[i].st == E_REL;
        check("all keys up: every voice releases", all);
    }

    snd_reset(0);                                       /* the octave changes while a key is down */
    fm1_in.notes = 1u;
    render(256);
    snd_oct = 1;
    fm1_in.notes = 0;
    render(256);
    check("OCT changed while held: the key's release still matches", eng.v[0].st == E_REL);
    fm1_in.notes = 1u;
    render(SEC);
    render(SEC);
    check("OCT +1: key F3 plays F4, 349.2 Hz (+-1 %)", fabs(pitch(buf, SEC) - 349.23) < 3.5);
    fm1_in.notes = 0;

    snd_reset(0);                                       /* HOLD */
    snd_hold = 1;
    fm1_in.notes = 1u;
    render(SEC);
    fm1_in.notes = 0;
    render(SEC);
    check("HOLD: a released key keeps sounding", peak(buf + SEC, SEC / 2u) > 2000 && voices_on() == 1u);
    snd_hold = 0;
    render(64);
    check("HOLD off: the latched note releases", eng.v[0].st == E_REL || eng.v[0].st == E_OFF);

    snd_reset(0);                                       /* MIDI */
    host_midi(0x90, 69, 100);
    render(2u * SEC);
    check("MIDI A4: 440 Hz (+-1 %)", fabs(pitch(buf + SEC, SEC) - 440.0) < 4.4);
    host_midi(0x80, 60, 0);
    render(256);
    check("note-off of another note: A4 goes on", eng.v[0].st == E_DEC);
    host_midi(0x90, 69, 0);
    render(64);
    check("note-on velocity 0: off", eng.v[0].st == E_REL);
    snd_reset(0);
    glob[GP_MIDICH] = 2;
    host_midi(0x90, 60, 100);
    render(64);
    check("MIDI CH 2: channel 1 ignored", voices_on() == 0u);
    host_midi(0x91, 60, 100);
    render(64);
    check("MIDI CH 2: channel 2 plays", voices_on() == 1u);
    midi_in_overflow = 1;
    render(64);
    check("MIDI ring overflow: every MIDI note released", eng.v[0].st == E_REL && !midi_in_overflow);
    fm1_in.notes = 1u;
    host_midi(0x91, 64, 100);
    render(64);
    app_audio_stop();
    render(64);
    check("app_audio_stop: silent at once, every voice off", peak(buf, 64) == 0 && voices_on() == 0u);
    fm1_in.notes = 0;
    render(64);
    while (host_midi_out(&pkt))
        ;
    midi_out(0x90, 60, 100);
    check("midi_out: a USB-MIDI note-on packet", host_midi_out(&pkt) && pkt == (0x09u | 0x90u << 8 | 60u << 16 | 100u << 24));

    snd_reset(0);                                       /* VOLUME and DRY (PAD at its sustain level) */
    fm1_in.notes = 1u;
    render(3u * SEC);
    render(2u * SEC);
    {
        int32_t full = peak(buf + SEC, SEC / 2u);
        glob[GP_VOLUME] = 50;
        render(SEC);
        check("VOLUME 50: half the level (+-5 %)", abs(peak(buf + SEC / 2u, SEC / 2u) - full / 2) < full / 20);
        glob[GP_VOLUME] = 100;
        glob[GP_DRY] = 0;
        render(256);
        check("DRY 0, nothing on the tape: silent", peak(buf + 128u, 128) == 0);
    }
    fm1_in.notes = 0;
}

/* record ~0.5 s of A4 onto an empty tape (REC on, PLAY off, nothing heard), then play it back with playhead 1 */
static void record_a4(uint32_t quality)
{
    snd_reset(0);
    tape_mode(quality, 100);
    glob[GP_DRY] = 0;
    recp[RP_INPUT] = 100;
    tape[TP_FEEDBACK] = 0;
    host_midi(0x90, 69, 100);
    render(SEC / 2u);                                   /* (the attack) */
    snd_rec = 1;
    render(SEC);
    snd_rec = 0;
    host_midi(0x80, 69, 0);
    render(4u * SEC);
}

static void smooth_grains(void)                         /* grains that add up to plain tape: Hann halves at 2x overlap,
                                                         * no spray, no reverse, jitter or fine */
{
    uint32_t h;
    for (h = 0; h < 3u; h++) {
        head[h][HP_SPRAY] = head[h][HP_REVERSE] = head[h][HP_JITTER] = head[h][HP_FINE] = 0;
        head[h][HP_SHAPE] = 0;
        head[h][HP_DENS] = 2;
    }
    tape_like = 1;
}

static void glided(void)                                /* every head's level already where LEVEL puts it (no 25 ms
                                                         * glide: for checks that measure at once) */
{
    uint32_t h;
    for (h = 0; h < 3u; h++)
        eng.hl[h] = (snd_heads >> h & 1u) ? head[h][HP_LEVEL] * 327 : 0;
}

static void play_from(uint32_t q16_of_rec)              /* playhead 1 alone from where the record head was at q16 */
{
    smooth_grains();
    grains_reset();
    head[1][HP_LEVEL] = head[2][HP_LEVEL] = 0;
    head[0][HP_LEVEL] = 100;
    head[0][HP_PAN] = 0;
    eng.hp[0] = (uint32_t)((uint64_t)eng.len * q16_of_rec >> 16) << 12;
    glided();
    snd_play = 1;
}

static uint32_t rp_keep;

static void tape_tests(void)
{
    static const char *const Q[3] = {"HI", "MID", "LO"};
    char t[96];
    uint32_t q, rp, i;
    for (q = 0; q < 3u; q++) {
        record_a4(q);
        rp = eng.rp;
        snprintf(t, sizeof t, "tape %s: REC writes (the record head moved, the peaks show it)", Q[q]);
        check(t, rp > 1000u && tape_peak(0, 224) > 50u);
        play_from(0);
        render(SEC / 4u);
        snprintf(t, sizeof t, "tape %s: playhead 1 plays it back at 440 Hz (+-1 %%)", Q[q]);
        check(t, fabs(pitch(buf, SEC / 4u) - 440.0) < 4.4 && peak(buf, SEC / 4u) > 3000);
        snd_play = 0;
    }
    record_a4(1);
    rp = eng.rp;
    play_from(0);
    head[0][HP_SPEED] = 200;
    render(SEC / 8u);
    check("SPEED 2.00x: an octave up (880 Hz +-1 %)", fabs(pitch(buf, SEC / 8u) - 880.0) < 8.8);
    head[0][HP_SPEED] = 800;
    play_from(0);
    render(SEC / 16u);
    check("SPEED 8.00x: three octaves up (3520 Hz +-1 %)", fabs(pitch(buf, SEC / 16u) - 3520.0) < 35.2);
    head[0][HP_SPEED] = 50;
    play_from(0);
    render(SEC / 4u);
    check("SPEED 0.50x: an octave down (220 Hz +-1 %)", fabs(pitch(buf, SEC / 4u) - 220.0) < 2.2);
    head[0][HP_SPEED] = 100;
    head[0][HP_DIR] = 1;
    eng.hp[0] = (rp - 100u) << 12;
    grains_reset();
    render(SEC / 4u);
    check("REV: backwards, the same pitch", fabs(pitch(buf, SEC / 4u) - 440.0) < 4.4 && eng.hp[0] < ((rp - 100u) << 12));
    head[0][HP_PAN] = -50;
    render(SEC / 8u);
    {
        int32_t l = 0, r = 0;
        for (i = 0; i < SEC / 8u / CTL * CTL; i++) {    /* (what render wrote) */
            l = abs(buf[2u * i]) > l ? abs(buf[2u * i]) : l;
            r = abs(buf[2u * i + 1u]) > r ? abs(buf[2u * i + 1u]) : r;
        }
        check("PAN L50: all left", l > 3000 && r == 0);
    }
    head[0][HP_PAN] = 0;
    snd_play = 0;
    render(64);
    check("PLAY off: the playhead is silent", peak(buf, 64) == 0);

    tape_clear();
    play_from(0);
    render(SEC / 4u);
    check("CLEAR: the tape is silent, the picture empty", peak(buf, SEC / 4u) == 0 && tape_peak(0, 224) == 0u);

    record_a4(1);                                       /* a frozen loop fed back fades to exact silence */
    tape_length(10);
    eng.rp = 0;
    tape[TP_FEEDBACK] = 70;
    recp[RP_INPUT] = 0;
    snd_rec = 1;
    for (i = 0; i < 60u; i++)                           /* ~84 s: 60 passes of the 1.4 s loop */
        render(3u * SEC / 2u);
    snd_rec = 0;
    play_from(0);
    render(SEC);
    check("FEEDBACK 70 %, no input: the loop fades to exact silence (MID)", peak(buf, SEC) == 0);

    record_a4(0);                                       /* .. and on the 16-bit tape */
    tape_length(10);
    eng.rp = 0;
    tape[TP_FEEDBACK] = 70;
    recp[RP_INPUT] = 0;
    snd_rec = 1;
    for (i = 0; i < 40u; i++)                           /* 40 passes of the 0.7 s loop */
        render(SEC);
    snd_rec = 0;
    play_from(0);
    render(SEC);
    check("FEEDBACK 70 %, no input: the loop fades to exact silence (HI)", peak(buf, SEC) == 0);

    record_a4(1);
    play_from(32768);
    for (i = 0; i < 3u; i++)
        head[i][HP_DIR] = (int16_t)i;
    head[2][HP_SPEED] = 200;
    for (i = 0; i < 20u; i++)
        render(SEC);
    check("FWD, REV, PING over 20 s: every head inside the loop", eng.hp[0] < eng.len << 12 &&
                                                                    eng.hp[1] < eng.len << 12 && eng.hp[2] < eng.len << 12);
    tape_length(10);
    render(64);
    check("LENGTH shortened under the heads: they wrap inside", eng.hp[0] < eng.len << 12 && eng.hp[1] < eng.len << 12 &&
                                                                    eng.hp[2] < eng.len << 12);
    snd_play = 0;
}

static void solo(uint32_t h, uint32_t speed, uint32_t dir)   /* playhead h alone at the tape's start */
{
    uint32_t k;
    for (k = 0; k < 3u; k++)
        head[k][HP_LEVEL] = 0;
    head[h][HP_LEVEL] = 100;
    head[h][HP_PAN] = 0;
    head[h][HP_SPEED] = (int16_t)speed;
    head[h][HP_DIR] = (int16_t)dir;
    eng.hp[h] = dir == 1u ? (eng.rp - 200u) << 12 : 0u;
    smooth_grains();
    grains_reset();
    glided();
    snd_play = 1;
}

static void three_heads(void)
{
    uint32_t i, h, flips = 0;
    int32_t one, three;
    record_a4(1);
    solo(1, 50, 0);
    render(SEC / 4u);
    check("playhead 2 alone: heard, at its own speed (0.50x: 220 Hz)", fabs(pitch(buf, SEC / 4u) - 220.0) < 2.2);
    solo(2, 200, 0);
    render(SEC / 8u);
    check("playhead 3 alone: heard, at its own speed (2.00x: 880 Hz)", fabs(pitch(buf, SEC / 8u) - 880.0) < 8.8);
    solo(1, 100, 1);
    render(SEC / 8u);
    check("playhead 2 REV: backwards, 440 Hz", fabs(pitch(buf, SEC / 8u) - 440.0) < 4.4);
    solo(2, 100, 0);
    head[2][HP_LEVEL] = 0;
    render(SEC / 20u);                                  /* (its 25 ms glide down) */
    render(SEC / 8u);
    check("LEVEL 0: a head is silent (and still moves)", peak(buf, SEC / 8u / CTL * CTL) == 0 && eng.hp[2] > 0u);
    solo(0, 100, 0);
    head[1][HP_LEVEL] = 100;
    head[1][HP_PAN] = 50;
    head[0][HP_PAN] = -50;
    head[1][HP_SPEED] = 200;
    head[1][HP_DIR] = 0;
    eng.hp[1] = 0;
    grains_reset();
    render(SEC / 8u);
    check("two heads panned apart: 1 left at 440 Hz, 2 right at 880 Hz",
          fabs(pitch(buf, SEC / 8u) - 440.0) < 4.4 && fabs(pitch(buf + 1, SEC / 8u) - 880.0) < 8.8);
    snd_play = 0;

    /* a full-scale tone on the 16-bit tape: one head, then three on the same spot */
    snd_reset(0);
    tape_mode(0, 100);
    glob[GP_DRY] = 0;
    for (i = 0; i < 22050u; i++)
        tape_wr(i, SIN[(uint32_t)((uint64_t)i * 440u * SIN_N / 22050u) % SIN_N] * 30000 / 32767);
    solo(0, 100, 0);
    render(SEC / 4u);
    one = peak(buf, SEC / 4u);
    check("one head at full level, centre: ~0.71 x 30000, a little bent by the knee", one > 20700 && one < 21000);
    for (h = 0; h < 3u; h++) {
        head[h][HP_LEVEL] = 100;
        head[h][HP_PAN] = 0;
        head[h][HP_SPEED] = 100;
        head[h][HP_DIR] = 0;
        eng.hp[h] = 0;
    }
    grains_reset();
    render(SEC / 4u);
    three = peak(buf, SEC / 4u);
    for (i = 0; i < SEC / 4u / CTL * CTL; i++) {         /* the mix follows the tone's sign: no wrap-around */
        int32_t want = SIN[(uint32_t)((uint64_t)(i / 2u) * 440u * SIN_N / 22050u) % SIN_N];
        if ((want > 3000 && buf[2u * i] < 0) || (want < -3000 && buf[2u * i] > 0))
            flips++;
    }
    check("three heads at full level: louder, never past full scale, no wrap-around",
          three > one && three <= 32767 && flips == 0u);
    snd_play = 0;
}

static uint32_t grains_on(uint32_t h)
{
    uint32_t g, n = 0;
    for (g = 0; g < NGR; g++)
        n += eng.gr[h][g].len != 0;
    return n;
}

static void grain_tests(void)
{
    uint32_t i, most, c0, nrev = 0, lo = 0xFFFFFFFFu, hi = 0, centre;
    int32_t pk;
    record_a4(1);                                       /* ~1 s of A4 from the tape's start */
    rp_keep = eng.rp;
    play_from(0);
    tape_like = 0;                                      /* from here SCAN and SPEED apart */
    head[0][HP_SCAN] = 0;
    eng.hp[0] = (uint32_t)(rp_keep / 2u) << 12;         /* the middle of the recording */
    grains_reset();
    centre = eng.hp[0];
    render(SEC);
    check("SCAN 0: the head stays put (frozen) ..", eng.hp[0] == centre);
    render(SEC);
    check(".. and keeps sounding A4 from that spot (440 Hz +-2 %)",
          peak(buf, SEC) > 3000 && fabs(pitch(buf, SEC) - 440.0) < 8.8);
    head[0][HP_SCAN] = 400;
    render(SEC / 16u);
    check("SCAN 4.00x, SPEED 1.00x: the head races, the pitch stays (440 Hz +-2 %)",
          eng.hp[0] > centre + ((uint32_t)(SEC / 16u * 4u / 2u - 200u) << 12) &&
              fabs(pitch(buf, SEC / 16u) - 440.0) < 8.8);
    eng.hp[0] = (uint32_t)(rp_keep / 4u) << 12;
    grains_reset();
    head[0][HP_SCAN] = 100;
    head[0][HP_SPEED] = 200;
    render(SEC / 8u);
    check("SPEED 2.00x, SCAN 1.00x: an octave up, travelling at tape speed",
          fabs(pitch(buf, SEC / 8u) - 880.0) < 17.6);
    head[0][HP_SPEED] = 100;

    for (i = 1; i <= 4u; i++) {                         /* DENSITY: how many grains overlap */
        char t[80];
        head[0][HP_DENS] = (int16_t)i;
        grains_reset();
        most = 0;
        for (c0 = 0; c0 < 60u; c0++) {
            render(256);
            most = grains_on(0) > most ? grains_on(0) : most;
        }
        snprintf(t, sizeof t, "DENSITY %u: %u grains at once", i, i);
        check(t, most == i);
    }
    head[0][HP_DENS] = 2;
    head[0][HP_SIZE] = 50;
    grains_apply();
    check("SIZE 50 ms: 2205 samples a grain", eng.gs[0].len == 2205);
    head[0][HP_SHAPE] = 100;
    grains_apply();
    check("SHAPE 100: near-square (short fades), SHAPE 0: all fade",
          eng.gs[0].fl < eng.gs[0].len / 50 && (head[0][HP_SHAPE] = 0, grains_apply(), eng.gs[0].fl == eng.gs[0].len / 2));
    head[0][HP_SIZE] = 200;

    head[0][HP_SPRAY] = 100;                            /* SPRAY: where grains start around the head */
    grains_apply();
    centre = (eng.len / 2u) << 12;                      /* (mid-loop: the spray does not wrap round the tape) */
    for (i = 0; i < 200u; i++) {                        /* (all slots free: the new grain is slot 0) */
        grains_reset();
        grain_start(0, centre, 2048u, eng.len << 12);
        c0 = eng.gr[0][0].pos >> 12;
        lo = c0 < lo ? c0 : lo;
        hi = c0 > hi ? c0 : hi;
    }
    check("SPRAY 100: grains start anywhere on the tape (spread over 90 % of the loop)",
          hi - lo > eng.len * 9u / 10u && hi < eng.len);
    head[0][HP_SPRAY] = 10;                             /* curved: low settings stay close */
    grains_apply();
    lo = 0xFFFFFFFFu;
    hi = 0;
    for (i = 0; i < 200u; i++) {
        grains_reset();
        grain_start(0, centre, 2048u, eng.len << 12);
        c0 = eng.gr[0][0].pos >> 12;
        lo = c0 < lo ? c0 : lo;
        hi = c0 > hi ? c0 : hi;
    }
    check("SPRAY 10: close to the head (within 1 % of half the loop)",
          hi - lo > 500u && lo + eng.len / 200u + 2u >= (centre >> 12) && hi <= (centre >> 12) + eng.len / 200u + 2u);
    head[0][HP_SPRAY] = 0;
    head[0][HP_REVERSE] = 50;
    head[0][HP_JITTER] = 100;
    head[0][HP_FINE] = 0;
    grains_apply();
    lo = 0xFFFFFFFFu;
    hi = 0;
    for (i = 0; i < 200u; i++) {
        grains_reset();
        grain_start(0, centre, 2048u, eng.len << 12);
        nrev += eng.gr[0][0].rev;
        lo = eng.gr[0][0].inc < lo ? eng.gr[0][0].inc : lo;
        hi = eng.gr[0][0].inc > hi ? eng.gr[0][0].inc : hi;
    }
    check("REVERSE 50: about half the grains backwards", nrev > 70u && nrev < 130u);
    check("JITTER 100: each grain's pitch differs, within +-half", lo < 1300u && hi > 2800u && lo >= 1020u && hi <= 3076u);
    head[0][HP_REVERSE] = 100;
    head[0][HP_JITTER] = 0;
    head[0][HP_FINE] = 50;
    grains_apply();
    grains_reset();
    grain_start(0, centre, 2048u, eng.len << 12);
    check("REVERSE 100: backwards (on a FWD head)", eng.gr[0][0].rev == 1u);
    check("FINE +50 cents: the pitch x1.029", eng.gr[0][0].inc > 2100u && eng.gr[0][0].inc < 2112u);
    head[0][HP_REVERSE] = 0;
    head[0][HP_FINE] = 0;

    head[0][HP_SPRAY] = 15;                             /* scattered grains, hard-edged: the fades keep it click-free */
    head[0][HP_SHAPE] = 100;                            /* (SPRAY 15: +-3456 samples, inside the recording all along:
                                                         * the recording's own edges are steps of their own) */
    head[0][HP_SIZE] = 30;
    head[0][HP_DENS] = 4;
    head[0][HP_SCAN] = 100;
    eng.hp[0] = (rp_keep / 4u) << 12;
    grains_reset();
    render(SEC / 2u);
    pk = peak(buf, SEC / 2u);
    check("scattered short square grains: sound, no clicks (largest step under a quarter of the peak)",
          pk > 2000 && max_step(buf, SEC / 2u) < pk / 4);
    head[0][HP_LEVEL] = 0;
    render(SEC / 20u);
    check("LEVEL 0: the head's grains end (after a 25 ms glide down)", grains_on(0) == 0u);
    snd_play = 0;
    tape_like = 0;
}

static void synth_pages(void)                          /* SEQ: the SYNTH pages edit the ALGORITHM preset */
{
    int32_t att0;
    reset_ui();
    press(B_SEQ);
    check("SEQ: SYNTH page 1 (ATTACK RELEASE BRIGHT COLOUR), SEQ lit",
          ui.page == PG_SYN1 && host_led[panel.btn[B_SEQ]] && pdef(0, ui.page, 3) == &SYN_DEF[SP_COLOUR]);
    host_png("build/shots/synth1_pad.png");
    press(B_SEQ);
    check("SEQ again: page 2 (DECAY SUSTAIN NOISE DETUNE)", ui.page == PG_SYN2 && pdef(0, ui.page, 3) == &SYN_DEF[SP_DETUNE]);
    press(B_SEQ);
    check("SEQ a third time: back to page 1", ui.page == PG_SYN1);
    att0 = pre[0].att;
    detents(EN_K1, 1, 3);
    check("ATTACK turned: PAD's 600 ms -> 660 ms, the sound follows at once",
          synp[0][SP_ATTACK] == 660 && pre[0].att < att0);
    detents(EN_K1, -1, 200);
    check("ATTACK: 1 ms at least", synp[0][SP_ATTACK] == 1);
    detents(EN_K2, 1, 200);
    check("RELEASE: 8 s at most, shown in seconds", synp[0][SP_RELEASE] == 8000);
    lint("SYNTH 1 at 8.0S");
    detents(EN_ALGO, 1, 1);
    check("ALGORITHM: the page now edits GLASS, PAD keeps its edits",
          cur_preset == 1u && synp[1][SP_ATTACK] == 8 && synp[0][SP_ATTACK] == 1);
    detents(EN_ALGO, 1, 5);
    press(B_ARP);                                       /* the widest header: SYNTH DUST with HOLD */
    lint("SYNTH DUST header with HOLD");
    host_png("build/shots/synth1_dust_hold.png");
    reset_ui();
}

static void synth_sound(void)                          /* what the SYNTH values do to the sound */
{
    uint32_t i;
    int32_t lo = 1 << 30, hi = 0, w;
    snd_reset(2);                                       /* REED: a steady sustain */
    synp[2][SP_BRIGHT] = 0;
    synth_apply(2);
    check("BRIGHT 0: no FM at all (a plain sine)", pre[2].k0 == 0 && pre[2].k1 == 0);
    fm1_in.notes = 1u << 7;
    render(SEC);
    check("BRIGHT 0: C4 at 261.6 Hz (+-1 %)", fabs(pitch(buf + SEC / 2u, SEC / 2u) - 261.63) < 2.62);
    fm1_in.notes = 0;
    synp[2][SP_DETUNE] = 50;                            /* half a semitone: a beat of ~7.6 Hz on C4 */
    synth_apply(2);
    render(4u * SEC);
    fm1_in.notes = 1u << 7;
    render(2u * SEC);
    for (i = 0; i < 20u; i++) {                         /* the level in 10 ms windows over 0.2 s */
        w = peak(buf + 2u * (SEC + i * 441u), 441);
        lo = w < lo ? w : lo;
        hi = w > hi ? w : hi;
    }
    check("DETUNE 50: a second carrier shimmers (the level swings, never to nothing)", lo < hi * 4 / 5 && lo > hi / 3);
    fm1_in.notes = 0;
    synp[2][SP_DETUNE] = 0;
    synp[2][SP_RELEASE] = 10;
    synth_apply(2);
    render(4u * SEC);
    fm1_in.notes = 1u << 7;
    render(SEC);
    fm1_in.notes = 0;
    render(SEC / 10u);
    check("RELEASE 10 ms: silent 0.1 s after the key", peak(buf + SEC / 20u, SEC / 20u) == 0 && voices_on() == 0u);
    synp[2][SP_ATTACK] = 4000;
    synth_apply(2);
    fm1_in.notes = 1u << 7;
    render(SEC / 10u);
    check("ATTACK 4 s: barely there after 0.1 s", peak(buf, SEC / 10u) < 600);
    fm1_in.notes = 0;
    render(SEC);
    data_defaults();
    synth_apply_all();
}

static void tape_screen(void)                           /* the strip shows what was recorded */
{
    reset_ui();
    press(B_REC);
    glob[GP_DRY] = 0;
    fm1_in.notes = 1u << 7;
    frames(60);
    fm1_in.notes = 0;
    press(B_REC);
    frames(2);
    check("recorded: the tape strip shows its level", ui.wave_sig != 0u && wave[0] > 0u &&
                                                           has_colour(30, 60, T_TEXT));
    press(B_HOME);
    host_png("build/shots/tape_recorded.png");
    ui.flash_until = fm1_ms;                            /* the REC message gone */
    frames(1);
    check("HOME: the loop's length and the CPU on the hint line", str_eq(hint_text(), "TAPE 13.9 S   CPU 0%"));
    press(B_HOME);
    reset_ui();
}

static int lane_has(uint32_t h, uint32_t lo, uint32_t hi)   /* a grain mark of head h (window lo..hi /256) on screen */
{
    uint32_t t;
    for (t = lo; t <= hi; t++)
        if (has_colour(TAPE_Y + 6u, TAPE_Y + 36u, mix565(HEAD_COL[h], T_BG, t)))
            return 1;
    return 0;
}

static void mute_solo(void)                             /* HOME held + keys 1-3: mute, solo; HOME alone: the view */
{
    int32_t before, fading, after;
    reset_ui();
    record_a4(1);
    play_from(0);
    tape_like = 1;
    host_press(B_HOME, 1);
    frames(1);
    check("HOME held: the hint says what the keys do", str_eq(hint_text(), "WHITE KEYS 1-3: MUTE  TWICE: SOLO") &&
                                                           ui.view == V_PAGE);
    check("HOME held: the mute keys (F3 G3 A3) lit, the others dark",
          host_led[14] && host_led[16] && host_led[18] && !host_led[15] && !host_led[17]);
    fm1_in.notes = 2u;                                  /* F#3, a black key: not a mute key */
    frames(1);
    check("HOME + the black key F#3: nothing muted, no note", ui.mute == 0u && voices_on() == 0u);
    fm1_in.notes = 0;
    frames(1);
    fm1_ms += 400;
    fm1_in.notes = 1u;                                  /* F3 */
    frames(1);
    check("HOME + key 1: playhead 1 muted, no note played",
          (ui.mute & 1u) && !(snd_heads & 1u) && voices_on() == 0u && str_eq(ui.flash, "PLAYHEAD 1 MUTED"));
    check(".. and its key goes dark (head 1 not heard)", !host_led[14] && host_led[16]);
    fm1_in.notes = 0;
    frames(1);
    host_press(B_HOME, 0);
    frames(1);
    check("HOME let go after muting: the view stays", ui.view == V_PAGE);
    fm1_ms += 400;                                      /* (not a double tap) */
    host_press(B_HOME, 1);
    frames(1);
    fm1_in.notes = 1u;
    frames(1);
    host_press(B_HOME, 0);
    frames(1);
    check("a key pressed with HOME, HOME let go first: still no note (until the key is let go); unmuted",
          voices_on() == 0u && ui.mute == 0u && ui.solo == -1 && snd_heads == 7u);
    fm1_in.notes = 0;
    frames(2);
    fm1_in.notes = 1u;
    frames(1);
    check(".. then the key plays again", voices_on() == 1u);
    fm1_in.notes = 0;
    frames(1);
    snd_reset(0);
    record_a4(1);
    play_from(0);
    tape_like = 1;
    render(SEC / 8u);
    before = peak(buf, SEC / 8u);
    ui.mute = 1u;
    host_frame();
    render(CTL * 8u);
    fading = peak(buf, CTL * 8u);
    render(SEC / 20u);
    render(SEC / 8u);
    after = peak(buf, SEC / 8u);
    check("mute: the head glides out (still sounding 6 ms on, silent after 25 ms), and keeps moving",
          before > 3000 && fading > before / 2 && after == 0 && eng.hp[0] > 0u);
    ui.mute = 0;
    frames(1);

    reset_ui();
    host_press(B_HOME, 1);
    frames(1);
    fm1_in.notes = 4u;   /* G3 */
    frames(1);
    fm1_in.notes = 0;
    frames(1);
    fm1_in.notes = 4u;   /* G3 */
    frames(1);
    fm1_in.notes = 0;
    frames(1);
    check("HOME + key 2 twice quickly: solo playhead 2 (its mute undone)",
          ui.solo == 1 && ui.mute == 0u && snd_heads == 2u && str_eq(ui.flash, "SOLO PLAYHEAD 2"));
    host_press(B_HOME, 0);
    frames(1);
    press(B_HOME);
    check("HOME tapped alone: the HOME view, which shows SOLO and MUTED",
          ui.view == V_HOME && (ui.mute = 4u, frames(1), has_colour(ROW_Y0, ROW_Y0 + ROW_H * 2, T_DIM)));
    host_png("build/shots/home_solo.png");
    host_press(B_HOME, 1);
    frames(1);
    fm1_in.notes = 4u;   /* G3 */
    frames(1);
    fm1_in.notes = 0;
    frames(1);
    fm1_in.notes = 4u;   /* G3 */
    frames(1);
    fm1_in.notes = 0;
    frames(1);
    host_press(B_HOME, 0);
    frames(1);
    check("twice again: solo off, playhead 3 still muted", ui.solo == -1 && snd_heads == 3u &&
                                                               str_eq(ui.flash, "SOLO OFF") && ui.view == V_HOME);
    fm1_ms += 400;
    ui.mute = 0;                                        /* (every head heard again) */
    host_press(B_HOME, 1);
    frames(1);
    fm1_in.notes = 16u;  /* A3 */
    frames(1);
    fm1_in.notes = 0;
    frames(1);
    check("HOME + A3: playhead 3 muted (its key dark)", (snd_heads & 4u) == 0u && !host_led[18] &&
                                                            str_eq(ui.flash, "PLAYHEAD 3 MUTED"));
    fm1_ms += 400;                                      /* (slower than a double tap) */
    frames(1);
    fm1_in.notes = 16u;  /* A3 */
    frames(1);
    fm1_in.notes = 0;
    frames(1);
    host_press(B_HOME, 0);
    frames(1);
    check("two slow taps: muted, then on again (no solo)", ui.solo == -1 && snd_heads == 7u);
    ui.mute = 0;
    ui.solo = -1;
    snd_play = 0;
    tape_like = 0;
    press(B_HOME);
    frames(1);
}

static void tape_mode_off(void)                         /* DENSITY OFF: a head plays as tape */
{
    reset_ui();
    select_head(H_P1);
    press(B_ENV);
    check("DENSITY starts OFF on every head (plain tape until grains are chosen)",
          head[0][HP_DENS] == 0 && head[1][HP_DENS] == 0 && head[2][HP_DENS] == 0 &&
              (grains_apply(), eng.gs[0].every == 0));
    detents(EN_K4, 1, 1);
    check("DENSITY up from OFF: 1 grain", head[0][HP_DENS] == 1);
    detents(EN_K4, -1, 5);
    check("DENSITY down past 1: OFF", head[0][HP_DENS] == 0 && (grains_apply(), eng.gs[0].every == 0));
    record_a4(1);
    play_from(0);
    tape_like = 0;
    head[0][HP_DENS] = 0;
    head[0][HP_SCAN] = 0;                               /* (ignored: OFF travels at SPEED) */
    head[0][HP_SPEED] = 200;
    head[0][HP_SPRAY] = 100;
    head[0][HP_JITTER] = 100;
    render(SEC / 8u);
    check("DENSITY OFF: the head moves at SPEED and plays plain tape (880 Hz), no grains",
          eng.hp[0] > (2000u << 12) && grains_on(0) == 0u && fabs(pitch(buf, SEC / 8u) - 880.0) < 8.8);
    head[0][HP_DENS] = 2;
    snd_play = 0;
}

static void grain_screen(void)                          /* the grains drawn over the tape, and the spray zone */
{
    uint32_t i, changed = 0, sig;
    reset_ui();
    record_a4(1);
    play_from(0);
    tape_like = 0;
    ui.play = snd_play = 1;
    head[0][HP_SCAN] = 0;                               /* frozen: the heads stand still, only grains move */
    head[0][HP_SPRAY] = 60;
    head[0][HP_SIZE] = 300;
    head[0][HP_DENS] = 4;
    head[0][HP_REVERSE] = 50;
    eng.hp[0] = (eng.len / 2u) << 12;
    frames(3);
    check("grains drawn in playhead 1's lane, each as bright as its window", lane_has(0, 60, 255));
    check("the spray zone: a faint band of playhead 1's colour", has_colour(TAPE_Y + 6u, TAPE_Y + 36u,
                                                                            mix565(HEAD_COL[0], T_BG, 40u)));
    sig = sig_tape;
    for (i = 0; i < 20u; i++) {
        frames(1);
        changed += sig_tape != sig;
        sig = sig_tape;
    }
    check("a frozen head's grains still move on screen (the strip redraws)", changed >= 15u);
    host_png("build/shots/grains_tape.png");
    ui.mute = 1u;
    frames(4);
    check("muted: no grain marks, no spray zone, the head dim", !lane_has(0, 60, 255) &&
          !has_colour(TAPE_Y + 6u, TAPE_Y + 36u, mix565(HEAD_COL[0], T_BG, 40u)));
    ui.mute = 0;
    ui.play = snd_play = 0;
    frames(2);
    check("PLAY off: no grain marks", !lane_has(0, 60, 255));
}

static int32_t sine_through_tone(int32_t tone_val, double hz)   /* TONE on a sine of 20000: its steady peak */
{
    static int32_t b[2u * CTL];
    uint32_t i, j;
    int32_t pk = 0;
    double ph = 0.0;
    tape[TP_TONE] = (int16_t)tone_val;
    tape_apply();
    eng.tlp[0] = eng.tlp[1] = 0;
    for (i = 0; i < 2000u; i++) {                       /* ~1.5 s; the peak from the second half */
        for (j = 0; j < CTL; j++) {
            b[2u * j] = b[2u * j + 1u] = (int32_t)(20000.0 * sin(ph));
            ph += 2.0 * 3.14159265358979 * hz / FS;
        }
        if (eng.tone_q)
            tone(b, CTL);
        if (i >= 1000u)
            for (j = 0; j < 2u * CTL; j++)
                pk = abs(b[j]) > pk ? abs(b[j]) : pk;
    }
    tape[TP_TONE] = 0;
    tape_apply();
    return pk;
}

static void record_loop_a4(int16_t sat)                 /* a 1.4 s loop (LENGTH 10) all of A4, recorded at SATURATE sat */
{
    snd_reset(0);
    tape[TP_SATURATE] = sat;
    tape_mode(1, 10);
    glob[GP_DRY] = 0;
    recp[RP_INPUT] = 100;
    tape[TP_FEEDBACK] = 0;
    host_midi(0x90, 69, 127);
    render(SEC / 2u);
    snd_rec = 1;
    render(SEC * 2u);
    snd_rec = 0;
    host_midi(0x80, 69, 0);
}

static void tape_harmonics(double *h3, double *db)      /* the loop's A4: its 3rd harmonic / fundamental, its level */
{
    uint32_t i, n = 8192u;
    double f = 440.0 / (double)((uint32_t)FS >> eng.div_sh), r1 = 0, i1 = 0, r3 = 0, i3 = 0, e = 0;
    for (i = 0; i < n; i++) {
        double x = tape_rd(1000u + i), w = 0.5 - 0.5 * cos(2.0 * 3.14159265358979 * i / n);   /* (Hann) */
        r1 += w * x * cos(2.0 * 3.14159265358979 * f * i);
        i1 += w * x * sin(2.0 * 3.14159265358979 * f * i);
        r3 += w * x * cos(6.0 * 3.14159265358979 * f * i);
        i3 += w * x * sin(6.0 * 3.14159265358979 * f * i);
        e += x * x;
    }
    *h3 = sqrt(r3 * r3 + i3 * i3) / sqrt(r1 * r1 + i1 * i1);
    *db = 10.0 * log10(e / n + 1e-9);
}

static void tape_colour(void)                           /* milestone 4: SATURATE, WOW, TONE */
{
    int32_t x, prev, k, p0, p1, lo_pk, hi_pk;
    uint32_t i, ok = 1, w;
    double f, fmin = 1e9, fmax = 0.0;
    reset_ui();
    check("TAPE colour starts neutral: SATURATE 0, WOW 0, TONE 0",
          tape[TP_SATURATE] == 0 && tape[TP_WOW] == 0 && tape[TP_TONE] == 0);
    press(B_FX);
    detents(EN_K2, 1, 30);
    detents(EN_K3, 1, 20);
    detents(EN_K4, -1, 10);
    check("FX: the knobs set SATURATE, WOW, TONE", tape[TP_SATURATE] > 0 && tape[TP_WOW] > 0 && tape[TP_TONE] < 0);

    tape[TP_SATURATE] = 100;                            /* SATURATE: the curve itself */
    tape_apply();
    for (k = 1; k <= 100; k++) {                        /* every setting: the curve never louder, rising, symmetric,
                                                         * at most its ceiling */
        tape[TP_SATURATE] = (int16_t)k;
        tape_apply();
        for (x = 0, prev = -1; x <= 400000; x += 13) {
            int32_t y = saturate(x);
            ok &= y >= prev && y <= x && y <= eng.sat_c && saturate(-x) == -y;
            prev = y;
        }
    }
    check("SATURATE 1-100: never louder, rising, symmetric, at most its ceiling", ok);
    tape[TP_SATURATE] = 100;
    tape_apply();
    check("SATURATE 100: ceiling full scale / 6 (5461), knee 6 dB under it, the input x6",
          eng.sat_c == 5461 && eng.sat_t == 2730 && eng.sat_in > 1530 && eng.sat_in < 1540);
    check("SATURATE 100: straight below its knee, at the ceiling from twice past it",
          saturate(2700) == 2700 && saturate(2730) == 2730 && saturate(2730 + 2 * 2731) == 5461 &&
              saturate(9000) == 5461 && saturate(6000) > 4900 && saturate(6000) < 5200);
    check("SATURATE 100: smooth at the knee (slope ~1 just past it)", saturate(2730 + 50) >= 2730 + 48);
    tape[TP_SATURATE] = 50;
    tape_apply();
    check("SATURATE 50: half way in dB (ceiling 13377 = full / 2.45, input x2.45)",
          abs(eng.sat_c - 13377) < 20 && eng.sat_in > 620 && eng.sat_in < 632);
    tape[TP_SATURATE] = 0;
    tape_apply();
    check("SATURATE 0: off (no curve at all)", eng.sat_k == 0 && eng.sat_in == 256);

    {                                                   /* one note recorded at SATURATE 0, 25, 50, 100: */
        static const int16_t SETS[4] = {0, 25, 50, 100};
        double h3[4], db[4];
        for (k = 0; k < 4; k++) {
            record_loop_a4(SETS[k]);
            tape_harmonics(&h3[k], &db[k]);
            printf("   (SATURATE %3d: level %+.1f dB, 3rd harmonic %.1f %%)\n", SETS[k], db[k] - db[0], 100.0 * h3[k]);
        }
        check("SATURATE 0: the note as PAD makes it (its own 3rd harmonic < 4 %)", h3[0] < 0.04);
        check("SATURATE 50: clearly driven (3rd harmonic > 6 %, over 2.5x clean)", h3[2] > 0.06 && h3[2] > 2.5 * h3[0]);
        check("SATURATE 100: crushed (3rd harmonic > 25 %)", h3[3] > 0.25);
        check("SATURATE: rising with the knob", h3[1] <= h3[2] && h3[2] < h3[3]);
        check("SATURATE: the level stays within -4 .. +7 dB of clean", db[1] - db[0] > -4.0 && db[1] - db[0] < 7.0 &&
                                                                         db[2] - db[0] > -4.0 && db[2] - db[0] < 7.0 &&
                                                                         db[3] - db[0] > -4.0 && db[3] - db[0] < 7.0);
    }
    for (p0 = 0, i = 0; i < eng.len; i++)               /* the SATURATE 100 loop, frozen with FEEDBACK 95 */
        p0 = abs(tape_rd(i)) > p0 ? abs(tape_rd(i)) : p0;
    snd_rec = 1;
    tape[TP_SATURATE] = 100;
    recp[RP_INPUT] = 0;
    tape[TP_FEEDBACK] = 95;
    render(SEC / 2u);
    for (p0 = 0, i = 0; i < eng.len; i++)
        p0 = abs(tape_rd(i)) > p0 ? abs(tape_rd(i)) : p0;
    render(SEC * 3u);                                  /* two passes or more round a 1.4 s loop */
    for (p1 = 0, i = 0; i < eng.len; i++)
        p1 = abs(tape_rd(i)) > p1 ? abs(tape_rd(i)) : p1;
    check("SATURATE 100: the crushed loop, frozen with FEEDBACK 95, still fades", p0 > 4000 && p1 < p0 * 95 / 100);
    printf("   (frozen loop peak %d -> %d)\n", p0, p1);
    snd_rec = 0;
    tape[TP_SATURATE] = 0;

    tape[TP_SATURATE] = 0;
    record_loop_a4(0);                                  /* WOW: the heads' pitch wobbles */
    play_from(0);
    tape_like = 0;
    head[0][HP_DENS] = 0;
    tape[TP_WOW] = 100;
    for (w = 0; w < 30u; w++) {                         /* 30 x 50 ms: over a whole 0.7 Hz swing */
        render(SEC / 20u);
        f = pitch(buf, SEC / 20u);
        fmin = f < fmin ? f : fmin;
        fmax = f > fmax ? f : fmax;
    }
    check("WOW 100: the pitch swings 4-12 % (440 Hz plain tape)", fmax / fmin > 1.04 && fmax / fmin < 1.12);
    printf("   (WOW 100: %.1f .. %.1f Hz)\n", fmin, fmax);
    fmin = 1e9;
    fmax = 0.0;
    head[0][HP_DENS] = 2;
    head[0][HP_SCAN] = 100;
    for (w = 0; w < 30u; w++) {
        render(SEC / 20u);
        f = pitch(buf, SEC / 20u);
        fmin = f < fmin ? f : fmin;
        fmax = f > fmax ? f : fmax;
    }
    check("WOW 100: grains wobble too, as much as tape (once, not twice)", fmax / fmin > 1.03 && fmax / fmin < 1.12);
    printf("   (WOW 100, grains: %.1f .. %.1f Hz)\n", fmin, fmax);
    tape[TP_WOW] = 0;
    head[0][HP_DENS] = 0;
    fmin = 1e9;
    fmax = 0.0;
    for (w = 0; w < 20u; w++) {
        render(SEC / 20u);
        f = pitch(buf, SEC / 20u);
        fmin = f < fmin ? f : fmin;
        fmax = f > fmax ? f : fmax;
    }
    check("WOW 0: steady pitch", fmax / fmin < 1.01);
    render(SEC / 4u);                                   /* TONE on the heads themselves: 440 Hz, bright cuts it */
    p0 = peak(buf, SEC / 4u);
    tape[TP_TONE] = 50;
    render(SEC / 4u);
    render(SEC / 4u);
    p1 = peak(buf, SEC / 4u);
    tape[TP_TONE] = 0;
    check("TONE +50 on the heads: 440 Hz well down", p1 < p0 * 7 / 10 && p1 > p0 / 5);
    printf("   (heads at 440 Hz: TONE 0 %d, +50 %d)\n", p0, p1);
    tape[TP_TONE] = -50;                                /* TONE on, off, the heads faded out, then on again: */
    render(SEC / 4u);
    tape[TP_TONE] = 0;
    render(SEC / 4u);
    head[0][HP_LEVEL] = 0;
    render(SEC / 10u);
    tape[TP_TONE] = -50;
    render(CTL * 8u);
    check("TONE back on with PLAY running: no burst from an old filter state", peak(buf, CTL * 8u) < 50);
    head[0][HP_LEVEL] = 100;
    printf("   (WOW 0: %.1f .. %.1f Hz)\n", fmin, fmax);
    snd_play = 0;

    p0 = sine_through_tone(0, 110.0);                   /* TONE: the heads' sum tilted at ~800 Hz */
    lo_pk = sine_through_tone(-50, 110.0);
    hi_pk = sine_through_tone(-50, 4000.0);
    check("TONE -50 (dark): lows kept, highs cut", lo_pk > 19000 && hi_pk < 5500);
    printf("   (TONE -50: 110 Hz %d, 4 kHz %d of 20000)\n", lo_pk, hi_pk);
    lo_pk = sine_through_tone(50, 110.0);
    hi_pk = sine_through_tone(50, 4000.0);
    check("TONE +50 (bright): lows cut, highs kept", lo_pk < 4000 && hi_pk > 18000);
    printf("   (TONE +50: 110 Hz %d, 4 kHz %d of 20000)\n", lo_pk, hi_pk);
    lo_pk = sine_through_tone(-25, 4000.0);
    hi_pk = sine_through_tone(25, 110.0);
    check("TONE +-25: half way, never louder", lo_pk > 8000 && lo_pk < 14000 && hi_pk > 8000 && hi_pk < 14000 &&
                                                 sine_through_tone(-25, 110.0) <= 20050);
    check("TONE 0: untouched", p0 == 20000 || p0 == 19999);

    snd_reset(0);                                       /* only the heads: the synth's dry sound keeps its highs */
    glob[GP_DRY] = 100;
    head[0][HP_LEVEL] = head[1][HP_LEVEL] = head[2][HP_LEVEL] = 0;
    snd_play = 1;                                       /* (PLAY on, the heads silent) */
    host_midi(0x90, 81, 100);
    render(2u * SEC);                                   /* (past PAD's attack and decay) */
    render(SEC / 2u);
    p0 = peak(buf, SEC / 2u);
    tape[TP_TONE] = -50;
    render(SEC / 2u);
    p1 = peak(buf, SEC / 2u);
    host_midi(0x80, 81, 0);
    tape[TP_TONE] = 0;
    check("TONE: the dry synth not filtered, and turning TONE on makes no burst (no stale filter state)",
          abs(p1 - p0) < p0 / 20);
    snd_play = 0;
    render(SEC);
    reset_ui();
}

static int32_t side_peak(uint32_t frames_n, uint32_t side)
{
    uint32_t i;
    int32_t pk = 0;
    for (i = 0; i < frames_n; i++)
        pk = abs(buf[2u * i + side]) > pk ? abs(buf[2u * i + side]) : pk;
    return pk;
}

static void drift_tests(void)                           /* milestone 5: an LFO per playhead */
{
    char b[16];
    uint32_t i, ups = 0, w, moved = 0, last;
    int32_t gmin = 0x7FFFFFFF, gmax = -1, v, prev, vmin = 99999, vmax = -99999, maxstep = 0, pmin, pmax, lo, hi, l0 = 0, r0 = 0;
    double f, fmin = 1e9, fmax = 0.0;
    reset_ui();
    check("DRIFT starts off on every head (DEPTH 0)", head[0][HP_DEPTH] == 0 && head[1][HP_DEPTH] == 0 &&
                                                         head[2][HP_DEPTH] == 0);
    check("RATE: 20 mHz at 0, 10 Hz at 100, even steps between", drift_mhz(0) == 20u && drift_mhz(100) > 9950u &&
                                                                     drift_mhz(100) < 10050u && drift_mhz(50) > 440u &&
                                                                     drift_mhz(50) < 455u);
    fmt_value(b, &HEAD_DEF[HP_RATE], 0);
    check("RATE shown in Hz: 0.02HZ", str_eq(b, "0.02HZ"));
    fmt_value(b, &HEAD_DEF[HP_RATE], 40);
    check("RATE 40 (the start): 0.24HZ", str_eq(b, "0.24HZ"));
    fmt_value(b, &HEAD_DEF[HP_RATE], 70);
    check("RATE 70: 1.6HZ", str_eq(b, "1.6HZ"));
    fmt_value(b, &HEAD_DEF[HP_RATE], 100);
    check("RATE 100: 10HZ", str_eq(b, "10HZ"));
    {                                                   /* every RATE drawn whole in the large face (a missing
                                                         * glyph draws nothing) */
        int32_t r, whole = 1;           /* (glyph_at, as boot checks APP_NAME) */
        for (r = 0; r <= 100; r++) {
            uint32_t k, n;
            fmt_value(b, &HEAD_DEF[HP_RATE], r);
            n = str_len(b);
            for (k = 0; k < n; k++)
                whole &= glyph_at(&AF_L, (uint8_t)b[k]) >= 0;
        }
        check("every RATE (0.02HZ .. 10HZ) has all its letters in the large face (Z included)", whole);
    }
    select_head(H_P1);
    press(B_LFO);
    detents(EN_K2, 1, 20);
    detents(EN_K3, 1, 1);
    check("LFO page: DEPTH and TARGET turn (POS -> LEVEL)", head[0][HP_DEPTH] == 20 && head[0][HP_TARGET] == DT_LEVEL);
    host_png("build/shots/drift_page.png");

    head[0][HP_RATE] = 63;                              /* ~1 Hz, WANDER 0: a sine */
    head[0][HP_WANDER] = 0;
    head[0][HP_DEPTH] = 100;
    grains_apply();
    eng.lph[0] = 0;
    prev = drift(0, CTL);
    for (i = 0; i < 4134u; i++) {                       /* 3 s of blocks */
        v = drift(0, CTL);
        ups += prev < 0 && v >= 0;
        vmin = v < vmin ? v : vmin;
        vmax = v > vmax ? v : vmax;
        maxstep = abs(v - prev) > maxstep ? abs(v - prev) : maxstep;
        prev = v;
    }
    check("RATE 63: ~1 Hz (3 cycles in 3 s), a full swing", ups == 3u && vmin < -32000 && vmax > 32000);
    v = drift(0, CTL);
    check("WANDER 0: a pure sine of the phase", abs(v - (SIN[eng.lph[0] >> 21] * 100 * 327 >> 15)) < 2);
    head[0][HP_WANDER] = 100;
    grains_apply();
    vmin = 99999;
    vmax = -99999;
    maxstep = 0;
    prev = drift(0, CTL);
    ups = 0;
    for (i = 0; i < 20u * 1378u; i++) {                 /* 20 s */
        v = drift(0, CTL);
        ups += prev < 0 && v >= 0;
        vmin = v < vmin ? v : vmin;
        vmax = v > vmax ? v : vmax;
        maxstep = abs(v - prev) > maxstep ? abs(v - prev) : maxstep;
        prev = v;
    }
    check("WANDER 100: smooth (under 1 % of the swing a block) ..", maxstep < 650);
    check(".. wandering over most of the range, not a sine's rhythm", vmin < -20000 && vmax > 20000 && ups != 20u);
    printf("   (WANDER 100: %d .. %d, largest step %d, %u rises in 20 cycles)\n", vmin, vmax, maxstep, ups);

    record_loop_a4(0);                                  /* SPEED: plain tape, 440 Hz, DEPTH 20 at ~1 Hz */
    play_from(0);
    tape_like = 0;
    head[0][HP_DENS] = 0;
    head[0][HP_TARGET] = DT_SPEED;
    head[0][HP_DEPTH] = 20;
    head[0][HP_WANDER] = 0;
    head[0][HP_RATE] = 63;
    for (w = 0; w < 30u; w++) {
        render(SEC / 20u);
        f = pitch(buf, SEC / 20u);
        fmin = f < fmin ? f : fmin;
        fmax = f > fmax ? f : fmax;
    }
    check("TARGET SPEED, DEPTH 20: the pitch swings about +-10 %", fmin > 370.0 && fmin < 410.0 && fmax > 470.0 &&
                                                                    fmax < 510.0);
    printf("   (SPEED drift: %.1f .. %.1f Hz)\n", fmin, fmax);

    head[0][HP_TARGET] = DT_POS;                        /* POS: the read point sways, the head stays (SCAN 0) */
    head[0][HP_DENS] = 2;
    head[0][HP_SCAN] = 0;
    head[0][HP_DEPTH] = 50;
    head[0][HP_RATE] = 40;
    eng.hp[0] = (eng.len / 2u) << 12;
    grains_apply();                                     /* (before any audio: DENSITY 2 now) */
    pmin = 0x7FFFFFFF;
    pmax = -0x7FFFFFFF;
    ui.play = 1;
    last = ui.pos[0];
    for (w = 0; w < 300u; w++) {                        /* ~5 s: over a whole 0.24 Hz cycle */
        frames(1);
        pmin = eng.poff[0] < pmin ? eng.poff[0] : pmin;
        pmax = eng.poff[0] > pmax ? eng.poff[0] : pmax;
        moved += ui.pos[0] != last;
        last = ui.pos[0];
        for (i = 0; i < NGR; i++)                       /* where its grains play (SPRAY 10: near the read point) */
            if (eng.gr[0][i].len) {
                int32_t gp = (int32_t)(eng.gr[0][i].pos >> 12);
                gmin = gp < gmin ? gp : gmin;
                gmax = gp > gmax ? gp : gmax;
            }
    }
    check("TARGET POS, DEPTH 50: the read point sways a quarter of the loop each way",
          pmax >> 12 > (int32_t)eng.len / 4 - 200 && pmax >> 12 <= (int32_t)eng.len / 4 &&
              pmin >> 12 < -(int32_t)eng.len / 4 + 200 && eng.hp[0] == (eng.len / 2u) << 12);
    check(".. and the head is drawn where it reads (it moves on screen, SCAN 0)", moved > 100u);
    check(".. and its grains play where it reads (spread over 40 % of the loop, SPRAY only 10)",
          gmax - gmin > (int32_t)eng.len * 4 / 10);
    record_loop_a4(0);                                  /* (the whole loop A4 again) */
    play_from(0);
    tape_like = 0;
    head[0][HP_TARGET] = DT_LEVEL;                      /* LEVEL: tremolo */
    head[0][HP_WANDER] = 0;                             /* (the recording reset every head's values) */
    head[0][HP_SCAN] = 100;
    head[0][HP_DEPTH] = 100;
    head[0][HP_RATE] = 63;
    lo = 99999;
    hi = 0;
    for (w = 0; w < 40u; w++) {
        render(SEC / 40u);
        v = peak(buf, SEC / 40u);
        lo = v < lo ? v : lo;
        hi = v > hi ? v : hi;
    }
    check("TARGET LEVEL, DEPTH 100: down to silence and back", lo < hi / 10 && hi > 3000);
    head[0][HP_DEPTH] = 50;
    lo = 99999;
    hi = 0;
    for (w = 0; w < 40u; w++) {
        render(SEC / 40u);
        v = peak(buf, SEC / 40u);
        lo = v < lo ? v : lo;
        hi = v > hi ? v : hi;
    }
    check("TARGET LEVEL, DEPTH 50: down to about half", lo > hi * 4 / 10 && lo < hi * 65 / 100);
    printf("   (LEVEL drift 50: %d .. %d)\n", lo, hi);

    head[0][HP_TARGET] = DT_PAN;                        /* PAN: left and right in turn */
    head[0][HP_DEPTH] = 100;
    for (w = 0; w < 40u; w++) {
        render(SEC / 40u);
        lo = side_peak(SEC / 40u, 0);
        hi = side_peak(SEC / 40u, 1);
        l0 += lo > hi * 4;                              /* (windows well to the left) */
        r0 += hi > lo * 4;
    }
    printf("   (PAN drift: %d windows left, %d right)\n", l0, r0);
    check("TARGET PAN, DEPTH 100: well to the left and well to the right in turn", l0 > 3 && r0 > 3);
    check("DRIFT on playhead 1 leaves the others alone", eng.poff[1] == 0 && eng.poff[2] == 0 && eng.lph[1] == 0u);
    record_a4(1);                                       /* plain tape read through a sway, inside a recording with no
                                                         * seam (its own edges are steps of their own) */
    rp_keep = eng.rp;
    play_from(0);
    tape_like = 0;
    head[0][HP_DENS] = 0;
    head[0][HP_TARGET] = DT_POS;
    head[0][HP_DEPTH] = 3;                              /* +-4608 samples, slowly: within +-31 % of the speed */
    head[0][HP_RATE] = 40;
    head[0][HP_WANDER] = 0;
    eng.hp[0] = (rp_keep / 4u) << 12;
    grains_apply();
    render(SEC / 4u);                                   /* (the read point back from the last test's sway) */
    render(SEC / 2u);
    printf("   (POS drift on plain tape: largest step %d, peak %d)\n", max_step(buf, SEC / 2u), peak(buf, SEC / 2u));
    check("POS drift on plain tape: smooth (largest step under a quarter of the peak)",
          max_step(buf, SEC / 2u) < peak(buf, SEC / 2u) / 4 && peak(buf, SEC / 2u) > 2000);
    eng.hp[0] = (rp_keep / 4u) << 12;                   /* (inside the recording again) */
    head[0][HP_DEPTH] = 20;                             /* a big DEPTH turn at once: the read point may not jump */
    render(SEC / 8u);
    check("POS drift on plain tape: a sudden DEPTH change makes no click (a swoop of at most 2x speed)",
          max_step(buf, SEC / 8u) < peak(buf, SEC / 8u) / 2 && peak(buf, SEC / 8u) > 2000);
    eng.hp[0] = (rp_keep / 4u) << 12;
    head[0][HP_TARGET] = DT_LEVEL;                      /* .. nor TARGET away from POS */
    render(SEC / 8u);
    check("POS drift on plain tape: TARGET away from POS makes no click",
          max_step(buf, SEC / 8u) < peak(buf, SEC / 8u) / 2 && peak(buf, SEC / 8u) > 2000);

    head[0][HP_DEPTH] = 0;
    render(SEC / 8u);
    check("DEPTH 0: no offset left behind", eng.poff[0] == 0);
    snd_play = 0;
    ui.play = 0;
    reset_ui();
}

static void power_cycle(void)                           /* the RAM gone, the flash kept */
{
    memset(&ui, 0, sizeof ui);
    memset(head, 0x55, sizeof head);
    memset(synp, 0x55, sizeof synp);
    memset(tape, 0x55, sizeof tape);
    memset(revp, 0x55, sizeof revp);
    memset(recp, 0x55, sizeof recp);
    memset(glob, 0x55, sizeof glob);
    scene_used = 0;
    fm1_in.notes = fm1_in.buttons = 0;
    host_boot();
    frames(1);
}

static void odd_values(uint32_t seed)                   /* every stored value somewhere in its range, by seed */
{
    uint32_t h, i;
#define ODD(d) (int16_t)((d).lo + (int32_t)((seed = seed * 1664525u + 1013904223u) >> 8) % ((d).hi - (d).lo + 1))
    for (h = 0; h < 3u; h++)
        for (i = 0; i < NHP; i++)
            head[h][i] = ODD(HEAD_DEF[i]);
    recp[RP_INPUT] = ODD(REC_DEF[RP_INPUT]);
    recp[RP_LENGTH] = ODD(REC_DEF[RP_LENGTH]);
    for (i = 0; i < 4u; i++)
        tape[i] = ODD(TAPE_DEF[i]);
    for (i = 0; i < 4u; i++)
        revp[i] = ODD(REV_DEF[i]);
    for (h = 0; h < NPRESET; h++)
        for (i = 0; i < NSP; i++)
            synp[h][i] = ODD(SYN_DEF[i]);
    cur_preset = ui.preset = snd_preset = (uint8_t)(seed >> 9 & 7u);
    ui.mute = (uint8_t)(1u + (seed >> 13) % 6u);
#undef ODD
}

static void scene_to(uint32_t n)                        /* PRESETS turned up to scene n (0 ..), loaded */
{
    while (ui.scene != n)
        detents(EN_PRESET, 1, 1);
    frames(5);
}

static void scene_tests(void)                           /* milestone 6: SAVE, PRESETS, the flash */
{
    static scene_t a, b, now;
    static uint8_t keep[0x1000];
    int16_t live[3 * NHP + 12 + NPRESET * NSP], *l = live;   /* the live values themselves, not through scene_take */
    settings_t g;
    uint32_t er, i, ok, off;
    int32_t pk;
    host_nor_erase();
    power_cycle();
    check("a new unit: scene 1, the defaults, nothing unsaved", ui.scene == 0 && scene_used == 0 && !ui.unsaved &&
                                                                    head[0][HP_SPEED] == 100 && glob[GP_VOLUME] == 80);
    odd_values(1);
    frames(1);
    scene_take(&a, ui.mute);
    memcpy(l, head, sizeof head);
    memcpy(l + 3 * NHP, recp, sizeof recp);
    memcpy(l + 3 * NHP + 4, tape, sizeof tape);
    memcpy(l + 3 * NHP + 8, synp, sizeof synp);
    memcpy(l + 3 * NHP + 8 + NPRESET * NSP, revp, sizeof revp);
    press(B_HOME);
    ui.flash_until = fm1_ms;
    frames(1);
    check("edited: unsaved", ui.unsaved);
    host_png("build/shots/scene_unsaved.png");
    press(B_HOME);
    er = host_erases;
    press(B_SAVE);
    check("SAVE: scene 1 and the settings written (2 erases), said, nothing unsaved",
          host_erases == er + 2u && scene_used == 1u && !ui.unsaved && str_eq(hint_text(), "SCENE 1 SAVED"));
    press(B_SAVE);
    check("SAVE again: only the scene (the settings have not changed)", host_erases == er + 3u);
    power_cycle();
    scene_take(&now, ui.mute);
    check("power cycle: scene 1 back, every value", !memcmp(&now, &a, sizeof a) && ui.scene == 0 && !ui.unsaved &&
                                                        ui.preset == a.preset && snd_preset == a.preset);
    check("power cycle: the live values: playheads, record head, TAPE, REVERB, synth edits",
          !memcmp(l, head, sizeof head) && !memcmp(l + 3 * NHP, recp, sizeof recp) &&
              !memcmp(l + 3 * NHP + 4, tape, sizeof tape) && !memcmp(l + 3 * NHP + 8, synp, sizeof synp) &&
              !memcmp(l + 3 * NHP + 8 + NPRESET * NSP, revp, sizeof revp));
    check("power cycle: LENGTH reaches the tape", eng.len == eng.cap * (uint32_t)a.length / 100u);

    detents(EN_PRESET, 1, 1);                           /* an empty scene */
    check("PRESETS to an empty scene: said ..", ui.scene == 1 && str_eq(hint_text(), "SCENE 2 EMPTY: SOUND KEPT"));
    frames(5);
    scene_take(&now, ui.mute);
    check(".. and the sound kept", !memcmp(&now, &a, sizeof a));
    odd_values(2);
    frames(1);
    scene_take(&b, ui.mute);
    press(B_SAVE);
    scene_to(0);
    scene_take(&now, ui.mute);
    check("PRESETS back to 1: loaded", !memcmp(&now, &a, sizeof a) && !ui.unsaved);
    scene_to(1);
    scene_take(&now, ui.mute);
    check("PRESETS to 2: loaded", !memcmp(&now, &b, sizeof b));
    check("PRESETS: the scene's LENGTH reaches the tape", a.length != b.length &&
                                                              eng.len == eng.cap * (uint32_t)b.length / 100u);
    for (i = 0, ok = 1; i < NPRESET; i++) {
        preset_t was = pre[i];
        synth_apply(i);
        ok &= !memcmp(&was, &pre[i], sizeof was);
    }
    check("a loaded scene's synth edits reach the sound", ok);

    head[0][HP_LEVEL] = 33;                             /* SAVE held, PRESETS turned */
    frames(1);
    scene_take(&a, ui.mute);
    host_press(B_SAVE, 1);
    frames(1);
    check("SAVE held: nothing written yet, lit, the hint asks where",
          ui.saving && host_led[panel.btn[B_SAVE]] && str_eq(hint_text(), "SAVE TO 2 (USED)  PRESETS: PICK"));
    detents(EN_PRESET, -1, 1);
    frames(5);
    scene_take(&now, ui.mute);
    check("SAVE held, PRESETS turned over a used scene: not loaded", ui.save_to == 0 && !memcmp(&now, &a, sizeof a));
    detents(EN_PRESET, -1, 2);
    lint("SAVE held");
    host_png("build/shots/save_held.png");
    check("SAVE held: an empty scene says so", str_eq(hint_text(), "SAVE TO 7 (EMPTY)  PRESETS: PICK"));
    host_press(B_SAVE, 0);
    frames(1);
    check("let go: saved there, and that scene is chosen", ui.scene == 6 && scene_used == 0x43u);
    power_cycle();
    scene_take(&now, ui.mute);
    check("power cycle: the scene last saved", ui.scene == 6 && !memcmp(&now, &a, sizeof a));
    er = host_erases;
    host_press(B_SAVE, 1);
    frames(1);
    press(B_PLAY);
    check("SAVE held, another button: called off, the button does nothing else", !ui.saving && !ui.play &&
                                                                                    str_eq(hint_text(), "SAVE CANCELLED"));
    host_press(B_SAVE, 0);
    frames(1);
    check(".. and nothing is written", host_erases == er);

    glob[GP_VOLUME] = 41;                               /* the settings */
    glob[GP_TAPE] = 2;
    glob[GP_MIDICH] = 5;
    ui.snap = SN_FREE;
    ui.oct = -2;
    press(B_SAVE);
    power_cycle();
    check("power cycle: VOLUME, TAPE, MIDI CH, SCL, the octave", glob[GP_VOLUME] == 41 && glob[GP_TAPE] == 2 &&
              glob[GP_MIDICH] == 5 && ui.snap == SN_FREE && ui.oct == -2 && snd_oct == -2 && eng.div_sh == 2u);

    scene_take(&a, ui.mute);                            /* the flash misbehaving */
    flash_ok = 0;
    head[0][HP_LEVEL] = 77;
    frames(1);
    press(B_SAVE);
    check("no flash: SAVE FAILED, still unsaved", str_eq(hint_text(), "SAVE FAILED: NOT SAVED") && ui.unsaved);
    power_cycle();
    check("no flash: starts with the defaults", scene_used == 0 && head[0][HP_SPEED] == 100);
    flash_ok = 1;
    power_cycle();
    scene_take(&now, ui.mute);
    check(".. and the records are still there", !memcmp(&now, &a, sizeof a));

    press(B_SAVE);                                      /* both copies good; the next save cut off at every point */
    off = store_sector(SLOT_SCENE + 6u, 0);
    for (i = 0; i < 2u; i++) {
        store_head_t h[2];
        st_read(store_sector(SLOT_SCENE + 6u, 0), &h[0], sizeof h[0]);
        st_read(store_sector(SLOT_SCENE + 6u, 1), &h[1], sizeof h[1]);
        off = store_sector(SLOT_SCENE + 6u, h[0].seq < h[1].seq ? 0 : 1);   /* (the one the next save goes over) */
    }
    memcpy(keep, nor + off, sizeof keep);
    for (i = 0, ok = 1; i <= STORE_HEAD + sizeof a; i += 3u) {
        memset(nor + off, 0xFF, 0x1000u);
        memcpy(nor + off + STORE_HEAD, keep + STORE_HEAD, i < sizeof a ? i : sizeof a);
        if (i > sizeof a)
            memcpy(nor + off, keep, i - sizeof a < STORE_HEAD ? i - sizeof a : STORE_HEAD - 1u);
        ok &= scene_read(6, &now) && !memcmp(&now, &a, sizeof a);
    }
    check("a save cut off anywhere: the scene before it", ok);

    a = scene_def;                                      /* an older, shorter record: its values, defaults after */
    a.head[0][HP_SPEED] = 400;
    store_save(SLOT_SCENE + 2u, APP_ID, &a, 96u);
    check("a shorter record: what it has, the rest defaults", scene_read(2, &now) && now.head[0][HP_SPEED] == 400 &&
              !memcmp((uint8_t *)&now + 96, (uint8_t *)&scene_def + 96, sizeof now - 96u));
    memset(&a.revp, 0x33, sizeof a.revp);
    store_save(SLOT_SCENE + 2u, APP_ID, &a, 238u);      /* 0.1's record */
    check("a scene of 0.1: its values, the reverb off (MIX 0)", scene_read(2, &now) && now.head[0][HP_SPEED] == 400 &&
              now.revp[VP_MIX] == 0 && now.revp[VP_DECAY] == 60);
    memset(&a, 0x7F, sizeof a);                         /* valid records full of nonsense */
    store_save(SLOT_SCENE + 3u, APP_ID, &a, sizeof a);
    memset(&b, 0x80, sizeof b);
    store_save(SLOT_SCENE + 4u, APP_ID, &b, sizeof b);
    memset(&g, 0xEE, sizeof g);
    store_save(SLOT_SETTINGS, APP_ID, &g, sizeof g);
    power_cycle();
    check("nonsense settings: in range", ui.scene < NSCENE && ui.snap < NSNAP && ui.oct >= -2 && ui.oct <= 2 &&
              glob[GP_TAPE] >= 0 && glob[GP_TAPE] <= 2 && glob[GP_VOLUME] >= 0 && glob[GP_VOLUME] <= 100);
    ok = 1;
    for (i = 3; i < 5u; i++) {
        uint32_t h, k;
        scene_to(i);
        for (h = 0; h < 3u; h++)
            for (k = 0; k < NHP; k++)
                ok &= head[h][k] >= HEAD_DEF[k].lo && head[h][k] <= HEAD_DEF[k].hi;
        for (h = 0; h < NPRESET; h++)
            for (k = 0; k < NSP; k++)
                ok &= synp[h][k] >= SYN_DEF[k].lo && synp[h][k] <= SYN_DEF[k].hi;
        for (k = 0; k < 4u; k++)
            ok &= tape[k] >= TAPE_DEF[k].lo && tape[k] <= TAPE_DEF[k].hi && revp[k] >= 0 && revp[k] <= 100;
        ok &= recp[RP_LENGTH] >= 10 && recp[RP_LENGTH] <= 100 && cur_preset < NPRESET && ui.mute < 8u;
        ui.mute = 0;
        snd_play = ui.play = snd_rec = 1;
        frames(20);                                     /* (and the engine runs on it) */
        snd_play = ui.play = snd_rec = 0;
    }
    check("nonsense scenes: every value in range, they play", ok);
    store_save(SLOT_SCENE + 5u, 0x12345678u, &a, sizeof a);
    check("another firmware's record: empty", !scene_read(5, &now));
    scene_to(0);
    nor[store_sector(SLOT_SCENE + 1u, 0) + 60u] ^= 1u;   /* scene 2 goes bad while running */
    nor[store_sector(SLOT_SCENE + 1u, 1) + 60u] ^= 1u;
    scene_take(&a, ui.mute);
    scene_to(1);
    scene_take(&now, ui.mute);
    check("a damaged scene: said, the sound kept", str_eq(hint_text(), "SCENE 2 DAMAGED: NOT LOADED") &&
                                                       !memcmp(&now, &a, sizeof a) && !(scene_used & 2u));
    lint("the longest scene message");

    host_nor_erase();                                   /* the change itself: the heads fade out, then the values */
    power_cycle();
    record_loop_a4(0);
    head[0][HP_LEVEL] = 0;
    head[1][HP_LEVEL] = head[2][HP_LEVEL] = 0;
    head[2][HP_PAN] = 50;
    cur_preset = 0;
    frames(1);
    press(B_SAVE);                                      /* scene 1: silent heads */
    play_from(0);
    tape_like = 0;
    head[0][HP_DENS] = 0;
    head[0][HP_PAN] = -50;
    frames(3);
    detents(EN_PRESET, -1, 1);                          /* 8: empty, then back to 1: loads */
    ui.play = 1;
    frames(5);
    pk = side_peak(704, 0);
    host_render(fbuf, 704);
    for (i = 0, pk = 0; i < 704u; i++)
        pk = abs(fbuf[2u * i]) > pk ? abs(fbuf[2u * i]) : pk;
    check("(a head sounds before the change)", pk > 2000);
    host_turn(EN_PRESET, 1);
    host_frame();
    check("PRESETS: the old values stay while the heads fade ..", ui.loading && head[0][HP_LEVEL] == 100 && snd_heads == 0u);
    frames(2);
    check(".. out, before the new ones come", ui.loading && eng.hl[0] == 0 && head[0][HP_LEVEL] == 100);
    frames(2);
    check(".. which then do, the heads heard again", !ui.loading && head[0][HP_LEVEL] == 0 && snd_heads == 7u);
    snd_play = ui.play = 0;
    host_nor_erase();
    power_cycle();
    reset_ui();
}

static void cc_tests(void)                              /* milestone 6: MIDI CC */
{
    uint32_t i, ok = 1;
    int16_t prev;
    reset_ui();
    for (i = 0; i < NHP; i++)
        ok &= cc_value(&HEAD_DEF[i], 0, SN_FREE) == HEAD_DEF[i].lo && cc_value(&HEAD_DEF[i], 127, SN_FREE) == HEAD_DEF[i].hi;
    for (i = 0; i < NSP; i++)
        ok &= cc_value(&SYN_DEF[i], 0, 0) == SYN_DEF[i].lo && cc_value(&SYN_DEF[i], 127, 0) == SYN_DEF[i].hi;
    check("CC: 0 and 127 reach both ends of every value", ok);
    for (i = 0, ok = 1, prev = 0; i < 128u; i++) {
        int16_t v = cc_value(&HEAD_DEF[HP_SPEED], i, SN_FREE);
        ok &= v >= prev;
        prev = v;
    }
    check("CC: SPEED rises all the way", ok);
    select_head(H_P1);
    press(B_ENV);
    press(B_EDIT);
    host_midi(0xB0, 20, 127);
    host_midi(0xB0, 21, 0);
    host_midi(0xB0, 23, 127);
    frames(2);
    check("CC 20, 21, 23 on PLAYHEAD 1: SPEED 8x, SCAN 0, PAN right",
          head[0][HP_SPEED] == 800 && head[0][HP_SCAN] == 0 && head[0][HP_PAN] == 50);
    host_midi(0xB0, 20, 60);
    frames(2);
    check("CC SPEED snaps as SCL says (OCT)", head[0][HP_SPEED] == snap_speed(head[0][HP_SPEED], SN_OCT));
    head[0][HP_SPEED] = 100;
    frames(5);
    check("CC: acts once, the knob is free after", head[0][HP_SPEED] == 100);
    host_midi(0xB0, 24, 0);
    host_midi(0xB0, 25, 64);
    host_midi(0xB0, 26, 127);
    press(B_GLO);
    frames(1);
    check("CC 24-26: the playheads' LEVEL on any page", head[0][HP_LEVEL] == 0 && head[1][HP_LEVEL] == 50 &&
                                                            head[2][HP_LEVEL] == 100);
    record_a4(1);
    ui.tape_q = 1;
    i = eng.peak[4];
    host_midi(0xB0, 20, 127);
    host_midi(0xB0, 23, 40);
    frames(2);
    check("CC on GLOBAL: TAPE and MIDI CH stay, the tape whole", glob[GP_TAPE] == 1 && glob[GP_MIDICH] == 0 && i > 0 &&
                                                                      eng.peak[4] == i);
    select_head(H_REC);
    press(B_ENV);
    press(B_EDIT);
    host_midi(0xB0, 23, 127);
    frames(2);
    check("CC on RECORD: CLEAR does nothing", eng.peak[4] == i);
    host_midi(0xB0, 22, 0);
    frames(2);
    check("CC on RECORD: LENGTH reaches the tape", recp[RP_LENGTH] == 10 && eng.len == eng.cap / 10u);
    press(B_SEQ);
    host_midi(0xB0, 20, 127);
    frames(2);
    check("CC on SYNTH 1: ATTACK reaches the sound", synp[cur_preset][SP_ATTACK] == 4000 && pre[cur_preset].att < 20000);

    snd_reset(5);                                       /* CC 64, in one block with the notes around it */
    ui.hold = 0;
    host_midi(0x90, 60, 100);
    render(CTL * 4u);
    host_midi(0xB0, 64, 127);
    host_midi(0x80, 60, 0);
    render(CTL * 4u);
    check("CC 64 down, then the note let go at once: held", snd_hold && eng.v[0].st != E_REL && eng.v[0].st != E_OFF);
    frames(1);
    check("CC 64: HOLD shown and lit", ui.hold && host_led[panel.btn[B_ARP]]);
    host_midi(0xB0, 64, 0);
    frames(1);
    check("CC 64 up: let go", !ui.hold && !snd_hold && (eng.v[0].st == E_REL || eng.v[0].st == E_OFF));
    host_midi(0x90, 64, 100);
    render(CTL * 2u);
    host_midi(0xB0, 123, 0);
    render(CTL * 2u);
    for (i = 0, ok = 1; i < NV; i++)
        ok &= eng.v[i].st == E_REL || eng.v[i].st == E_OFF;
    check("CC 123, ALL NOTES OFF: every MIDI note let go", ok);
    glob[GP_MIDICH] = 5;
    head[0][HP_LEVEL] = 70;
    host_midi(0xB0, 24, 0);
    frames(2);
    check("MIDI CH 5: a CC on channel 1 ignored", head[0][HP_LEVEL] == 70);
    host_midi(0xB4, 24, 0);
    frames(2);
    check("MIDI CH 5: one on channel 5 acts", head[0][HP_LEVEL] == 0);
    reset_ui();
}

/* ---------------------------------------------------------------- reverb --- */
static uint32_t rv_seed;
static double rv_e[2];                                  /* rv_run: the energy a sample, per side */
static int32_t rv_pk, rv_step;                          /* its peak and its largest jump between two samples */

static void rv_run(uint32_t blocks, int32_t amp, double hz)   /* the reverb alone: noise, or a sine of hz, or nothing */
{
    static double ph;
    static int32_t last;
    int32_t b[2u * CTL];
    uint32_t i, k;
    rv_e[0] = rv_e[1] = 0;
    rv_pk = rv_step = 0;
    for (k = 0; k < blocks; k++) {
        if (k % 22u == 0u)
            rev_apply();
        for (i = 0; i < CTL; i++) {
            if (hz > 0.0)
                b[2u * i] = b[2u * i + 1u] = (int32_t)(amp * sin(ph += 2.0 * 3.14159265358979 * hz / FS));
            else {
                rv_seed = rv_seed * 1664525u + 1013904223u;
                b[2u * i] = amp ? (int32_t)(rv_seed >> 8) % (2 * amp + 1) - amp : 0;
                rv_seed = rv_seed * 1664525u + 1013904223u;
                b[2u * i + 1u] = amp ? (int32_t)(rv_seed >> 8) % (2 * amp + 1) - amp : 0;
            }
        }
        if (rev.run || rev.wet_to)
            rev_block(b);
        for (i = 0; i < CTL; i++) {
            rv_e[0] += (double)b[2u * i] * b[2u * i];
            rv_e[1] += (double)b[2u * i + 1u] * b[2u * i + 1u];
            rv_pk = abs(b[2u * i]) > rv_pk ? abs(b[2u * i]) : rv_pk;
            rv_step = abs(b[2u * i] - last) > rv_step ? abs(b[2u * i] - last) : rv_step;
            last = b[2u * i];
        }
    }
    rv_e[0] /= blocks * CTL;
    rv_e[1] /= blocks * CTL;
}

static double rv_db(void) { return 10.0 * log10(rv_e[0] + rv_e[1] + 1e-9); }

static void rv_set(int32_t decay, int32_t tone_v, int32_t mix)   /* from an empty, stopped reverb */
{
    rev.run = 0;
    rev.clean = 0;
    revp[VP_DECAY] = (int16_t)decay;
    revp[VP_TONE] = (int16_t)tone_v;
    revp[VP_MIX] = (int16_t)mix;
    rev_apply();
}

static void rev_tests(void)                             /* 0.2: the REVERB page, the plate */
{
    static const int16_t DEC[4] = {20, 50, 70, 90};
    static int32_t dry[2u * CTL * 200u];
    char b[16], t[96];
    uint32_t i, k, ok, whole, same;
    double e0, e1, x;
    int32_t p;
    reset_ui();
    press(B_FX);
    check("FX: page TAPE, the hint says how to reach REVERB", ui.page == PG_TAPE && str_eq(hint_text(), "TAPE   FX: REVERB"));
    press(B_FX);
    check("FX again: page REVERB (DECAY TONE MIX, KNOB 4 free), FX lit", ui.page == PG_REV && host_led[panel.btn[B_FX]] &&
              pdef(0, ui.page, 0) == &REV_DEF[VP_DECAY] && pdef(0, ui.page, 2) == &REV_DEF[VP_MIX] &&
              !pdef(0, ui.page, 3) && !pval(0, ui.page, 3));
    check("REVERB starts off: MIX 0", revp[VP_MIX] == 0);
    detents(EN_K1, -1, 3);
    detents(EN_K2, 1, 3);
    detents(EN_K3, 1, 3);
    detents(EN_K4, 1, 3);
    check("its knobs turn; KNOB 4 does nothing, says nothing", revp[VP_DECAY] == 57 && revp[VP_TONE] == 53 &&
              revp[VP_MIX] == 3 && revp[VP_SPARE] == 70 && !flash_on());
    host_midi(0xB0, 20, 127);
    host_midi(0xB0, 22, 127);
    host_midi(0xB0, 23, 127);
    frames(2);
    check("CC 20, 22 on REVERB: DECAY FREEZE, MIX 100", revp[VP_DECAY] == 100 && revp[VP_MIX] == 100);
    check("frozen: the hint says so", str_eq(hint_text(), "FROZEN: NEW SOUND STAYS DRY"));
    host_png("build/shots/reverb_freeze.png");
    lint("REVERB frozen");
    press(B_FX);
    check("FX a third time: TAPE", ui.page == PG_TAPE);
    press(B_GLO);
    press(B_FX);
    check("FX from another page: TAPE first", ui.page == PG_TAPE);
    for (i = 0, ok = whole = 1, k = 0; i <= 100u; i++) {
        uint32_t c;
        fmt_value(b, &REV_DEF[VP_DECAY], (int32_t)i);
        for (c = 0; c < str_len(b); c++)
            whole &= glyph_at(&AF_L, (uint8_t)b[c]) >= 0;
        if (i < 100u) {
            ok &= rev_ms((int32_t)i) > k;
            k = rev_ms((int32_t)i);
        } else
            ok &= str_eq(b, "FREEZE");
    }
    check("DECAY: 0.4 s, always rising, ~30 s at 99, then FREEZE", ok && rev_ms(0) == 400u && k > 29000u && k < 31000u);
    check("every DECAY has all its letters in the large face", whole);
    for (i = 0, ok = 1; i < 700000u; i += 997u)
        ok &= fabs(exp2_neg(i) / 1073741824.0 - pow(2.0, -(double)i / 65536.0)) < 5e-6;
    check("exp2_neg: within 5 millionths", ok);

    snd_reset(0);                                       /* off: nothing runs, nothing changes */
    host_midi(0x90, 60, 100);
    rev.run = 0;
    rev.wet = 0;
    render(SEC);
    check("MIX 0: the reverb never starts", !rev.run && rev.clean && peak(buf, SEC) > 1000);

    for (i = 0; i < 4u; i++) {                          /* the time to -60 dB, TONE open */
        double want = rev_ms(DEC[i]) / 1000.0;
        rv_set(DEC[i], 100, 100);
        rv_run(2000, 4000, 311.0);                      /* (a low note: TONE leaves it alone) */
        rv_run(140, 0, 0);
        rv_run(140, 0, 0);
        e0 = rv_db();
        k = (uint32_t)(want * 0.4 * FS / CTL);
        rv_run(k - 140u, 0, 0);
        rv_run(140, 0, 0);
        e1 = rv_db();
        x = 60.0 * k / (FS / (double)CTL) / (e0 - e1);
        snprintf(t, sizeof t, "DECAY %d: asked %.1f s, falls as %.1f s", DEC[i], want, x);
        check(t, x > want * 0.85 && x < want * 1.15);
    }
    rv_set(60, 50, 100);
    rv_run(4000, 8000, 0);
    x = 10.0 * log10(rv_e[0] / rv_e[1]);
    snprintf(t, sizeof t, "left and right as loud (%.1f dB apart)", x);
    check(t, fabs(x) < 1.0);
    rv_run(400, 0, 0);
    rv_run(400, 0, 0);
    e0 = rv_db();                                       /* (the tail: the first echoes come before TONE) */
    rv_set(60, 0, 100);
    rv_run(4000, 8000, 0);
    rv_run(400, 0, 0);
    rv_run(400, 0, 0);
    snprintf(t, sizeof t, "TONE 0 is darker than 50 (its tail %.1f dB down)", e0 - rv_db());
    check(t, e0 - rv_db() > 4.0);

    rv_set(60, 50, 100);                           /* MIX 100: no dry sound; the first echo after the lines */
    rv_run(200, 0, 0);
    rv_run(11, 8000, 0);
    check("MIX 100: only the reverb (silent for its first 8 ms)", rv_pk < 4);
    rv_run(300, 8000, 0);
    check(".. which then sounds", rv_pk > 500);

    for (i = 0; i < 2u * CTL * 200u; i++)               /* MIX 50: the dry sound exactly as it was, plus the reverb */
        dry[i] = (int32_t)(20000.0 * sin(i / 2 * 0.05));
    rv_set(60, 50, 50);
    for (k = 0, same = 1; k < 11u; k++) {
        int32_t o[2u * CTL];
        memcpy(o, dry + 2u * CTL * k, sizeof o);
        rev_block(o);
        for (i = 0; i < 2u * CTL; i++)
            same &= abs(o[i] - dry[2u * CTL * k + i]) < 4;
    }
    check("MIX 50: the dry sound untouched", same);

    rv_set(80, 60, 50);                             /* FREEZE */
    rv_run(3000, 8000, 0);
    revp[VP_DECAY] = 100;
    rv_run(2000, 0, 0);
    rv_run(1378, 0, 0);
    e0 = rv_db();
    rv_run(1378u * 58u, 0, 0);
    rv_run(1378, 0, 0);
    e1 = rv_db();
    snprintf(t, sizeof t, "FREEZE: a minute later %.2f dB from where it was", e1 - e0);
    check(t, e0 > 40.0 && fabs(e1 - e0) < 0.15);
    rv_set(80, 60, 100);                                /* a quiet one: the rounding's hiss adds up slowly */
    rv_run(1000, 1000, 0);
    revp[VP_DECAY] = 100;
    rv_run(2000, 0, 0);
    rv_run(1378, 0, 0);
    x = rv_db();
    rv_run(1378u * 58u, 0, 0);
    rv_run(1378, 0, 0);
    snprintf(t, sizeof t, "FREEZE, a quiet tail: a minute later %.2f dB from where it was", rv_db() - x);
    check(t, x > 30.0 && fabs(rv_db() - x) < 0.3);
    rv_set(80, 60, 50);
    rv_run(3000, 8000, 0);
    revp[VP_DECAY] = 100;
    rv_run(3378, 0, 0);
    rv_run(1378, 0, 0);
    e1 = rv_db();
    revp[VP_MIX] = 0;                                   /* hidden, then brought back */
    rv_run(300, 0, 0);
    check("FREEZE, MIX 0: silent but kept ..", rv_pk > 0 && rev.run);
    rv_run(300, 8000, 0);
    revp[VP_MIX] = 50;
    rv_run(1378, 0, 0);
    rv_run(1378, 0, 0);
    snprintf(t, sizeof t, ".. and back with MIX, nothing new in it (%.2f dB)", rv_db() - e1);
    check(t, fabs(rv_db() - e1) < 1.0);

    rv_set(99, 100, 100);                          /* everything at its worst, far past full scale */
    rv_run(100, 100000, 0);                             /* (the dry sound gone) */
    rv_run(1378u * 40u, 100000, 0);
    p = rv_pk;
    revp[VP_DECAY] = 0;
    rv_run(1378u * 3u, 0, 0);
    rv_run(100, 0, 0);
    snprintf(t, sizeof t, "overloaded 40 s: bounded (%d), then dies away (%d)", p, rv_pk);
    check(t, p > 1000 && p <= 65536 && rv_pk < 4);

    rv_set(90, 50, 100);                            /* no hiss left by the rounding */
    rv_run(2000, 8000, 0);
    rv_run(1378u * 60u, 0, 0);
    rv_run(1378, 0, 0);
    snprintf(t, sizeof t, "DECAY 90 (20 s), a minute on: silence (%d)", rv_pk);
    check(t, rv_pk == 0);

    rv_set(95, 50, 50);                             /* off and on again: no old tail */
    rv_run(2000, 8000, 0);
    revp[VP_MIX] = 0;
    rv_run(100, 0, 0);
    check("MIX back to 0: it stops", !rev.run && rev.dry == 32768);
    revp[VP_MIX] = 100;
    rv_run(1000, 0, 0);
    check(".. and on again it starts empty", rv_pk == 0 && rev.run);
    rv_run(500, 8000, 0);
    revp[VP_MIX] = 0;                                   /* off and on within a frame, before the main loop emptied it */
    rev_apply();
    for (i = 0; i < 40u; i++) {
        int32_t o[2u * CTL] = {0};
        rev_block(o);
    }
    revp[VP_MIX] = 100;
    rev.wet_to = 16384;
    {
        int32_t o[2u * CTL] = {0};
        rev_block(o);
        check("on before it is emptied: it waits", !rev.run && !rev.clean);
    }
    rv_run(1000, 0, 0);
    check(".. and then starts empty too", rv_pk == 0 && rev.run);

    rv_set(60, 50, 50);                            /* no clicks: a sine through every change */
    rv_run(1500, 6000, 220.0);
    rv_run(1500, 6000, 220.0);
    ok = 1;
    for (i = 0; i < 6u; i++) {
        static const int16_t TO[6][4] = {{70, 0, 50, 50}, {70, 99, 50, 50}, {70, 100, 50, 50}, {70, 40, 100, 50},
                                         {70, 40, 100, 0}, {70, 70, 50, 100}};
        memcpy(revp, TO[i], sizeof revp);
        rv_run(1200, 6000, 220.0);
        if (rv_step > rv_pk * 0.0313 * 1.25 + 60) {     /* (a sine's steepest step: 2 pi 220 / FS of its peak) */
            printf("  (change %u: a jump of %d, peak %d)\n", i, rv_step, rv_pk);
            ok = 0;
        }
    }
    check("DECAY, FREEZE, TONE, MIX changed under a note: no click", ok);

    snd_reset(0);                                       /* through the whole instrument */
    revp[VP_MIX] = 50;
    revp[VP_DECAY] = 80;
    host_midi(0x90, 60, 100);
    render(2u * SEC);
    host_midi(0x80, 60, 0);
    render(4u * SEC);
    check("the synth's reverb rings on after the note", peak(buf + 2u * 3u * SEC, SEC) > 100 && !voices_on());
    app_audio_stop();
    render(SEC);
    check("app_audio_stop: the tail gone at once", peak(buf + 2u * CTL, SEC - CTL) == 0);
    record_a4(1);                                       /* the playheads too */
    revp[VP_MIX] = 100;
    play_from(0);
    render(2u * SEC);
    check("the playheads run through it", peak(buf + 2u * SEC, SEC) > 200);
    snd_play = 0;
    tape_like = 0;
    snd_reset(0);
    reset_ui();
}

int main(void)
{
    if (system("mkdir -p build/shots"))
        return 1;
    screens();
    controls();
    synth();
    tape_tests();
    three_heads();
    grain_tests();
    synth_pages();
    synth_sound();
    tape_screen();
    mute_solo();
    tape_mode_off();
    grain_screen();
    tape_colour();
    drift_tests();
    scene_tests();
    cc_tests();
    rev_tests();
    puts(failed ? "APP TEST FAILED" : "app test passed");
    return failed ? 1 : 0;
}
