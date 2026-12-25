/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors, GHOSTDAD */
/* FM1ogene (docs/SPEC.md): a soft synth plays onto a loop of tape that three playheads read back in grains.
 * The screens and controls (ui.c, data.c); the synth, the tape and its heads (sound.c); the reverb
 * (reverb.c); what the flash keeps
 * (scenes.c). The five hooks of app.h. */
#ifndef APP_NAME
#define APP_NAME "FM1OGENE"
#endif
#ifndef APP_VERSION
#define APP_VERSION "v0.2"       /* build.py --release X.Y */
#endif
#define APP_ID 0xA495F34Eu       /* this app's records in the store (store.c): every app its own (setup/new_project.py
                                  * draws one), so another firmware's data in the same flash reads as empty */

#include "data.c"
#include "reverb.c"
#include "sound.c"
#include "scenes.c"
#include "ui.c"

static void app_audio(int32_t *out, uint32_t n) { snd_audio(out, n); }

static void app_audio_stop(void) { eng.stop_req = 1; }

static void app_init(void)
{
    palette_set(UI_TAPE_INDEX);              /* the tape deck look (tools/gen_ui_palettes.py TAPE) */
    data_defaults();
    snd_init();
    ui_init();
    ui_load();                               /* the settings and the scene last saved, over the defaults */
    grains_apply();
    app_redraw = 1;                          /* the first frame draws everything (nothing is drawn here) */
}

static void app_frame(void) { ui_frame(); }

static const char *app_fault_name(void) { return APP_NAME " CRASH"; }
