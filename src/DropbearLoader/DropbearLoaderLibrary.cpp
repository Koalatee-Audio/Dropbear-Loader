// Shell services the library controller calls back into (LibraryHost). The
// library session, index snapshot, import/browse/manage flows and library UI
// live in LibraryController; Ui()/ReportError() are shared shell services
// implemented in DropbearLoaderPresets.cpp.

#include "DropbearLoader.h"

#include "PresetController.h"

#include <memory>

void DropbearLoader::MarkLabelsDirty()
{
  mNeedsLabelUpdate.store(true);
}

void DropbearLoader::MarkPresetUiDirty()
{
  mPreset.mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

std::shared_ptr<PresetCallbackGuard> DropbearLoader::PresetGuard()
{
  return mPreset.mPresetChangeAlive;
}
