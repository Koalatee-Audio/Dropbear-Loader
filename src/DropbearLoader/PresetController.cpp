// Preset identity, dirty tracking, preset files and the preset UI.

#include "PresetController.h"

#include <cmath>

#include "DropbearConstants.h"
#include "FxChainController.h"
#include "IGraphics.h"
#include "MatchController.h"
#include "PresetManager.h"
#include "wdlstring.h"

// The preset UI headers use the editor's unqualified iPlug types, like the
// other UI translation units; keep that concession inside this TU.
using namespace iplug;
using namespace igraphics;

#include "ControlTags.h"
#include "UiModal.h"
#include "UiPresetBrowserPopup.h"
#include "UiPresetControls.h"
#include "UiPresetRenamePopups.h"
#include "UiPresetSavePopup.h"

namespace
{
/**
 * Canonical bytes for one chain description. Uses the same writer as preset
 * saving, so "dirty" means the chain would serialize differently from what was
 * saved, down to the IR path and every node parameter.
 */
std::string ChainSnapshotBytes(const EffectChainDescription& chain)
{
  IByteChunk chunk;

  if (!StateFormat::WriteEffectChain(chunk, chain))
    return {};

  return std::string(reinterpret_cast<const char*>(chunk.GetData()), static_cast<size_t>(chunk.Size()));
}
} // namespace

bool PresetSnapshot::operator==(const PresetSnapshot& other) const
{
  // Parameters are step-quantised, but a value restored through
  // SetNormalized()/FromNormalized() can differ from the raw baseline value by
  // a ULP. Compare with a tolerance well below every parameter step so float
  // noise cannot make an untouched preset look modified.
  for (size_t i = 0; i < params.size(); i++)
  {
    if (std::fabs(params[i] - other.params[i]) > 1e-9)
      return false;
  }

  return models == other.models && irs == other.irs && chains == other.chains && folder == other.folder &&
         name == other.name;
}

PresetController::PresetDirtySuppression::PresetDirtySuppression(PresetController& preset) : preset(preset)
{
  preset.mPresetDirtySuppression.fetch_add(1, std::memory_order_acq_rel);
}

PresetController::PresetDirtySuppression::~PresetDirtySuppression()
{
  preset.mPresetDirtySuppression.fetch_sub(1, std::memory_order_acq_rel);
}

void PresetController::RefreshPresetParamCache()
{
  // Called on the UI thread after a restore; stores are lock-free so a
  // concurrent automation callback never blocks here either.
  for (int i = 0; i < StateFormat::kNumParams; i++)
    mPresetParamCache[static_cast<size_t>(i)].store(mHost->ParamValue(i), std::memory_order_release);
}

PresetSnapshot PresetController::CapturePresetSnapshot()
{
  PresetSnapshot snapshot;

  // Parameter values are cached from OnParamChange() instead of being read
  // ad-hoc here, so a comparison cannot mix values from different edits.
  for (int i = 0; i < StateFormat::kNumParams; i++)
    snapshot.params[static_cast<size_t>(i)] = mPresetParamCache[static_cast<size_t>(i)].load(std::memory_order_acquire);

  {
    std::lock_guard<std::mutex> lock(mMatch->mPathMutex);

    for (int b = 0; b < Dropbear::kNumBands; b++)
      snapshot.models[static_cast<size_t>(b)] =
        mMatch->mModelPaths[b].Get() != nullptr ? mMatch->mModelPaths[b].Get() : "";

    for (int slot = 0; slot < Dropbear::kNumIRFiles; slot++)
      snapshot.irs[static_cast<size_t>(slot)] =
        mMatch->mSharedIRPaths[slot].Get() != nullptr ? mMatch->mSharedIRPaths[slot].Get() : "";
  }

  // FX chains are not parameters, so serialize their descriptions too. The UI
  // mirror already contains every staged edit, so there is nothing to overlay.
  {
    std::lock_guard<std::mutex> lock(mFx->mFxDescriptionMutex);

    for (int path = 0; path < Dropbear::kNumPaths; path++)
    {
      snapshot.chains.push_back(ChainSnapshotBytes(mFx->mFxDescriptions.globalPre[path]));
      snapshot.chains.push_back(ChainSnapshotBytes(mFx->mFxDescriptions.globalPost[path]));
    }

    for (int b = 0; b < Dropbear::kNumBands; b++)
    {
      for (int path = 0; path < Dropbear::kNumPaths; path++)
      {
        snapshot.chains.push_back(ChainSnapshotBytes(mFx->mFxDescriptions.blockPre[b][path]));
        snapshot.chains.push_back(ChainSnapshotBytes(mFx->mFxDescriptions.blockPost[b][path]));
      }
    }
  }

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    snapshot.folder = mPresetFolder;
    snapshot.name = mPresetName;
  }

  return snapshot;
}

void PresetController::SetPresetBaseline()
{
  RefreshPresetParamCache();
  PresetSnapshot snapshot = CapturePresetSnapshot();

  {
    std::lock_guard<std::mutex> lock(mPresetSnapshotMutex);
    mSavedPresetSnapshot = std::move(snapshot);
  }

  mPresetDirty.store(false, std::memory_order_release);
}

void PresetController::UpdatePresetDirtyState()
{
  if (mPresetDirtySuppression.load(std::memory_order_acquire) > 0)
    return;

  const PresetSnapshot current = CapturePresetSnapshot();
  bool dirty = false;

  {
    std::lock_guard<std::mutex> lock(mPresetSnapshotMutex);
    dirty = !(current == mSavedPresetSnapshot);
  }

  // The optimistic flag in MarkPresetDirty() can be wrong in both directions
  // (a restore touches every parameter, an edit can be undone), so publish the
  // reconciled value and refresh the star whenever it actually changed.
  if (mPresetDirty.exchange(dirty, std::memory_order_acq_rel) != dirty)
    mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void PresetController::MarkPresetDirty()
{
  if (mPresetDirtySuppression.load(std::memory_order_acquire) > 0)
    return;

  // OnParamChange can be called on the audio thread, so keep this path cheap.
  // OnIdle reconciles the flag against the real state, which also clears the
  // misleading dot after a restore touches every parameter.
  if (!mPresetDirty.exchange(true, std::memory_order_release))
    mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void PresetController::SetParameterValue(int paramIdx, double value)
{
  if (paramIdx < 0 || paramIdx >= StateFormat::kNumParams)
    return;

  if (std::fabs(mHost->ParamValue(paramIdx) - value) < 1e-9)
    return;

  // Publish the value first so the audio thread sees it immediately, then let
  // iPlug notify the host and both parameter callbacks. The guard prevents the
  // nested OnParamChange() from repeating forced routing decisions.
  mApplyingForcedParam.store(true, std::memory_order_release);
  mHost->PublishParamValue(paramIdx, value);
  mApplyingForcedParam.store(false, std::memory_order_release);
}

std::vector<std::string> PresetController::CachedListPresets(const std::string& folder) const
{
  return mPresetListCache.Get(folder, [](const std::string& key) { return PresetManager::ListPresets(key); });
}

std::vector<std::string> PresetController::CachedListFolders() const
{
  return mPresetFolderCache.Get("", [](const std::string&) { return PresetManager::ListFolders(); });
}

std::vector<PresetItem> PresetController::CachedListAllPresets() const
{
  return mAllPresetCache.Get("", [](const std::string&) { return PresetManager::ListAllPresets(); });
}

void PresetController::RefreshPresetUi()
{
  UpdatePresetDirtyState();

  std::string folder;
  std::string name;
  bool dirty = false;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    folder = mPresetFolder;
    name = mPresetName;
    dirty = mPresetDirty.load(std::memory_order_acquire);
  }

  if (mPresetNavControl)
    mPresetNavControl->SetInfo(name.empty() ? "New Preset" : name.c_str(), dirty);

  // An unsaved New Preset can step to the first saved preset; a loaded preset
  // needs at least one sibling. A folder holding only the current preset has
  // nowhere to step, so both arrows in the grouped control stay disabled.
  const size_t count = CachedListPresets(folder).size();
  const bool hasOther = count > (name.empty() ? 0u : 1u);

  if (mPresetNavControl)
    mPresetNavControl->SetArrowsEnabled(hasOther);

  if (iplug::igraphics::IGraphics* pGraphics = mHost->Ui())
  {
    const auto setDisabled = [pGraphics](int tag, bool disabled) {
      if (auto* pButton = dynamic_cast<PresetIconButtonControl*>(pGraphics->GetControlWithTag(tag)))
        pButton->SetDisabled(disabled);
    };

    // New is pointless at a clean, unnamed New Preset; Reset needs a loaded,
    // modified preset to return to; Rename and Trash need a loaded file.
    setDisabled(kCtrlPresetNew, name.empty() && !dirty);
    setDisabled(kCtrlPresetReset, name.empty() || !dirty);
    setDisabled(kCtrlPresetRenameButton, name.empty());
    setDisabled(kCtrlPresetDelete, name.empty());
  }

  UpdatePresetManagerLists();
}

void PresetController::RequestPresetChange(std::function<void()> action)
{
  if (!action)
    return;

  UpdatePresetDirtyState();

  if (!mPresetDirty.load(std::memory_order_acquire))
  {
    action();
    return;
  }

  iplug::igraphics::IGraphics* pGraphics = mHost->Ui();

  if (pGraphics == nullptr)
    return;

  std::string folder;
  std::string name;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    folder = mPresetFolder;
    name = mPresetName;
  }

  // Name the preset being abandoned. Root is the browser's "All Presets" row,
  // and an unnamed, edited preset is the "New Preset" state.
  std::string identity;

  if (name.empty())
    identity = "New Preset";
  else
  {
    identity = folder.empty() ? "All Presets" : folder;
    identity += " / ";
    identity += name;
  }

  const std::string message = "The currently active preset (" + identity + ") has unsaved changes. Discard them?";

  const auto guard = mPresetChangeAlive;
  pGraphics->ShowMessageBox(message.c_str(), "Unsaved preset changes", kMB_YESNO,
                            [guard, action](EMsgBoxResult result) {
                              if (result == kYES)
                                guard->Invoke([action]() { action(); });
                            });
}

void PresetController::StepPreset(int direction)
{
  std::string folder;
  std::string currentName;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    folder = mPresetFolder;
    currentName = mPresetName;
  }

  const std::vector<std::string> presets = CachedListPresets(folder);

  if (presets.empty())
    return;

  int selected = -1;

  for (size_t i = 0; i < presets.size(); i++)
  {
    if (presets[i] == currentName)
    {
      selected = static_cast<int>(i);
      break;
    }
  }

  const int count = static_cast<int>(presets.size());
  const int index = selected < 0 ? (direction > 0 ? 0 : count - 1) : (selected + direction + count) % count;
  const std::string name = presets[static_cast<size_t>(index)];

  RequestPresetChange([this, folder, name]() { LoadPreset(folder, name); });
}

void PresetController::LoadPreset(const std::string& folder, const std::string& name)
{
  iplug::IByteChunk chunk;

  if (!PresetManager::Read(folder, name, chunk))
  {
    mHost->ReportError("Could not load preset", "The preset file could not be read: " + folder + "/" + name);
    return;
  }

  int endPos = -1;

  {
    const PresetDirtySuppression suppress(*this);
    endPos = mHost->RestorePresetState(chunk);
  }

  if (endPos < 0)
  {
    mHost->ReportError("Could not load preset", "The preset file has an unsupported state format.");
    return;
  }

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    mPresetFolder = folder;
    mPresetName = name;
    mPresetBrowserFolder = folder;
  }

  SetPresetBaseline();
  mHost->AfterStateRestore();
  mHost->SyncParamsFromUI();
  mHost->RefreshFxButtons();
  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void PresetController::SavePreset(const std::string& requestedFolder, const std::string& requestedName)
{
  if (!PresetManager::IsValidFolder(requestedFolder) || !PresetManager::IsValidName(requestedName))
  {
    mHost->ReportError("Could not save preset", "Enter a valid preset name and folder before saving.");
    return;
  }

  const std::string folder = requestedFolder;
  const std::string name = requestedName;

  if (!folder.empty() && !PresetManager::FolderExists(folder))
  {
    mHost->ReportError("Could not save preset", "The folder \"" + folder + "\" does not exist. Create it first.");
    return;
  }

  IByteChunk chunk;
  const bool ok = mHost->SerializePresetState(chunk) && PresetManager::Write(folder, name, chunk);

  if (!ok)
  {
    mHost->ReportError("Could not save preset", "Check the preset name and that the AppData folder is writable.");
    return;
  }

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    mPresetFolder = folder;
    mPresetName = name;
    mPresetBrowserFolder = folder;
    mPresetDirty.store(false, std::memory_order_release);
  }

  SetPresetBaseline();
  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void PresetController::RenamePreset(const std::string& folder, const std::string& oldName,
                                    const std::string& requestedName)
{
  if (!PresetManager::IsValidFolder(folder) || !PresetManager::IsValidName(oldName) ||
      !PresetManager::IsValidName(requestedName))
  {
    mHost->ReportError("Could not rename preset", "Enter a valid preset name before renaming.");
    return;
  }

  const std::string safeName = requestedName;

  if (safeName == oldName)
    return;

  const bool caseOnlyRename = PresetManager::NamesEqualCaseInsensitive(oldName, safeName);

  if (!caseOnlyRename && PresetManager::Exists(folder, safeName))
  {
    mHost->ReportError("Could not rename preset", "A preset named \"" + safeName + "\" already exists in " +
                                                   (folder.empty() ? "the root folder" : folder) + ".");
    return;
  }

  // v20 has no stored identity, so a filesystem rename is atomic and lossless.
  if (!PresetManager::Rename(folder, oldName, safeName))
  {
    mHost->ReportError("Could not rename preset", "The preset file could not be moved: " + oldName);
    return;
  }

  bool wasCurrent = false;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    wasCurrent = folder == mPresetFolder && oldName == mPresetName;

    if (wasCurrent)
      mPresetName = safeName;
  }

  if (wasCurrent)
  {
    // The name is part of the dirty snapshot; update both sides so a pure
    // rename does not suddenly look like an unsaved edit.
    std::lock_guard<std::mutex> lock(mPresetSnapshotMutex);
    mSavedPresetSnapshot.name = safeName;
  }

  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void PresetController::RenamePresetFolder(const std::string& oldFolder, const std::string& requestedFolder)
{
  if (!PresetManager::IsValidName(oldFolder) || !PresetManager::IsValidName(requestedFolder))
  {
    mHost->ReportError("Could not rename folder", "Enter a valid folder name before renaming.");
    return;
  }

  if (oldFolder == requestedFolder)
    return;

  if (!PresetManager::FolderExists(oldFolder))
  {
    mHost->ReportError("Could not rename folder", "The folder could not be found: " + oldFolder);
    return;
  }

  if (PresetManager::FolderExists(requestedFolder))
  {
    mHost->ReportError("Could not rename folder", "A folder named \"" + requestedFolder + "\" already exists.");
    return;
  }

  // v20 stores no folder identity inside presets, so the whole folder can be
  // renamed in one filesystem operation with no staged copies to roll back.
  if (!PresetManager::RenameFolder(oldFolder, requestedFolder))
  {
    mHost->ReportError("Could not rename folder", "The folder could not be moved: " + oldFolder);
    return;
  }

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);

    if (mPresetBrowserFolder == oldFolder)
      mPresetBrowserFolder = requestedFolder;

    if (mPresetFolder == oldFolder)
      mPresetFolder = requestedFolder;
  }

  {
    // Identity is part of the dirty snapshot; update both sides so renaming
    // a folder with unsaved edits does not change the dirty state.
    std::lock_guard<std::mutex> lock(mPresetSnapshotMutex);

    if (mSavedPresetSnapshot.folder == oldFolder)
      mSavedPresetSnapshot.folder = requestedFolder;
  }

  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void PresetController::DeletePreset(const std::string& folder, const std::string& name)
{
  if (!PresetManager::IsValidFolder(folder) || !PresetManager::IsValidName(name))
    return;

  const std::string safeFolder = folder;
  const std::string safeName = name;

  if (!PresetManager::Delete(safeFolder, safeName))
  {
    mHost->ReportError("Could not delete preset", "The preset file could not be removed: " + folder + "/" + name);
    return;
  }

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);

    if (mPresetFolder == safeFolder && mPresetName == safeName)
    {
      // The settings remain in memory as a New Preset, but the file is gone.
      mPresetName.clear();
      mPresetDirty.store(true, std::memory_order_release);
    }
  }

  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void PresetController::SaveCurrentPreset()
{
  std::string folder;
  std::string name;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    folder = mPresetFolder;
    name = mPresetName;
  }

  // An unsaved New Preset has no file to overwrite, so the save icon opens the
  // same naming dialog used by Save As and switches to the result.
  if (name.empty())
  {
    OpenSaveCopyPopup(true);
    return;
  }

  SavePreset(folder, name);
}

void PresetController::StartNewPreset()
{
  // RequestPresetChange() shows the same "unsaved changes. Discard them?"
  // confirmation used when switching presets, then runs this on the UI thread.
  RequestPresetChange([this]() {
    if (mHost->RestorePresetState(mDefaultStateChunk) < 0)
    {
      mHost->ReportError("Could not start a new preset", "The default state could not be restored.");
      return;
    }

    mHost->AfterStateRestore();
    mHost->SyncParamsFromUI();
  });
}

void PresetController::ResetCurrentPreset()
{
  std::string folder;
  std::string name;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    folder = mPresetFolder;
    name = mPresetName;
  }

  if (name.empty())
    return;

  // The active preset's file is the authority for its saved state. Reloading
  // it also re-establishes the clean baseline, so the '*' clears.
  RequestPresetChange([this, folder, name]() { LoadPreset(folder, name); });
}

void PresetController::RenameCurrentPreset()
{
  std::string folder;
  std::string name;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    folder = mPresetFolder;
    name = mPresetName;
  }

  OpenPresetRenamePopup(folder, name);
}

void PresetController::OpenSaveCopyPopup(bool newPreset)
{
  iplug::igraphics::IGraphics* pGraphics = mHost->Ui();

  if (pGraphics == nullptr || mSaveCopyPopup == nullptr)
    return;

  const bool wasHidden = mSaveCopyPopup->IsHidden();

  if (!wasHidden)
  {
    mHost->Modals().Close(mSaveCopyPopup);
    return;
  }

  std::string name;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    name = mPresetName;
  }

  WDL_String suggested;
  suggested.Set(newPreset ? "" : (name.empty() ? "New Preset" : name.c_str()));

  if (!newPreset)
    suggested.Append(" Copy");

  mSaveCopyPopup->SetNewPreset(newPreset);
  // "All Presets" (the root) is always preselected. The dialog only lists
  // folders that already exist, so there is no free-text folder entry.
  mSaveCopyPopup->SetFolders(PresetManager::ListFolders(), "");
  mSaveCopyPopup->SetName(suggested.Get());
  mHost->Modals().Open(mSaveCopyPopup);
}

void PresetController::OpenPresetRenamePopup(const std::string& folder, const std::string& name)
{
  iplug::igraphics::IGraphics* pGraphics = mHost->Ui();

  if (pGraphics == nullptr || mRenamePopup == nullptr || name.empty())
    return;

  const bool wasHidden = mRenamePopup->IsHidden();

  // Preset dialogs are alternatives; close siblings before opening this one.
  if (mSaveCopyPopup)
    mSaveCopyPopup->Hide(true);

  if (mCreateFolderPopup)
    mCreateFolderPopup->Hide(true);

  if (!wasHidden)
    return;

  mRenamePopup->SetPreset(folder, name);
  mHost->Modals().Open(mRenamePopup);
}

void PresetController::OpenFolderRenamePopup(const std::string& folder)
{
  iplug::igraphics::IGraphics* pGraphics = mHost->Ui();

  if (pGraphics == nullptr || mRenamePopup == nullptr || folder.empty())
    return;

  const bool wasHidden = mRenamePopup->IsHidden();

  // Preset dialogs are alternatives; close siblings before opening this one.
  if (mSaveCopyPopup)
    mSaveCopyPopup->Hide(true);

  if (mCreateFolderPopup)
    mCreateFolderPopup->Hide(true);

  if (!wasHidden)
    return;

  mRenamePopup->SetFolder(folder);
  mHost->Modals().Open(mRenamePopup);
}

void PresetController::OpenCreateFolderPopup()
{
  iplug::igraphics::IGraphics* pGraphics = mHost->Ui();

  if (pGraphics == nullptr || mCreateFolderPopup == nullptr)
    return;

  const bool wasHidden = mCreateFolderPopup->IsHidden();

  // Preset dialogs are alternatives; close siblings before opening this one.
  if (mSaveCopyPopup)
    mSaveCopyPopup->Hide(true);

  if (mRenamePopup)
    mRenamePopup->Hide(true);

  if (!wasHidden)
    return;

  mCreateFolderPopup->SetName("");
  mHost->Modals().Open(mCreateFolderPopup);
}

void PresetController::DeleteCurrentPreset()
{
  std::string folder;
  std::string name;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    folder = mPresetFolder;
    name = mPresetName;
  }

  if (!name.empty())
    ConfirmDeletePreset(folder, name);
}

void PresetController::ConfirmDeletePreset(const std::string& folder, const std::string& name)
{
  iplug::igraphics::IGraphics* pGraphics = mHost->Ui();

  if (pGraphics == nullptr || name.empty())
    return;

  std::string currentFolder;
  std::string currentName;
  bool dirty = false;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    currentFolder = mPresetFolder;
    currentName = mPresetName;
    dirty = mPresetDirty.load(std::memory_order_acquire);
  }

  std::string message = "Delete preset \"" + name + "\" from " + (folder.empty() ? "the root folder" : folder) + "?";

  if (folder == currentFolder && name == currentName && dirty)
    message += "\n\nThe currently active preset has unsaved changes. They will be discarded.";

  const auto guard = mPresetChangeAlive;
  pGraphics->ShowMessageBox(message.c_str(), "Delete preset", kMB_YESNO,
                            [this, guard, folder, name](EMsgBoxResult result) {
                              if (result == kYES)
                                guard->Invoke([this, folder, name]() { DeletePreset(folder, name); });
                            });
}

void PresetController::DeletePresetFolder(const std::string& folder)
{
  if (folder.empty() || !PresetManager::DeleteFolder(folder))
  {
    mHost->ReportError("Could not delete folder", "The folder could not be removed: " + folder);
    return;
  }

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);

    if (mPresetBrowserFolder == folder)
      mPresetBrowserFolder.clear();

    if (mPresetFolder == folder)
    {
      mPresetFolder.clear();
      mPresetName.clear();
      mPresetDirty.store(true, std::memory_order_release);
    }
  }

  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void PresetController::CreatePresetFolder(const std::string& requestedFolder)
{
  if (!PresetManager::IsValidName(requestedFolder))
  {
    mHost->ReportError("Could not create folder", "Enter a valid folder name.");
    return;
  }

  const std::string folder = requestedFolder;

  if (PresetManager::FolderExists(folder))
  {
    mHost->ReportError("Could not create folder", "A folder named \"" + folder + "\" already exists.");
    return;
  }

  if (!PresetManager::EnsureDirectory(PresetManager::PresetDirectory(folder)))
  {
    mHost->ReportError("Could not create folder", "The folder could not be created: " + folder);
    return;
  }

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    mPresetBrowserFolder = folder;
  }

  UpdatePresetManagerLists();
  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void PresetController::OpenPresetManager()
{
  if (mPresetPopup == nullptr)
    return;

  if (!mPresetPopup->IsHidden())
  {
    mHost->Modals().Close(mPresetPopup);
    return;
  }

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    mPresetBrowserFolder = mPresetFolder;
  }

  UpdatePresetManagerLists();
  mHost->Modals().Open(mPresetPopup);
}

void PresetController::UpdatePresetManagerLists()
{
  if (mPresetPopup == nullptr)
    return;

  std::string selectedFolder;
  std::string selectedName;
  std::string browserFolder;
  bool dirty = false;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    selectedFolder = mPresetFolder;
    selectedName = mPresetName;
    browserFolder = mPresetBrowserFolder;
    dirty = mPresetDirty.load(std::memory_order_acquire);
  }

  // The root row is a true All Presets view. Other rows still show only their
  // own folder, and the save-copy picker keeps using folders as destinations.
  std::vector<PresetItem> presets;

  if (browserFolder.empty())
  {
    presets = CachedListAllPresets();
  }
  else
  {
    for (const std::string& name : CachedListPresets(browserFolder))
      presets.push_back({browserFolder, name});
  }

  mPresetPopup->SetLists(CachedListFolders(), browserFolder, presets, selectedFolder, selectedName, dirty);
}
