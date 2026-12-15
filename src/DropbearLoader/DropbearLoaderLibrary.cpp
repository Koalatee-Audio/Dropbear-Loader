// Forwarders to the library controller, plus the shell services it calls back
// into (LibraryHost). The library session, index snapshot, import/browse/manage
// flows and library UI live in LibraryController.

#include "DropbearLoader.h"

#include "PresetController.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// --- LibraryHost: shell services --------------------------------------------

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

// --- Forwarders --------------------------------------------------------------

void DropbearLoader::OpenLibrary()
{
  mLibrary.OpenLibrary();
}

void DropbearLoader::OpenLibraryOrBrowse(bool allowModels,
                                         bool allowIRs,
                                         bool reverbIRsOnly,
                                         const char* title,
                                         const WDL_String& initialDir,
                                         std::function<void(const char*)> onPath)
{
  mLibrary.OpenLibraryOrBrowse(allowModels, allowIRs, reverbIRsOnly, title, initialDir, std::move(onPath));
}

void DropbearLoader::PumpLibraryWorker()
{
  mLibrary.PumpLibraryWorker();
}

void DropbearLoader::PollLibrarySearchEntry()
{
  mLibrary.PollLibrarySearchEntry();
}

void DropbearLoader::ImportLibraryFiles(bool reverbIr)
{
  mLibrary.ImportLibraryFiles(reverbIr);
}

void DropbearLoader::ImportLibraryFolder(bool reverbIr)
{
  mLibrary.ImportLibraryFolder(reverbIr);
}

void DropbearLoader::ApplyLibraryImport(const std::string& instrument,
                                        const std::string& modelType,
                                        const std::string& gearType,
                                        const std::string& toneType,
                                        bool reverbIr)
{
  mLibrary.ApplyLibraryImport(instrument, modelType, gearType, toneType, reverbIr);
}

void DropbearLoader::RescanLibrary()
{
  mLibrary.RescanLibrary();
}

void DropbearLoader::CancelLibraryImport()
{
  mLibrary.CancelLibraryImport();
}

void DropbearLoader::ChooseLibraryFolder()
{
  mLibrary.ChooseLibraryFolder();
}

void DropbearLoader::RenameLibraryItem(const std::string& hash, const std::string& displayName)
{
  mLibrary.RenameLibraryItem(hash, displayName);
}

void DropbearLoader::ToggleLibraryFavourite(const std::string& hash)
{
  mLibrary.ToggleLibraryFavourite(hash);
}

void DropbearLoader::OpenLibraryDetails(const std::string& hash)
{
  mLibrary.OpenLibraryDetails(hash);
}

void DropbearLoader::SaveLibraryDetails(const std::string& hash,
                                        const std::string& instrument,
                                        const std::string& modelType,
                                        const std::string& gear,
                                        const std::string& tone,
                                        const std::string& role)
{
  mLibrary.SaveLibraryDetails(hash, instrument, modelType, gear, tone, role);
}

void DropbearLoader::DeleteLibraryItem(const std::string& hash)
{
  mLibrary.DeleteLibraryItem(hash);
}

void DropbearLoader::RemoveLibraryDuplicates()
{
  mLibrary.RemoveLibraryDuplicates();
}
