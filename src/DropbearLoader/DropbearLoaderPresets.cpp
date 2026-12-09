// Preset identity, dirty tracking and preset file management (browser, save, rename, delete).

#include "DropbearLoader.h"
#include "DropbearLoaderInternal.h"

#include "PresetManager.h"
#include "UiControls.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

bool DropbearLoader::PresetSnapshot::operator==(const PresetSnapshot& other) const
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

namespace
{
/**
 * Canonical bytes for one chain description. Uses the same writer as preset
 * saving, so "dirty" means the chain would serialize differently from what was
 * saved, down to the IR path and every node parameter.
 */
std::string ChainSnapshotBytes(const EffectChain& chain)
{
  IByteChunk chunk;

  if (!StateFormat::WriteEffectChain(chunk, chain))
    return {};

  return std::string(reinterpret_cast<const char*>(chunk.GetData()), static_cast<size_t>(chunk.Size()));
}
} // namespace

void DropbearLoader::RefreshPresetParamCache()
{
  // Called on the UI thread after a restore; stores are lock-free so a
  // concurrent automation callback never blocks here either.
  for (int i = 0; i < kNumParams; i++)
    mPresetParamCache[static_cast<size_t>(i)].store(GetParam(i)->Value(), std::memory_order_release);
}

DropbearLoader::PresetSnapshot DropbearLoader::CapturePresetSnapshot(bool includePendingFxEdit)
{
  PresetSnapshot snapshot;

  // Parameter values are cached from OnParamChange() instead of being read
  // ad-hoc here, so a comparison cannot mix values from different edits.
  for (int i = 0; i < kNumParams; i++)
    snapshot.params[static_cast<size_t>(i)] = mPresetParamCache[static_cast<size_t>(i)].load(std::memory_order_acquire);

  {
    std::lock_guard<std::mutex> lock(mPathMutex);

    for (int b = 0; b < kNumBands; b++)
      snapshot.models[static_cast<size_t>(b)] =
        mModelPaths[b].Get() != nullptr ? mModelPaths[b].Get() : "";

    for (int slot = 0; slot < kNumIRFiles; slot++)
      snapshot.irs[static_cast<size_t>(slot)] =
        mSharedIRPaths[slot].Get() != nullptr ? mSharedIRPaths[slot].Get() : "";
  }

  // FX chains are not parameters, so serialize their descriptions too. A
  // staged edit is overlaid on its scope for the dirty check: the audio thread
  // applies it a block later, and a reconciliation in between must not treat
  // the old chain as current and clear the flag the edit just set.
  EffectChain pendingChain;
  FxChainScope pendingScope = FxChainScope::BlockPost;
  int pendingBand = 0;
  bool hasPending = false;

  if (includePendingFxEdit && mNeedsFxEdit.load(std::memory_order_acquire))
  {
    std::lock_guard<std::mutex> lock(mFxEditMutex);
    pendingChain.enabled = mFxEdit.enabled;
    pendingChain.outputGainDb = mFxEdit.outputGainDb;
    pendingChain.nodes = mFxEdit.nodes;
    pendingScope = mFxEdit.scope;
    pendingBand = std::clamp(mFxEdit.band, 0, kNumBands - 1);
    hasPending = true;
  }

  const auto appendChain = [&snapshot, &pendingChain, &hasPending, pendingScope, pendingBand](const EffectChain& chain,
                                                                                              FxChainScope scope,
                                                                                              int band) {
    const bool usePending = hasPending && scope == pendingScope && band == pendingBand;
    snapshot.chains.push_back(ChainSnapshotBytes(usePending ? pendingChain : chain));
  };

  for (int path = 0; path < kNumPaths; path++)
  {
    appendChain(mGlobalPre[path], FxChainScope::GlobalPre, 0);
    appendChain(mGlobalPost[path], FxChainScope::GlobalPost, 0);
  }

  for (int b = 0; b < kNumBands; b++)
  {
    for (int path = 0; path < kNumPaths; path++)
    {
      appendChain(mBlockPre[b][path], FxChainScope::BlockPre, b);
      appendChain(mBlockPost[b][path], FxChainScope::BlockPost, b);
    }
  }

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    snapshot.folder = mPresetFolder;
    snapshot.name = mPresetName;
  }

  return snapshot;
}

void DropbearLoader::SetPresetBaseline()
{
  RefreshPresetParamCache();
  PresetSnapshot snapshot = CapturePresetSnapshot();

  {
    std::lock_guard<std::mutex> lock(mPresetSnapshotMutex);
    mSavedPresetSnapshot = std::move(snapshot);
  }

  mPresetDirty.store(false, std::memory_order_release);
}

void DropbearLoader::UpdatePresetDirtyState()
{
  if (mPresetDirtySuppression.load(std::memory_order_acquire) > 0)
    return;

  const PresetSnapshot current = CapturePresetSnapshot(true);
  bool dirty = false;

  {
    std::lock_guard<std::mutex> lock(mPresetSnapshotMutex);
    dirty = !(current == mSavedPresetSnapshot);
  }

  mPresetDirty.store(dirty, std::memory_order_release);
}

void DropbearLoader::MarkPresetDirty()
{
  if (mPresetDirtySuppression.load(std::memory_order_acquire) > 0)
    return;

  // OnParamChange can be called on the audio thread, so keep this path cheap.
  // OnIdle reconciles the flag against the real state, which also clears the
  // misleading dot after a restore touches every parameter.
  if (!mPresetDirty.exchange(true, std::memory_order_release))
    mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

DropbearLoader::PresetDirtySuppression::PresetDirtySuppression(DropbearLoader& plugin) : plugin(plugin)
{
  plugin.mPresetDirtySuppression.fetch_add(1, std::memory_order_acq_rel);
}

DropbearLoader::PresetDirtySuppression::~PresetDirtySuppression()
{
  plugin.mPresetDirtySuppression.fetch_sub(1, std::memory_order_acq_rel);
}

void DropbearLoader::SetParameterValue(int paramIdx, double value)
{
  if (paramIdx < 0 || paramIdx >= kNumParams)
    return;

  IParam* pParam = GetParam(paramIdx);

  if (std::fabs(pParam->Value() - value) < 1e-9)
    return;

  // Publish the value first so the audio thread sees it immediately, then let
  // iPlug notify the host and both parameter callbacks. The guard prevents the
  // nested OnParamChange() from repeating forced routing decisions.
  mApplyingForcedParam.store(true, std::memory_order_release);
  pParam->Set(value);
  SendParameterValueFromUI(paramIdx, pParam->GetNormalized());
  mApplyingForcedParam.store(false, std::memory_order_release);
}

void DropbearLoader::RefreshPresetUi()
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
  const size_t count = PresetManager::ListPresets(folder).size();
  const bool hasOther = count > (name.empty() ? 0u : 1u);

  if (mPresetNavControl)
    mPresetNavControl->SetArrowsEnabled(hasOther);

  if (IGraphics* pGraphics = GetUI())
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

void DropbearLoader::RequestPresetChange(std::function<void()> action)
{
  if (!action)
    return;

  UpdatePresetDirtyState();

  if (!mPresetDirty.load(std::memory_order_acquire))
  {
    action();
    return;
  }

  IGraphics* pGraphics = GetUI();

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
  pGraphics->ShowMessageBox(message.c_str(), "Unsaved preset changes",
                            kMB_YESNO,
                            [guard, action](EMsgBoxResult result) {
                              if (result == kYES)
                                guard->Invoke([action]() { action(); });
                            });
}

void DropbearLoader::StepPreset(int direction)
{
  std::string folder;
  std::string currentName;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    folder = mPresetFolder;
    currentName = mPresetName;
  }

  const std::vector<std::string> presets = PresetManager::ListPresets(folder);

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

void DropbearLoader::LoadPreset(const std::string& folder, const std::string& name)
{
  iplug::IByteChunk chunk;

  if (!PresetManager::Read(folder, name, chunk))
  {
    ReportLoadError("Could not load preset", "The preset file could not be read: " + folder + "/" + name);
    return;
  }

  int endPos = -1;

  {
    const PresetDirtySuppression suppress(*this);
    endPos = UnserializeState(chunk, 0);
  }

  if (endPos < 0)
  {
    ReportLoadError("Could not load preset", "The preset file has an unsupported state format.");
    return;
  }

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    mPresetFolder = folder;
    mPresetName = name;
    mPresetBrowserFolder = folder;
  }

  SetPresetBaseline();
  OnRestoreState();
  DirtyParametersFromUI();
  RefreshFxButtonStates();
  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void DropbearLoader::SavePreset(const std::string& requestedFolder, const std::string& requestedName)
{
  if (!PresetManager::IsValidFolder(requestedFolder) || !PresetManager::IsValidName(requestedName))
  {
    ReportLoadError("Could not save preset", "Enter a valid preset name and folder before saving.");
    return;
  }

  const std::string folder = requestedFolder;
  const std::string name = requestedName;

  if (!folder.empty() && !PresetManager::FolderExists(folder))
  {
    ReportLoadError("Could not save preset", "The folder \"" + folder + "\" does not exist. Create it first.");
    return;
  }

  IByteChunk chunk;
  const bool ok = SerializePresetState(chunk, folder, name) && PresetManager::Write(folder, name, chunk);

  if (!ok)
  {
    ReportLoadError("Could not save preset", "Check the preset name and that the AppData folder is writable.");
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

void DropbearLoader::RenamePreset(const std::string& folder,
                               const std::string& oldName,
                               const std::string& requestedName)
{
  if (!PresetManager::IsValidFolder(folder) || !PresetManager::IsValidName(oldName) ||
      !PresetManager::IsValidName(requestedName))
  {
    ReportLoadError("Could not rename preset", "Enter a valid preset name before renaming.");
    return;
  }

  const std::string safeName = requestedName;

  if (safeName == oldName)
    return;

  if (PresetManager::Exists(folder, safeName))
  {
    ReportLoadError("Could not rename preset",
                    "A preset named \"" + safeName + "\" already exists in " +
                      (folder.empty() ? "the root folder" : folder) + ".");
    return;
  }

  // v20 has no stored identity, so a filesystem rename is atomic and lossless.
  if (!PresetManager::Rename(folder, oldName, safeName))
  {
    ReportLoadError("Could not rename preset", "The preset file could not be moved: " + oldName);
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

void DropbearLoader::RenamePresetFolder(const std::string& oldFolder, const std::string& requestedFolder)
{
  if (!PresetManager::IsValidName(oldFolder) || !PresetManager::IsValidName(requestedFolder))
  {
    ReportLoadError("Could not rename folder", "Enter a valid folder name before renaming.");
    return;
  }

  if (oldFolder == requestedFolder)
    return;

  if (!PresetManager::FolderExists(oldFolder))
  {
    ReportLoadError("Could not rename folder", "The folder could not be found: " + oldFolder);
    return;
  }

  if (PresetManager::FolderExists(requestedFolder))
  {
    ReportLoadError("Could not rename folder", "A folder named \"" + requestedFolder + "\" already exists.");
    return;
  }

  // v20 stores no folder identity inside presets, so the whole folder can be
  // renamed in one filesystem operation with no staged copies to roll back.
  if (!PresetManager::RenameFolder(oldFolder, requestedFolder))
  {
    ReportLoadError("Could not rename folder", "The folder could not be moved: " + oldFolder);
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

void DropbearLoader::DeletePreset(const std::string& folder, const std::string& name)
{
  if (!PresetManager::IsValidFolder(folder) || !PresetManager::IsValidName(name))
    return;

  const std::string safeFolder = folder;
  const std::string safeName = name;

  if (!PresetManager::Delete(safeFolder, safeName))
  {
    ReportLoadError("Could not delete preset", "The preset file could not be removed: " + folder + "/" + name);
    return;
  }

  bool wasCurrent = false;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    wasCurrent = mPresetFolder == safeFolder && mPresetName == safeName;

    if (wasCurrent)
    {
      // The settings remain in memory as a New Preset, but the file is gone.
      mPresetName.clear();
      mPresetDirty.store(true, std::memory_order_release);
    }
  }

  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void DropbearLoader::SaveCurrentPreset()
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

void DropbearLoader::StartNewPreset()
{
  // RequestPresetChange() shows the same "unsaved changes. Discard them?"
  // confirmation used when switching presets, then runs this on the UI thread.
  RequestPresetChange([this]() {
    if (UnserializeState(mDefaultStateChunk, 0) < 0)
    {
      ReportLoadError("Could not start a new preset", "The default state could not be restored.");
      return;
    }

    OnRestoreState();
    DirtyParametersFromUI();
  });
}

void DropbearLoader::ResetCurrentPreset()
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

void DropbearLoader::RenameCurrentPreset()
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

void DropbearLoader::OpenSaveCopyPopup(bool newPreset)
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || mSaveCopyPopup == nullptr)
    return;

  const bool wasHidden = mSaveCopyPopup->IsHidden();
  CloseSettingsPopups();

  if (!wasHidden)
    return;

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
  mSaveCopyPopup->Hide(false);
}

void DropbearLoader::OpenPresetRenamePopup(const std::string& folder, const std::string& name)
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || mRenamePopup == nullptr || name.empty())
    return;

  const bool wasHidden = mRenamePopup->IsHidden();

  // The modal dialogs are separate top layers; never stack them.
  if (mSaveCopyPopup)
    mSaveCopyPopup->Hide(true);

  if (mCreateFolderPopup)
    mCreateFolderPopup->Hide(true);

  if (!wasHidden)
    return;

  mRenamePopup->SetPreset(folder, name);
  mRenamePopup->Hide(false);
}

void DropbearLoader::OpenFolderRenamePopup(const std::string& folder)
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || mRenamePopup == nullptr || folder.empty())
    return;

  const bool wasHidden = mRenamePopup->IsHidden();

  // The modal dialogs are separate top layers; never stack them.
  if (mSaveCopyPopup)
    mSaveCopyPopup->Hide(true);

  if (mCreateFolderPopup)
    mCreateFolderPopup->Hide(true);

  if (!wasHidden)
    return;

  mRenamePopup->SetFolder(folder);
  mRenamePopup->Hide(false);
}

void DropbearLoader::OpenCreateFolderPopup()
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || mCreateFolderPopup == nullptr)
    return;

  const bool wasHidden = mCreateFolderPopup->IsHidden();

  // These dialogs are separate top layers; never stack them.
  if (mSaveCopyPopup)
    mSaveCopyPopup->Hide(true);

  if (mRenamePopup)
    mRenamePopup->Hide(true);

  if (!wasHidden)
    return;

  mCreateFolderPopup->SetName("");
  mCreateFolderPopup->Hide(false);
}

void DropbearLoader::DeleteCurrentPreset()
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

void DropbearLoader::ConfirmDeletePreset(const std::string& folder, const std::string& name)
{
  IGraphics* pGraphics = GetUI();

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

void DropbearLoader::DeletePresetFolder(const std::string& folder)
{
  if (folder.empty() || !PresetManager::DeleteFolder(folder))
  {
    ReportLoadError("Could not delete folder", "The folder could not be removed: " + folder);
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

void DropbearLoader::CreatePresetFolder(const std::string& requestedFolder)
{
  if (!PresetManager::IsValidName(requestedFolder))
  {
    ReportLoadError("Could not create folder", "Enter a valid folder name.");
    return;
  }

  const std::string folder = requestedFolder;

  if (PresetManager::FolderExists(folder))
  {
    ReportLoadError("Could not create folder", "A folder named \"" + folder + "\" already exists.");
    return;
  }

  if (!PresetManager::EnsureDirectory(PresetManager::PresetDirectory(folder)))
  {
    ReportLoadError("Could not create folder", "The folder could not be created: " + folder);
    return;
  }

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    mPresetBrowserFolder = folder;
  }

  UpdatePresetManagerLists();
  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void DropbearLoader::OpenPresetManager()
{
  const bool wasHidden = mPresetPopup == nullptr || mPresetPopup->IsHidden();

  CloseSettingsPopups();

  if (mPresetPopup == nullptr || !wasHidden)
    return;

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    mPresetBrowserFolder = mPresetFolder;
  }

  UpdatePresetManagerLists();
  mPresetPopup->Hide(false);
}

void DropbearLoader::UpdatePresetManagerLists()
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
    presets = PresetManager::ListAllPresets();
  }
  else
  {
    for (const std::string& name : PresetManager::ListPresets(browserFolder))
      presets.push_back({browserFolder, name});
  }

  mPresetPopup->SetLists(PresetManager::ListFolders(), browserFolder, presets, selectedFolder, selectedName, dirty);
}
