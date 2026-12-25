# FM1ogene

A tape-loop soundscape instrument for the M-VAVE FM-1. A soft polyphonic synth plays from the keys onto a loop of
"tape" in memory; three playheads read that tape back at their own speeds and directions, in soft-edged grains, so
whatever goes in comes back as a slowly moving texture. The reference points are the Make Noise Phonogene and
Morphagene, the Expedition Electronics 60-second delay and the Autochroma granulizer (three grain streams over a
rolling buffer). The defaults aim at pleasing results most of the time: speeds snap to musical ratios, grains fade in
and out, and the drift moves slowly.

The FM-1 has no audio input: the synth is the only source.

## Controls

| Control | What it does |
| --- | --- |
| 27 keys | play the synth (4 voices, oldest note stolen); what they play is recorded onto the tape while REC is on |
| OCT− / OCT+ | the keys' octave (−2 .. +2); both held 5 s is the platform's recovery gesture |
| SELECT | which head the pages edit: playhead 1, 2, 3 (red, yellow, blue) or the record head |
| ALGORITHM | the synth's sound preset (8: PAD, GLASS, REED, BOW, AIR, BELL, DUST, SUB) |
| PRESETS | scene 1–8: turning selects and loads a scene (the heads fade out, change and come back in ~50 ms; the tape plays on). An empty scene keeps the sound as it is. Turned with SAVE held: where to save |
| KNOB 1–4 | the four values of the page on screen |
| EDIT | page PLAYHEAD 1: SPEED (the grains' pitch), SCAN (how fast the head travels), LEVEL, PAN; press again for PLAYHEAD 2: DIRECTION, REVERSE (the chance a grain plays backwards), JITTER (random pitch per grain), FINE (cents) |
| ENV | page GRAINS: SIZE, SPRAY, SHAPE, DENSITY (OFF, 1–4; OFF, the default: the head plays plain tape, travelling at SPEED; 1–4 turns grains on) |
| LFO | page DRIFT: RATE, DEPTH, TARGET, WANDER (of the selected playhead) |
| FX | page TAPE: FEEDBACK, SATURATE, WOW, TONE (shared); press again for page REVERB: DECAY (up to FREEZE), TONE, MIX (KNOB 4 free) |
| SCL | speed snapping, cycles OCTAVES → FIFTHS → FREE (shown in the header) |
| GLO | page GLOBAL: TAPE (quality), VOLUME, DRY, MIDI CH |
| HOME | tapped: the overview, the tape strip and all heads. Held: the first three white keys (F3 G3 A3) mute / unmute playheads 1–3 (lit while HOME is held for the heads heard), and two taps within 350 ms solo that head (again: solo off); keys pressed with HOME play no note until let go. Mutes glide over ~25 ms and a muted head keeps travelling |
| REC | recording on / off. Off freezes the tape (the playheads keep reading) |
| PLAY | the playheads run / stop (stopped: silent, the tape is kept) |
| ARP | HOLD: the held notes latch and keep sounding (a drone for the tape) until ARP again |
| SEQ | the SYNTH pages for the current ALGORITHM preset: page 1 ATTACK, RELEASE, BRIGHT, COLOUR; press again for page 2 DECAY, SUSTAIN, NOISE, DETUNE |
| SAVE | let go: saves the current state into the selected scene. Held, PRESETS picks another (the hint line says USED or EMPTY); any other button calls it off. The sound pauses ~50–100 ms while the flash is written |
| MASTER pot | output level (sets VOLUME once moved) |

**Button lights:** every button glows faintly all the time so its label can be read in the dark; the active ones are
fully lit (the page's button, or HOME; REC, PLAY and ARP while on). The note keys light only while held. The LEDs are
one colour, so "active" is shown by brightness.

With the record head selected, EDIT shows its page instead: INPUT (synth level onto the tape), FEEDBACK, LENGTH
(the loop's length, up to the tape), CLEAR (turn right to erase the tape).

## Screens

Dark, simple and text-first, in the style of the BB Sonic Suite tape deck: a near-black warm background (#0c0a02),
cream text in a monospace face, panels framed with thin single and double rules (drawn as lines), letter-spaced
titles, levels as ░ bars. Colour is used only for the heads: playhead 1 red, 2 yellow, 3 blue, the record head cream.

- **Header (0–22):** the page title letter-spaced (P L A Y H E A D 1, T A P E, ...), the selected head's colour
  block, the snapping mode (OCT / 5TH / FREE), ● when recording, ► when playing.
- **Tape strip (24–84):** the loop as a row of ░ bars (the recorded level along it), the record head as a cream
  line, each playhead as a coloured marker with a faint span showing its grain size; frozen tape is drawn dimmer.
- **Page (86–222):** four boxed values in a 2 × 2 grid (label, value, a ░ bar), in the selected head's colour.
- **Hint line (224–240):** what the controls do now, or a message (SCENE 3 SAVED, SCENE 3, TAPE CLEARED).
- **HOME:** titled with the scene (SCENE 3, with a * once something differs from it as loaded or saved); the tape strip larger, and one line per head: speed, direction, level as a bar, MUTED / SOLO, TAPE
  (DENSITY OFF).
- **Grains on the tape strip (PLAY on):** each head's SPRAY as a faint band of its colour around it; each grain
  sounding as a mark in its head's lane (heads 1, 2, 3 top to bottom), as long as the tape it plays and as bright as
  its window is open, a tick where it reads now (a chevron: backwards). A muted head is drawn dim, without grains.

The platform's start-up and recovery screens stay as they are.

## Sound

- **Synth:** 4 voices of two-operator FM (a sine modulating a sine; with DETUNE a second carrier a few cents off at a
  quarter of the level, a shimmer), an amplitude envelope (ATTACK 1 ms–4 s, DECAY and RELEASE 10 ms–8 s to ~−43 dB,
  SUSTAIN), an FM index that glides from a bite to a steady depth (BRIGHT 0–100: 0 a pure sine, 50 the preset as
  designed, 100 twice the depth), COLOUR (the modulator's ratio to the note: 0.5, 1, 1.5, 2, 3, 3.5, 4, 5.4, 7),
  NOISE (filtered). 8 presets chosen with ALGORITHM (PAD, GLASS, REED, BOW, AIR, BELL, DUST, SUB), each editable
  on the SYNTH pages; the edits stay with their preset (and are saved with the scenes, milestone 6).
- **Tape:** mono, a circular buffer in the pool (~300 KB). Quality (GLOBAL TAPE), changing it clears the tape:

  | Setting | Format | Length |
  | --- | --- | --- |
  | HI | 16-bit, 22.05 kHz | ~7 s |
  | MID | 8-bit µ-law, 22.05 kHz | ~14 s |
  | LO | 8-bit µ-law, 11.025 kHz | ~28 s |

  ADPCM would be longer but cannot be read backwards or from any point cheaply, so it is left out.
- **Record head:** writes input × INPUT + old tape × FEEDBACK (sound-on-sound); REC off writes nothing.
- **Playheads (3):** each travels along the tape at SCAN (0 = frozen in place .. 8.00 ×, in its DIRECTION) and plays
  grains from where it is: SPEED 0.25 × .. 8.00 × is their pitch (a magnitude: DIRECTION gives the way; SCAN = SPEED
  sounds like tape; faster is higher; snapped per SCL: octaves 0.25 / 0.5 / 1 / 2 / 4 / 8 ×; fifths add 0.38, 0.75, 1.5,
  3 and 6 ×; FREE in steps of 0.01 × up to 2 ×, 0.02 × up to 4 ×, 0.05 × above). Grains: up to 4 per head
  overlapping (DENSITY 1–4, a new one every SIZE / DENSITY), SIZE 20–800 ms, each under a window whose fades are
  sin² halves (SHAPE 0: all fade, a Hann; 100: ~1 % fades, near-square; overlapping fades sum to 1, and a gain
  brings the windows' sum back to ~1), started around the head up to (SPRAY / 100)² of half the loop either side
  (curved: 10 % stays within 1 % of it, 100 % reaches the whole tape)
  (wrapping round the loop), REVERSE % of them backwards, JITTER % of half an octave of random pitch each, FINE
  ±50 cents. DENSITY OFF: no grains, the head reads the tape where it is, travelling at SPEED (SCAN unused).
  DIRECTION FWD / REV / PING-PONG, LEVEL (glides ~25 ms), PAN;
  DRIFT (LFO), one per playhead, off by default (DEPTH 0): RATE 0.02–10 Hz (even steps, shown in Hz), DEPTH 0–100 %,
  TARGET SPEED (±50 % of the pitch at 100, grains and tape), POS (the read point sways up to half the loop either
  way at 100; grains start there, plain tape may move at most ±1× its speed so DEPTH turns never click; the head is
  drawn where it reads), LEVEL (tremolo down to 1 − DEPTH) or PAN (±50); WANDER 0–100 % blends the sine towards a
  value gliding to a new random one each half cycle. Reading interpolates (linear in v1).
- **Tape colour (FX), all neutral (0) by default:**
  - SATURATE 0–100 %: tape drive on writing. The new input is driven up to 6× into a curve whose ceiling falls to
    full scale / 6 (−15.6 dB), both in even steps of dB; the curve is straight up to a knee 6 dB under the ceiling and
    bends smoothly into it. One held note: about 8 % 3rd harmonic at 50, 32 % at 100, the level within −4 .. +7 dB
    of clean. The curve is never louder than what goes in and the FEEDBACK path is not driven, so a frozen loop still
    fades (re-saturated on every pass).
  - WOW 0–100 %: every head's pitch (grains and plain tape) wobbles, 0.8 × a 0.7 Hz swing + 0.2 × a 5.2 Hz flutter,
    up to ±5 % at 100.
  - TONE −50..+50: a tilt at ~800 Hz on the playheads' sum (not the dry synth). Dark takes away highs, bright takes
    away lows, all of them at ±50; never louder.
- **Reverb (FX again), off by default (MIX 0), after the playheads and the dry synth, before VOLUME** (`reverb.c`).
  One reverb, Dattorro's plate, at half the sample rate (nothing above ~10 kHz in the tail) in 33 KB of 16-bit
  memory (6 KB of it in the pool, the rest in RAM).
  - DECAY 0–99: 0.4–30 s to −60 dB (shown in seconds; TONE makes the highs shorter). 100 is FREEZE: the tail stays and
    new sound is only heard dry; TONE waits until it is let go.
  - TONE 0–100: the damping in the tail, 700 Hz–9.8 kHz.
  - MIX 0–50 % brings the reverb in under the untouched dry sound; 50–100 % then takes the dry sound away. At 0 the
    reverb stops and costs nothing (a frozen one is kept, silent).
- **Output:** the playheads' sum, panned, plus the synth itself at DRY; VOLUME and the MASTER pot; a soft knee from
  −6 dB bends three loud heads into full scale instead of clipping.

## Timing

No sequencer and no tempo in v1. HOLD (ARP) latches notes for a drone. Everything else moves in real time.

## What is stored

In `firmware/app/scenes.c`; records are append-only and every loaded value is clamped to its range.

- Settings (slot 0): the GLOBAL page, the selected scene, the snapping mode, the octave. Written with a scene's SAVE,
  when they have changed.
- 8 scenes (slots 1–8): the synth preset and the SYNTH pages' edits of all eight, all three playheads (playhead,
  grain, drift values), which are muted, the record head (INPUT, LENGTH), the TAPE page and the
  REVERB page (a scene of 0.1 loads with the reverb off). The reverb's tail plays on through a scene change.
- At power-on: the settings and the scene last saved. Nothing is saved by itself.
- A damaged or empty scene is never loaded; a save cut off by a power loss leaves the one before it.
- The tape audio is not stored.

## MIDI

- In (USB and TRS), on the channel of MIDI CH, or omni: notes play the synth.
- CC 20–23 = KNOB 1–4 on the page shown, over the value's whole range (SPEED snaps as SCL says). CLEAR, TAPE quality
  and MIDI CH are left to the knobs: a fader would wipe the tape or lose the channel.
- CC 24–26 = playhead 1–3 LEVEL, on any page. CC 64 = HOLD. CC 120 and 123 let every MIDI note go.
- Out: none in v1.

## Open questions

- The monospace face: an OFL font (IBM Plex Mono or JetBrains Mono) through `tools/gen_aa_font.py --face`; the
  box-drawing characters drawn as lines rather than glyphs.
- How many grains three playheads can afford at once: three heads without grains measured 4 % CPU on the unit
  (milestone 2), so there is ample room.
- Whether the playheads should also feed back into the tape (Morphagene-style layering), as a later option.

## Out of scope for v1

Audio input, saving the tape audio, a sequencer or arpeggiator, MIDI clock, MIDI out.

## Milestones

Each milestone is installed and checked on the real FM-1 before the next starts.

0. **Screen check:** the kit's start app on the unit (the screen, keys and sound work with m-bootloader 3.1).
1. **Skeleton:** every page and control showing its values (SOON where not built), the synth on the keys, the tape
   recording, playhead 1 at normal speed. Measure the CPU load on the unit.
2. **Three playheads:** speed, direction, level, pan, the snapping modes.
3. **Grains:** size, spray, shape, density; SCAN (travel apart from pitch); reverse, jitter, fine.
4. **Tape:** feedback, record head page, saturate, wow, tone, the three quality settings. Also SPRAY up to the
   whole tape.
5. **Drift:** the LFOs.
6. **Scenes and MIDI:** saving, PRESETS, CCs, HOLD over MIDI; the HOME screen finished.
7. **0.2, the reverb:** the plate and the REVERB page; the CPU measured on the unit.
