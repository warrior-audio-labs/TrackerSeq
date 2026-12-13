# AGENTS.md - Tracker Seq

## Project

- **Name:** Tracker Seq (`TrackerSeq`)
- **Type:** VCV Rack 2 plugin (C++)
- **Folder:** `/Users/studiomac/Documents/open code projects/tracker seq project`
- **Purpose:** Rack Access-friendly tracker sequencer (Tracker Lite v1).
- **Developer/Author:** Warrior Audio Labs

## Key docs

- `VCV_TRACKER_LITE_SPEC.md` - main spec (decisions recorded).
- `Designing for Rec Access.md` - Rack Access-friendly design guidance.
- `STATUS.md` - current status and next tasks.

## Build

```bash
cd "/Users/studiomac/Documents/open code projects/tracker seq project"
make -j4
```

SDK: `deps/sdk/Rack-SDK` symlink to `/Users/studiomac/Documents/open code projects/music software modular/deps/vcv-sdk/Rack-SDK`.

## Rules

- Keep changes local (no remote pushes).
- Prefer Rack Access-friendly standard controls/ports/menus over custom-only UI.
- Keep edits small and build after meaningful changes.
- Do not break existing build behavior.

## Packaging (this project)

- Do **not** package as `.pkg` and do **not** use virack build numbering.
- Package as a **VCV Rack plugin** (VCV plugin format / `make dist` output) only when the user gives explicit permission.
- Test build output location: `/Users/studiomac/Desktop/test builds/mac/tracker seq`
- No build numbers in filenames.
- The user installs test builds themselves. Do not install into Rack automatically.
