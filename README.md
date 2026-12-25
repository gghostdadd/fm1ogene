# FM1ogene

A tape-loop soundscape instrument for the **M-VAVE FM-1** pocket synthesizer. A soft synth plays onto a loop of tape, and three playheads read it back at their own speeds and directions, as plain tape or in grains.

**[Try it in your browser](https://gghostdadd.github.io/fm1ogene/webapp/emu/)**: press *Switch on*, then **REC**, play some keys, and press **PLAY**. No FM-1 needed.

**[Install it on your FM-1](https://gghostdadd.github.io/fm1ogene/webapp/installer/)**: open the page in Chrome or Edge, connect the FM-1 by USB, press **Install**, and allow MIDI when the browser asks. The same page can return the FM-1 to the official firmware. Read [Safety](#safety) first.

Version 0.2 ([release](https://github.com/gghostdadd/fm1ogene/releases/tag/v0.2)).

| Overview | Grains on the tape | Synth |
| :---: | :---: | :---: |
| <img src="docs/images/home.png" width="240" alt="The overview: the tape strip and all four heads"> | <img src="docs/images/grains.png" width="240" alt="A playhead's grains drawn on the tape strip"> | <img src="docs/images/synth.png" width="240" alt="The synth page of the PAD preset"> |

## Features

- **Synth:** 4 voices, 8 editable presets
- **Tape:** up to 14 s at the default quality, with feedback, saturation, wow and tone
- **Three playheads:** speed up to 8x, forward, reverse or ping-pong, each with its own level, pan, grains and drift
- **Reverb:** a plate from 0.4 to 30 s, or frozen
- **Scenes:** 8 slots that keep every setting (the recording itself is not saved)
- **MIDI in:** USB and TRS, notes and CCs

## Quick start

1. Press **REC** and play some keys: they are recorded onto the tape.
2. Press **PLAY** to start the playheads.
3. Press **REC** again to freeze the tape and keep it looping.
4. Turn **SELECT** to choose a playhead, then **KNOB 1–4** to change it.
5. Press **ENV** and turn up **DENSITY** to switch from plain tape to grains.
6. Tap **SAVE** to keep the settings in the current scene.

| Button | Page |
| --- | --- |
| EDIT | Playhead: speed, scan, level, pan; again for direction, reverse, jitter, fine |
| ENV | Grains: size, spray, shape, density |
| LFO | Drift: rate, depth, target, wander |
| FX | Tape: feedback, saturate, wow, tone; again for reverb: decay (up to freeze), tone, mix |
| SEQ | Synth: attack, release, brightness, colour; again for decay, sustain, noise, detune |
| GLO | Global: tape quality, volume, dry level, MIDI channel |
| HOME | Overview; held with F3, G3 or A3: mute a playhead |

Every control, screen and MIDI CC is in [docs/SPEC.md](docs/SPEC.md).

## Build and test

Set up the tools once, as in [BUILDING.md](BUILDING.md). Then build `build/firmware.fwsc`:

```sh
./build.sh
```

Run the host tests (screenshots go to `build/shots/`):

```sh
tests/run_tests.sh
```

Try it in the browser emulator at <http://localhost:8000>:

```sh
sh web/emu/build.sh
python3 -m http.server -d build/emu 8000
```

Put the emulator online (the `gh-pages` branch), or the web installer too when a package and its version are given:

```sh
web/publish.sh
```

## Safety

> [!WARNING]
> The FM-1 has one firmware bank and no recovery button. A firmware that does not start needs extra hardware to recover. Always work in this order: host tests, browser emulator, careful install.

- **Back to the official firmware:** while this one still starts, run `python3 tools/fm1_install.py --stock`, use "Return to official V15" in the web installer, or use M-VAVE's own updater.
- **Boot mode:** hold OCT− and OCT+ for 5 s. Two failed boots in a row also lead there.
- **If it no longer starts:** [FM-1-transporter](https://github.com/kurogedelic/FM-1-transporter) reads and writes the flash from boot mode, using a Seeed XIAO RP2040. Back up the flash before the first install.
- **When changing the code:** leave `firmware/loader/`, the boot guard, the update path and the package identity (`FM-1_900`) alone. They are the ways back.

## Repository

| Folder | Contents |
| --- | --- |
| `firmware/app/` | This instrument: controls and screens, synth, tape, scenes |
| `firmware/src/` | Platform: boot, audio, USB-MIDI, display, storage |
| `firmware/hal/` | Platform: all hardware register access |
| `firmware/loader/` | Platform: the update loader (do not change) |
| `docs/` | The specification and project setup |
| `tests/` | Host tests, with the app on a simulated FM-1 |
| `web/` | Web installer and browser emulator |
| `tools/` | Build, package, install and font tools |
| `.claude/` | Claude Code skills, with the rules for firmware changes |

## Credits and licence

Built on the FM-1 Firmware Kit: the platform of [Felucca](https://github.com/hugelton/Felucca) by Leo Kuroshita (Hügelton Instruments), as run by [M-Vave-OP1](https://github.com/janschulten/m-vave-op1).

GPL-3.0-only. Copyright (C) 2026 GHOSTDAD, Leo Kuroshita (Hügelton Instruments) and the M-Vave-OP1 contributors. If you publish it, keep the licence headers, credit Felucca and M-Vave-OP1, and give your users the source. Third-party parts are listed in [LICENSING.md](LICENSING.md).

M-VAVE and FM-1 are trademarks of their respective owners. This firmware is not affiliated with or endorsed by them, nor by Hügelton Instruments.
