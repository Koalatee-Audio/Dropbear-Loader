# Technical reference

Implementation and behavior notes for maintainers. The user-facing guide is in
[`README.md`](../README.md).

## Signal flow

### SPLIT

```text
input -> gate -> input gain -> [after input gain, after IN meter: Global Pre FX] -> split mode (BW2 / LR2 / LR4)
  +-- LP(low)  -> [Block Pre FX] -> drive -> NAM -> match -> EQ -> band limit -> [Block Post FX] -> out level --+
  +-- HP(low) -> LP(high) -> [Block Pre FX] -> drive -> NAM -> match -> EQ -> band limit -> [Block Post FX] -> out level --+-> mix -> widen tap -> [Global Post FX, wet-only] -> IR A/B blend -> trim -> output gain -> fold
  +-- HP(low) -> HP(high) -> [Block Pre FX] -> drive -> NAM -> match -> EQ -> band limit -> [Block Post FX] -> out level --+
```

### AMP

```text
input -> gate -> input gain -> [Global Pre FX] -> +-> LEFT   -> [Block Pre FX] -> drive -> NAM -> match -> EQ -> [Block Post FX] -> out level -> widen 1/2 -> [Global Post FX, wet-only] -> IR -> OUT 1 / L
                              +-> CENTER -> [Block Pre FX] -> drive -> NAM -> match -> EQ -> [Block Post FX] -> out level -> no widen -> [Global Post FX, wet-only] -> IR -> folded into L/R x0.5 (3 amps)
                              +-> RIGHT  -> [Block Pre FX] -> drive -> NAM -> match -> EQ -> [Block Post FX] -> out level -> widen full -> [Global Post FX, wet-only] -> IR -> OUT 2 / R
  1 amp uses a single block copied to L/R; 2 amps use LEFT/RIGHT; 3 amps fold CENTER into both sides.
  Final stage (both topologies): folded L/R -> reverb IR (mono per side or true-stereo 2x2) -> HP/LP -> REVERB MATCH gain (or unity) -> IR TRIM -> dB send -> dry + wet -> OUT 1/2
```

With either stereo toggle enabled in SPLIT, or with one AMP, the whole chain is
instantiated once per side. The input toggle decides whether the host's first
two channels feed those sides separately (a mono source is duplicated); the
output toggle decides whether the two processed sides reach outputs 1 and 2
separately. Stereo input locks output to stereo. With both toggles off,
connected inputs are summed and the single result is copied to every output,
as in the original mono path.

The full processing order is drawn in
[`signal-chain.svg`](signal-chain.svg).

## Topology and panel behavior

- The icon-only **SPLIT/AMP** selector sits immediately before the **1/2/3**
  selector. **AMP** is on the left and **SPLIT** on the right; AMP is the default
  for new instances.
- In SPLIT mode the count selector reads **1 BAND / 2 BANDS / 3 BANDS**:
  - **1 BAND** shows a single **FULL RANGE** panel and bypasses the splitter.
  - **2 BANDS** splits once at **Low Split**; the panels are LOW and **MID +
    HIGH**.
  - **3 BANDS** uses both crossovers and all three panels.
- In AMP mode the same selector reads **1 AMP / 2 AMPS / 3 AMPS**. Active panel
  headers become **CENTER**, **LEFT/RIGHT** or **LEFT/CENTER/RIGHT**. The
  crossovers and **BAND LIMIT** are disabled because every block is full range.
- Inactive panels read **DISABLED** on a neutral grey header. Their models are
  not processed and all of their controls are disabled.
- Dialog titles keep the active block's role name.
- Two-amp mode forces stereo output: amp 1 goes to output 1, amp 2 to output 2.
  Three-amp mode keeps three internal L/C/R paths and folds the centre into both
  stereo outputs at -6 dB (0.5 per side); there is no output 3.
- AMP mode enters with **INPUT MONO** so every amp receives the same full-range
  source. Enabling stereo input feeds left / centre-sum / right instead.
- The footer's **BAND SPLIT** group chooses **BW2** (12 dB/oct Butterworth,
  natural +3 dB crossover lift), **LR2** (12 dB/oct, flat sum when the high side
  is inverted), or **LR4** (24 dB/oct flat split, default). **BAND LIMIT** is a
  separate toggle immediately to its right, rather than a segment of either
  footer group.
- **Band Limit** reapplies each band's own split filter after the model. It
  steepens the band edges and removes harmonics generated outside the band
  before the shared IR. Because the split filters are applied twice,
  alignment-specific compensation bells restore the chosen alignment's summed
  response: **+3 dB** for BW2 and **+6.2 dB** for LR2/LR4.

### Mono-input widening

With **INPUT MONO** and two processed paths, the **OUTPUT** split button adds a
widen segment and a click-to-type **5–15 ms** delay immediately before the
shared IRs. Mode, widen and delay share one tied control:

- left segment: MONO/STEREO
- middle expand-width glyph: enable widening
- right segment: type an exact delay value

The field shows a `ms` suffix, never changes on drag, and uses the blue accent
while widening is active. SPLIT and 1/2-amp mode delay only the right path.
3-amp mode delays the left path by half, leaves the centre amp undelayed and
delays the right path fully. Widening is disabled while **INPUT** is **STEREO**
and has no effect with a single processed path. It is not reported to the host
as plugin delay compensation because one path always stays undelayed.

## Preset system

The preset strip is in the top header (42 px) and sits slightly taller than the
32 px footer; the old main heading is gone. A new instance opens as **New Preset** with a
clean flag: loading or restoring state does not mark it changed, and `*` only
appears for real edits. The flag clears when a value returns to its saved state.

The previous arrow, single-row browser button and next arrow form one grouped
segmented control centred on the editor, with blue enabled arrows and a
regular-weight name. Plain **new / save / save-as** icons sit immediately to its
left and **reset / rename / trash** to its right, each group with the same 10 px
gutter and 3 px spacing, so the selector stays centred. They use Remix Icon's
`file-add`, `save-3`, `file-copy`, `arrow-go-back`, `pencil` and `delete-bin`
glyphs in 20 px square icon buttons that grey out when disabled.

- Clicking the name opens the browser popup. Clicking a preset row loads it
  immediately and closes the popup; clicking outside the panel closes it too.
  The browser closes before the discard-changes confirmation, so cancelling
  leaves the editor visible and the browser can be reopened. There is no
  separate highlight-then-load step.
- **Save** overwrites the loaded preset. For **New Preset** it opens the same
  naming dialog used by Save As, but starts with an empty name.
- The copy icon is **Save As**. It writes current, possibly edited settings
  under a new name in an existing folder and makes that preset active. The
  dialog has a preset-name field, a **Folder** label and a pick-list of existing
  folders; the highlighted row is the selection. There is no free-text folder
  entry, so a non-existent folder cannot be entered. The root is labelled
  **All Presets**, matching the browser, and is always the default selection.
  It does not create folders; use the folder-add row first. Names may be up to
  255 Unicode code points. Invalid names are rejected inline and the dialog
  stays open. An existing target name asks before being overwritten.
- The header **New** starts a factory-fresh, unnamed preset: every parameter
  returns to its default, all models and IRs are unloaded, the loaded identity
  is cleared and the preset is clean. It replays a state chunk captured at
  construction, before any host restore. With unsaved changes it asks the same
  discard confirmation as switching presets, and is disabled at a clean,
  unmodified **New Preset**.
- The header **Reset** discards unsaved edits by reloading the loaded preset's
  `.dlpreset` file. It is enabled only while the preset is modified (`*`) and
  asks the same discard confirmation. The header **Rename** pencil opens the
  same rename dialog as a browser row for the loaded preset; it is disabled for
  **New Preset**.
- The pencil on a preset row opens a rename dialog. It moves the preset to a new
  name in the same folder and updates the loaded identity without touching
  settings or state. The dialog labels the root folder **All Presets**. The
  pencil and trash on a folder row rename or delete that folder; renaming moves
  its preset files, and deleting removes everything in it. A preset's folder and
  name come from its file path, not from data stored inside the `.dlpreset` file.
- Each preset row has a trash icon that deletes the preset after confirmation,
  and the header **Trash** deletes the loaded preset. Confirmation warns when
  the target is the loaded preset with unsaved changes.
- The popup has folder and preset columns. Both scroll with the mouse wheel and
  have visible, clickable/draggable scrollbars. **All Presets** is the first
  folder-list item and lists every saved preset, prefixing names with their
  folder when needed. It and the final folder-add row use a darker button-off
  background. The folder-add row uses Remix Icon's `folder-add` glyph and
  selects the new folder after creation.
- Presets are shared by APP and VST3 under `<dataRoot>/Presets`
  (`Documents\Dropbear Loader\Presets` by default on Windows), with one
  `.dlpreset` file per preset. The arrows step only through the loaded preset's
  folder and are disabled when it has no sibling.
  Confirmation dialogs guard leaving a changed preset, starting a new preset,
  resetting a changed preset, deleting a preset and deleting a folder.

## User library

The library is an optional managed store for imported NAM models and IR WAVs.
Files can still be loaded from anywhere; importing copies them into the
library so they are easy to find and can travel with presets.

- **Data root**: one configurable folder shared with presets. Default on
  Windows: `Documents\Dropbear Loader`. It is machine configuration, stored in
  `%LOCALAPPDATA%\Dropbear Loader\settings.json` (`dataRoot`, with a legacy
  `libraryRoot` fallback, and `lastImportDir`), not in preset state. The
  library browser has **SET FOLDER**, and the installer offers the same choice.
- **Layout**:
  ```
  <dataRoot>/Presets/<Folder>/<Preset>.dlpreset
  <dataRoot>/Models/<readable>-<hash16>.nam
  <dataRoot>/Cab IRs/<readable>-<hash16>.wav
  <dataRoot>/Reverb IRs/<readable>-<hash16>.wav
  <dataRoot>/library.json
  ```
- **Naming**: `<readable name>-<16 hex hash>.<ext>`. The physical filename never
  changes after import: presets store absolute paths, so renaming on disk would
  break them. Editable display names live in `library.json`.
- **Identity**: the full SHA-256 of the file bytes. Importing the same bytes
  again reports a duplicate instead of storing a second copy.
- **Tags**: `modelType` (Head / Full Rig), `instrument` (Guitar / Bass / Other),
  `gearType` and `toneType` (NAM metadata values), plus the IR role
  (Cab / Reverb). Tags are edited in the Details popup; changing the IR
  role moves the file between the two IR folders (presets resolve by hash).
- **Metadata**: NAM files are JSON with an optional `metadata` object near the
  end (`name`, `gear_type`, `tone_type`, ...). Import reads only the last
  512 KB, brace-matches the object and parses it, so weights are never parsed
  twice. `amp_cab` / `amp_pedal_cab` suggest Full Rig, `amp` / `pedal_amp` /
  `preamp` suggest Head. There is no instrument field, so that tag is manual.
- **Index**: `library.json` is a cache, keyed by schema version. Paths are
  stored relative to the root so moving the root does not invalidate it. A
  missing/corrupt index triggers a background rescan; the filesystem is the
  source of truth.
- **Index schema changes**: the file carries a top-level `schemaVersion`
  (`LibraryIndex::kSchemaVersion`, currently 1) and `Load` accepts exactly that
  version; anything else rejects the whole file and the session clears the index
  and rescans. Per-entry parsing tolerates missing and unknown fields, so
  additive changes need no version bump. There is no migration path yet, and
  display names, tags, favourites, IR role and timestamps live only in
  `library.json`, so a rescan cannot rebuild them. Any version bump must ship
  its migration (or an explicit decision to reset that metadata) in the same
  change: once a new build saves, the old file is overwritten and the old
  metadata is unrecoverable. Tracked in
  [issue #5](https://github.com/Koalatee-Audio/Dropbear-Loader/issues/5).
- **Import**: single file, multi-select (Win32 dialog) or a folder scanned
  recursively. The worker streams each file through SHA-256 while copying to a
  temp file in the destination, validates the content lightly (NAM starts with
  `{`; WAV has a RIFF/WAVE header), then renames atomically. Cancelling removes
  the temp file. `.nam` goes to `Models/`; `.wav` goes to the IR folder selected
  by role.
- **Worker**: one owned thread per plugin instance, with atomic progress and a
  mutex-protected completed-result slot. The UI thread owns the index and
  commits finished items from `OnIdle()`; the audio thread is never involved.
- **Browser**: opened from the header **LIBRARY** button and sized to most of
  the editor. A search field and filter chips cover kind/favourites,
  instrument, model type, gear type and tone type; the kind filter is a single
  choice and the other filters are disabled when they cannot match it. Actions:
  Import File(s), Import Folder, Rescan, Set Folder, Rename,
  Favourite, Details, Delete (row icons) and Remove Duplicates. Deleting warns
  that presets may reference the file; removing duplicates keeps the indexed
  copy.
- **Details editor**: a separate modal with one option list per field
  (instrument, model type, gear, tone, IR role, each with a `(none)` entry).
  It is type-aware (models get the amp fields, cab IRs get instrument + role,
  reverb IRs get role) and is reused as the pre-import tag editor. Edits are
  staged and applied with **Save**.
- **Pick mode**: the NAM, IR A/B, reverb IR and IR Reverb pedal load buttons open
  the same browser filtered to the right file type and IR role. Choosing a row
  returns the absolute path to the existing staging function; **BROWSE FILES...**
  keeps the native dialog available.

## Model loading and gain matching

- Each band's model button turns blue and shows the loaded filename, or stays
  dark with **LOAD NAM MODEL** when empty. Clicking opens the file dialog in the
  loaded model's folder, or the last dialog folder when the slot is empty.
- The **<** and **>** buttons load the previous or next `.nam` file in the
  loaded model's folder, wrapping around. They are disabled when the band is
  inactive, has no model, or the folder has only one `.nam` file.
- The trashcan icon between the strip and the settings cog unloads the
  model. The cog opens that model's settings once a model is loaded; the
  per-block **FULL/LITE** selector is gone. Model size is one global switch
  (**NAM MODE** **FULL/LITE** in the footer) shared by all three blocks, so a
  preset can never be partly LITE. The status line under the button shows gain-match
  status plus **LITE** and **NO IR** as applicable.
- NAM capture-level metadata is not used. Input level is staged with each
  band's **Drive** and **Out Level**; use the footer's **NAM** output match
  switch with the gain and output controls to set the final level.
- **Drive** is ±24 dB into that band's NAM model, smoothed to avoid zipper
  noise. NAM Gain Match is measured before this gain, so Drive deliberately
  changes how hard the model is driven. **Out Level** is applied after the
  model, match, EQ and band limit, just before the bands are summed.
- Automatic model output gain matching (**NAM** in the footer's **OUTPUT MATCH**
  group, on by default) runs a short built-in training-style sweep through a
  private copy of the model: 20 Hz to 20 kHz, 3 s, at the plugin's -12 dBFS RMS
  gain-match reference. The measured gain is stored as a fixed post-model gain,
  so the audio thread does no level tracking. The result is clamped to ±30 dB
  and shown in the band's status line.
- The old model keeps playing during the sweep. The new file and its measured
  gain are staged together in one audio block, so there is no unnormalized
  first block.
- Loading several files in quick succession cancels stale measurements instead
  of applying later results.
- Reloading a model, switching model size, or changing the sample rate re-runs
  the match.

## Tone EQ, band limit and compressor

- Per-model three-band tone EQ: low shelf at 120 Hz, bell at 1.2 kHz and high
  shelf at 5 kHz, each ±15 dB. Click a band's NAM settings cog to edit **EQ
  LOW** / **EQ MID** / **EQ HIGH**. All gains start at 0 dB, which is
  transparent; there is no separate EQ bypass.
- **Band Limit** is on by default in the footer. In three-band mode it applies
  low-pass to LOW, high-pass→low-pass to MID and high-pass to HIGH. In two-band
  mode it applies low-pass and high-pass at the low crossover. One-band mode
  applies no filter. Compensation bells restore the chosen alignment's summed
  response as described above.
- The compressor is now the **Compressor** effect, a node you add to a block's
  **POST FX** (or any other) chain from the FX pedal board (see "Effect chains").
  There is no separate POST COMP button, parameter or dialog any more; the
  controls live on the pedal. Chains start empty and disabled, so no compressor
  runs until you add one.
- The compressor sits after the model, match, EQ and band limit, but before the
  band level and sum, so each band can be tamed independently before the shared
  IR. The detector is a 10 ms RMS follower with dB-domain attack/release
  ballistics and a 6 dB soft knee.
- **Amount** is the coupled one-knob control. It moves the threshold from -6 dB
  down to -36 dB and raises makeup gain to hold a -18 dBFS RMS signal within
  roughly 0.7 dB across the sweep. It behaves the same at any **Mix** setting.
  Makeup is limited to +18 dB and only applied to the wet path.
- Pedal defaults are 4:1, 3 ms attack, 600 ms release and 100 % wet. **Amount**
  defaults to 60 %, putting the threshold near -24 dB with about +4.5 dB
  makeup, a useful starting point for tightening the low end of a five-string
  bass.

## Shared IRs and final reverb

- Two shared cabinet IR slots sit after the block mix. In mono routing a single
  **MIX** knob crossfades IR A and IR B for the whole signal. Stereo routing
  shows **L MIX** and **R MIX**; three-amp mode also adds **C MIX** for the
  centre amp. On first entry to multi-amp mode, mixes default to A for amp 1/L,
  B for amp 2/R and an even A/B blend for the centre; later edits are preserved.
- Each slot has an **IR A dB** / **IR B dB** trim (±24 dB) applied after IR Gain
  Match, useful when matching is off or a capture needs manual correction.
- Slot buttons turn blue and show the loaded filename, or stay dark with **LOAD
  IR A** / **LOAD IR B**. The arrow buttons load the previous or next `.wav` in
  the same folder, wrapping around, and are disabled until the slot has an IR
  and the folder has more than one `.wav`. The trashcan unloads the slot.
  Clicking a loaded slot's button opens the file dialog in that IR's folder.
- With only one slot loaded, that IR runs at full level regardless of the mix.
  Both loaded IRs keep processing while a mix moves, so convolution state stays
  continuous. The stage is always active when an IR is loaded; the per-block
  **Bypass IR** flag routes that block around it.
- Automatic cabinet IR matching (**CAB** in the footer's **OUTPUT MATCH**
  group, on by default) uses the same offline sweep to measure each IR's gain
  and apply a fixed correction so its output matches its input (unity), clamped
  to ±30 dB. The previous IR stays audible until the sweep finishes; the new IR
  and its gain are swapped in together. The label shows `gain matching...`, then
  the measured correction (for example `match -4.2 dB`). It applies only to IR
  A/B, not to the reverb IR.
- **CAB** and **ROOM** now share one row: the cabinet IR panel takes the left
  two thirds (dials on the left, the two stacked IR loaders on the right) and the
  final **ROOM** reverb takes the right third (a 2×2 dial grid above one IR row).
  The **ROOM** block still runs after the output fold, so it sees the finished
  stereo pair just before the host outputs and output meter. Load a mono or
  stereo `.wav` with **ROOM REVERB IR**; the filename turns blue when loaded.
- The IR A/B mix dials share one centred three-slot span inside the CAB panel:
  **MIX** alone in mono routing, a centred **L MIX** / **R MIX** pair in stereo
  or two-amp routing, and **L MIX** / **C MIX** / **R MIX** in three-amp routing.
  A single loaded IR always runs at full level, so the dials are disabled until
  both slots hold an IR.
- A mono reverb IR runs independently on L and R. A stereo IR is a true stereo
  2×2 reverb: each final input feeds both IR outputs through its own convolution
  state, and matching outputs are summed. The status line marks stereo files
  with `STEREO`. Arrows step through other `.wav` files in the same folder and
  the trashcan unloads it. The file is staged to every internal path.
- **REVERB** is a separate toggle in the footer's **OUTPUT MATCH** group, on by
  default. It measures the reverb IR even while off, so switching it back on is
  immediate. ON applies the measured gain; OFF uses raw unity gain. **IR TRIM**
  and **REVERB OUT** remain active either way. The status line shows `MATCH OFF`,
  `matching...`, `match +x.x dB`, and the trim value.
- Reverb matching drives private per-channel copies of the IR with deterministic,
  decorrelated L/R pink-noise-like references at -12 dBFS RMS for 3 s, plus a
  fixed 8 s of silence so the full tail is always included. Mono IRs process L
  and R independently; stereo IRs use the full true-stereo 2×2 matrix. The
  measurement uses ITU-R BS.1770 K-weighted, gated loudness; stereo channels
  are combined as power (`L² + R²`), never a sample sum that could cancel. The
  target is the reference loudness minus 12 LU, with the correction clamped to
  ±24 dB and reduced further when a 4× interpolated
  sample peak would exceed -1 dBTP. Silent or invalid measurements are rejected.
  The gain is runtime-only: it is recomputed on IR path/load-counter, sample-rate
  and mono/stereo changes, never stored in state.
- **REVERB OUT** is a wet send in dB, from -60 dB (effectively off) to +12 dB,
  default 0 dB. Dry is never attenuated; at 0 dB the matched wet signal targets
  12 LU below dry. Convolution keeps running at -60 dB so moving the control
  does not reset its tail. **IR TRIM** is a ±24 dB manual correction applied
  after the reverb output match and before the send, default 0 dB. **HIGH PASS**
  (20–5000 Hz) and **LOW PASS** (500–20000 Hz) shape the convolution output and
  are fully open at their defaults (20 Hz / 20 kHz); they are tone controls
  after the measured match, not part of the measurement. All four reverb dials
  are disabled when no IR is loaded. The parameter's display name was renamed
  from `Reverb Level` to `Reverb Out`; the parameter ID and state slot are
  unchanged, so presets and host automation keep working.
- NAM models and the two shared cabinet IR slots must be mono. The final reverb
  block accepts mono or stereo WAV IRs; other stereo WAV IR files are rejected
  with an error dialog. Routing stereo comes from the plugin's input/output
  toggles or multi-amp mode, not from stereo NAM files.
- Cabinet IRs are parsed on the UI thread when CAB output matching is off, or by
  the matching thread when it is on. The reverb IR is always parsed and measured
  on the matching thread. Either way it is swapped into the audio thread in
  `NamChain::ApplyStaging()`; the audio thread never blocks waiting for a load.

## Auto level

The small magic-wand icon beside a section's dB value readout re-measures
that section offline and sets its output dial to the normalized value: the dial
position at which the section plays its default volume. It is designed to
compose with the footer's **OUTPUT MATCH** switches: matches normalise each
loaded file once, auto level re-normalises the knob tweaks on top.

- Buttons: one per block next to **OUT LEVEL**, one next to **IR OUT**, one
  next to **REVERB OUT**, one next to the main **OUTPUT** and one beside the
  **FX OUT** readout in the pedal-board popup header. A running measurement
  lights the button blue and disables it until the result lands.
  A band button is disabled while its panel is inactive; the IR button waits
  for pending A/B matches, the reverb button for a pending reverb match, the
  OUTPUT button for any pending model/IR match, and the FX-chain button is only
  available while its popup is open.
- Clicks capture a frozen `AutoLevelSnapshot` (routing, every dial, loaded
  paths and published match gains) and queue a job on the existing match
  thread. A second click supersedes the running job via a per-slot generation
  counter; the loser stops without touching published state. The finished
  value is applied on the UI thread from `OnIdle()` through
  `SetParameterValue()` and marks the preset dirty.
- **OUT LEVEL**: renders the training sweep twice through a private copy of
  the block (drive, model, NAM match gain, NAM EQ, band limit; effect-chain
  nodes are intentionally not modelled offline),
  once with the current settings and once with the block defaults (Drive 0 dB,
  flat EQ, comp off but its parameters kept, exactly like the audio path's
  disabled state). OUT LEVEL lands on the absolute value that restores the
  block's default volume, so unchanged settings snap the dial to 0.0 dB and
  anything that made the block louder lands it at a negative value. Snapped to
  the 0.1 dB dial grid, correction clamped to ±24 dB.
- **IR OUT**: renders the sweep twice through private copies of the loaded IR
  convolutions, with current IR IN / blend / slot trims versus the defaults
  (IR IN 0 dB, the factory mix parameters for the active routing, 0 dB slot
  trims). Per-path blends are folded like the output stage (including the
  three-amp centre fold), so one number covers stereo and multi-amp routing.
  IR OUT lands on the absolute default-volume value, snapped to the dial grid
  and clamped to ±24 dB.
- **REVERB OUT**: renders the decorrelated stereo pink-noise reference plus
  the fixed 8 s tail twice through private per-channel copies of the wet path
  (reverb IR, HP/LP, output-match gain, trim), with the current IR TRIM / HIGH
  PASS / LOW PASS versus the defaults (0 dB trim, fully open filters). Each
  true-stereo matrix output passes through its own HP/LP pair exactly once. The
  gated-loudness difference lands REVERB OUT on the absolute value that restores
  the default wet send, so unchanged settings snap the dial to 0.0 dB. Snapped
  to the dial grid, correction clamped to ±24 dB.
- **OUTPUT**: renders the whole chain once with private per-path copies of
  every stage (splitter, per-block model + match + EQ + comp + level, mute/solo
  fades, widening, the shared IR stage including IR OUT, the output fold at
  unity OUTPUT gain, and the reverb send), using 3 s of decorrelated stereo
  pink noise plus a tail (8 s when a reverb IR is loaded, else 0.25 s). Input
  routing mirrors the audio path: mono mode averages and duplicates the source,
  stereo mode preserves L/R, and three-amp mode inserts its centre average.
  The pink reference is scaled so its sample peak reaches the IN meter's -12
  dBFS target, which reproduces material peaking in the meter's ideal band
  without sampling live input; the non-linear captures then run at the level
  such material drives them to, rather than the fixed -12 dBFS RMS match
  reference. Every rendered sample, including the full reverb tail, contributes
  to the output power; that total-response energy is compared against the 3 s
  reference's power after the same mono/stereo routing seen by the IN meter,
  and OUTPUT is set to cancel the chain's broadband RMS gain. Feeding -12 dBFS
  material therefore leaves the OUT meter back around -12 dBFS, roughly the IN
  meter's reading when INPUT is at 0 dB. INPUT itself
  is excluded and is never absorbed into the correction. Mute/solo is honoured,
  so the measurement covers the currently audible chain. Power is used rather
  than gated loudness so the dial follows the same RMS reference as the NAM and
  CAB sweep matches instead of chasing the K-weighted spectral shaping of cabs
  and EQ. This target is absolute, not relative to the current dial; the gate
  sits before INPUT and is not part of the measurement. Snapped to the dial
  grid and clamped to the ±48 dB dial range.
- **FX OUT**: renders the decorrelated stereo pink-noise reference plus the
  fixed 8 s tail twice through a private copy of the pedal board's effect chain
  - once with the chain running and once with it bypassed (dry) - and sets the
  chain's output gain from the gated-loudness difference, so a chain that adds
  energy lands at a negative dB value and an unchanged chain snaps back to
  0.0 dB. The long tail means time-based effects (delays, reverbs) are counted
  in full instead of being cut off, and gated loudness keeps a long decay from
  inflating the measured level. Unlike the other renders this one does model
  the FX nodes offline; IR Reverb nodes are transparent because no WAV is
  decoded into the private copy. The result is applied to the chain
  description (no `EParam`) via `SetFxChainOutputGain()`, snapped to the 0.1 dB
  grid and clamped to ±24 dB.
- Band and IR measurements use the same mono sweep and 0.25 s tail as
  `DspUtils::MeasureSweepGain`; NAM and CAB matching remain mono by nature.
  Reverb and FX-chain auto level use the decorrelated stereo pink reference
  with gated loudness, while the whole-chain measurement uses that stereo
  reference with broadband power so it follows the meters' RMS reference.
  Failures (a model or IR that cannot be re-loaded, an ungated loudness) show
  the shared error dialog and leave the dial untouched.

## Meters and gate

- **INPUT** and **OUTPUT** both span -48 to +48 dB in 0.1 dB steps, so 0 dB is
  the centred detent. Older presets storing INPUT above +48 dB load as +48 dB;
  the parameter IDs are unchanged.
- Meters show L/R bars (mono routing duplicates the same signal on both bars),
  use a -48 to +6 dBFS scale, and highlight -16 to -8 dBFS RMS centred on the
  -12 dBFS gain-match reference. The RMS fill matches the knob rings and the
  held peak line matches the knob dots. `0 dB` is a high-contrast marker and the
  zone above it is muted red. The bottom `-48` label is omitted because it is
  clipped vertically.
- A peak at or above 0 dBFS turns the **IN** or **OUT** label background solid
  red for about 1.5 s, then clears automatically. There are no per-channel clip
  LEDs and no click-to-clear behavior.
- The **IN** meter is measured after the gate and INPUT gain: the signal sent to
  the models. **OUT** is the final post-output-gain, post-reverb level. The IN
  meter no longer draws a gate-threshold line.
- The optional noise gate sits ahead of INPUT gain and the splitter. The
  **THRESHOLD** dial means raw input dBFS. The **GATE** split button toggles it
  on the left; its cog opens **ATTACK**, **CLOSE FADE**, **DETECT SMOOTH**,
  **HOLD** and **HYSTERESIS**.
- Defaults are 1.5 ms attack, 50 ms close fade, 2 ms detector smoothing, 10 ms
  minimum hold and 6 dB hysteresis. A fast peak path opens the gate; a
  peak/RMS hold decides when it may close. Noise spikes do not refresh the
  minimum hold, so palm-muted passages close fully about 50–100 ms after the
  last note peak. Stereo/three-amp paths share one linked detector but keep
  independent gain multipliers.
- Any hiss still audible after the gate closes is the reverb/IR tail.

## State format and compatibility

- Plugin state is a `DBLR`-magic chunk at **version 3** - a clean pre-release
  baseline with **no migration**. It stores a fixed 62-double parameter block,
  three model paths and three IR paths (A, B and the final reverb), followed by
  all 24 effect chains (Global Pre/Post per path and Block Pre/Post per band/path).
- The 62-double block is every `EParams` value, including `kBpm`. The old
  per-band compressor controls were removed entirely (the compressor is now a
  `Compressor` effect node), and effect-chain node parameters are stored inside
  the chain bytes, not in the parameter block.
- Because the project is pre-release with a single user, all earlier development
  chunks (the previous v1–v4 formats) are **rejected**, not migrated. Presets
  must be re-saved from this build; a one-off backup of the old presets lives
  under `.agent/temp/effect-integration/`. Adding or reordering effect types,
  or changing the parameter block, requires a `kStateVersion` bump.
- Only an exact `kStateVersion` match is accepted.
  Wrong magic, unsupported version, wrong parameter count, unknown
  effect type or truncated chunk is ignored: current plugin state is retained
  rather than reset to defaults. `APLG` state and stored preset folder/name
  strings are rejected. Measured reverb gains are never stored and are
  recomputed on load.
- The payload ends with an optional layout tag (`LAYO` magic, parameter count,
  24-chain count). This build writes it and verifies it when present, so a
  mismatched build is rejected instead of silently reinterpreting the chain
  bytes; older v3 chunks and host payloads with trailing data still load.
- After the layout tag, an optional `HASH` section can store (path, SHA-256)
  pairs for referenced files (main models/IRs and chain IR Reverb paths). It is
  versioned, length-prefixed and ignored when malformed or from an unknown
  version, so v3 chunks without it load unchanged. Older builds ignore it as
  trailing data. On restore an existing path wins; a missing path is resolved
  against the library by hash, which keeps presets working after a file rename
  or a library-root change. The section is not part of the preset dirty
  snapshot.
  Effect type ids and enum ids are validated, never clamped into a different
  effect.
- Preset files are capped at 8 MB on read. Names count UTF-16 units (255 max)
  and the full preset path must leave room for the atomic-save temp suffix
  inside Windows' `MAX_PATH`.
- Preset folder/name are not stored in state or `.dlpreset` files. Host state
  restores a plain **New Preset** identity; a loaded preset gets its identity
  from the file path.
- User-facing name and plugin IDs are **Dropbear Loader**, `DBLR` and `KAUD`.
  The state magic matches the plugin ID (`DBLR`), and preset files use
  `.dlpreset` instead of the old AudioPlugin `.apreset`.
- `SHARED_RESOURCES_SUBPATH` is `DropbearLoader`; the preset root is
  `<dataRoot>/Presets` (default `Documents\Dropbear Loader\Presets`) with no
  legacy fallback.

## Threading, staging and latency

- Cabinet gain matching sweeps a private copy of the model or IR on the matching
  thread, so it never interrupts playback. With matching on, old DSP stays
  active during the sweep; new file and measured gain are staged in the same
  audio block with the smoother already settled on that gain.
- Reverb matching also runs on the matching thread, with a private `NamChain`
  and a deterministic loudness measurement. It runs even when `REVERB MATCH` is
  off. The measured gain is published to the audio thread; the toggle only
  chooses between that gain and unity, with trim and send applied after it.
- Cabinet IRs are parsed on the UI thread when CAB output matching is off, or by
  the matching thread when it is on. The reverb IR is always handled by the
  matching thread. The audio thread never blocks waiting for a load.
- A preset or host restore performs no DSP construction or file I/O on the
  caller thread: it parses the chunk, publishes the restored paths and chain
  descriptions, then queues the FX runtime rebuild and the model/IR loads on
  the matching thread. Load counters make a newer user load win over a stale
  restore.
- FX chain edits and NAM model/IR swaps are handed to the audio thread through
  lock-free queues (`FxHandoff.h`): the callback swaps owning pointers only,
  and the replaced DSP is retired to the message thread for destruction. NAM
  FULL/LITE slimming rebuilds the model on the UI thread through a shared model
  snapshot, never in the callback.
- NAM models and IRs whose sample rate differs from the host rate are resampled
  internally. The maximum resampler latency across active model and IR stages
  is reported to the host with `SetLatency()`. Bands are not delayed to match
  the slowest stage.
- The plugin is processed in chunks of up to 512 samples internally, so very
  large host buffer sizes are split automatically.
- Widening is a per-path time offset, not added latency. One reference path
  stays undelayed and the delay is not reported to the host as PDC.
- The standalone app shows **CPU** and **LATENCY** at the left edge of the
  full-width footer, each followed by its value. CPU is the share of
  audio-callback time spent in this plugin's DSP, averaged over about 250 ms.
  Latency is reported DSP resampler delay plus an estimate of the ASIO/device
  buffer round trip (input + output, about two buffers). Buffer size is read
  from the app's `settings.ini` because iPlug2 does not expose the RtAudio
  stream to plugin code. The VST3 has no on-screen readout and reports only the
  DSP resampler delay to the host.

## Effect chains

There is an ordered effect chain for every signal location: Global **Pre** and
**Post** (one per path) and per-block **Pre** and **Post** (one per band/path) -
24 chain instances in total. Placement in the signal flow is fixed (Global Pre
after input gain/IN meter, Global Post wet-only before IR, Block Pre before
drive, Block Post after EQ/band-limit before out level/fade); the *order of
effects inside each chain* is free.

- The framework lives in `EffectChain.h` plus the `effects/` folder. Each effect
  module owns its parameters and DSP: `effects/CompressorEffect.h` (wraps
  `BandCompressor`) and `effects/ConvolutionReverbEffect.h` (streaming FIR
  convolution). Every effect implements the `IEffect` interface
  (`Reset`/`Flush`/`Process`) and `Process()` takes one or more audio signals,
  so a chain can route mono, stereo or parallel paths through any effect.
- `EffectNode` is a `std::variant` of effect parameter structs. `EffectChain`
  pairs the serializable description (`EffectChainDescription`: enabled, node
  list, output gain) with the polymorphic runtime instances. The UI owns the
  descriptions (`mFxDescriptions`), the audio thread owns the runtime graph
  (`mGlobalPre/Post`, `mBlockPre/Post`) exclusively, and edits cross through a
  staged command queue (`FxHandoff.h`): the UI builds replacement chains
  off-thread, the audio thread only swaps owning pointers at the start of the
  callback, and retired DSP is destroyed on the message thread.
  `SyncNodesToRuntime()` rebuilds instances after structural changes (clearing
  DSP state), while `SyncParamsToRuntime()` only refreshes parameter values so
  detector/tail state survives per-block updates.
- All chains start disabled. Available effect types (in `AvailableEffects()`),
  grouped by the pedal-board categories:
  - **Dynamics**: **Compressor** (wraps `BandCompressor`), **Opto Compressor**
    (slow fixed 3:1 leveling with AMOUNT/RELEASE/MIX) and **FET Compressor**
    (INPUT-driven fast peak compression with ATTACK/RELEASE/RATIO/MIX).
  - **Drive**: **Overdrive**, **Distortion**, **Fuzz** (asymmetric clip with a
    sputter **GATE**), **Bass Overdrive**, **Saturation** (TAPE / TUBE / DIODE /
    CONSOLE model selector) and **Bass Saturation**. They share
    `effects/DriveDsp.h`: input gain, shaper, tone low-pass, DC blocker,
    dry/wet mix and output level. Deliberately no oversampling.
  - **Modulation**: **Chorus**, **Phaser** (4/6/8/12 stages), **Tremolo**
    (SINE / TRI / SQUARE shape, MONO / PAN stereo), **Envelope Filter**
    (UP / DOWN), **Bass Chorus** (chorus on the high band only) and **Octaver**
    (granular octave-down voice plus a rectified octave-up voice).
  - **Delay**: **Digital Delay**, **Tempo Digital Delay**, **Analog Delay**
    (darkened repeats), **Tape Delay** (wow plus band-limited repeats) and
    **Slapback**. They share the `SimpleDelayLine` core in
    `DigitalDelayEffect.h`; the variants add a tone filter in the feedback path.
  - **Reverb**: **Reverb** (basic; **MODE** Spring / Hall / Plate / Room /
    Chamber plus a **REVERB** amount added to the dry signal), **IR Reverb**
    (convolution) and **Shimmer** (octave-up stage in the comb feedback, so the
    tail climbs in pitch).
  - **EQ**: **Bass Preamp** (low shelf, mid bell, high shelf, soft clip and
    output trim), **Graphic EQ** (100 Hz / 300 Hz / 1 kHz / 3 kHz / 8 kHz plus
    **LEVEL**).
  **Digital Delay** is a simple stereo/multi-buffer delay with **MIX** (dry/wet), **FEEDBACK** and **TIME** (1–3000 ms). **Tempo Digital Delay** uses the app/host BPM: **MIX** (dry/wet), **FEEDBACK** and **SUBDIVISION** (`1/4, 1/8, 1/8D, 1/8T, 1/16`), with delay time computed from `SetTempo(bpm)` pushed each audio block.
  **IR Reverb** performs genuine streaming FIR convolution from a WAV
  impulse response held in the node's `irPath`; the always-on-screen final Reverb
  IR stage remains a separate post-amp room simulation. An IR Reverb node
  with no IR is fully transparent (dry). IR samples are decoded on the UI
  thread (`ConvolutionIRLoader.h`) into the replacement chain before it is
  handed to the audio thread; the WAV is linearly resampled to the host rate
  when necessary.
- Each `EffectChain` carries a per-chain **FX OUT** gain (dB, -24..+24), applied
  at the end of `EffectChain::Process()` with a short one-pole ramp so dial moves
  do not zipper. A bypassed chain applies no gain. The gain is edited from the
  popup header readout (drag / wheel / click-to-type / double-click reset) and
  can be normalized with its magic-wand button (see **Auto level**).
- Chain state is serialized in v3: per chain `enabled`, output gain (dB), node
  count, then type id + per-effect params (IR Reverb also stores its IR path;
  delay params store ms/levels/subdivision; Basic Reverb stores mode + reverb).
  Effect type ids are stable and append-only: `Compressor = 1`,
  `ConvolutionReverb = 2`, `DigitalDelay = 3`, `TempoDigitalDelay = 4`,
  `BasicReverb = 5`, then the packs: `Overdrive = 6`, `Distortion = 7`,
  `Fuzz = 8`, `BassOverdrive = 9`, `Saturation = 10`, `BassSaturation = 11`,
  `Chorus = 12`, `Phaser = 13`, `Tremolo = 14`, `EnvelopeFilter = 15`,
  `AnalogDelay = 16`, `TapeDelay = 17`, `Slapback = 18`, `Octaver = 19`,
  `BassChorus = 20`, `BassPreamp = 21`, `OptoCompressor = 22`,
  `FetCompressor = 23`, `ShimmerReverb = 24`, `GraphicEq = 25`
  (see `effects/IEffect.h`). There is no
  migration: older chunks are rejected and presets must be re-saved.
- UI: per-block **PRE FX** / **POST FX** and the section-strip **PRE FX** /
  **POST FX** (global chains) split buttons toggle a chain on/off (primary colour
  when active) and their cog
  opens a shared **FX pedal board** (`FxPedalBoardControl.h`). Each effect node is
  drawn as a short guitar-stompbox enclosure - a dark tinted body with near-white
  name/labels drawn directly on the body and pointer knobs, an LED + footswitch
  (node bypass), a bare white trash icon in the top-right corner and bare caret
  icons on the left/right edges for reordering. There is no accent strip or
  separate action row; pedal text uses the shared `UiFont` small-control sizes
  (`UiFont.h`). The header's top-right strip holds the **FX OUT** dB readout and
  its magic auto-level button, left of the close button.
  A single pedal-sized **+** slot (front and end) opens an **ADD EFFECT** modal
  (`FxEffectPickerPopupControl` in `UiEffectPickerPopup.h`), attached as an extra layer
  above the pedal board and laid out like the presets browser: a fixed,
  non-scrolling column of all six categories on the left (Delay / Drive /
  Dynamics / EQ / Modulation / Reverb, alphabetical; empty categories greyed but
  still present) and a scrollable column listing the selected category's effects
  on the right, sorted by display name. Categories and display names live on the
  effect classes; the picker is built from `AvailableEffects()`. The front slot
  inserts at the chain start, the end slot appends. Knobs respond to vertical
  drag, wheel and double-click (reset); the IR Reverb (Convolution Reverb) pedal has a LOAD IR strip. Knob specs that
  carry a choices table (MODEL, STAGES, SHAPE, STEREO, RATIO, DIRECTION) draw as full-width split rows stacked above
  the footswitch instead of dials; Tremolo's SHAPE and STEREO take the two rows. The cog is inert while a chain is disabled (the left toggle enables it first). Adding a pedal implicitly enables the chain.
- Pedal enclosures resolve a per-pedal `FxPedalTheme` (`FxPedalTheme.h`): each
  pedal draws its body, accent, text, knobs and LED from its own theme, so
  light and dark pedals coexist on one board. The palette is generated from the
  effect type: accents walk the hue wheel from the app's blue accent with the
  golden angle (one distinct colour per pedal), bodies are deep or pastel tints
  of that hue, and a stable type-keyed hash gives a roughly 40% light / 60%
  dark mix. `PedalThemeFor()` is the single place where a pedal's look is
  resolved.
- What the choice selectors mean: **Saturation MODEL** picks the transfer curve
  (TAPE = rounded tanh with a touch of head-bump asymmetry, TUBE = asymmetric
  soft clip with even harmonics, DIODE = soft-knee `x/(1+|x|)` grit, CONSOLE =
  very soft cubic saturation); **Phaser STAGES** is the allpass stage count
  (4/6/8/12, a pair of stages per notch, so more stages = more notches and a
  denser swirl); **Tremolo SHAPE** is the LFO waveform (SINE smooth, TRI linear,
  SQUARE chop) and **STEREO** MONO/PAN (PAN runs the two sides in opposite
  phase); **Envelope Filter DIRECTION** UP opens the band-pass as you play
  louder, DOWN closes it (reverse wah); **FET Compressor RATIO** is the
  compression ratio.
- Chain edits are staged on the UI thread (`FxPendingEdit`) and applied at the top
  of `ProcessBlock()` so runtime effects/node vectors are never mutated by the UI
  thread mid-block. WAV decoding happens on the UI thread; only the decoded
  samples are handed to the audio thread. A pedal board edit is mirrored across
  all three DSP paths of its chain group.

## Tempo (BPM)

- A **BPM** control sits at the far right of the footer, after **OUTPUT MATCH**:
  a Fontaudio metronome glyph followed by a borderless black click-to-edit text
  box just wide enough for three digits. In plugin builds it shows the host
  tempo (`GetTempo()`) and is read-only; in standalone builds clicking the box
  opens a text entry that writes the `kBpm` parameter (20–300 BPM, default 120),
  which is stored in state.
- `ProcessBlock()` publishes the effective tempo once per block to the atomic
  `mCurrentBpm` (via `CurrentBpm()`), pushes it into every `EffectChain` with
  `SetTempo(...)`, and tempo-synced effects (currently **Tempo Digital Delay**)
  read it.

## UI implementation notes

- The top header strip puts the Dropbear emblem and the all-caps
  **DROPBEAR LOADER** wordmark at the left edge, with the plugin version
  (`v` + `PLUG_VERSION_STR`) stacked under the wordmark in the small UI font.
  The emblem is the committed
  `dropbear-logo.png` / `dropbear-logo@2x.png` pair embedded as `PNG`
  resources; the centred preset group and the standalone settings cog keep
  their existing positions. The left icon group sits between the wordmark and
  the centred selector without overlapping either.
- Modal popups are siblings on one graphics layer, so `ModalStack` in
  `UiModal.h` owns their ordering: only the top popup is visible, opening one
  hides the previous, and hiding the top restores it (close buttons, Escape and
  direct `Hide()` calls all unwind through `ModalPopupControl::Hide`). Keyboard
  handling asks the stack for its top popup instead of maintaining a separate
  z-order list. Callers open nested layers (library details over the library,
  the IR picker over the pedal board, preset dialogs over the preset browser)
  without closing their parent first.
- The full-width main-screen footer sits on a slightly darker 32 px strip. From
  left to right: standalone CPU and latency readouts (Remix processor/timer
  icons), the **OUTPUT MATCH** label and its independent **NAM** / **CAB** /
  **REVERB** toggle segments (narrowed to fit), and a compact borderless
  metronome **BPM** text box at the far right. Every footer control uses the
  shared `kControlHeight` (24 px), centred with a 4 px inset; tab/segment labels
  are vertically centred too.
- `kControlHeight` (24 px) is the single height for all button-like controls:
  top-row GATE / MONO-STEREO / OUTPUT / AMP-SPLIT / band-count selectors, the
  per-block MUTE/SOLO/BYPASS/PRE/POST flags, the section PRE/POST FX buttons and
  every footer group. These controls are independent `IControl` subclasses (only
  the tab selectors share iPlug2's `IVTabSwitchControl`), so their size comes
  entirely from the `IRECT` passed at construction - hence the shared constant.
- Three labelled section strips organise the editor: **GLOBAL** above the input
  meter / main knob row, **AMPS / BANDS** above the three NAM blocks (with
  **PRE FX**, **POST FX**, **BAND SPLIT**, **BAND LIMIT** and the global
  **NAM MODE** **FULL/LITE** switch after the caption), and **CABS** / **ROOM**
  above the combined cabinet/reverb row (with **POST FX** after the CABS
  caption). Every strip uses `kControlHeight` controls centred in a 28 px row.
  The **AMP / SPLIT** and `1/2/3` selectors stay in the top control band under
  the crossover knobs, between **GATE** and **OUTPUT**.
- The default editor size is 1080x848, which is also the minimum: the layout is
  fixed-pixel, so smaller host windows are not offered. Larger bounds re-run
  the layout to fill them.
- The header strip centres the wordmark, the preset selector, the preset action
  icons and the settings icon on one mid-line. `DrawBitmap` only clips a bitmap to
  the destination rect without scaling it, so the 24x24 (48x48 @2x) emblem is
  drawn with `DrawFittedBitmap` into a 20 px box; otherwise its right/bottom edge
  is cut off. The wordmark uses `EVAlign::Middle` with a 2 px downward optical
  nudge so its ink bottom lines up with the icon buttons' bottom edge.
- Custom button frames use `FramedButtonRect()` in `UiStyle.h`: a 1 px stroke
  is centred on its path, so drawing it on the full control rect spills outside
  and makes the button look ~2 px taller than iPlug2's vector tab switches (which
  inset their handle by half the frame thickness in
  `IVectorBase::GetAdjustedHandleBounds`). The helper insets the frame rect by
  half the stroke so every button family - GATE, MONO/STEREO, PRE/POST FX, BAND
  SPLIT, BAND LIMIT, OUTPUT MATCH, NAM MODE - has exactly the shared 24 px
  visual height.
- Text uses the bundled IBM Plex Sans Medium font under iPlug2's default `IText`
  font ID: open counters, clear letterforms and a medium stem weight stay legible
  at a distance, unlike the monospace Space Mono Regular it replaced. IBM Plex
  Sans is also registered as `IBMPlexSans`; Space Mono remains registered as
  `SpaceMono` for tabular readouts and the wordmark uses `SpaceGrotesk`. All sizes
  come from the shared `UiFont` scale in `UiFont.h` (flag 14, value 15, label
  16, header 23, popup title 19 px). The fontaudio and Remix Icon glyph fonts are
  bundled too. The internal font ID is `DropbearLoaderUIFont`.

## Architecture map

The source is organised by subsystem. A file belongs to the subsystem whose
policy it implements, not to the file that happens to call it.

| Subsystem | Main files | Responsibility |
|---|---|---|
| Plugin shell | `DropbearLoader.h`, `DropbearLoader.cpp`, `DropbearLoaderState.cpp`, `DropbearLoaderApp.cpp` | iPlug2 plugin lifecycle, parameter and control-tag enums, editor entry point, top-level audio path, host/preset state (de)serialization, standalone window chrome and timing hooks |
| Subsystem state | `AudioBuffers.h`, `EditorControls.h`, `FxChainController.h`, `MatchController.h`, `PresetController.h`, `LibraryController.h` | State grouped per subsystem: `AudioBuffers` is `mAudio`, the FX/match/preset/library controllers are composed members, and `EditorControls` remains the one inherited mixin |
| DSP | `BandSplitter.h`, `BandCompressor.h`, `NoiseGate.h`, `ToneEq.h`, `ReverbStage.h`, `ReverbMix.h`, `ReverbNormalizer.h`, `DspUtils.h`, `NamProcessor.h`, `ModelSweep.h`, `AutoLevel.h` | Real-time and offline signal processing plus the shared NAM/IR wrapper; no UI, preset or file-storage policy |
| Effects | `effects/IEffect.h`, `effects/DriveDsp.h`, `effects/*Effect.h` | One header per effect implementing the `IEffect` contract, plus shared drive cores |
| FX model and pedal board | `EffectChain.h`, `FxEffectCatalog.h`, `FxNodeParams.h/.cpp`, `FxPedalModel.h`, `FxPedalTheme.h`, `FxPedalBoardControl.h`, `FxChainGainControl.h`, `FxHandoff.h` | Chain descriptions and runtime chain containers, knob specs, pedal-board UI, and the lock-free UI-to-audio handoff |
| UI controls | `Ui*.h`, with `UiControls.h` as the call-site umbrella | Editor widgets, meters, status and modal popups |
| Presets, library and storage | `PresetManager.h`, `PresetList.h`, `LibraryIndex.h`, `LibraryManager.h`, `LibrarySession.h`, `LibraryWorker.h`, `LibraryLocation.h`, `DataRoot.h`, `NameUtils.h`, `Sha256.h/.cpp` | User data: preset folders/files, library index, imports, data-root and path helpers |
| External | `external/iPlug2`, WDL, nlohmann JSON, NeuralAmpModelerCore, AudioDSPTools | Framework and third-party dependencies |

The plugin shell is one class implemented across several translation units
(`DropbearLoader.cpp`, `DropbearLoaderUi.cpp`, `DropbearLoaderState.cpp`,
`DropbearLoaderFx.cpp`, `DropbearLoaderMatch.cpp`,
`DropbearLoaderAutoLevel.cpp`, `DropbearLoaderPresets.cpp`,
`DropbearLoaderLibrary.cpp`, `DropbearLoaderApp.cpp`). A TU may use the state
mixins owned by the shell, but a mixin or DSP header must not depend on the
shell.

### Ownership rules

- **Modal layer.** `ModalStack` in `UiModal.h` owns popup visibility and
  ordering. Every popup derives from `ModalPopupControl` and reports its own
  show/hide; openers never hide sibling popups and never pass "keep this one"
  flags. See the modal-layer contract below.
- **Runtime/UI mirrors.** The audio thread owns the runtime DSP graph (the
  `EffectChain` instances in `DropbearLoader`). The UI thread owns the chain
  descriptions (`mFxDescriptions`, guarded by `mFxDescriptionMutex`). Edits move
  one way only: the description is updated first, then a command is handed to
  the audio thread. Neither side edits the other side's data directly.
- **Audio handoff.** `FxHandoff.h` provides the queues (`StagedQueue` for
  commands, `SpscRing` for retired DSP). Producers (UI or host restore) may
  lock, allocate and destroy; the audio thread only moves already-built objects
  and never allocates, locks, logs or touches files in `ProcessBlock`. Retired
  objects cross back on the trash ring and are destroyed on the UI thread.

### Modal-layer contract

`ModalStack` (`UiModal.h`) is the single owner of popup visibility and
ordering. The rules below keep nested dialogs predictable:

1. Every popup derives from `ModalPopupControl` and is bound to the stack with
   `SetModalStack`.
2. Only the top popup of the stack is visible. The stack, not the opener,
   decides which popup is hidden or shown.
3. Opening a child pushes it on top of the parent; the parent stays on the
   stack but is hidden. Closing the child restores the parent.
4. Closing a popup removes it and everything above it. Close buttons, Escape
   and direct `Hide()` calls all unwind through `ModalPopupControl::Hide`, so
   they behave identically.
5. Openers never hide sibling popups and never pass "keep this one" flags. If
   two popups must not be open together, that policy belongs in the stack or in
   the owner of the state, not at each call site.
6. Keyboard handling goes through the top popup: Escape dismisses, Tab moves
   focus and Return activates the focused control or the default action.
7. Nested UI paths are verified both ways: confirming/selecting and
   cancelling/closing. Testing only that the top popup appears is not enough.

### Umbrella headers

Umbrellas exist for call-site convenience only. A component header includes
its direct dependencies instead.

| Umbrella | Contents | Allowed includers |
|---|---|---|
| `UiControls.h` | All themed UI widget and popup headers | Plugin translation units only (currently the core, UI, FX, match, presets, auto-level and app TUs); never a component header |
| `FxPedalModel.h` | Pedal theme, effect catalog, node params and board callbacks | Pedal-board and FX call-site code |
| `UiPresetPopups.h` | The three preset popup headers | `UiControls.h` and preset call sites |

Component headers include only their direct dependencies: the former
`FxPedalModel.h` includers (`BpmControl.h`, `FxPedalBoardControl.h`,
`FxChainGainControl.h`) now include the specific headers they use, and
`FxBoardCallbacks.h` holds the board/chain callback interface.

Known compile hubs from the structure review: `effects/IEffect.h`,
`DspUtils.h`, `UiStyle.h`, `IconsFontRemix.h`, `DropbearLoader.h`,
`UiModal.h`, `UiControls.h`, `EffectChain.h`, `UiButtons.h`,
`PresetManager.h`, `effects/DriveDsp.h`, `DropbearLoaderInternal.h` and
`UiPresetControls.h`. Adding a dependency to one of these fans out widely, so
prefer forward declarations and narrow headers.

## Project layout and build internals

```text
CMakeLists.txt                 Root CMake project (3.21+) with the optional DROPBEAR_ASAN build
CMakePresets.json              Windows x64 presets for VS 2022/VS 2026 and the ASan test build
src/DropbearLoader/
  config.h                     Plugin metadata and UI constants
  ControlTags.h                Editor control-tag enum shared by the shell and UI headers
  ParamIds.h                   Parameter ID enum (append-only, fixed by the state format)
  DropbearLoader.h             Plugin shell: lifecycle, parameters and method declarations
  DropbearConstants.h          Fixed topology counts shared by the shell and state structs
  AudioBuffers.h               Audio-thread scratch buffers and meter senders
  EditorControls.h             Editor control pointers and UI-only state
  FxChainController.h          FxChainScope, FxCommand, FX handoff, description mirror and runtime graph
  MatchController.h            Model/IR identity, match jobs/worker and auto-level bookkeeping
  PresetController.h           Preset identity, dirty snapshot and callback lifetime guard
  LibraryController.h/.cpp     Library session plus the shared index snapshot
  DropbearLoader.cpp           Plugin core: audio path, parameter handling, lifetime
  DropbearLoaderUi.cpp         Editor layout builders (EditorRects + per-section builds)
  DropbearLoaderState.cpp      State (de)serialization (host chunks + presets)
  DropbearLoaderFx.cpp         FX-chain ownership glue and staged edits
  DropbearLoaderMatch.cpp      Offline model/IR gain matching
  DropbearLoaderAutoLevel.cpp  Per-section auto-level renders
  DropbearLoaderPresets.cpp    PresetHost services for PresetController (UI, params, host state)
  DropbearLoaderLibrary.cpp    LibraryHost services for LibraryController (labels, preset UI, guard)
  DropbearLoaderApp.cpp        Standalone hooks: window chrome, CPU/latency, tempo, UI attach
  DropbearLoaderInternal.h     Param-index tables + small helpers shared by the split TUs
  MatchConstants.h             Offline match block size / gain limits shared across TUs
  ConvolutionIRLoader.h        Shared WAV IR decode + resample helper
  IrLimits.h                   Shared IR tap limit for the loader and the effect
  StateFormat.h                DBLR v3 state layout (no migration) and validation helpers
  EffectChain.h                Effect nodes, chain container and effect factory
  FxBoardCallbacks.h           Interface between the pedal board and chain storage
  FxHandoff.h                  Lock-free SPSC ring + staged producer queue
  FxPedalModel.h               Umbrella: pedal theme, effect catalog and node params
  FxPedalTheme.h               Pedal-board colours and per-effect pedal themes
  FxEffectCatalog.h            Effect catalog, knob specs and effect titles
  FxNodeParams.h/.cpp          Knob value read/write/format helpers
  FxPedalBoardControl.h        FX pedal-board control (draw/edit a chain as pedals)
  FxPedalInteraction.h         Board interaction state and hit-test types
  FxPedalLayout.h              Pedal-row geometry, scroll metrics and dial geometry
  FxChainGainControl.h         Per-chain FX OUT readout for the pedal-board header
  BpmControl.h                 Footer tempo control
  GainRange.h                  Shared parameter range mapping
  MeterMath.h                  Meter scale/latch maths
  ReverbMix.h                  Shared IR mix-weight helpers
  PresetManager.h              Named-preset folder/file storage
  PresetList.h                 Preset list scroll/index maths and PresetItem
  UiControls.h                 Umbrella for the UI headers below
  UiStyle.h                    Shared UI palette, text styles and tokens
  UiFont.h                     Shared typography scale (used by editor and pedals)
  UiModal.h                    Modal popup chrome base, close geometry and modal stack
  UiEditorControls.h           Editor control widgets and control tag tables
  UiMeterControl.h             Gain meter control and meter colours
  UiStatusControl.h            CPU/latency status readout
  UiButtons.h                  Flag/mode/split/action button family
  UiSettingsPopup.h            Modal settings popup container
  UiPresetControls.h           Preset icon button, nav split, text entry, list scrollbar
  UiPresetPopups.h             Umbrella for the preset popup headers
  UiPresetBrowserPopup.h       Preset browser popup
  UiPresetSavePopup.h          Save As / save-copy popup
  UiPresetRenamePopups.h       Rename preset/folder and new-folder dialogs
  UiEffectPickerPopup.h        Add-effect picker popup
  UiListingCache.h             Short-TTL directory listing cache
  DspUtils.h                   Umbrella for the DSP unit headers (kept for one migration cycle)
  DspSmoothing.h               Smoothers and one-pole time constants
  DspFilters.h                 One-pole and SVF filter helpers
  DspDelay.h                   Fractional delay lines
  DspLfo.h                     Low-frequency oscillator
  DspRouting.h                 Routing layout, IR mix and widen-delay helpers
  ReverbStage.h                Final reverb high-pass/low-pass tone pair
  ReverbNormalizer.h           Offline reverb loudness and true-peak helper
  BandSplitter.h               BW2/LR2/LR4 splitter + alignment-aware band-limit filters
  BandCompressor.h             Per-band feed-forward compressor DSP
  NamProcessor.h               NAM/IR loading, slimming and resampling wrapper
  ModelSweep.h                 Training-style sweep for offline model/IR matching
  SweepGain.h                  Sweep-based gain measurement for matching
  ToneEq.h                     Per-model three-band EQ for model outputs
  NoiseGate.h                  Optional downward-expander noise gate
  effects/                     One header per effect plus shared cores
                               (IEffect.h, DriveDsp.h, DigitalDelayEffect.h, ...)
  IconsFontaudio.h             Generated fontaudio icon classes
  IconsFontRemix.h             Generated Remix Icon classes
  resources/                   Windows resources, fonts + logo PNGs
external/
  iPlug2/                      iPlug2 framework (submodule)
  NeuralAmpModelerCore/        NAM inference core (submodule)
tests/
  CMakeLists.txt               First-party DSP/state/preset test target
  test_harness.h               CHECK macros, failure counter and signal helpers
  test_registry.h              Entry points of the split suites
  test_main.cpp                Runs the suites
  test_dsp.cpp                 DSP and effect-chain checks
  test_presets.cpp             Preset naming, browsing and storage checks
  test_state.cpp               State format checks
scripts/setup.ps1              Dependency bootstrap script
scripts/package-installer.ps1  Inno Setup packaging script
scripts/package-binaries.ps1   Portable standalone/VST3 zip packaging script
installer/DropbearLoader.iss   Inno Setup script for the Windows x64 installer
```
CMake target names are `DropbearLoader-app`, `DropbearLoader-vst3` and
`dropbear_loader_tests`. Outputs are `build/out/DropbearLoader.exe`,
`build/out/DropbearLoader.vst3` and
`build/tests/Release/dropbear_loader_tests.exe`.

The app and VST3 bundle embed `resources/dropbear-badge.ico` as `IDI_ICON1`;
the standalone host also applies it to the root window at runtime, and the
installer uses the same badge via `SetupIconFile`. The badge is a theme-neutral
dark rounded tile behind the white moon, legible on both light and dark
taskbars. `WizardStyle=modern dynamic` makes the installer follow the Windows
light/dark setting, which requires Inno Setup 6.6 or later. After a Release
build, `scripts/package-installer.ps1` invokes Inno Setup (6.6+ or 7) and writes
`build/installer/DropbearLoader-<version>-win-x64-setup.exe`. The installer lets
the user choose the app folder and the VST3 folder, and asks for the shared data
folder (default `Documents\Dropbear Loader`) only when no `settings.json`
exists yet. The uninstaller can remove settings (preselected) or the whole data
folder with its presets, models and IRs; it also offers Keep data and Cancel,
and silent uninstalls remove no user data.

`scripts/package-binaries.ps1` packages the same Release outputs without the
installer: `DropbearLoader-<version>-win-x64-standalone.zip` (the exe plus
`LICENSE`, `THIRD_PARTY_NOTICES.md` and `LICENSES/`) and
`DropbearLoader-<version>-win-x64-vst3.zip` (the `DropbearLoader.vst3` bundle at
the zip root, ready to extract into a VST3 folder), both written to
`build/packages/`. Pushing a `v*` tag runs `.github/workflows/release.yml`, which
builds everything and attaches the setup exe and both zips to the GitHub
release; other runs upload them as workflow artifacts.

The repository URL is
<https://github.com/Koalatee-Audio/Dropbear-Loader>. The project is released
under the [MIT License](../LICENSE); third-party notices are in
[`THIRD_PARTY_NOTICES.md`](../THIRD_PARTY_NOTICES.md).
