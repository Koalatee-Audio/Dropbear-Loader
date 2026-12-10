#pragma once

// Pedal-board model: theme, catalog, node parameters and board callbacks.

#include <functional>

#include "EffectChain.h"
#include "FxEffectCatalog.h"
#include "FxNodeParams.h"
#include "FxPedalTheme.h"

/**
 * Callbacks that connect the pedal board to the plugin's chain storage. The
 * board only ever draws and edits a plain EffectChain description; it never
 * touches DSP runtime directly.
 */
struct FxBoardCallbacks
{
  // Apply an edited description to every path in the group. `structural` is
  // true for add/remove/reorder (runtime must be rebuilt), false for a knob or
  // footswitch tweak (parameter refresh only).
  std::function<void(const EffectChainDescription& edited, bool structural)> commit;
  // Open a WAV IR picker for a Convolution Reverb node. The plugin applies the
  // result itself, so the callback carries no control lifetime.
  std::function<void(int nodeIndex)> chooseIR;
  // Open the ADD EFFECT picker; front=true inserts at the front, false appends.
  // The board itself no longer draws a menu - it is a separate modal popup.
  std::function<void(bool front)> openAddEffect;
};
