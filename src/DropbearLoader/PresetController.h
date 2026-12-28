#pragma once

// Preset identity, dirty baseline, preset files and the preset UI, plus the
// lifetime guard for deferred callbacks.

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "IPlugStructs.h"
#include "PresetList.h"
#include "StateFormat.h"
#include "UiListingCache.h"

namespace iplug
{
namespace igraphics
{
class IGraphics;
} // namespace igraphics
} // namespace iplug

class FxChainController;
class MatchController;
class ModalStack;
class PresetCreateFolderPopupControl;
class PresetManagerPopupControl;
class PresetNavControl;
class PresetRenamePopupControl;
class PresetSaveCopyPopupControl;

/**
 * Lifetime gate for deferred message-box callbacks. The destructor takes the
 * same mutex it uses for Invoke(), so even a callback delivered on another
 * thread cannot call into a destroyed plugin after the check.
 */
struct PresetCallbackGuard
{
  std::mutex mutex;
  // Opaque shell identity: only checked for null, so the guard does not need
  // the plugin type.
  void* owner = nullptr;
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

/**
 * Shell services a preset operation needs: the UI and modal stack, an error
 * report, parameter reads/writes and host-state calls. Implemented by
 * DropbearLoader so the controller never includes the plugin header.
 */
struct PresetHost
{
  virtual ~PresetHost() = default;

  // UI thread surface.
  virtual iplug::igraphics::IGraphics* Ui() = 0;
  virtual ModalStack& Modals() = 0;

  // Errors go through the shell's deferred dialog.
  virtual void ReportError(const char* title, const std::string& message) = 0;

  // Parameter access. Publish sets the parameter and tells the host/UI; the
  // controller brackets it with its re-entrancy guard.
  virtual double ParamValue(int index) const = 0;
  virtual void PublishParamValue(int index, double value) = 0;

  // Host state.
  virtual int RestorePresetState(const iplug::IByteChunk& chunk) = 0;
  virtual bool SerializePresetState(iplug::IByteChunk& chunk) const = 0;
  virtual void AfterStateRestore() = 0;
  virtual void SyncParamsFromUI() = 0;
  virtual void RefreshFxButtons() = 0;
};

/** Selected preset identity, dirty baseline, preset files, preset UI and callback lifetime. */
struct PresetController
{
  // Wiring, done once by the shell constructor. The controller reads preset
  // identity inputs from the match/FX controllers when it captures a snapshot.
  void Init(PresetHost& host, MatchController& match, FxChainController& fx)
  {
    mHost = &host;
    mMatch = &match;
    mFx = &fx;
  }

  PresetHost* mHost = nullptr;
  MatchController* mMatch = nullptr;
  FxChainController* mFx = nullptr;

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

  // Preset UI, attached by the editor layout and driven from here.
  PresetNavControl* mPresetNavControl = nullptr;
  PresetManagerPopupControl* mPresetPopup = nullptr;
  PresetSaveCopyPopupControl* mSaveCopyPopup = nullptr;
  PresetRenamePopupControl* mRenamePopup = nullptr;
  PresetCreateFolderPopupControl* mCreateFolderPopup = nullptr;
  // Short-lived preset listings shared by the browser and the steppers.
  mutable ListingCache<std::string> mPresetListCache;
  mutable ListingCache<std::string> mPresetFolderCache;
  mutable ListingCache<PresetItem> mAllPresetCache;

  /** RAII guard so nested restores cannot clear dirty suppression too early. */
  struct PresetDirtySuppression
  {
    explicit PresetDirtySuppression(PresetController& preset);
    ~PresetDirtySuppression();
    PresetController& preset;
  };

  // Dirty baseline and parameter publication.
  void RefreshPresetParamCache();
  PresetSnapshot CapturePresetSnapshot();
  void SetPresetBaseline();
  /** Refreshes the cached parameter values used for dirty comparisons. */
  void UpdatePresetDirtyState();
  void MarkPresetDirty();
  /** Writes a parameter and informs the host/UI without re-entrant routing loops. */
  void SetParameterValue(int paramIdx, double value);

  std::vector<std::string> CachedListPresets(const std::string& folder) const;
  std::vector<std::string> CachedListFolders() const;
  std::vector<PresetItem> CachedListAllPresets() const;

  // Preset files.
  void LoadPreset(const std::string& folder, const std::string& name);
  /** Writes the current settings under folder/name and makes that preset active. */
  void SavePreset(const std::string& folder, const std::string& name);
  /** Renames one preset file without changing its saved settings or folder. */
  void RenamePreset(const std::string& folder, const std::string& oldName, const std::string& requestedName);
  /** Renames a folder and rewrites each contained preset's stored folder. */
  void RenamePresetFolder(const std::string& oldFolder, const std::string& requestedFolder);
  void SaveCurrentPreset();
  /** Factory-fresh, unnamed preset; asks before discarding unsaved changes. */
  void StartNewPreset();
  /** Reloads the loaded preset's file, discarding unsaved edits after confirmation. */
  void ResetCurrentPreset();
  /** Opens the rename dialog for the loaded preset. */
  void RenameCurrentPreset();
  /** newPreset=true starts with an empty name; false is Save As with a suggested name. */
  void OpenSaveCopyPopup(bool newPreset);
  void OpenPresetRenamePopup(const std::string& folder, const std::string& name);
  void OpenFolderRenamePopup(const std::string& folder);
  void OpenCreateFolderPopup();
  void ConfirmDeletePreset(const std::string& folder, const std::string& name);
  void DeletePreset(const std::string& folder, const std::string& name);
  void DeleteCurrentPreset();
  void DeletePresetFolder(const std::string& folder);
  void CreatePresetFolder(const std::string& folder);

  // Preset UI.
  void RefreshPresetUi();
  void RequestPresetChange(std::function<void()> action);
  void StepPreset(int direction);
  void OpenPresetManager();
  void UpdatePresetManagerLists();
};
