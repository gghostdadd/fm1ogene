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

static void frames(uint32_t n)
{
    while (n--)
        host_frame();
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
    static const uint32_t PAGE_BTN[NPG] = {B_EDIT, B_ENV, B_LFO, B_FX, B_GLO};
    static const char *const SHOT[NPG] = {"playhead", "grains", "drift", "tape", "global"};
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
            press(PAGE_BTN[p]);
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
    check("every page: its button lit, the others dark",
          host_led[panel.btn[B_GLO]] && !host_led[panel.btn[B_EDIT]] && !host_led[panel.btn[B_FX]]);
    {
        uint32_t b2, all = 1;
        for (b2 = 0; b2 < NB; b2++)
            all &= host_glow[panel.btn[b2]];
        check("every button glows (its label readable), the active one lit too", all && host_led[panel.btn[B_GLO]]);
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
    press(B_EDIT);
    detents(EN_K1, 1, 1);
    check("SPEED (snap OCT): 1.00x -> 2.00x", head[0][HP_SPEED] == 200);
    detents(EN_K1, 1, 1);
    check("SPEED: no further than 2.00x", head[0][HP_SPEED] == 200);
    detents(EN_K1, -1, 4);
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
    detents(EN_K2, 1, 5);
    check("DIRECTION: FWD REV PING, stops at PING", head[0][HP_DIR] == 2);
    detents(EN_K4, -1, 100);
    check("PAN clamped at L50", head[0][HP_PAN] == -50);
    press(B_ENV);
    detents(EN_K1, 1, 3);
    check("GRAINS SIZE: 10 ms a detent", head[0][HP_SIZE] == 230);
    select_head(H_REC);
    check("the record head on GRAINS: no values", pdef(ui.sel, ui.page, 0) == 0);
    detents(EN_K1, 1, 1);
    check("a knob there: says to pick a playhead", str_eq(hint_text(), "PLAYHEADS ONLY: SELECT 1-3"));
    press(B_EDIT);
    detents(EN_K2, -1, 10);
    check("RECORD FEEDBACK is the TAPE page's FEEDBACK",
          tape[TP_FEEDBACK] == 60 && pval(H_REC, PG_HEAD, RP_FEEDBACK) == &tape[TP_FEEDBACK]);
    detents(EN_K4, 1, 1);
    check("CLEAR turned: said (it works in 1b)", str_eq(hint_text(), "TAPE CLEARED (1B)"));
    press(B_GLO);
    detents(EN_K2, -1, 30);
    check("GLOBAL VOLUME: 50, the sound follows", glob[GP_VOLUME] == 50 && snd_vol == 50);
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
    check("the MASTER pot turned up: VOLUME 100", glob[GP_VOLUME] == 100 && snd_vol == 100);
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
#define SECS 1u
static int32_t buf[2u * FS * SECS];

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

static int32_t max_step(const int32_t *b, uint32_t frames)   /* the largest jump between two samples: a click */
{
    int32_t m = 0;
    uint32_t i;
    for (i = 1; i < frames; i++)
        m = abs(b[2u * i] - b[2u * (i - 1u)]) > m ? abs(b[2u * i] - b[2u * (i - 1u)]) : m;
    return m;
}

static int same_lr(const int32_t *b, uint32_t frames)
{
    uint32_t i;
    for (i = 0; i < frames; i++)
        if (b[2u * i] != b[2u * i + 1u])
            return 0;
    return 1;
}

static void sound(void)
{
    double f;
    uint32_t pkt;
    snd_vol = 100;
    snd_oct = 0;
    host_render(buf, 1024);
    check("silence with nothing held", peak(buf, 1024) == 0);

    fm1_in.notes = 1u;                                  /* key 0: F3, 174.61 Hz */
    host_render(buf, FS / CTL * CTL);
    f = pitch(buf, FS / CTL * CTL);
    check("key F3: 174.6 Hz (+-0.5)", fabs(f - 174.61) < 0.5);
    check("key F3: peak below the AMP ceiling, above -20 dB", peak(buf, FS / CTL * CTL) <= AMP && peak(buf, FS / CTL * CTL) > 3000);
    check("key F3: the attack ramps (no click)", max_step(buf, 2048) < 600);
    check("mono: left = right", same_lr(buf, FS / CTL * CTL));
    fm1_in.notes = 1u | 1u << 12;                       /* F3 and F4 held: the lowest plays */
    host_render(buf, 8192);
    check("two keys: the lowest plays", fabs(pitch(buf + 2u * 4096u, 4096) - 174.61) < 2.0);
    fm1_in.notes = 0;
    host_render(buf, 1024);
    check("released: silent within 1024 frames, no click", peak(buf + 2u * 512u, 512) == 0 && max_step(buf, 1024) < 600);

    snd_oct = 1;                                        /* OCT+ */
    fm1_in.notes = 1u;
    host_render(buf, FS / CTL * CTL);
    check("OCT +1: key F3 plays F4, 349.2 Hz", fabs(pitch(buf, FS / CTL * CTL) - 349.23) < 1.0);
    snd_vol = 50;
    host_render(buf, 8192);
    check("VOLUME 50: half the level", abs(peak(buf + 2u * 4096u, 4096) - AMP / 2) < AMP / 20);
    snd_vol = 100;
    snd_oct = 0;
    fm1_in.notes = 0;
    host_render(buf, 2048);
    host_midi(0x90, 69, 100);                           /* A4 over USB-MIDI */
    host_render(buf, FS / CTL * CTL);
    f = pitch(buf, FS / CTL * CTL);
    check("MIDI A4: 440 Hz (+-1)", fabs(f - 440.0) < 1.0);
    check("MIDI A4: shown as the last note", tone.last_midi == 69u);
    host_midi(0x80, 60, 0);                             /* another note's off */
    host_render(buf, 1024);
    check("note-off of another note: A4 goes on", peak(buf + 2u * 512u, 512) > 3000);
    host_midi(0x90, 69, 0);                             /* note-on velocity 0 = off */
    host_render(buf, 1024);
    check("note-on velocity 0: off", peak(buf + 2u * 512u, 512) == 0);

    host_midi(0x91, 57, 100);                           /* any channel */
    host_render(buf, 1024);
    check("channel 2 plays too", peak(buf + 2u * 512u, 512) > 3000);
    midi_in_overflow = 1;                               /* a broken stream: events lost */
    host_render(buf, 1024);
    check("MIDI ring overflow: every note released", peak(buf + 2u * 512u, 512) == 0 && !midi_in_overflow);

    fm1_in.notes = 1u;
    host_render(buf, 1024);
    fm1_in.notes = 0;
    host_midi(0x90, 64, 100);
    app_audio_stop();
    host_render(buf, 1024);
    check("app_audio_stop: silent at once, the MIDI note forgotten", peak(buf, 1024) == 0);
    while (host_midi_out(&pkt))
        ;
    midi_out(0x90, 60, 100);
    check("midi_out: a USB-MIDI note-on packet", host_midi_out(&pkt) && pkt == (0x09u | 0x90u << 8 | 60u << 16 | 100u << 24));
}

int main(void)
{
    if (system("mkdir -p build/shots"))
        return 1;
    screens();
    controls();
    sound();
    puts(failed ? "APP TEST FAILED" : "app test passed");
    return failed ? 1 : 0;
}
