# Galah integration plan (rough)

**Status:** rough draft, not started.
**Created:** 2026-12-16.
**Platform plan:** `Koalatee-Audio/Galah` -> `docs/plans/galah-platform.md`.
**Basis:** the closed codebase structure cleanup. Its remaining match/auto-level
extraction is deferred here.

## Goal

Replace Dropbear Loader's internals with the Galah platform piece by piece
while the product keeps shipping: the DSP path moves onto `galah`, reusable
controls move into `galahui`, and pedals become graph presets plus skins.
Behaviour, DSP and the DBLR state format stay unchanged at every step.

## Guiding rules

- One adoption step per change set; app, VST3 and tests stay green.
- No state-format reinterpretation. Adapters read the existing DBLR v3 chunk
  into the graph until a versioned migration is explicitly approved.
- The product never pushes policy down into Galah; Galah never includes product
  code.
- Golden renders (current model/IR/chain output on fixed input) gate each DSP
  swap.
- Pin Galah by tag or commit, so a rollback is one dependency-version change.

## Rough steps

- [ ] **1 - Vendor Galah.** Add it as a submodule (or CMake FetchContent)
  pinned to a release, plus a build option. No code adoption yet.
- [ ] **2 - FX chain first.** Port `EffectChain`/`FxChainController` onto
  `galah` processors and the graph runner; keep the pedal-board description
  mirror and handoff unchanged. Compare rendered output with the current chain.
- [ ] **2b - Match renders.** Move `MatchController`'s remaining shell renders
  (`RunRestore`, auto-level stages) onto graph-owned processors once the graph
  owns the audio path. This is the deferred C6 remainder.
- [ ] **3 - One band path.** Move band split, NAM, IR and reverb for one band
  onto the graph; keep the other paths on the old code until parity is proven.
- [ ] **4 - Whole audio path.** Replace the remaining paths, then delete the
  old staging code one owner at a time.
- [ ] **5 - GalahUI.** Move reusable controls out of `DropbearLoaderUi.cpp` and
  `Ui*.h` into `galahui`; the product keeps its layout and specific widgets.
- [ ] **6 - Pedals and wrapper.** Move the pedal library onto Galah, then let a
  product be a graph preset plus a skin (the `galahost` idea).

## What stays in Dropbear Loader

- The plugin shell, preset/library storage, product state format and editor
  layout.
- Product pedal designs and presets.
- The standalone app chrome.

## Risks

- State migration and preset compatibility.
- Latency/PDC changes that shift rendered output.
- Real-time-safety regressions.
- Two graph implementations living side by side during adoption.

## Success

- Dropbear Loader runs on the Galah graph with unchanged output and state.
- The old match/auto-level shell remainder is gone because the graph owns the
  audio path.
- Reverting Galah to the previous version restores the old path.
