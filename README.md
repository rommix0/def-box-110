![](docs/images/panel.png)

# Def Box 110
<a href="https://newvsts.com/plugins/rommix0-def-box-110/"><img src="https://newvsts.com/badge/rommix0-def-box-110.svg" width="240" height="64" alt="Listed on NewVSTs"></a>

An analog-style rhythm machine for Windows and Linux, as a standalone app and a VST3 instrument. It is inspired by the **Boss DR-110 Dr. Rhythm Graphic** (1983). The six voices are circuit simulations of the original's voicing board, built from its service-manual schematics and tuned by ear against recordings of a real unit.

The sequencer works like the original's: 32 patterns on an LCD grid, step and tap writing, and two songs. It adds MIDI, DAW sync, separate outputs and a MIDI note for the accent trigger.

## Features

- **Six voices:** bass drum, snare, closed and open hi-hat, cymbal and hand clap, plus accent. They are circuit simulations: the transistor drums, the square-wave oscillators and noise register behind the metals, and the clap's pulse train.
- **The original sequencer:** banks A and B hold 16 patterns of your own. Banks C and D hold 16 presets of ours, which you can play but not overwrite. Patterns have 16 steps, or 12 for triplet feels. You write them step by step or by tapping in time, and chain them into two songs of up to 128 measures.
- **MIDI in:** play any voice from a keyboard or a DAW's piano roll, with velocity accents.
- **Accent note out:** the original's ACC TRIG OUT jack becomes a MIDI note on every accented step, for triggering other instruments.
- **DAW sync:** the sequencer can follow the host's tempo, transport and loops, or be switched off so Def Box 110 is just a sound module.
- **Separate outputs:** BD, SD, CP and the metals (hi-hats and cymbal share one output, as they share one circuit) can each go to their own mixer track.

## Using it

### Knobs and switches

| Control | What it does |
| --- | --- |
| TEMPO | 45–300 BPM. The panel shows the BPM. Dimmed when the DAW sets the tempo. |
| BALANCE | Crossfades the drums (BD, SD) against the metals (hi-hats, cymbal). The clap isn't affected. |
| ACCENT | How much accented steps are boosted. |
| VOLUME | Output level. |
| SEQUENCER | INT, HOST or OFF. See [In a DAW](#in-a-daw). |
| OUTPUTS | Per voice: MAIN (the main mix) or OWN (its own output). |

### Keys

The keys work as on the original. The labels over the number keys are their functions with SHIFT.

| Key | Alone | With SHIFT |
| --- | --- | --- |
| A B C D | Next bank | Song I / II (in the song modes) |
| 1–8 | Select a pattern in the bank | 1 SONG PLAY, 2 PATTERN PLAY, 3 SONG WRITE, 4 STEP WRITE, 5 TAP WRITE, 6 12/16 steps, 7 PATTERN CLEAR (STEP WRITE), 8 MEASURE RESET (song modes) |
| START / STOP | Start and stop. In STEP WRITE: write a note / a rest and move on one step | |
| Instrument keys | Play the voice (with ACCENT held: accented). In STEP WRITE: pick the row to write | |

In SONG WRITE, O.HIHAT is ENTER, C.HIHAT marks D.C. (the song's end), and BASS DRUM / SNARE DRUM step the measure down / up. Hold both to fast-forward. In TAP WRITE, hold 7 and an instrument key to erase that row as the pattern plays.

**Chords with a mouse:** clicking SHIFT on its own keeps it lit for the next key. Right-click (or Ctrl-click) holds any key down until you click it again, so 7 + an instrument, ACCENT + an instrument and DOWN + UP all work with one mouse. On a Windows touchscreen you can also press several keys at once. **Space** = START and **Enter** = STOP when the panel has the keyboard focus.

### Presets

| Bank C | | Bank D | |
| --- | --- | --- | --- |
| 1 | Rock | 1 | Bossa nova |
| 2 | Rock 2 | 2 | Samba |
| 3 | Disco | 3 | Reggae |
| 4 | Funk | 4 | Shuffle (12 steps) |
| 5 | Electro pop | 5 | Slow rock (12 steps) |
| 6 | Ballad | 6 | Swing |
| 7 | New wave | 7 | March |
| 8 | Fill-in | 8 | Fill-in 2 |

Your patterns and songs are saved with the DAW project. The standalone app keeps them between sessions.

## In a DAW

### SEQUENCER switch

| Mode | Behaviour |
| --- | --- |
| **INT** | Runs on its own TEMPO knob. START/STOP (or Space/Enter) start and stop it. |
| **HOST** (default) | Follows the DAW. It plays when the transport plays, on the DAW's tempo, and lines up with the song position: each pattern fills one 4/4 bar, in 16ths or triplets. Loops are followed. In the standalone app there's no DAW, so HOST runs like INT. |
| **OFF** | The built-in sequencer never runs. Def Box 110 only plays MIDI notes, for example from your DAW's own step sequencer. |

The keys still edit patterns in all three.

### MIDI notes in

| Note number | Name (middle C = C3, most DAWs) | Name in FL Studio (middle C = C5) | Voice |
| --- | --- | --- | --- |
| 36 | C1 | C3 | Bass drum |
| 38 | D1 | D3 | Snare drum |
| 39 | D#1 | D#3 | Hand clap |
| 42 | F#1 | F#3 | Closed hi-hat |
| 46 | A#1 | A#3 | Open hi-hat |
| 49 | C#2 | C#4 | Cymbal |

These are the General MIDI drum notes, so a standard drum map lines up. A velocity of 100 or more also triggers the accent. Other notes are ignored. MIDI plays the voices; it doesn't write into patterns.

### The accent note out

Every accented hit from the sequencer or the panel's keys sends **note 60** (C3, or C5 in FL Studio) at velocity 127 on channel 1, 10 ms long. Route Def Box 110's MIDI output to another instrument to trigger it on the accents, as the original's ACC TRIG OUT jack did. Accents that arrive over MIDI aren't echoed. In the standalone app, pick a MIDI output device under Options.

### Outputs

Def Box 110 has a stereo main output plus four extra stereo outputs: BD, SD, CP and Metals. Set a voice to OWN and it leaves the main mix and plays on its own output, still shaped by ACCENT and VOLUME (BALANCE only mixes the main output). Enable the extra outputs in your DAW and route each one to a mixer track. If the DAW hasn't enabled an output, a voice set to OWN stays on the main mix, so nothing goes silent.

## Known limits

The voices are full circuit simulations, and they are heavy, so Def Box 110 uses two CPU cores: the snare/clap circuit runs on a worker thread beside the audio thread (the output is identical either way). On the development PC (48 kHz, 512-sample buffers) preset C1 renders at about 2.6× real time and the heaviest case, all six voices accented on every beat so no circuit ever settles, at about 2.2×. Very small buffers, a single-core machine or a much slower PC may still crackle on busy patterns.

## Install

### Windows

From `DefBox110-<version>-win64.zip`:

- **VST3:** copy the whole `Def Box 110.vst3` folder to `C:\Program Files\Common Files\VST3`, then rescan plugins in your DAW.
- **Standalone:** `Def Box 110.exe` runs from anywhere. Pick the audio and MIDI devices under Options.

### Linux

From `DefBox110-<version>-linux-x64.tar.gz`:

```
tar xzf DefBox110-<version>-linux-x64.tar.gz
mkdir -p ~/.vst3
cp -r "DefBox110-<version>-linux-x64/Def Box 110.vst3" ~/.vst3/
```

- **VST3:** the copy above puts it in `~/.vst3`, where Linux DAWs look. Then rescan plugins.
- **Standalone:** `Def Box 110` runs from anywhere. Pick the audio (ALSA or JACK) and MIDI devices under Options.
- **Requirements:**
  - a 64-bit x86 system with glibc 2.38 or newer: Ubuntu 23.10/24.04 or later, Fedora 39 or later, Debian 13;
  - an X11 or XWayland desktop;
  - fontconfig, FreeType and ALSA, which desktop systems already have. The C++ runtime is built in.
- **Not yet tested:** the Linux build has only been tested on a virtual screen.

## Building from source

JUCE 9.0.6 is downloaded automatically on the first configure. During the build, a small tool (`gen_kernels`) writes each circuit's solver code from its netlist.

### Windows

You need Windows 10 or later, Visual Studio 2022 (or its Build Tools), CMake 3.22+ and git.

```
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target DefBox110_Standalone DefBox110_VST3
```

- The standalone app ends up in `build/DefBox110_artefacts/Release/Standalone/`.
- The VST3 is also copied to `C:\Program Files\Common Files\VST3`. That needs write access to the folder, usually admin. Without it, add `-DDEFBOX_COPY_VST3=OFF` to the first command. The VST3 then stays in `build/DefBox110_artefacts/Release/VST3/`.

To make a release zip, run:

```
cmake --build build --config Release --target dist
```

It builds both, then writes `dist/DefBox110-<version>-win64/` and its `.zip`.

### Linux

Ubuntu 24.04 (also works in WSL 2). You need g++, CMake 3.22+, git and JUCE's Linux development packages:

```
sudo apt install build-essential cmake git libasound2-dev libjack-jackd2-dev \
    libfreetype-dev libfontconfig1-dev libx11-dev libxcomposite-dev libxcursor-dev \
    libxext-dev libxinerama-dev libxrandr-dev libxrender-dev
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux --target DefBox110_Standalone DefBox110_VST3 -j
cmake --build build-linux --target dist -j
```

- The VST3 is copied to `~/.vst3` after each build. Add `-DDEFBOX_COPY_VST3=OFF` to the first `cmake` command to skip that.
- `dist` writes `dist/DefBox110-<version>-linux-x64/` and its `.tar.gz`.

## Tests

Windows:

```
cmake --build build --config Release --target engine_tests processor_smoke
build/Release/engine_tests.exe
build/processor_smoke_artefacts/Release/processor_smoke.exe
python -P tools/check_icon.py
python -P tools/check_dist.py
```

Linux (`xvfb-run` gives the smoke test a virtual screen):

```
cmake --build build-linux --target engine_tests processor_smoke -j
build-linux/engine_tests
xvfb-run -a build-linux/processor_smoke_artefacts/Release/processor_smoke
DEFBOX_BUILD=build-linux python3 tools/check_dist.py
```

- `engine_tests` covers the voices against the service manual's specs, the sequencer key by key as the owner's manual describes it, host sync, the panel's mouse handling and the accent note.
- `processor_smoke` runs the real plugin and panel with a fake DAW transport, writes `build/renders/panel.png` and prints the CPU figures.
- `check_icon.py` (Windows only) needs Pillow.
- `check_dist.py` checks the archive the `dist` target made for the platform it runs on.

## Credits and licences

- © 2026 Anthony C. Bartman. Def Box 110 is free software under the **GNU Affero General Public License v3** (see [LICENSE](LICENSE)). It is provided without warranty. Source: https://github.com/rommix0/def-box-110
- Built with [JUCE](https://juce.com), used under its AGPLv3 licence.
- Panel font: **D-DIN** by Datto, under the SIL Open Font License 1.1 ([licenses/D-DIN-OFL.txt](licenses/D-DIN-OFL.txt)).
- JUCE compiles in third-party code, including zlib, HarfBuzz, SheenBidi, LunaSVG, PlutoVG, libpng, the IJG JPEG library, libwebp, FLAC, Ogg Vorbis, Opus and the VST3 SDK. Their licences and notices are in [licenses/THIRD-PARTY.txt](licenses/THIRD-PARTY.txt), which `tools/third_party_notices.py` regenerates when the JUCE version changes.

Def Box 110 is an independent project. It is not affiliated with or endorsed by Roland Corporation. Boss and DR-110 are trademarks of Roland Corporation.
