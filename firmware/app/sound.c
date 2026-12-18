/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors, GHOSTDAD */
/* The sound of milestone 1a: still the kit's triangle on the lowest held key or MIDI note, now following OCT and
 * VOLUME (the synth, the tape and the playheads come in 1b). Audio ISR; the main loop sets snd_oct and snd_vol. */

#define NOTE_KEY0 53u            /* note key 0 is F3 (hal/fm1_input.h fm1_in.notes) */
#define AMP 12000                /* the triangle's peak, Q15 (~ -9 dB) */
#define RAMP 64                  /* gain steps per block up or down: ~6 ms from silence to full, no clicks */

/* phase increments of C4 .. B4 (2^32 f / FS); other octaves shift */
static const uint32_t OCT4_INC[12] = {25480119u, 26995246u, 28600467u, 30301139u, 32102938u, 34011878u,
                                      36034330u, 38177043u, 40447168u, 42852281u, 45400411u, 48100060u};

static struct {
    uint32_t phase, inc;
    int32_t gain;                /* 0 .. 1024 */
    uint8_t midi_note;           /* held over MIDI, 0 = none */
    volatile uint8_t last_midi;  /* for the screen: the last note-on received (0: none yet) */
    volatile uint8_t stop_req;   /* main loop -> ISR: forget every note (app_audio_stop) */
} tone;
static volatile int8_t snd_oct;      /* main loop -> ISR: the keys' octave, -2 .. 2 */
static volatile uint8_t snd_vol = 80; /* main loop -> ISR: VOLUME 0 .. 100 */

static uint32_t note_inc(uint32_t n)             /* MIDI note -> phase increment */
{
    uint32_t oct = n / 12u, inc = OCT4_INC[n % 12u];
    return oct >= 5u ? inc << (oct - 5u) : inc >> (5u - oct);
}

static __attribute__((noinline)) void tone_midi(uint32_t pkt)   /* one channel message (any channel) */
{
    uint32_t st = (pkt >> 8) & 0xF0u, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu;
    if (pkt == MIDI_LOST)
        tone.midi_note = 0;
    else if (st == 0x90u && d2) {
        tone.midi_note = (uint8_t)d1;
        tone.last_midi = (uint8_t)d1;
    } else if ((st == 0x80u || st == 0x90u) && d1 == tone.midi_note)
        tone.midi_note = 0;
}

static void snd_audio(int32_t *out, uint32_t n)
{
    uint32_t keys = fm1_in.notes, pkt, i, note = 0;
    int32_t vol = (int32_t)snd_vol * 1024 / 100;     /* VOLUME as a gain /1024: the divide once a block */
    int32_t target;
    while (midi_in_take(&pkt, 0))
        tone_midi(pkt);
    if (tone.stop_req) {                         /* after the queue: what came before the stop is forgotten too */
        tone.stop_req = 0;
        tone.midi_note = 0;
        tone.gain = 0;
    }
    if (keys)
        note = (uint32_t)((int32_t)(NOTE_KEY0 + (uint32_t)__builtin_ctz(keys)) + 12 * snd_oct);
    else if (tone.midi_note)
        note = tone.midi_note;
    if (note)
        tone.inc = note_inc(note);
    target = note ? 1024 : 0;
    for (i = 0; i < n; i++) {
        int32_t tri, s;
        if (tone.gain < target)
            tone.gain += tone.gain + RAMP / 8 > target ? target - tone.gain : RAMP / 8;
        else if (tone.gain > target)
            tone.gain -= tone.gain - RAMP / 8 < target ? tone.gain - target : RAMP / 8;
        tone.phase += tone.inc;
        tri = (int32_t)(tone.phase >> 16) - 32768;            /* saw, -32768 .. 32767 */
        tri = (tri < 0 ? -tri : tri) * 2 - 32768;             /* triangle */
        s = (tri * AMP >> 15) * tone.gain >> 10;
        s = s * vol >> 10;
        out[2u * i] = s;
        out[2u * i + 1u] = s;
    }
}
