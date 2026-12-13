# VCV Tracker Lite Spec

Status: Draft design spec (documentation phase).  
Target: VCV Rack 2 module, designed to be Rack Access-friendly.

## Purpose

Define a concrete v1 spec for a **Tracker Lite** module in VCV Rack format. This is not a 1:1 port of virack’s native tracker. It keeps the tracker concept but adapts it to VCV Rack’s module/panel model and to Rack Access constraints.

## Design goals

- **VCV-native**: works as a normal VCV Rack module with ports, params, menus, and patch saving.
- **Rack Access-friendly**: primary editing works through standard Rack controls/ports/text/menus, not a custom opaque grid.
- **Simple but useful**: enough tracker capability to be musical, without trying to clone a full desktop tracker.
- **Deterministic playback**: clear clock/reset/run behavior.
- **Extensible**: data model and UI can grow to v2 (more tracks/fields).

## Non-goals (v1)

- Full virack tracker parity.
- Large dense grid editing as the only interface.
- virack global shortcut layer / KeyBindingDispatcher behavior.
- Complex effects commands, instruments, or sample playback inside the tracker.
- Polyphonic per-track sequencing beyond simple note/gate/velocity.

## Rack Access constraints (must follow)

Rack Access works best with standard Rack widgets and normal Rack semantics. Therefore:

- Core editable state must be exposed as **standard params**, **switches/buttons**, **ports**, **text fields**, or **module menu items**.
- Do not make a custom grid the only editor.
- Tab order must be logical (top-to-bottom, left-to-right, grouped by function).
- Every param/port needs a clear, unique label and meaningful value.
- Bulk actions should be available in module menu and/or buttons.
- Edits should be undoable through Rack history where possible.
- Custom keyboard handling inside a widget may be added only as an optional enhancement when focused; it must not be the only accessible path.

## v1 scope

- **4 tracks** (monophonic).
- **16/32/64 steps** per pattern (selectable).
- **Pattern bank**: 16 patterns.
- **Per-step fields**: Note, Gate, Velocity. Optional later: Tie, Probability, Slide.
- **Playback**: forward; optional direction modes later.
- **Clock**: internal clock or external clock input.
- **Outputs**: per-track Pitch CV, Gate, Velocity CV.

## Module interface

### Inputs

| Port | Type | VCV voltage / behavior | Notes |
|---|---:|---|---|
| Clock | Trigger/Gate | 0/10V rising edge | Advances step when using external clock. |
| Reset | Trigger/Gate | 0/10V rising edge | Resets playhead to step 1 (or configured reset point). |
| Run | Gate/Trigger (optional v1.1) | 0/10V | Optional; v1 can use Run param/button. |
| Pattern CV | CV (optional v1.1) | 0-10V or 1V/step-style mapping TBD | Optional pattern selection. |

### Outputs

| Port | Type | VCV voltage / behavior | Notes |
|---|---:|---|---|
| Track 1 Pitch CV | CV | 1V/oct | Monophonic pitch for track 1. |
| Track 1 Gate | Gate | 0/10V | Gate on/off for active step. |
| Track 1 Velocity CV | CV | 0-10V | Velocity scaled from 0-127 or 0-1. |
| Track 2 Pitch CV | CV | 1V/oct |  |
| Track 2 Gate | Gate | 0/10V |  |
| Track 2 Velocity CV | CV | 0-10V |  |
| Track 3 Pitch CV | CV | 1V/oct |  |
| Track 3 Gate | Gate | 0/10V |  |
| Track 3 Velocity CV | CV | 0-10V |  |
| Track 4 Pitch CV | CV | 1V/oct |  |
| Track 4 Gate | Gate | 0/10V |  |
| Track 4 Velocity CV | CV | 0-10V |  |
| End of Pattern | Trigger (optional) | 0/10V 1ms pulse | Fires on pattern wrap. |
| Step | CV (optional) | 0-10V scaled by step/length | Useful for debugging/modulation. |

v1 minimum: Clock, Reset, 4x (Pitch/Gate/Velocity) = 14 ports.

## Parameters / controls

All core editing controls must be standard Rack params/widgets.

### Transport / clock

| Control | Type | Range / choices | Default | Notes |
|---|---|---:|---:|---|
| Clock Source | Enum | Internal, External | Internal | Internal clock built in. |
| BPM | Knob/param | 20-300 BPM | 120 | Used when Clock Source = Internal. |
| Run | Button/switch | Off/On | Off | Starts/stops playback. |
| Reset | Button | momentary | - | Resets playhead. |
| Clock Division | Enum | 1/4, 1/8, 1/16, 1/32 (etc.) | 1/16 | Default 16th notes. Division applies to both Internal and External clock. |
| External Clock Resolution | Enum | 1/4 note per pulse, 1/8 per pulse, 1/16 per pulse, 1/32 per pulse, 24 PPQN (MIDI), 48 PPQN | 1/16 per pulse | Used when Clock Source = External. Defines how incoming pulses map to musical time. |
| Gate Length | Knob/param | 1-100% | 50% | Adjustable gate length per step. |

### Pattern / structure

| Control | Type | Range / choices | Default | Notes |
|---|---|---:|---:|---|
| Pattern | Param | 1-16 | 1 | Selects active pattern. |
| Length | Param | 1-64 | 16 | Active pattern length. |
| Direction | Enum (v1.1 optional) | Forward | Forward | Keep simple in v1. |

### Focused-cell editing (primary accessible editor)

Tab order (locked): Pattern, Length, Edit Track, Edit Step, Edit Bar, status text field (Pattern/Track/Bar/Step/Length), then per-step aliases (Selected step Note, Gate, Velocity, Probability, Ratchet/Roll, Micro-timing Nudge, Accent, Step Gate Length, Step Condition), then the 16 bar step-gate buttons, then quantize/transpose, CV inputs, and outputs last (End of Pattern with the utility outputs). Global Gate Length tabs with transport/clock; global Randomness tabs with the performance controls. Neither global sits inside the per-step alias row.

| Control | Type | Range / choices | Default | Notes |
|---|---|---:|---:|---|
| Edit Track | Param | 1-4 | 1 | Selects track being edited. |
| Edit Step | Param | 1-64 | 1 | Selects step being edited. |
| Edit Bar | Param | 1-4 | 1 | Selects edit bar (steps 1-16 of the bar grid); synced with Edit Step. |
| Note | Param | C-1..G9 or MIDI 0-127 | C4 | Display as note name; F2/exact value supported. Selected-step alias. |
| Gate | Switch/button | Off/On | Off | Whether the selected step fires. |
| Velocity | Param | 0-127 (or 0-100%) | 100 | Output scaled to 0-10V. Selected-step alias. |

### Track controls

| Control | Type | Range / choices | Default | Notes |
|---|---|---:|---:|---|
| Track 1 Mute | Switch | Off/On | Off | Optional v1. |
| Track 1 Solo | Switch | Off/On | Off | Optional v1. |
| ... |  |  |  | Repeat for tracks 2-4. |

Mute/solo can be v1.1 if panel space is tight; if omitted, document clearly.

## Visual UI (secondary)

The panel should include a visual grid/display, but it is **secondary** to the focused-cell controls.

- Show **one selected track at a time** (with Track selector), with visible step rows.
- Highlight current playhead row.
- Highlight focused edit cell (Track + Step).
- Display note/gate/velocity succinctly.
- Visual grid may support mouse interaction, but all editing must also be possible through standard controls.

Recommended layout:
- Top: transport/clock/pattern/length.
- Middle: focused-cell edit controls (selectors, status text field, then per-step aliases), then the bar gate-button grid.
- Bottom/main: selected-track step grid display.
- Right/bottom: per-track outputs, with End of Pattern alongside the other utility outputs at the end.

## Keyboard / Rack Access workflow

### Primary (must work)
Use existing Rack Access commands:
- **Tab / Shift+Tab**: move among params/ports.
- **Arrows / Page Up/Page Down / Home/End**: adjust selected param.
- **F2 or Enter on knob**: type exact value.
- **Enter/Space**: toggle switch/button.
- **Delete/Backspace**: reset param/default (and port cable behavior on ports).
- **Ctrl+Enter**: module menu.
- **Ctrl+Z / Ctrl+Shift+Z**: undo/redo.

### Optional focused-widget enhancement (not required)
If a custom grid widget has focus, it may handle:
- Arrow keys: move edit cursor
- Enter: toggle gate
- `.`: clear cell
- `+`/`-`: note up/down

These must not be the only accessible path. VCV/Rack Access may consume keys differently; document conflicts.

## Playback behavior

- **Internal clock**: when `Clock Source = Internal` and `Run = On`, generate clock pulses from BPM and Division.
- **External clock**: when `Clock Source = External`, interpret incoming pulses using **External Clock Resolution** (default 1 pulse = 1/16 note), then advance steps according to **Clock Division** (default 1/16). Division applies to external clock too. For MIDI clock, use 24 PPQN (6 pulses per 16th note).
- **Reset**: rising edge at Reset input or Reset button sets playhead to step 1. Also reset internal phase/division counter.
- **Run**: when off, do not advance. Outputs should go to safe state (gates off, pitch holds last value).
- **Gate length**: adjustable via **Gate Length** param (1-100%, default 50% of step).
- **Pattern length**: clamp playhead to 1..Length.
- **End of pattern**: when stepping past Length, wrap to 1 and optionally emit End-of-Pattern trigger.

## Data model

Suggested C++ structures:

```cpp
struct TrackerStep {
    int note = 60;        // MIDI note 0-127
    bool gate = false;
    uint8_t velocity = 100; // 0-127
};

struct TrackerTrack {
    std::array<TrackerStep, 64> steps{};
    bool mute = false;
    bool solo = false;
};

struct TrackerPattern {
    std::array<TrackerTrack, 4> tracks{};
    int length = 16;
    std::string name;
};

struct TrackerModuleData {
    std::array<TrackerPattern, 16> patterns{};
    int currentPattern = 0;
    int editTrack = 0;
    int editStep = 0;
    int playStep = 0;
    bool running = false;
    int clockSource = 0; // 0=internal,1=external
    float bpm = 120.f;
};
```

Notes:
- Keep data plain and versioned.
- Store only musical state in JSON; runtime DSP phase can be transient.
- Clamp all loaded values.

## JSON persistence

Implement `dataToJson()` / `dataFromJson()`.

Suggested shape:

```json
{
  "version": 1,
  "currentPattern": 0,
  "editTrack": 0,
  "editStep": 0,
  "clockSource": "internal",
  "bpm": 120,
  "run": false,
  "patterns": [
    {
      "length": 16,
      "name": "Pattern 1",
      "tracks": [
        {
          "mute": false,
          "solo": false,
          "steps": [
            { "note": 60, "gate": true, "velocity": 100 }
          ]
        }
      ]
    }
  ]
}
```

Rules:
- Include `version`.
- Accept missing fields with defaults.
- Clamp out-of-range values.
- Preserve unknown fields if practical (optional, but nice).

## Module menu actions

Expose via module context menu:
- Clear Step
- Clear Track
- Clear Pattern
- Copy Pattern
- Paste Pattern
- Randomize Track (optional, with confirmation/undo)
- Initialize Pattern
- Export Pattern JSON (optional)
- Import Pattern JSON (optional)

All actions should be undoable where possible.

## Implementation phases

### Phase 1 - Skeleton and playback
- Create VCV plugin/module skeleton.
- Define params/ports.
- Implement internal/external clock, run/reset, playhead.
- Output pitch/gate/velocity for 4 tracks.
- No advanced UI yet; basic param controls only.

### Phase 2 - Focused-cell editing
- Add Edit Track/Step/Note/Gate/Velocity params.
- Wire params to current pattern data.
- Add module menu actions (clear/copy/paste).
- Implement JSON save/load.

### Phase 3 - Visual grid
- Add custom display widget showing grid/playhead/focused cell.
- Optional mouse editing; standard controls remain primary.
- Keep accessibility-first behavior.

### Phase 4 - Polish
- End-of-pattern output, mute/solo, direction, gate length.
- Optional focused-widget keyboard enhancements.
- Testing in VCV Rack with Rack Access.

## Testing checklist

- [ ] All core edits possible via standard params (no grid required).
- [ ] Tab order is logical.
- [ ] Param names/values are clear.
- [ ] Clock Source Internal/External works.
- [ ] Internal BPM clock works.
- [ ] External clock/reset inputs work.
- [ ] Per-track Pitch/Gate/Velocity outputs are correct.
- [ ] Pattern save/load round-trips JSON.
- [ ] Undo/redo works for edits where implemented.
- [ ] Rack Access can navigate and edit core controls.
- [ ] No mouse-only required action.

## Decisions made

- **Gate length**: adjustable `Gate Length` param (1-100%, default 50%). Per-step gate length (`Step Gate Length` focused-cell control) runs in steps: 0 = use global %, otherwise hundredths of a step from 0.01 to 64.00 steps, so notes can be held across multiple steps. Legacy values 1-100 keep identical durations.
- **Clock division**: applies to both Internal and External clock. Default is 16th notes.
- **Layout**: show **one selected track at a time** with a Track selector (not all 4 tracks at once).

## Remaining risks / open decisions

- **Note display**: note names (C4) are better for users than raw MIDI numbers; need good param display formatting.
- **External clock division counting**: implemented as specified - `External Clock Resolution` defines incoming pulse meaning (default 1 pulse = 1/16 note); `Clock Division` defines step rate. Include 24 PPQN option for MIDI clock.
- **Rack Access custom grid keys**: may conflict with host/screen reader; treat as optional.
- **VCV accessibility**: Rack Access improves VCV, but not all custom widgets become equally accessible; standard controls remain the safe path.
- **Run output state**: recommended gates off, pitch holds last value when stopped.
