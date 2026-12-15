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
