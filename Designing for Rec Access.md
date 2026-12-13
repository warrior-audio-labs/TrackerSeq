# Designing for Rack Access

This document explains how to design VCV Rack modules so they work well with **Rack Access** (Raised Bar), the accessibility plugin that makes VCV Rack 2 usable with screen readers and keyboard.

It is written for humans and AIs. It is based on Rack Access behavior observed from its README, source code, and practical design analysis, and on modules designed, built, reviewed, and user-tested with a totally blind VoiceOver + RackAccess user since then (FD16, EasyCords, Sample Jockey, Tracker Seq, Tropic Step, Tropic Raine, ClockStep, Crossfire, Effects Mission, and the shared Electribe FX Rack Port). Sections marked as house practice reflect decisions proven in those modules.

## What Rack Access is

Rack Access is a VCV Rack 2 plugin that:
- Builds an accessibility tree for Rack (using AccessKit).
- Describes modules, knobs, switches, buttons, inputs, outputs, and text boxes to screen readers.
- Adds keyboard navigation and editing commands.
- Supports cable creation/movement/deletion, module menus, MIDI-Map workflows, undo/redo announcements, and module arrangement.

It works on top of normal VCV Rack module UI. It works best when a module uses **standard Rack widgets and standard Rack patterns**.

## Core principle

**Design for Rack Access by designing for normal Rack semantics.**

If a blind user can reach it as a normal Rack control/port/text field/menu item, Rack Access can usually expose it. If the feature only exists inside a custom opaque drawing/widget with hidden internal state, Rack Access may not be able to see it.

## What Rack Access users already expect

From the Rack Access README, common interactions include:

- **Tab / Shift+Tab**: move through controls, text boxes, inputs, outputs in **panel position order** in current RackAccess (rows top-to-bottom by control centre, then left-to-right within each row band — see the corrected Tab order authority below). This is not Param/Input/Output enum order, and it differs from plain Rack's creation-order tabbing, so panel positions and creation order must be aligned deliberately.
- **Ctrl+Tab / Ctrl+Shift+Tab**: move between modules (Control+Tab on macOS too).
- **Up/Down**: change knob/switch a little.
- **Page Up/Page Down**: change a lot.
- **Home/End**: min/max.
- **F2 or Enter on knob**: type exact value.
- **Enter/Space on switch/button**: activate/step.
- **Delete/Backspace**: reset control to default, or remove cable on port.
- **Applications/Shift+F10** (or VO+Shift+M on macOS): context menu for focused control/port.
- **Ctrl+Enter**: module menu.
- **Enter/Space on port**: start/complete cable.
- **Ctrl+Z / Ctrl+Shift+Z**: undo/redo with spoken action.

Design modules so these commands make sense.

## Do this

### 1. Use standard Rack widgets
- Use normal `ParamWidget`s for knobs, sliders, switches, buttons.
- Use normal `PortWidget`s for inputs/outputs.
- Use normal text fields where text entry is needed.
- Use normal module/menu items for actions.
- Keep behavior close to standard Rack expectations.

### 2. Give everything clear names
- Every param should have a clear label.
- Every port should have a clear label and type/purpose.
- Avoid duplicate ambiguous names like “CV”, “CV”, “CV” when “Pitch CV”, “Gate CV”, “Mod CV” is possible.
- Make values meaningful: units, ranges, and display labels matter.

### 3. Keep panel/tab order logical
**Corrected December 2026 after the five-module panel audit (see Panel audit findings below).** There are two tab orders and they must be aligned deliberately:

- **RackAccess tab order follows panel position, not widget creation order.** In the current RackAccess source (`Access.cpp`, `describe()` → `sortByPanel()`), every control/port entry is stable-sorted by its panel centre-y, then grouped into row bands (an entry joins the current row when its centre lies within the top-to-bottom span of the row's first entry) and sorted left-to-right by centre-x within each band. Creation order only breaks exact ties. This is what VoiceOver users actually tab through, confirmed by owner testing (for example Tropic Step controls physically between the two step-grid rows are tabbed between Step 8 and Step 9).
- **Native Rack keyboard tab order follows widget creation (add) order** in the widget constructor, and enum/config order is a third, separate ordering (the patch-compatibility contract).
- Design all three together: lay panel positions out in top-to-bottom functional bands so the panel-sort order is the logical order, **and** create widgets in that same band order so native tabbing matches. A module whose creation order is grouped in code comments ("logical tab order") but whose panel positions interleave groups row by row will tab logically with a mouse/keyboard in plain Rack and chaotically under RackAccess — the single most common defect found in the December 2026 audit of Tropic Step, Collider Synth, Crossfire, Sample Jockey and Tropic Raine.
- Within the panel-sort order: grouped by function with each functional group contiguous, primary controls before advanced controls, and within a group following signal flow (inputs, then the controls that process them, then that strip's outputs). Keep functional groups contiguous in panel layout **and** in both tab orders.
- Screws and lights are not tab stops; a read-only `ui::TextField` status display **is** a tab stop wherever panel position places it. Place it first, or immediately after the selectors it describes (see Focused-cell editors). Sample Jockey's status field as the very first stop is the positive exemplar from the audit.

### 4. Make state visible as params/state
If something affects behavior, expose it as a visible control/port/menu state when possible:
- mode
- range
- on/off
- selected pattern/track/step
- mute/solo

Hidden internal state is hard to discover.

### 5. Make actions undoable
Put edits through Rack’s undo/history where appropriate. Rack Access speaks undo/redo actions, so good undo labels improve usability.

### 6. Use module menus for bulk actions
For actions that don’t fit well as a single knob/switch, put them in the module context menu:
- Clear
- Randomize
- Copy/Paste
- Export/Import
- Reset pattern
- Fill

Menus are accessible in Rack Access.

### 7. Prefer explicit ports over hidden routing
If a signal can be an input/output, make it a real port. Don’t hide important patch points behind custom-only interactions.

### 8. Keep custom widgets secondary
Custom widgets are fine for visuals (grids, scopes, displays), but don’t make them the only way to edit critical data. Provide a standard-control fallback.

## Avoid this

- **Custom opaque grid as the only editor.** A screen reader user may not be able to reach individual cells.
- **Mouse-only drag interactions.** Every important action needs a keyboard-accessible path.
- **Hidden modes/gestures.** If right-drag, double-click, or hidden modifier behavior is required, provide an accessible alternative.
- **Too many tiny controls with no structure.** Large grids of per-cell params can be overwhelming. Use a focused-cell model instead. A hybrid (a bar of gate buttons plus a focused-cell detail editor) is acceptable *only* when the selectors, status readout, and detail editor are contiguous in tab order — never park a button grid between the selectors and the details they select for.
- **Globals hidden inside a per-cell editor row.** Global controls (for example a global gate length or randomness amount) placed among per-step aliases read as if they were per-step. Keep globals in transport/performance groups.
- **Stale panel artwork.** Printed SVG labels that no longer match widget positions mislead sighted collaborators and signal that tab order has drifted. Verify SVG label coordinates against widget `Vec` positions whenever controls move.
- **Ambiguous labels.** “Button 1”, “Knob 3”, “Output” are not enough.
- **State only in visuals.** Color-only state, blinking-only state, or canvas-only text is inaccessible.

## Designing complex modules (sequencers, trackers, matrices)

Complex modules are where Rack Access-friendly design matters most.

### Focused-cell pattern (recommended)
Instead of exposing every cell as a separate control, expose the current edit cursor as standard params:

- `Track` / `Row` selector
- `Step` / `Column` selector
- `Note` / value param
- `Gate` switch
- `Velocity` param
- other fields as needed

House requirements for focused-cell editors (learned the hard way):

- **Order is locked: selectors, then status, then details.** Tab order must be selector(s) → read-only status text field → detail params, with nothing interposed. A grid of per-cell buttons between the selectors and the details (for example 16 gate switches before Note) is the single most damaging ordering mistake in a tracker-style module.
- **Add a tabbable read-only status text field** (`ui::TextField` subclass with locked text, following the Map23/EasyCords pattern; updated in widget `step()` only when the text changes) announcing the current selection, for example `Pattern 1 Track 2 Bar 1 Step 5 Length 16 Note C4` or `Voice 3 (Space Snare)`. Canvas/`LedDisplay` text is pixels only and is **not** readable by RackAccess — never let it be the only place selection state exists. Do not add live play-position params as a substitute: rapidly changing values cause screen-reader chatter. Status text should change only when the user changes selection or edit state.
- **Editor param names carry their scope**: `Selected step note`, `Selected part level`, `Selected voice decay` — or the status field must immediately precede them. Bare names (`Note`, `Level`) repeated for every selected cell invite editing the wrong cell silently.
- **Sync algorithm (lock this in the specs):** track the last-synced selection and last value of every editor param. Run sync once per `process()` sample before DSP. If the selection changed: update the module's selected index first, load the new cell's stored values into the editor params, set every tracker to the loaded values, and return **without writing back**. If unchanged: store any param whose value differs from its tracker into the selected cell. Reset trackers on patch load, config import, and module reset (stored arrays are the authority on load; overwrite editor params from them). Without the load-and-return rule, the previous cell's values get written into the newly selected cell — the classic focused-editor corruption bug, triggered by simply loading a patch whose saved selection is not cell 1.
- **Paste/copy procedures must write both places:** the stored arrays *and* the editor params *and* the trackers, or the next sync immediately overwrites the paste with stale editor values. Copy actions should force a sync write-back first so same-sample edits are included.
- **No globals inside the alias row.** Global controls that look like editor fields (gate length %, randomness) belong in transport/performance groups, tabbed outside the editor block.
- **Dedicated vs shared controls:** controls needed simultaneously for many channels/parts (per-channel level, pan, gates, CVs) get dedicated widgets per channel in complete per-channel strips; deep per-cell/per-slot editing (notes, effect parameters) gets the shared focused editor. Do not duplicate a full editor per cell, and do not force performance controls through a selector.

Then provide a visual grid that reflects the selected cell. This gives:
- Tab/Shift+Tab to move fields
- Up/Down/Page/Home/End to edit values
- F2/Enter for exact entry
- Delete/Backspace for reset/clear
- Undo/redo for user edits through normal Rack param history; bulk menu actions (paste, clear-all, import, preset load) wrapped in a single `history::ModuleChange`. Continuous sync loads use direct `setValue` with **no** history actions — otherwise every selection change floods the undo stack. Document the split.

This is much better for Rack Access than a giant inaccessible grid.

### Bulk actions
Provide buttons/menu items for:
- Clear step
- Clear track/row
- Clear pattern
- Copy/paste
- Randomize/fill

### Display vs. editor
It’s okay to have a rich visual display. Just don’t make it the only editor.

## Tab order authority, enums, and patch compatibility (house practice)

These are separate orderings and confusing them causes real bugs:

- **Two tab orders exist and both must be specified.** RackAccess tab order = panel-position order (`sortByPanel`: centre-y row bands, then centre-x — see section 3 above, corrected December 2026). Native Rack tab order = widget add order in the widget constructor. State both explicitly in the module specs as enumerated lists that match, and audit panel positions (not just add order) before calling a layout build-ready. Enum order is neither of these (it is the compatibility contract below). **Re-verify this authority statement against the installed RackAccess source after every RackAccess update** (re-read its `describe()`/sorting logic and re-run one exemplar module's panel-sort reconstruction): this document previously stated the wrong authority for over a year, and RackAccess behaviour is version-dependent.
- **Enum order (ParamId/InputId/OutputId) is a patch-compatibility contract.** IDs are forever: never renumber or repurpose them. New params/inputs/outputs append at the ends of their enums in later revisions. Old patches and presets missing the new IDs simply take the new params' defaults — design those defaults to preserve old behaviour (for example a new output-mode switch defaulting to the original polyphonic mode).
- Enum order and tab order may legitimately differ (for example direct outputs appended in the enum but tabbed inside each channel strip). That is fine — the two tab orders are set by widget creation and by panel position respectively — but document the divergence so nobody "fixes" it by renumbering IDs.
- Counts in documents must add up: param/input/output totals must match the tables and the code. Wrong totals and tab-order lists that omit a control (for example a tempo division selector described in prose but missing from the tab list) are recurring documentation defects — check them arithmetically before calling a design build-ready.
- Growing a repeating block (per-channel/per-output parameter groups) must never bump the block-size constant in place, because every later ID would shift. Append a new block at the enum end instead, and route access through an accessor that delegates legacy indices to the old formula and new indices to the appended block (Session Mod assignables 9-12, 2026-12-11).

## CV placement and effective readouts (house practice)

- **One CV rule, applied everywhere:** each CV input sits with its CV mode switch and amount knob as a trio immediately after its parent parameter (parent → CV Input → CV Mode → CV Amount). Grouping all CVs by type in one distant block is the acceptable alternative only if applied consistently. Do not mix both systems in one module: users learn "CV follows its knob" from the controls that do it and are then stranded by the ones that don't.
- CV system semantics should be stated once and reused: bipolar CV centred on 0 V, ±10 V full scale, Attenuator = positive part only, Attenuverter = bipolar, scaled by amount, added to the normalised knob position and clamped. Say explicitly whether amount applies before or after the positive-part selection, and that non-finite CV sanitises to 0 V.
- **Effective values under override:** when CV, a tempo clock, or another source overrides a knob, a plain quantity announces the *knob* value, not the sounding one. Preferred pattern: custom quantities that display the **effective** value from a per-sample snapshot stored in module state (effective type name under Type CV, effective position under CV modulation, derived BPM with a `(clock)` suffix while a tempo clock is valid), with typed entries setting the underlying base knob. Disclose in docs that these readouts are pull-only snapshots (momentary under a moving LFO) and that no announcement is pushed when focus is elsewhere.
- Where effective display is not implemented, document the limitation honestly (knob-base readout; inert controls in bypassed modes still announce plausible values). Silent no-ops must be a stated, accepted trade-off, never an accident.

## Real-unit quantities (house practice)

Normalized 0–1 and canonical 0–127 values are internal only. Wherever a meaningful unit exists, the quantity a VoiceOver user hears must be the real-world value — this applies across every module in a suite, using the same conversion rules everywhere:

- dB for gains (with the exact minimum spelling, for example `-inf` at −90 dB, and −90 dB mapping to exactly 0 linear gain), % for mix/depth/amounts, Hz/Q for filters (log-domain where the taper is exponential), ms/s for times, beats and tempo-note labels (`1/16`, `1/4`…) for musical divisions, cents for pitch shift, note names for pitches, pattern names for pattern selectors, and words for every switch position via `configSwitch` labels.
- Stepped/named selectors (parts, voices, patterns, modes) should speak names, not bare numbers, via a custom `ParamQuantity` or switch labels — while keeping the underlying numeric range unchanged for patch compatibility. If pattern names exist in code, the quantity must read them; several announced numbers mapping to the same audible pattern is a defect to document or remove.
- Display rounding is display-only; DSP always uses exact values. State precision rules (for example 1 decimal below 10 BPM, integer above) where low values make integer rounding musically misleading.
- Every quantity needs a locked table before build: name, displayed range/format, unit, and default. "Per-type range/unit" without the table is not build-ready.
- Centre positions that must be reachable exactly (silence at crossfader centre, pan centre, DJ-filter flat) need a snap epsilon (house value: ±0.01 on the effective target, applied before smoothing and display, underlying param unchanged) because 7-bit MIDI cannot land on exact 0.5.

## Smoothing, state clearing, and live transitions (house practice)

- Smooth every continuous audio-affecting position (gains, crossfaders, pans, filter/DJ cutoffs in the log domain, mixes) with one house coefficient — `clamp(sampleTime × 50, 0, 1)`, roughly 20 ms — toward its target, initialised to the target at construction, load, import, and reset. Never initialise smoothed gains to 1.0 by copying a reference module whose defaults differ (for example mutes defaulting On): that bursts audio on every load/reset.
- Write a state-clearing table into the specs: for each of patch load, preset load, module reset/Initialize, Reset Input, source patch/unpatch, mode/ratio switches, bypass, and randomize, state exactly which runtime elements clear (counters, phases, parity, pending queues, measured intervals, derived tempo) and which survive. Most sequencer bugs live in these gaps.
- Tempo derivation shared rule: first clock edge records time only; held derived BPM from the last interval; valid while age since the last edge is at most twice the last interval; longer gap intervals discarded; division changes recompute from the last interval; unpatch clears. State clamp scope explicitly (display/fallback vs raw-interval timing) — a clamped display must never silently change edge-counted divider timing.
- Pending-event semantics must be stated: what freezes on stop, what drops when it falls due while a channel is off, what an already-sounding pulse does at a stop/off transition, and same-sample tie-breaks (for example Reset before source edges). "Freezes" without these details is not a specification.
- Randomize safety: mark switches whose randomised state would silently stop the module or remove a safety ceiling (run switches, output protection) as non-randomisable. Everything else may keep Rack defaults. State the flags per parameter.

## Panel discipline (house practice)

- Standard control sizes only. If the grid needs more width, the panel grows to the next whole HP and the final HP is recorded in the specs after drawing; controls never shrink or hide. Keep at least ~2 mm clear between footprints.
- Lock the panel *arrangement* (section order, strip order, column meanings) in the specs; exact coordinates are a build-phase task within those rules. If a height/width proof fails, state the fallback arrangement in advance (for example a master column instead of a master row) rather than improvising.
- The SVG is code-checked documentation: label positions must match widget coordinates, every group needs a printed heading, outputs that tab last should read as outputs visually, and any reserved blank template areas (for example tempo controls present on only some singles) must be a stated decision. Verify labels against `Vec` positions whenever controls move — stale artwork is the most common panel defect found in reviews.
- Keep a tap (direct output) inside its strip's tab group where the FD16 pattern applies, with the tap point defined in signal-flow terms (which stages included, mono fold-down formula if mono-after-pan). A single jack cannot address separate monophonic modules with different pitches — polyphonic jacks are interpreted per-channel only by polyphonic modules, and mono inputs read channel 1. Mode switches on one jack (Polyphonic / Mono Root / Mono Step) are the single-jack alternative; an extra jack buys simultaneity, not new pitches.
- Non-standard panel heights are acceptable when appended controls need room (prefer growing the panel over shrinking controls; Session Mod 520->610 px and FD16 128.5->168 mm both shipped this way). Bottom screws must be positioned from `box.size.y`, not `RACK_GRID_HEIGHT`, whenever the panel height is non-standard.

## Panel audit findings, December 2026 (Tropic Step, Collider Synth, Crossfire, Sample Jockey, Tropic Raine)

Added after auditing five shipped modules by reconstructing their RackAccess tab order from widget `Vec` positions (evaluating the constructor's constants and loops, then sorting centre-y bands centre-x) and comparing it with functional groups. Implementation was approved by the owner on 2026-12-12, proceeded chunk by chunk (see Panel_Redesign_Plan.md in the VCV Rack accessible modules folder), and was packaged and hash-verified installed on completion; no IDs or DSP change in any of them — positions, creation order and SVG only.

**Audit method (new house practice):** before runtime testing, reconstruct the panel-sort order from the widget constructor (every `Vec` position, including loop-generated rows) and list it group by group. Also scan for duplicate positions: two widgets created at the identical `Vec` (found in Tropic Raine, where the Selected step condition knob and the Pattern Advance trigger input share one position, so one visually obscures the other for sighted users while both remain tab stops). Duplicate-position and same-band interruption checks are now part of the testing checklist below.

**Recurring failure patterns found:**

- **A non-step row landing between grid rows.** Tropic Step's Edit Bar, Selected step ghost, Clock/Reset/End-of-Pattern outputs and Global Probability CV sit at y176, exactly between step-grid rows at y170 and y188, so six non-step stops interrupt Step 8 to Step 9. Rule: step-grid rows must be adjacent bands with no other control row between them, and no selector/detail row may split the grid. If a two-row grid cannot be kept adjacent within the panel, widen the panel to a next whole HP and lay the grid out as one row (Tropic Step recommendation: 240 to 300 px, 16 steps at 18 px pitch in a single row) rather than compressing controls.
- **Side-by-side vertical zones guaranteed to interleave.** Collider Synth's three zones (Oscillator/Mixer, Filter/Generator/Matrix, Modifiers/Voice) share row heights, so RackAccess order alternates zones every few knobs and no group is contiguous; Crossfire's eight channel strips plus Returns plus two FX slot grids side by side interleave the same way, as do Sample Jockey's sixteen slot columns against its right-hand editor zone. Sighted zone layout is not tab grouping. Rule: use full-width horizontal bands stacked top-to-bottom (in signal-flow or transport-first order) so panel-sort order is the logical order, and create widgets in that same band order.
- **Mixer-strip exception, documented honestly.** Vertical strip modules (Crossfire, FD16-style) inherently tab row-wise across strips under panel sort; per-strip completeness exists only in creation order. Either accept and document the row-wise order in the spec/manual as the tab order, or extract a focused selected-strip editor into an early top band. Never claim per-strip contiguity in documentation that panel positions contradict.
- **Selected/focused editors and performance controls buried at the panel end.** Crossfire's Selected Channel filter editor and Master Crossfader sit in the bottom row (y348) at the far left and far right respectively; Collider Synth's Volume and Master Tune sit inside the modulation-matrix row and Clock Counting is the last knob tabbed; Session Mod's Assignable Selector at the panel bottom (about the 85th stop) was effectively unfound by the owner even with the correct build loaded. Rule: the selector for a focused editor, and global/performance controls (volume, master tune/level, crossfader, octave), belong in an early band — first band, or immediately after transport — never in a bottom row or far-right column reached only after every strip and editor.
- **Editor selectors/details split around the grid.** Tropic Raine has Edit Bar above its grid and Edit Step below it, with its remaining step details split across two rows separated by the transport input row. Rule: selectors, status and all details form one contiguous block on one side of the grid (see Focused-cell editors: selectors → status → details, nothing interposed — and nothing may interpose between the details themselves either).
- **CV inputs collected in a distant row.** Tropic Step dumps six inputs at y154 above its grid; Tropic Raine collects Length/Transpose/Variation/Swing CVs in a row near the outputs, far below their knobs (all violating the "CV placement" house practice above). Rule: every CV input tabs immediately after its parent knob group (parent → CV input → CV mode → CV amount where those exist); a single consistent distant CV block is the only acceptable alternative, and mixing the two systems in one module is a defect.
- **Primary outputs and timing inputs tabbed last.** Collider Synth outputs run Voice 1–6 then Main last, and Clock input last at the far right of the input row; Crossfire's Master outputs follow all direct outputs. Rule: Main/master output first in the outputs row, Clock input immediately after Gate in the inputs row, and a tempo division knob immediately after (tabbed after) its Tempo Clock input — Sample Jockey currently tabs Tempo division before its input because the pair straddles two rows.
- **Dead bands while related controls are stranded.** Collider Synth leaves about 62 px empty between its last knob row and its input row; Tropic Raine leaves about 60 px below its outputs while its transport inputs sit mid-panel. Rule: audit for unused bands first and spend the slack on re-banding (transport inputs up with transport knobs, a utilities row in the gap) before compressing row pitches or growing the panel.
- **Healthy patterns to keep:** Sample Jockey's status field as the first stop; Tropic Raine's two grid rows adjacent with nothing between them (its editor split, not its grid, is the problem); complete per-part rows in Tropic Step (Mute, Solo, Accent, Probability, CVs, Output together per part); Crossfire's per-strip CV jack/mode/amount triples and FX slot CV-next-to-knob triples.

**Redesign queue (implemented December 2026 chunk by chunk, then packaged and hash-verified installed — see Panel_Redesign_Plan.md):** Tropic Step (widened single-row grid, banded layout), Collider Synth (horizontal signal-flow bands, Volume/Master Tune pulled forward, Main output first, Clock beside Gate), Crossfire and Crossfire Expander (selected-channel editor and Master/Crossfader to a top band, tempo controls with FX header), Sample Jockey (contiguous FX-editor and Group bands below the slot grid, tempo pair together), Tropic Raine (same-position overlap fix plus banded layout). Suggested order when taken off ice: Tropic Step, then Tropic Raine (overlap bug), then the other three.

### Complete-audit addendum: remaining Warrior Audio Labs plugins (December 2026)

After auditing every other currently installed Warrior Audio Labs plugin (AtomicRedux, ClockStep, ConFlyp, DigiDream Drums, Drum Sampler, DSQ, EasyCords, Effects Mission, Future Drums, Librarian Legend, MSQ, Melody Sampler, Quant8, SGS 300–314, Save Rack Access, Session Mod, Tracker Seq, Tri Voice Drums, Warrmmie, fd16 + FD16 Expander, map23, Break Mangler), on top of the five modules in the section above. All redesigns remain on ice; the following are audit lessons that were not in the first round:

- **Near-collisions matter, not only exact duplicates.** DigiDream Drums places Resonator Tune and CV Mod 3 Destination knob centres 2.2 px apart (effectively one position). Tracker Seq creates its non-tabbable display widget at the identical origin as its tabbable status field, visually burying the status field and clock knobs while both still tab. Audit rule: scan for duplicate centres **and** for any two widgets (tabbable or not) whose centres are closer than one widget footprint (~28 px for knobs, ~24 px for ports), and for display widgets created over tabbable controls.
- **Widget extents must be checked against the panel bounds, not just centres.** FD16 Expander's bottom screws use a fixed 380 px height on a 128.5 px panel (off-panel entirely; the main FD16 correctly uses `box.size.y` — see Panel discipline), its last direct-output row overflows the SVG bottom by 11.4 px, and 42% of its width is empty copied artwork with zero widgets. Break Mangler's editor row overflows its panel height by 2.3 mm. Audit rule: scripted bounds check (centre ± half widget size within viewBox) for every widget including screws, plus a dead-area scan (largest empty rectangle / unused width or height bands) — dead space is also the re-banding budget, spend it before compressing pitches.
- **Use verified widget heights in band simulations.** Rack component heights are: RoundBlackKnob 28.35 px (4.80 mm half), PJ301MPort 23.7 px (4.01 mm), CKSS 20.64 px (3.50 mm), VCVButton 18 px (3.05 mm). Assumed larger heights produced both false band merges (MSQ, retracted on re-run) and missed margins. Row pitches close to a widget height (Librarian Legend 15–20 px rows against 28 px knobs; DSQ's confirmed y54/y56 CKSS merge) are fragile: band membership then depends on the span of the row's first entry, so audit verdicts near the threshold must state the assumed heights. Design rule: keep row pitch comfortably above the tallest widget in the row (house minimums used in recommendations: ≥26 px port rows, ≥32–34 px knob rows, ≥12 mm in mm-scaled panels).
- **A jack column at the same height as an editor row tabs inside the editor, however far right it is.** Session Mod's first assignable output jack shares the editor row's y, so band sorting interposes it between the editor rows. Band membership is by centre-y span only; x distance does not protect contiguity. Output jack columns for a focused editor must start below the editor's last row.
- **Creation-only fixes are a distinct, cheapest remedy class.** Whole modules needed creation reorder with no position or SVG change (Drum Sampler and Melody Sampler CV-block order, MSQ creation scramble, Break Mangler's output-before-CVs creation, SGS 312's Band CV creation after the inputs, Tracker Seq's utility-output creation order, Session Mod's BPM CV creation position). Audit reports should classify each fix as creation-only, positions-only, both, or panel-resize, and prefer creation-only where panel order is already logical.
- **Row-major strip order can be acceptable if documented as the real order.** SGS 310 (creation per-channel, panel row-by-function with every CV→attenuator pair intact), SGS 302's parameter-major panel reading, FD16 strips, Sample Jockey slot columns and Crossfire strips all tab predictably row-wise. The defect is claiming per-strip/per-channel contiguity in specs or code comments that panel positions contradict (FD16's constructor comment and Control Spec did exactly this). Audit rule: state the panel-sort order as the documented tab order for strip modules, and fix the documents, not just the code.
- **Selector range must cover every strip it claims to edit.** FD16's Selected Channel selector reaches only channels 1–16, leaving expander channels 17–32 unselectable from either panel (copy/paste and rename for those channels live only in menus). Audit rule: check selector min/max against total channel/part/voice counts across main + expander.
- **Shared/global utility controls belong with the transport/clock group, early.** SGS 313's Shared Trig sits at the end of creation and panel order despite feeding the Pulser/Envelope/Sequencer/Random clock sources; Collider Synth's Clock Counting is its last knob. Global utilities that many sections depend on are performance controls for layout purposes.
- **Missing status fields are common; misplaced ones are worse.** Many focused editors have no tabbable status at all (all AtomicRedux modules, DigiDream Drums, SGS 303/304, FD16). Where the selector quantity itself speaks the selection name (SGS 311/312, DigiDream part selectors) contiguity can still hold, but the house pattern remains a status field after the selectors. The recurring defect is a status field created correctly but positioned elsewhere in panel order (Future Drums: correct in creation, last in its band on panel; Quant8: last stop on the panel; Tracker Seq: in the top input band before its selectors). Audit both orders for every status field.
- **Hidden backing parameters must be counted in audits.** DigiDream Drums has 156 widgetless, unconfigured backing parameters behind its focused editor (65 tabbable widgets of 191 param IDs); they correctly never tab, but any audit or spec claiming tab counts from PARAMS_LEN alone will be wrong. Record tabbable count (widgeted params + ports + status fields) separately from ID counts.
- **Shared widget templates audit once and apply everywhere.** Effects Mission's 18 single-effect modules share one templated widget whose positions are identical by design — healthy in both orders, with per-module deviation limited to parameter names/counts (and Stutter's Amount knob spilling into the tempo row, splitting its Edit group). For multi-module packages sharing a widget template, audit the template, then diff each module's creation list against it.
- **Renaming is position-neutral (verified on Quant8 and FD16/Crossfire):** rename flows rewrite port `info->name` strings and selector display text only — no `Vec`, creation-order or ID changes — so renaming never alters tab order. State this in rename documentation so nobody re-audits layout after a rename feature.
- **Healthy exemplars from the full audit:** single-column modules whose creation order is the panel order (EasyCords apart from its last-tabbed sole output, Save Rack Access, Warrmmie's signal-order column, AtomicRedux POLY/TRG/CRV); SGS 305 and SGS 311 (creation ≡ panel exactly); Effects Mission singles template. Small stacked-band modules rarely need anything beyond one-row fixes; the expensive defects concentrate in multi-zone, side-by-side-strip and wide-panel modules.

### Complete-audit addendum (second pass): sizing, copying, severity, and status variants

Fewer and smaller than the first addendum, from the same December 2026 complete audit of the remaining Warrior Audio Labs plugins:

- **Oversized panels are a defect, not a neutral choice.** ConFlyp uses only x20–160 and y45–150 of a 450×380 panel; Librarian Legend's widgets occupy x12–52 of a 207px panel (its 70 mm SVG is roughly three times the used width); FD16 Expander carries 230 px of empty copied artwork on its right. Panel discipline above says grow rather than shrink controls — the inverse also holds: size the panel to the widget extents plus margin, and shrink an oversized panel found in audit (removing copied template rectangles), because wasted rack width is real estate other modules cannot use and sighted scanning pays for it on every row.
- **Copied panel code must be re-derived at the new size.** FD16 Expander copied the main module's bottom screws (fixed full-height coordinates on a short panel, off-panel entirely) and its SVG section rectangles. Whenever widget or SVG code is copied between panel sizes (main/expander, template instances), every absolute coordinate — screws, section rectangles, labels — must be recomputed from `box.size`, never carried over as constants. The bounds scan in the checklist catches the failures; this rule prevents them.
- **Audit severity definitions (for consistent future audits):** *Needs re-banding* = a functional group, focused-editor sequence, or grid is non-contiguous in panel order, a performance/selected control is buried at the panel end, or a definite defect exists (collision, overflow, off-panel element). *Minor* = local trio/order defects, one buried global, or creation-only divergence with panel order already logical. *Healthy* = creation and panel orders agree and every group is contiguous. Report the agreement count (positions agreeing between the two orders, e.g. "5 of 44") — it distinguishes a module needing surgical fixes from one needing re-banding, and creation-only fixes (cheapest class) from position moves, SVG redraws and panel resizes.
- **Fix prioritisation when several defects coexist:** collisions, overflows and off-panel elements first (visible breakage), then editor-breaking interpositions (selector/status/details and grid rows), then buried performance/selected controls, then local CV-trio and ordering defects. The on-ice queue in the section above follows this order.
- **Selector-quantity announcements as a status variant, examined and bounded.** SGS 311 and SGS 312 have no tabbable status field yet pass editor contiguity, because their selector quantities announce the full selection context ("Band N, Hz") when tabbed. Recorded as examined-and-acceptable only where the editor is otherwise contiguous and the quantity speaks complete context; the tabbable read-only status field after the selectors remains the preferred house pattern, and a selector quantity never substitutes for one where details would otherwise be bare-named or interposed.
- **Expander panels must mirror the main panel's geometry and order.** FD16 Expander and Crossfire Expander correctly repeat the main module's strip layout, so the tab story continues across the pair; any future expander should copy the main panel's band order, row pitches and jack positions exactly (re-derived per the copy rule above), and selector ranges must span main + expander channels together so the focused editor can reach every strip.

## Build hygiene for accessible modules (house practice)

- Standard widgets/params/ports/menus only. No macOS-only APIs for loading or processing (for example no AudioToolbox sample loading): cross-machine compatibility on macOS, plus Windows/Linux where the project is open-source, is a design constraint, not a nicety.
- No allocation or decoding on the audio thread. Buffer preparation happens on the UI thread: detect type changes in `process()`, flag a pending prepare, drain it in widget `step()` under the same lock `process()` holds around processor calls, and pass dry (or keep previous buffers, per module type) until drained. Prepare for the current type only — preallocating worst-case buffers for 48 processors wastes hundreds of megabytes.
- Sanitize every CV/param/input read used in decisions (non-finite → 0 or last-good, exactly as documented) and sanitize outputs.
- Shared DSP cores vendored into modules must carry a recorded version pin; behavioural fixes bump the version and every consumer pin is updated in the same pass.
- VCV plugin test builds carry **no build number** in the filename (Rack's plugin handling requires the plain version filename); this overrides any general build-number preference from other software.
- **Module slugs must be valid identifiers with no spaces** (spoken module names may contain spaces; the slug in `plugin.json` and in `createModel` may not). An invalid slug makes Rack reject the entire plugin ("Module slug is invalid" in the Rack log) and the module never appears in the browser — found December 2026 closing out TriVoiceDrums and ColliderSynth, whose slugs "Tri Voice Drums" and "Collider Synth" contained spaces. After every install, check the Rack log for slug/ABI load warnings for the new plugin.
- End-of-build protocol: full bug sweep, accessibility/stability/reliability sweep, behaviour-preserving cleanup, refinement sweep, compile verification, then a plain-English report. The user is the runtime tester in Rack/VoiceOver at the end of the cycle; static checks and scripted consistency checks (table counts, preset mapping, enum appends, tab-order enumeration) are the agent's verification before that.

## Menu text entry, renaming, and RackAccess focus (house practice, added 2026-12-11)

Hard-won from the 2026-12-11 renaming work across Quant8, ConFlyp, Librarian Legend, FD16 and Crossfire. RackAccess source behaviour (verified in Access.cpp/platform_mac.mm):

- **RackAccess keyboard focus is internal to RackAccess and invisible to plugins.** It tracks focus itself, captures plugin menus via `createContextMenu()` into its own native menus, and never sets Rack's selected widget during tab navigation. Modules therefore cannot detect "the currently focused widget" for keyboard users (hovered-widget checks only work with a mouse). Never target actions by focused/hovered widget. Target by selector parameters (read at menu-build time), by indices carried in the menu items themselves, or by submenu rows. Menu labels computed at build time from current parameter values are reliable and are the correct way to name the target in the item text.
- **Menu text fields become native Edit dialogues.** RackAccess converts a `ui::TextField` in a menu into an "Edit ..." item opening its own native prompt (text field + OK/Cancel). The item's label is derived from the field's **placeholder**, not from any preceding menu label. Preceding `MenuLabel`s always render dimmed and non-selectable in the native menu, and users reasonably mistake them for disabled rename options — so do not put a descriptive label line before a rename field. Put the full description in the placeholder instead (for example "Rename Voice 3", "Rename Channel 29", "Rename selected context"), and let the converted item read "Edit Rename Voice 3: <current text>...". With a mouse the same placeholder shows as grey text in the field.
- **Custom dialogue overlays do not work.** A plugin-built Rack-widget dialogue opened from a menu action appears on screen but RackAccess focus never enters it: for VoiceOver users nothing happens. Text entry must live in menu text fields, which RackAccess presents through its own prompt. Do not build rename/edit flows as custom overlay widgets.
- **Commit must survive both application paths.** In Rack's native menu the user types and presses Enter (`onSelectKey`). RackAccess's prompt instead applies the result by calling `TextField::setText()`, which fires a change event (`onChange`) and never synthesises Enter — an Enter-only commit handler silently drops RackAccess edits while appearing to succeed. Reliable pattern: the field records pending text on every `onChange` (module-side pending state plus a `rack::WeakPtr` to the field); Enter commits immediately and clears pending; Escape clears pending without committing; the module widget's `step()` commits any remaining pending text once the field has been destroyed (`WeakPtr` null). Pending data lives in the module, never dereferences the dead field, and committing an unchanged value is a no-op in the commit helper.
- **Renaming guidance:** sanitise names (strip control characters, trim, cap length); apply them live to selector quantities, status text, and port names via `getInputInfo()/getOutputInfo()->name` (place custom names consistently — after the description for channel ports, for example "Channel 29 direct left output: Kick", or before it where the module's existing naming convention puts the voice first); store names additively in patch JSON so older builds ignore them; clear on module Reset; an empty entry restores default naming. Menu check items for membership-style assignment (for example channel groups) use the rightText checkmark, which RackAccess surfaces as checked state.

## Shortcut workflow emulation

Do **not** expect a virack-style global shortcut layer in VCV Rack. Rack Access has its own keyboard model, and VCV modules should fit it.

Best emulation strategy:
1. Map editing to standard Rack controls.
2. Let Rack Access handle navigation/value changes/menus.
3. Add module menu actions for bulk operations.
4. Only add custom widget key handling as optional enhancement when focused.

Example mapping:

| Desired action | Rack Access-friendly implementation |
|---|---|
| Move between fields | Tab / Shift+Tab |
| Change step | `Step` param + arrows/Page/Home/End |
| Change track | `Track` param |
| Edit note | `Note` param + arrows/F2 |
| Toggle gate | `Gate` switch + Enter/Space |
| Edit velocity | `Velocity` param |
| Clear value | Delete/Backspace |
| Bulk clear/copy/paste | Module menu or buttons |
| Undo/redo | Standard Rack undo/redo |

## Tracker-specific guidance

For a VCV tracker:
- Prefer **Tracker Lite / focused-cell** design over a full dense grid-only editor.
- Expose `Pattern`, `Track`, `Step`, `Note`, `Gate`, `Velocity`, `Length`, `Run` as standard params — in that neighbourhood, with a status text field after the selectors (see Focused-cell editors above).
- Distinguish the three lengths by name: *Pattern length* (structure), *Global gate length* (transport), *Selected step gate length* (per-step alias). Never let three controls share the word "Length" undifferentiated.
- Expose clock/reset and per-track outputs as standard ports, with utility outputs (End of Pattern, Run Gate, Step Trigger, Clock Out) grouped at the end.
- Put Clear/Copy/Paste/Randomize/Export/Import in module menu.
- Keep visual grid as display/secondary aid. If a bar grid of gate buttons exists, it tabs *after* the focused-step details, and its buttons announce their track/bar/step context (names updated on selection change) — remembering that toggling a grid button re-points the focused editor must be documented where users will meet it.
- If adding custom key shortcuts, make them optional and only when widget has focus; never the only accessible path.

## Testing checklist

When testing a module for Rack Access friendliness:

- [ ] Can I reach every important control with Tab/Shift+Tab?
- [ ] Does every param have a clear name and value?
- [ ] Do arrows/Page/Home/End/F2 behave sensibly?
- [ ] Can I operate switches/buttons with Enter/Space?
- [ ] Are all inputs/outputs clearly labeled?
- [ ] Can I connect/disconnect cables using Rack Access port workflow?
- [ ] Are module menu actions available for bulk operations?
- [ ] Does every menu text entry commit on BOTH paths: Enter in the Rack-native menu, and the RackAccess Edit prompt (text applied via change event and committed by the module once the field is gone)? Is the field's description carried by its placeholder, with no dimmed label line suggesting a dead end?
- [ ] Can I undo/redo important edits?
- [ ] Is there any feature that requires mouse-only or custom hidden gestures?
- [ ] If there’s a custom grid/display, is there a standard-control fallback?
- [ ] Does the tab order in code match the documented tab order list, group by group — checking **both** orders: RackAccess panel-position order (reconstruct centre-y bands then centre-x from every widget `Vec`, including loops) and native widget add order, with the two aligned band by band?
- [ ] Duplicate-position scan: does any two widgets share the same `Vec` centre (one visually obscuring the other), and does any non-step control row fall between step-grid rows in panel-sort order (grid rows must be adjacent, with nothing between them)? Include non-tabbable display widgets (a display sharing a tabbable control's origin buries it visually), and near-collisions whose centres are closer than one widget footprint.
- [ ] Bounds scan: does every widget (including screws, placed from `box.size.y` on non-standard heights, never a fixed 380) fit within the SVG viewBox by centre ± half widget size, and how much dead panel area (empty bands, oversized width) remains unspent that re-banding could use? Are row pitches comfortably above the tallest widget height in the row (knob 28.35 px, port 23.7 px, CKSS 20.64 px verified), so band membership is not span-sensitive?
- [ ] Do focused-editor selectors cover every channel/part/voice they claim to edit (including expander channels), and is the tabbable count (widgeted params + ports + status fields) recorded separately from total param IDs where hidden backing parameters exist?
- [ ] Are performance/global controls (volume, master level/tune, crossfader, octave) and every focused-editor selector reached early (transport/first bands), never buried in a bottom row or far-right column? Is the Main/master output first in the outputs row and Clock input immediately after Gate in the inputs row, with tempo division tabbed immediately after its tempo clock input?
- [ ] Are selectors immediately followed by a status readout and then the details those selectors choose? Can I edit the selected cell without tabbing through a button grid?
- [ ] Do editor announcements identify which part/voice/track/step they belong to (names or preceding status field)?
- [ ] Does every CV sit by the same rule (after its parent, or in one consistent CV block), and do overridden knobs announce effective values or a documented limitation?
- [ ] Are all quantities real-unit (dB, %, Hz, beats, note/pattern names), with centre positions reachable exactly (snap epsilon) including by 7-bit MIDI steps?
- [ ] Do new params/inputs/outputs append at enum ends with defaults preserving old-patch behaviour, and do doc counts (params/inputs/outputs) match the tables arithmetically?
- [ ] Do SVG panel labels match current widget coordinates, and does the panel grow rather than shrink controls?
- [ ] On patch load with a non-first selection saved, does the focused editor load without writing one cell's values into another (tracker reset check)?
- [ ] Is any state trapped in canvas-drawn text, colours, or lights with no named param/port/text-field equivalent?

## Notes for AIs

When generating or modifying VCV Rack module code:
- Prefer standard Rack widgets and params over custom-only interaction.
- Do not hide core editable state in internal widget-only data structures without exposing controls.
- Name params/ports explicitly, with real-unit quantities (see Real-unit quantities).
- Preserve panel order intentionally — and remember there are two tab orders: RackAccess follows panel position (`sortByPanel` centre-y bands, then centre-x), native Rack follows widget add order, and neither is enum order. Align panel bands and add order band by band, and reconstruct the panel-sort list from `Vec` positions before claiming any group is contiguous. Read an existing module's widget constructor before redesigning its order.
- Never renumber or repurpose IDs. Append new ones at enum ends with behaviour-preserving defaults.
- Add module menu actions for bulk operations, wrapped in one undo action each; keep continuous sync/programmatic updates out of history.
- Make edits undoable.
- If the user asks for an accessible tracker/sequencer, default to the focused-cell pattern unless they explicitly request a custom grid-only design.
- Treat Rack Access compatibility as a first-class constraint, not a post-hoc patch.
- Before calling a design build-ready, run the documentation arithmetic: tab-order list vs widget adds, parameter/port counts vs tables, defaults per type, and the state-clearing table. Most late defects found in reviews were documentation contradictions, not code mistakes.
- Verify with a fresh compile and scripted consistency checks (table counts, preset/file mapping, duplicate widget adds). The user validates in Rack/VoiceOver at the end of the cycle; do not claim runtime behaviour you have not observed.
