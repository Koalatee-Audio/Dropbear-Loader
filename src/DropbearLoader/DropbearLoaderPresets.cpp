// Forwarders to the preset controller, plus the shell services it calls back
// into (PresetHost). The preset identity, dirty tracking, files and UI live in
// PresetController.

#include "DropbearLoader.h"
#include "DropbearLoaderInternal.h"

#include "PresetManager.h"
#include "UiControls.h"

#include <string>

// --- PresetHost: shell services ---------------------------------------------

IGraphics* DropbearLoader::Ui()
{
  return GetUI();
}

ModalStack& DropbearLoader::Modals()
{
  return mModalStack;
}

void DropbearLoader::ReportError(const char* title, const std::string& message)
{
  ReportLoadError(title, message);
}

double DropbearLoader::ParamValue(int index) const
{
  return GetParam(index)->Value();
}

void DropbearLoader::PublishParamValue(int index, double value)
{
  IParam* pParam = GetParam(index);
  pParam->Set(value);
  SendParameterValueFromUI(index, pParam->GetNormalized());
}

int DropbearLoader::RestorePresetState(const IByteChunk& chunk)
{
  return UnserializeState(chunk, 0);
}

bool DropbearLoader::SerializePresetState(IByteChunk& chunk) const
{
  return WriteState(chunk);
}

void DropbearLoader::AfterStateRestore()
{
  OnRestoreState();
}

void DropbearLoader::SyncParamsFromUI()
{
  DirtyParametersFromUI();
}

void DropbearLoader::RefreshFxButtons()
{
  RefreshFxButtonStates();
}

// --- Forwarders --------------------------------------------------------------

void DropbearLoader::SetPresetBaseline()
{
  mPreset.SetPresetBaseline();
}

void DropbearLoader::MarkPresetDirty()
{
  mPreset.MarkPresetDirty();
}

void DropbearLoader::SetParameterValue(int paramIdx, double value)
{
  mPreset.SetParameterValue(paramIdx, value);
}

void DropbearLoader::RefreshPresetUi()
{
  mPreset.RefreshPresetUi();
}

void DropbearLoader::RequestPresetChange(std::function<void()> action)
{
  mPreset.RequestPresetChange(std::move(action));
}

void DropbearLoader::StepPreset(int direction)
{
  mPreset.StepPreset(direction);
}

void DropbearLoader::LoadPreset(const std::string& folder, const std::string& name)
{
  mPreset.LoadPreset(folder, name);
}

void DropbearLoader::SavePreset(const std::string& folder, const std::string& name)
{
  mPreset.SavePreset(folder, name);
}

void DropbearLoader::RenamePreset(const std::string& folder, const std::string& oldName,
                                  const std::string& requestedName)
{
  mPreset.RenamePreset(folder, oldName, requestedName);
}

void DropbearLoader::RenamePresetFolder(const std::string& oldFolder, const std::string& requestedFolder)
{
  mPreset.RenamePresetFolder(oldFolder, requestedFolder);
}

void DropbearLoader::SaveCurrentPreset()
{
  mPreset.SaveCurrentPreset();
}

void DropbearLoader::StartNewPreset()
{
  mPreset.StartNewPreset();
}

void DropbearLoader::ResetCurrentPreset()
{
  mPreset.ResetCurrentPreset();
}

void DropbearLoader::RenameCurrentPreset()
{
  mPreset.RenameCurrentPreset();
}

void DropbearLoader::OpenSaveCopyPopup(bool newPreset)
{
  mPreset.OpenSaveCopyPopup(newPreset);
}

void DropbearLoader::OpenPresetRenamePopup(const std::string& folder, const std::string& name)
{
  mPreset.OpenPresetRenamePopup(folder, name);
}

void DropbearLoader::OpenFolderRenamePopup(const std::string& folder)
{
  mPreset.OpenFolderRenamePopup(folder);
}

void DropbearLoader::OpenCreateFolderPopup()
{
  mPreset.OpenCreateFolderPopup();
}

void DropbearLoader::ConfirmDeletePreset(const std::string& folder, const std::string& name)
{
  mPreset.ConfirmDeletePreset(folder, name);
}

void DropbearLoader::DeleteCurrentPreset()
{
  mPreset.DeleteCurrentPreset();
}

void DropbearLoader::DeletePresetFolder(const std::string& folder)
{
  mPreset.DeletePresetFolder(folder);
}

void DropbearLoader::CreatePresetFolder(const std::string& folder)
{
  mPreset.CreatePresetFolder(folder);
}

void DropbearLoader::OpenPresetManager()
{
  mPreset.OpenPresetManager();
}

void DropbearLoader::UpdatePresetManagerLists()
{
  mPreset.UpdatePresetManagerLists();
}
