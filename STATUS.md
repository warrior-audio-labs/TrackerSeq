# Tracker Seq Status

## Current phase

Phase 1 + polish + accessibility/reliability pass implemented in code (code-complete for this slice; not runtime-validated in VCV Rack/Rack Access).

## Completed

- Project scaffolded (plugin.json, Makefile, src, res, docs).
- Rack SDK symlink configured (`deps/sdk/Rack-SDK`).
- Builds successfully (`make -j4`) and produces `plugin.dylib`.
- Spec decisions recorded:
  - Gate Length adjustable (1-100%, default 50%).
  - Clock Division applies to Internal and External clock, default 1/16.
  - External Clock Resolution default 1 pulse = 1/16 note (24 PPQN option).
  - Layout: one selected track at a time.
- Core (Phase 1):
  - Pattern data model (16 patterns x 4 tracks x 64 steps; note/gate/velocity).
  - Internal clock playback.
  - External clock playback (resolution + division counting).
  - Run/Reset handling.
  - Per-track pitch/gate/velocity outputs + EOP output.
  - Focused-cell param editing synced to selected pattern/track/step.
  - JSON persistence.
- Polish:
  - Context-menu actions: clear step/track/pattern, copy/paste pattern, copy/paste track, randomize selected track/pattern.
  - Menu labels include current selection context (track/step/pattern).
  - Note param display shows note names (e.g. C4 (60)).
  - Secondary visual display (selected track rows, playhead/edit highlight) on panel.
  - Panel widened to 16HP for better spacing.
- Added utility outputs: Run Gate and Step Trigger.
- Accessibility/reliability/stability pass:
  - Fixed per-pattern length sync bug.
  - Fixed external-clock gate-length timing (uses measured step interval with fallback).
  - Added mutex for data access (process/menu/JSON).
  - Added onReset() full state reset.
  - Reset/sanitize sync state after JSON load and edit actions.
  - Reset clock counters when clock source/division/resolution changes.
  - Clamps/guards for pattern/step/length values.

## Next tasks (after end-of-cycle testing feedback)

1. Refine panel visuals/spacing further if needed.
2. Add any Rack Access-specific label/readout tweaks found during testing.
3. Add more tracker workflow actions only if needed (keep simple and accessible).
4. Consider optional outputs/features (step CV, running gate) only if useful.

## 2026-12-09 generative CV + multi-step gate length pass

Implemented (research-session decision record; compiles clean, not packaged/installed in this pass):

- New appended CV inputs (enum appends after Condition CV, patch-compatible): Randomness CV (0-10V adds 0-100%, sampled per step), Mutate bar trigger (rising edge, calls mutateBar directly in process() following existing button precedent, no undo from audio thread), Velocity CV (0-10V adds 0-127 to stored+accent, latched per step/track, Fixed Velocity still overrides to 127 while held), Pattern advance trigger (rising edge increments saved patternAdvanceOffset added to knob pattern index, wrapped 1-16), Length CV (+/-10V adds -63 to +63 steps around stored pattern length, sampled/held per step in heldLengthSteps, never overwrites stored length or knob sync), Swing CV (0-10V adds 0-100%, sampled per step).
- Per-step gate length changed from percent to steps: stored hundredths of a step, 0 = use global Gate Length %, range 0-6400 (max 64 steps). Legacy values 1-100 keep identical durations (50 = 0.50 steps). StepGateLengthQuantity displays steps (0 shows "Use global Gate Length") and parses typed values. Notes longer than 1 step hold pitch (latched at onset after quantize+Note CV) and suppress new triggers on that track until expiry; ratchet repeats spread over the whole note duration with global Gate Length % duty; lengths of 1 step or less keep exact legacy scheduler behaviour. Long-note state clears on reset/stop/device-independent paths and on patch load.
- Accessibility fixes (included in this pass, not deferred): Fill CV and Condition CV now have configured port names; Apply Transpose to Pattern param now has its missing panel widget and is tabbable; EOP output moved off the Run input jack it overlapped; new CV inputs labelled on panel; latched velocity initialized from step 0 on reset/load.
- Root CV and Scale CV deferred to a possible future pass by user decision. Tracker Seq already had Probability CV (global multiplier), Ratchet CV (+1 repeat per volt), Nudge CV, Gate Length CV, Note CV (live transpose), Gate CV, Fill CV, and Condition CV before this pass.

## Packaging

- Use **VCV Rack plugin format** (`make dist`) only when the user gives explicit permission.
- Do **not** package as `.pkg`.
- Do **not** use build numbers.
- Test build output location: `/Users/studiomac/Desktop/test builds/mac/tracker seq`

## 2026-12-09 — RackAccess tab-order restructure + status field
- Tab order restructured (widget add order only; no IDs or behaviour changed): top-row inputs and CVs first in panel order, then unified transport/clock group (global Gate Length now with transport), track mute/solo performance group, selectors, new tabbable read-only status text field (Pattern/Track/Bar/Step/Length/Note, over the canvas header), focused-step aliases only (no globals in the row), quantize/transpose with global Randomness, 16 bar gate buttons, CV block (Swing CV adjacent), outputs last with End of Pattern moved to the utility outputs. Editor is now immediately after the selectors instead of behind the gate grid.
- Renames (display strings only): Pattern length, Global gate length, Selected step note/gate/velocity/probability/ratchet/micro-timing nudge/accent/gate length/condition, Post Scale (selected track), Apply Transpose to target / to pattern. Bar gate buttons now announce `Track N bar N step N gate` dynamically.
- Panel: clock-group knobs compressed (Clock Source/Division/Ext Res/Swing at x107/117/127/137) so Swing fits the 142.24mm panel; EOP jack moved to the utility output row; SVG labels corrected (mute/solo M/S labels at real positions, clock labels aligned, CONDITION added, bar-steps caption, EOP label with outputs). Removed the widget-less STEP_LIGHT.
- Compiles clean with Rack SDK. Not packaged in this pass (packaging only with explicit user permission, per above).

