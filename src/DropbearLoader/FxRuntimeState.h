#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "DropbearConstants.h"
#include "EffectChain.h"
#include "FxHandoff.h"

// Identifies which chain group the FX pedal editor is showing.
enum class FxChainScope
{
  GlobalPre,
  GlobalPost,
  BlockPre,
  BlockPost
};

/**
 * FX-owned state: the UI description mirror plus the handoff structures that
 * carry edits to the audio thread and retired DSP back to the message thread.
 * Inherited by DropbearLoader so the plugin class stays a shell.
 */
struct FxRuntimeState
{
  // FX thread handoff. The UI (and host state restore) build plain
  // descriptions or fully prepared runtime chains and push them here; the
  // audio thread consumes them at block start and never allocates, locks or
  // destroys DSP. Retired objects go to the trash stack, drained on the UI
  // thread in OnIdle().
  struct FxCommand
  {
    enum class Kind
    {
      EnabledEdit,    // flip a chain on/off, no rebuild
      ParamEdit,      // knob/footswitch tweak, parameter refresh only
      StructuralEdit, // add/remove/reorder/IR: replacement runtime chains
      ReplaceAll,     // preset/host restore: whole runtime set
    };

    Kind kind = Kind::EnabledEdit;
    FxChainScope scope = FxChainScope::BlockPost;
    int band = 0;
    bool enabled = false;
    double outputGainDb = 0.0;
    // ParamEdit: one description per path (the swap hands the old nodes back).
    std::vector<EffectNode> nodes[Dropbear::kNumPaths];
    // StructuralEdit: prepared runtime chains, already reset and IR-loaded.
    EffectChain chains[Dropbear::kNumPaths];
    // ReplaceAll: prepared runtime set for all 24 chains.
    std::unique_ptr<FxRuntimeSet> all;

    FxCommand* next = nullptr; // intrusive stack link
  };

  StagedQueue<std::unique_ptr<FxCommand>, 256> mFxCommands;
  // Retired DSP crosses back to the UI through a SPSC ring; the audio thread
  // keeps anything that does not fit on its private pending list.
  SpscRing<FxCommand*, 256> mFxTrashRing;
  FxCommand* mFxTrashPending = nullptr; // audio thread only

  // UI-owned chain descriptions. The audio thread never reads these; it owns
  // the runtime graph in mGlobalPre/mGlobalPost/mBlockPre/mBlockPost instead.
  mutable std::mutex mFxDescriptionMutex;
  FxChainSet mFxDescriptions;
  // Bumped on every description change under mFxDescriptionMutex, so a slow
  // runtime rebuild can detect that it raced a newer edit.
  std::uint64_t mFxDescriptionGeneration = 0;
  // Set from the audio thread / state load; serviced on the UI thread in OnIdle
  // because decoding WAV IRs is not realtime-safe.
  std::atomic<bool> mNeedsConvolutionIRRefresh{false};
  // A preset/host restore replaced the chain descriptions; the pedal board (if
  // open) must be rebound on the UI thread instead of committing its old copy.
  std::atomic<bool> mNeedsFxBoardRebind{false};
};
