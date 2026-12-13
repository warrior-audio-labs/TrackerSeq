# Tracker Seq

This is tracker seq A plug-in module for VCV rack. Even though I'm totally blind, for a long time I particularly wanted to use old school trackers, particularly as I am a fan of jungle. With the release of Rack Access and the recent accessibility of VCV Rack, I thought I would try to make a module that was based on the workflow of a tracker style sequencer. This is my attempt. It is completely compatible with rack access and should be completely accessible to those blind users using screen readers. It is vibe-coded with AI, open code specifically. I am not a software developer and do not claim to be. If you are a user, then feel free to enjoy this plugin and submit any bug reports or errors that you find. And if you are a developer and feel that you can meaningfully improve this plugin or any of the project, then feel free to submit your contributions for review.

A RackAccess-friendly tracker sequencer for VCV Rack 2 (Tracker Lite v1),
designed for keyboard and VoiceOver operation with standard Rack controls
only: 16 patterns, 4 tracks, 64 steps per track (note/gate/velocity),
focused-cell editing in tab order, probability, ratchet/roll, micro-timing
nudge, accent, per-step gate lengths and conditions, scale quantization,
transpose tools, and context-menu pattern/track editing.

## Using Tracker Seq with VoiceOver and RackAccess

**Transport:** **Clock Source** (Internal/External), **BPM** (20–300),
**Run**, **Reset**, **Clock Division** (1/4, 1/8, 1/16, 1/32), and
**External Clock Resolution** with clock division for external clocks
(default 1 pulse = 1/16 note). **Global gate length** (1–100%, spoken
percent) plus **Randomness** (percent) live in the transport/performance
groups.

**Pattern:** **Pattern** (1–16), **Pattern length** (1–64 steps).

**Focused-cell editing (tab order):** **Edit Track** (1–4), **Edit Step**
(spoken as step-in-bar and bar), **Edit Bar** (1–4), then the status field,
then the selected-step editor: **Selected step note** (spoken by note name,
for example “C4 (60)”), **Selected step gate**, **Selected step velocity**,
**Selected step probability** (percent), **Selected step ratchet**,
**Selected step micro-timing nudge**, **Selected step accent**,
**Selected step gate length** (0 = global percent, otherwise held steps),
and **Selected step condition** (trigger conditions spoken by name). Sixteen
**Bar step gate** buttons toggle gates for the edit bar quickly.

**Scales and transpose:** **Quantize** (Off/On) with **Scale** and **Root**
controls spoken by name; **Fixed Velocity** tools; **Transpose Amount**
with unit switch (Semitones/Octaves), target (Step/Bar/Track/Pattern), and
Apply buttons. **Swing** (percent) delays off-step timing.

**Tracks:** Track 1–4 Mute and Solo switches. Context-menu actions clear
the selected step/track/pattern, copy/paste patterns or tracks, and
randomize the selected track/pattern. Pattern data saves in patch JSON.

## Controls reference

| Control | Range | Default | Spoken value |
|---|---|---|---|
| BPM | 20–300 | 120 | BPM number |
| Pattern / Pattern length | 1–16 / 1–64 steps | 1 / 16 | numbers |
| Edit Track / Edit Step / Edit Bar | 1–4 / 1–64 / 1–4 | 1 / 1 / 1 | step speaks step-in-bar + bar |
| Selected step note | MIDI 0–127 | C4-class default | note name |
| Selected step velocity | 0–127 | 100 | number |
| Probability / Randomness / Swing | 0–100% | 100 / 0 / 0% | percent |
| Ratchet | 1–8 | 1 | count |
| Transpose Amount | −24 to +24 | 0 | semitones/octaves |

## Ports

Inputs: Clock, Reset (plus Run transport per the panel). Outputs per track:
Pitch, Gate, and Velocity; plus End-of-Pattern, Run Gate, and Step Trigger
outputs.

## Building from source

Requirements: [VCV Rack](https://vcvrack.com/) 2.x and the
[Rack SDK](https://vcvrack.com/downloads/) for your platform, plus GNU Make and a
C++11 compiler. This plugin has no extra dependencies.

```
export RACK_DIR=/path/to/Rack-SDK
make            # build plugin.dylib / plugin.dll / plugin.so
make dist       # create dist/TrackerSeq-<version>-<os>-<cpu>.vcvplugin
make install    # build and install into your Rack user plugins folder
```

On Windows, build inside MSYS2 (mingw64 shell) with the Windows Rack SDK.
GitHub Actions builds all four packages (macOS x64 and ARM64, Windows x64,
Linux x64) on every push; pushing a tag such as `v2.0.0` publishes them as a
GitHub Release (the tag must match the version in `plugin.json`).

Project docs: `VCV_TRACKER_LITE_SPEC.md` (main spec), `STATUS.md`, and
`AGENTS.md`.

## Installation

Manual install: unzip the `.vcvplugin` package into Rack’s user plugins folder
(`Documents/Rack2/plugins-mac-arm64/` on macOS ARM64, `plugins-win-x64/` on
Windows, `plugins-lin-x64/` on Linux), then restart Rack. Or use `make install`
when building from source.

## Licence

Tracker Seq is free software under the **GNU General Public License v3.0 or
later** (see the `LICENSE` file). Original implementation; no third-party code
or content is included.
