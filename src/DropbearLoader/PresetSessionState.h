#pragma once

// Preset identity, dirty baseline and the lifetime guard for deferred callbacks.

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "IPlugStructs.h"
#include "StateFormat.h"

class DropbearLoader;

  /**
   * Lifetime gate for deferred message-box callbacks. The destructor takes the
   * same mutex it uses for Invoke(), so even a callback delivered on another
   * thread cannot call into a destroyed plugin after the check.
   */
  struct PresetCallbackGuard
  {
    std::mutex mutex;
    DropbearLoader* owner = nullptr;
    bool alive = true;

    template <typename Fn>
    bool Invoke(Fn fn)
    {
      std::lock_guard<std::mutex> lock(mutex);

      if (!alive || owner == nullptr)
        return false;

      fn();
      return true;
    }
  };

  /** Dirty state is a comparison against the last saved/restored snapshot, not just an edit callback. */
  struct PresetSnapshot
  {
    std::array<double, StateFormat::kNumParams> params{};
    std::array<std::string, StateFormat::kNumModelPaths> models;
    std::array<std::string, StateFormat::kNumIRPaths> irs;
    // Serialized EffectChain descriptions, in a fixed order. FX-chain edits
    // are not parameters, so without them the idle reconciliation would clear
    // the dirty flag right after a chain edit set it.
    std::vector<std::string> chains;
    std::string folder;
    std::string name;

    bool operator==(const PresetSnapshot& other) const;
  };

/** Selected preset identity, dirty baseline and callback lifetime. */
struct PresetSessionState
{
  mutable std::mutex mPresetStateMutex;
  std::string mPresetFolder;
  std::string mPresetName;
  // Folder currently shown by the manager. It can differ from the loaded
  // preset's folder while the user browses; arrows always use mPresetFolder.
  std::string mPresetBrowserFolder;
  std::atomic<bool> mPresetDirty{false};
  // Last saved/restored state. Dirty is "current != baseline", so a programmatic
  // restore cannot mark a preset as changed just by touching every parameter.
  mutable std::mutex mPresetSnapshotMutex;
  PresetSnapshot mSavedPresetSnapshot;
  // Factory-default state captured in the constructor, before any host restore.
  // StartNewPreset() feeds it back through UnserializeState().
  iplug::IByteChunk mDefaultStateChunk;
  // Parameter values are updated from OnParamChange(), which can run on the
  // audio thread. Per-value atomics keep that write lock-free; the UI-thread
  // dirty comparison reads a coherent value for each parameter.
  std::array<std::atomic<double>, StateFormat::kNumParams> mPresetParamCache{};
  // Nested restores increment the depth instead of clearing a shared flag.
  std::atomic<int> mPresetDirtySuppression{0};
  // Guards forced parameter writes against re-entrant OnParamChange logic.
  std::atomic<bool> mApplyingForcedParam{false};
  std::atomic<bool> mNeedsPresetUiUpdate{true};
  // Captured by message-box callbacks so a late "yes" cannot call back into a
  // plugin instance that has already been destroyed.
  std::shared_ptr<PresetCallbackGuard> mPresetChangeAlive = std::make_shared<PresetCallbackGuard>();
};

