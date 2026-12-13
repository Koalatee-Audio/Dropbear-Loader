// User library: import, browse and manage NAM/IR files.

#include "DropbearLoader.h"
#include "DropbearLoaderInternal.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

#include "IconsFontRemix.h"
#include "LibrarySession.h"
#include "Sha256.h"
#include "UiLibraryBrowserPopup.h"
#include "UiLibraryDetailsPopup.h"

#if defined(_WIN32)
#include <commdlg.h>
#include <shlobj.h>
#include <windows.h>
#endif

namespace
{
std::string FormatItemDetail(const LibraryItem& item)
{
  std::string detail = item.kind == LibraryKind::Model
                         ? "NAM"
                         : (item.irRole == IrRole::Reverb ? "Reverb IR" : "Cab IR");

  const auto append = [&detail](const std::string& value) {
    if (value.empty())
      return;

    detail += " | ";
    detail += value;
  };

  if (item.kind == LibraryKind::Model)
  {
    append(item.modelType);
    append(item.instrument);
    append(item.gearType);
    append(item.toneType);
  }
  else
  {
    if (item.sampleRate > 0.0)
      append(std::to_string(static_cast<int>(std::lround(item.sampleRate / 1000.0))) + "k");

    if (item.channels == 1)
      append("mono");
    else if (item.channels == 2)
      append("stereo");
    else if (item.channels > 2)
      append(std::to_string(item.channels) + "ch");

    append(item.instrument);
  }

  return detail;
}

#if defined(_WIN32)
/** Multi-select open dialog; iPlug2's PromptForFile only returns one file. */
std::vector<std::filesystem::path> PromptForImportFiles(HWND owner, const std::filesystem::path& initialDir)
{
  std::vector<wchar_t> buffer(64 * 1024, 0);
  const std::wstring initial = initialDir.wstring();

  OPENFILENAMEW dialog{};
  dialog.lStructSize = sizeof(dialog);
  dialog.hwndOwner = owner;
  dialog.lpstrFilter = L"NAM and IR files\0*.nam;*.wav\0All files\0*.*\0";
  dialog.lpstrFile = buffer.data();
  dialog.nMaxFile = static_cast<DWORD>(buffer.size());
  dialog.lpstrInitialDir = initial.empty() ? nullptr : initial.c_str();
  dialog.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

  if (!GetOpenFileNameW(&dialog))
    return {};

  // Single selection: the buffer is one full path. Multi-selection: the first
  // string is the directory, followed by each file name, then a double null.
  const std::wstring directory = buffer.data();
  const wchar_t* cursor = buffer.data() + directory.size() + 1;

  std::vector<std::filesystem::path> files;

  if (*cursor == L'\0')
  {
    files.emplace_back(directory);
    return files;
  }

  while (*cursor != L'\0')
  {
    const std::wstring name = cursor;
    cursor += name.size() + 1;
    files.push_back(std::filesystem::path(directory) / name);
  }

  return files;
}

int CALLBACK BrowseFolderCallback(HWND hwnd, UINT message, LPARAM, LPARAM data)
{
  if (message == BFFM_INITIALIZED && data != 0)
    SendMessageW(hwnd, BFFM_SETSELECTIONW, TRUE, data);

  return 0;
}

/** Folder picker that actually opens at \p initial (iPlug2's ignores it). */
bool PromptForDirectoryAt(HWND owner, const std::filesystem::path& initial, std::filesystem::path& out)
{
  wchar_t display[MAX_PATH] = {};
  const std::wstring initialText = initial.wstring();

  BROWSEINFOW info{};
  info.hwndOwner = owner;
  info.pszDisplayName = display;
  info.lpszTitle = L"Choose a folder";
  info.ulFlags = BIF_USENEWUI | BIF_RETURNONLYFSDIRS;
  info.lpfn = BrowseFolderCallback;
  info.lParam = reinterpret_cast<LPARAM>(initialText.c_str());

  PIDLIST_ABSOLUTE idList = SHBrowseForFolderW(&info);

  if (idList == nullptr)
    return false;

  wchar_t path[MAX_PATH] = {};
  const bool ok = SHGetPathFromIDListW(idList, path) != FALSE;
  CoTaskMemFree(idList);

  if (ok)
    out = std::filesystem::path(path);

  return ok;
}
#endif

} // namespace

void DropbearLoader::OpenLibrary()
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || mLibraryPopup == nullptr)
    return;

  CloseSettingsPopups();

  if (!mLibrarySession)
  {
    mLibrarySession = std::make_unique<LibrarySession>();

    if (!mLibrarySession->Load())
    {
      mLibrarySession.reset();
      ReportLoadError("Could not open the library", "The data folder is not available.");
      return;
    }
  }

  RefreshLibraryUi();
  mLibraryPopup->SetManageMode();
  mLibraryPopup->Open();
}

void DropbearLoader::OpenLibraryPicker(bool allowModels,
                                      bool allowIRs,
                                      bool reverbIRsOnly,
                                      const char* title,
                                      std::function<void(const std::string&)> onSelected,
                                      std::function<void()> onBrowse,
                                      bool keepFxChainPopup)
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || mLibraryPopup == nullptr)
    return;

  CloseSettingsPopups(keepFxChainPopup);

  if (!mLibrarySession)
  {
    mLibrarySession = std::make_unique<LibrarySession>();

    if (!mLibrarySession->Load())
    {
      mLibrarySession.reset();
      ReportLoadError("Could not open the library", "The data folder is not available.");
      return;
    }
  }

  mLibraryPopup->SetPickMode(
    allowModels, allowIRs, reverbIRsOnly, title,
    [this, onSelected = std::move(onSelected)](const std::string& hash) {
      if (!mLibrarySession || !onSelected)
        return;

      if (const LibraryItem* item = mLibrarySession->FindByHash(hash))
        onSelected(LibraryLocation::PathToUtf8(item->path));
    },
    std::move(onBrowse));

  RefreshLibraryUi();
  mLibraryPopup->Open();
}

void DropbearLoader::OpenLibraryOrBrowse(bool allowModels,
                                         bool allowIRs,
                                         bool reverbIRsOnly,
                                         const char* title,
                                         const WDL_String& initialDir,
                                         std::function<void(const char*)> onPath,
                                         bool keepFxChainPopup)
{
  if (!onPath)
    return;

  OpenLibraryPicker(
    allowModels, allowIRs, reverbIRsOnly, title, [onPath](const std::string& path) { onPath(path.c_str()); },
    [this, allowModels, initialDir, onPath]() {
      IGraphics* pGraphics = GetUI();

      if (pGraphics == nullptr)
        return;

      WDL_String fileName;
      WDL_String dir;
      dir.Set(initialDir.Get());

      pGraphics->PromptForFile(
        fileName, dir, EFileAction::Open, allowModels ? "nam" : "wav",
        [this, onPath](const WDL_String& chosenFile, const WDL_String&) {
          if (chosenFile.GetLength() == 0)
            return;

          if (mLibraryPopup != nullptr)
            mLibraryPopup->Hide(true);

          onPath(chosenFile.Get());
        });
    },
    keepFxChainPopup);
}

void DropbearLoader::PumpLibraryWorker()
{
  if (!mLibrarySession)
    return;

  const bool changed = mLibrarySession->Pump();
  const bool busy = mLibrarySession->Busy();

  if (changed)
    mNeedsLabelUpdate.store(true);

  const bool busyEdge = mLibraryWasBusy != busy;

  // Refresh fully when the index changed or a job starts/stops; otherwise
  // update only the progress text, throttled, so a busy import does not
  // rebuild the whole browser every frame.
  if (changed || busyEdge)
  {
    RefreshLibraryUi();
    mLibraryProgressStamp = std::chrono::steady_clock::now();
  }
  else if (busy && std::chrono::steady_clock::now() - mLibraryProgressStamp >= std::chrono::milliseconds(100))
  {
    RefreshLibraryProgress();
    mLibraryProgressStamp = std::chrono::steady_clock::now();
  }

  mLibraryWasBusy = busy;
}

void DropbearLoader::PollLibrarySearchEntry()
{
  if (mLibraryPopup != nullptr)
    mLibraryPopup->PollSearchEntry();
}

void DropbearLoader::RefreshLibraryItems()
{
  if (mLibrarySession == nullptr || mLibraryPopup == nullptr)
    return;

  // Publish a copy for preset save/restore, which may run on another thread.
  {
    std::lock_guard<std::mutex> lock(mLibrarySnapshotMutex);
    mLibrarySnapshot = std::make_shared<const LibraryIndex>(mLibrarySession->Index());
    StampLibrarySnapshot(mLibrarySession->Root());
  }

  std::vector<LibraryBrowserPopupControl::Item> items;
  items.reserve(mLibrarySession->Index().Items().size());

  for (const auto& entry : mLibrarySession->Index().Items())
  {
    LibraryBrowserPopupControl::Item item;
    item.hash = entry.hash;
    item.name = entry.displayName;
    item.detail = FormatItemDetail(entry);
    item.favourite = entry.favourite;
    item.isModel = entry.kind == LibraryKind::Model;
    item.isReverbIr = entry.irRole == IrRole::Reverb;
    item.instrument = entry.instrument;
    item.modelType = entry.modelType;
    item.gearType = entry.gearType;
    item.toneType = entry.toneType;
    items.push_back(std::move(item));
  }

  mLibraryPopup->SetItems(std::move(items));
}

void DropbearLoader::RefreshLibraryProgress()
{
  if (mLibrarySession == nullptr || mLibraryPopup == nullptr)
    return;

  const LibraryWorker::Progress progress = mLibrarySession->Progress();
  std::string status;

  if (progress.busy)
  {
    status = "Working " + std::to_string(progress.filesDone) + "/" + std::to_string(progress.filesTotal);

    // A rescan reports files only; an import also reports bytes.
    if (progress.bytesTotal > 0)
    {
      const int percent = static_cast<int>((progress.bytesDone * 100u) / progress.bytesTotal);
      status += " - " + std::to_string(percent) + "%";
    }
  }
  else if (const auto& last = mLibrarySession->LastImport())
  {
    status = "Imported " + std::to_string(last->imported) + ", duplicates " +
             std::to_string(last->alreadyPresent) + ", invalid " + std::to_string(last->invalid) +
             ", failed " + std::to_string(last->failed);

    if (last->WasCancelled())
      status += ", cancelled";
  }
  else
  {
    status = std::to_string(mLibrarySession->Index().Items().size()) + " file(s) - " +
             LibraryLocation::PathToUtf8(mLibrarySession->Root());
  }

  mLibraryPopup->SetProgress(progress.busy, status);
}

void DropbearLoader::RefreshLibraryUi()
{
  RefreshLibraryItems();
  RefreshLibraryProgress();
}

void DropbearLoader::ImportLibraryFiles(bool reverbIr)
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || mLibrarySession == nullptr)
    return;

#if defined(_WIN32)
  const LibraryLocation::Settings settings = LibraryLocation::LoadSettings();
  const auto initialDir =
    settings.lastImportDir.empty() ? std::filesystem::path() : std::filesystem::u8path(settings.lastImportDir);
  const auto files = PromptForImportFiles(static_cast<HWND>(pGraphics->GetWindow()), initialDir);

  if (files.empty())
    return;

  if (!initialDir.empty() || files.front().has_parent_path())
  {
    const std::string importDir = LibraryLocation::PathToUtf8(files.front().parent_path());
    LibraryLocation::UpdateSettings(
      [&importDir](LibraryLocation::Settings& settings) { settings.lastImportDir = importDir; });
  }

  BeginLibraryImport(files, reverbIr);
#else
  WDL_String fileName;
  WDL_String initialDir;

  pGraphics->PromptForFile(fileName, initialDir, EFileAction::Open, "nam wav",
                           [this, reverbIr](const WDL_String& chosenFile, const WDL_String&) {
                             if (chosenFile.GetLength() == 0 || !mLibrarySession)
                               return;

                             BeginLibraryImport({std::filesystem::u8path(chosenFile.Get())}, reverbIr);
                           });
#endif
}

void DropbearLoader::ImportLibraryFolder(bool reverbIr)
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || mLibrarySession == nullptr)
    return;

  std::filesystem::path folder;
  const LibraryLocation::Settings settings = LibraryLocation::LoadSettings();
  const auto initial = settings.lastImportDir.empty() ? mLibrarySession->Root()
                                                      : std::filesystem::u8path(settings.lastImportDir);

#if defined(_WIN32)
  if (!PromptForDirectoryAt(static_cast<HWND>(pGraphics->GetWindow()), initial, folder))
    return;
#else
  WDL_String directory;
  directory.Set(LibraryLocation::PathToUtf8(initial).c_str());
  pGraphics->PromptForDirectory(directory, [this, reverbIr](const WDL_String&, const WDL_String& chosenDir) {
    if (chosenDir.GetLength() > 0 && mLibrarySession)
      ImportLibraryFolderSources(std::filesystem::u8path(chosenDir.Get()), reverbIr);
  });
  return;
#endif

  ImportLibraryFolderSources(folder, reverbIr);
}

void DropbearLoader::ImportLibraryFolderSources(const std::filesystem::path& folder, bool reverbIr)
{
  if (mLibrarySession == nullptr)
    return;

  const auto sources = LibraryManager::CollectFolderSources(folder);

  if (sources.empty())
  {
    ReportLoadError("Nothing to import", "No .nam or .wav files were found in that folder.");
    return;
  }

  LibraryLocation::UpdateSettings(
    [&folder](LibraryLocation::Settings& settings) { settings.lastImportDir = LibraryLocation::PathToUtf8(folder); });

  BeginLibraryImport(sources, reverbIr);
}

void DropbearLoader::BeginLibraryImport(std::vector<std::filesystem::path> sources, bool reverbIr)
{
  if (sources.empty() || mLibrarySession == nullptr || mLibraryDetailsPopup == nullptr)
    return;

  mPendingLibraryImport = std::move(sources);

  LibraryDetailsPopupControl::Values defaults;
  defaults.role = reverbIr ? "Reverb" : "Cab";

  bool hasModels = false;
  bool hasIrs = false;

  for (const auto& source : mPendingLibraryImport)
  {
    const std::string extension = LibraryManager::Detail::LowerExtension(source);

    if (extension == ".nam")
      hasModels = true;
    else if (extension == ".wav")
      hasIrs = true;
  }

  mLibraryDetailsPopup->OpenForImport(defaults, hasModels, hasIrs);
}

void DropbearLoader::ApplyLibraryImport(const std::string& instrument,
                                        const std::string& modelType,
                                        const std::string& gearType,
                                        const std::string& toneType,
                                        bool reverbIr)
{
  if (mLibrarySession == nullptr || mPendingLibraryImport.empty())
    return;

  LibraryManager::ImportTags tags;
  tags.instrument = instrument;
  tags.modelType = modelType;
  tags.gearType = gearType;
  tags.toneType = toneType;

  mLibrarySession->ClearLastImport();

  if (!mLibrarySession->ImportFiles(mPendingLibraryImport, reverbIr ? IrRole::Reverb : IrRole::Cab, tags))
    ReportLoadError("Could not import files", "A library task is already running.");

  mPendingLibraryImport.clear();
}

void DropbearLoader::RescanLibrary()
{
  if (mLibrarySession == nullptr)
    return;

  if (!mLibrarySession->Rescan())
    ReportLoadError("Could not rescan the library", "Another library task is already running.");
}

void DropbearLoader::CancelLibraryImport()
{
  if (mLibrarySession != nullptr)
    mLibrarySession->Cancel();
}

void DropbearLoader::ChooseLibraryFolder()
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || mLibrarySession == nullptr)
    return;

#if defined(_WIN32)
  std::filesystem::path root;

  if (!PromptForDirectoryAt(static_cast<HWND>(pGraphics->GetWindow()), mLibrarySession->Root(), root))
    return;

  ChooseLibraryFolderAt(root);
#else
  WDL_String directory;
  directory.Set(LibraryLocation::PathToUtf8(mLibrarySession->Root()).c_str());

  pGraphics->PromptForDirectory(directory, [this](const WDL_String&, const WDL_String& chosenDir) {
    if (chosenDir.GetLength() > 0 && mLibrarySession)
      ChooseLibraryFolderAt(std::filesystem::u8path(chosenDir.Get()));
  });
#endif
}

void DropbearLoader::ChooseLibraryFolderAt(const std::filesystem::path& root)
{
  if (mLibrarySession == nullptr)
    return;

  if (LibraryIndexDetail::PathsEqual(root, mLibrarySession->Root()))
    return;

  std::string reason;

  if (!LibraryLocation::IsValidRoot(root, &reason))
  {
    ReportLoadError("Could not use that data folder", reason);
    return;
  }

  IGraphics* graphics = GetUI();

  if (graphics == nullptr)
    return;

  const std::string rootText = LibraryLocation::PathToUtf8(root);
  const std::string message =
    "Use this folder from now on?\n\n" + rootText +
    "\n\nPresets and the library will be read from and saved to this folder. Nothing is moved: existing files stay "
    "in the old folder. Presets resolve imported files by content hash, so they keep working.";
  const auto guard = mPresetChangeAlive;
  graphics->ShowMessageBox(
    message.c_str(), "Set data folder", kMB_YESNO, [this, guard, root](EMsgBoxResult result) {
      if (result != kYES)
        return;

      guard->Invoke([this, root]() {
        if (mLibrarySession == nullptr)
          return;

        if (!mLibrarySession->SetRoot(root))
        {
          ReportLoadError("Could not change data folder",
                          "The settings file could not be written, or a library task is still running.");
          return;
        }

        RefreshLibraryUi();
        mNeedsLabelUpdate.store(true);
        mNeedsPresetUiUpdate.store(true, std::memory_order_release);
      });
    });
}

void DropbearLoader::RenameLibraryItem(const std::string& hash, const std::string& displayName)
{
  if (mLibrarySession != nullptr && mLibrarySession->Rename(hash, displayName))
  {
    // Slot labels show the library display name, so they must refresh too.
    mNeedsLabelUpdate.store(true);
    RefreshLibraryUi();
  }
}

void DropbearLoader::ToggleLibraryFavourite(const std::string& hash)
{
  if (mLibrarySession != nullptr && mLibrarySession->ToggleFavourite(hash))
    RefreshLibraryUi();
}

void DropbearLoader::SaveLibraryDetails(const std::string& hash,
                                        const std::string& instrument,
                                        const std::string& modelType,
                                        const std::string& gear,
                                        const std::string& tone,
                                        const std::string& role)
{
  if (mLibrarySession == nullptr)
    return;

  LibraryManager::ImportTags tags;
  tags.instrument = instrument;
  tags.modelType = modelType;
  tags.gearType = gear;
  tags.toneType = tone;

  // One index write and one UI refresh for the whole edit.
  if (mLibrarySession->UpdateTags(hash, tags, role == "Reverb" ? IrRole::Reverb : IrRole::Cab))
    RefreshLibraryUi();
}

void DropbearLoader::OpenLibraryDetails(const std::string& hash)
{
  if (mLibrarySession == nullptr || mLibraryDetailsPopup == nullptr)
    return;

  const LibraryItem* item = mLibrarySession->FindByHash(hash);

  if (item == nullptr)
    return;

  LibraryDetailsPopupControl::Values values;
  values.instrument = item->instrument;
  values.modelType = item->modelType;
  values.gear = item->gearType;
  values.tone = item->toneType;
  values.role = item->irRole == IrRole::Reverb ? "Reverb" : "Cab";

  mLibraryDetailsPopup->OpenForItem(hash, item->kind == LibraryKind::Model, item->kind == LibraryKind::Ir, values);
}

void DropbearLoader::DeleteLibraryItem(const std::string& hash)
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || mLibrarySession == nullptr)
    return;

  const LibraryItem* item = mLibrarySession->FindByHash(hash);

  if (item == nullptr)
    return;

  const std::string name = item->displayName;
  const std::string message = "Delete \"" + name +
                              "\" from the library?\n\nPresets that reference this file will lose it.";
  const auto guard = mPresetChangeAlive;

  pGraphics->ShowMessageBox(message.c_str(), "Delete library file", kMB_YESNO,
                            [this, guard, hash](EMsgBoxResult result) {
                              if (result != kYES)
                                return;

                              guard->Invoke([this, hash]() {
                                if (!mLibrarySession)
                                  return;

                                std::string error;

                                if (!mLibrarySession->Remove(hash, error))
                                  ReportLoadError("Could not delete library file", error);

                                RefreshLibraryUi();
                              });
                            });
}

void DropbearLoader::RemoveLibraryDuplicates()
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr || mLibrarySession == nullptr)
    return;

  const auto duplicates = mLibrarySession->FindDuplicateFiles();

  if (duplicates.empty())
  {
    pGraphics->ShowMessageBox("No duplicate files were found in the library.", "Remove duplicates", kMB_OK,
                              nullptr);
    return;
  }

  std::string message = "Delete " + std::to_string(duplicates.size()) + " duplicate file(s)?\n\n";

  constexpr std::size_t kMaxListed = 12;

  for (std::size_t i = 0; i < duplicates.size() && i < kMaxListed; i++)
    message += LibraryLocation::PathToUtf8(duplicates[i].filename()) + "\n";

  if (duplicates.size() > kMaxListed)
    message += "...\n";

  message += "\nThe library keeps one copy of each file.";
  const auto guard = mPresetChangeAlive;

  pGraphics->ShowMessageBox(message.c_str(), "Remove duplicates", kMB_YESNO,
                            [this, guard, duplicates](EMsgBoxResult result) {
                              if (result != kYES)
                                return;

                              guard->Invoke([this, duplicates]() {
                                if (!mLibrarySession)
                                  return;

                                std::string error;

                                if (!mLibrarySession->RemoveFiles(duplicates, error))
                                  ReportLoadError("Could not remove duplicates", error);

                                RefreshLibraryUi();
                              });
                            });
}

void DropbearLoader::StampLibrarySnapshot(const std::filesystem::path& root) const
{
  mLibrarySnapshotRoot = root;

  std::error_code error;
  const auto indexFile = root / "library.json";
  const auto writeTime = std::filesystem::last_write_time(indexFile, error);

  if (error)
  {
    mLibrarySnapshotStampValid = false;
    mLibrarySnapshotWriteTime = {};
    mLibrarySnapshotSize = 0;
    return;
  }

  const auto size = std::filesystem::file_size(indexFile, error);
  mLibrarySnapshotStampValid = !error;
  mLibrarySnapshotWriteTime = writeTime;
  mLibrarySnapshotSize = error ? 0 : size;
}

std::shared_ptr<const LibraryIndex> DropbearLoader::LibrarySnapshot() const
{
  std::lock_guard<std::mutex> lock(mLibrarySnapshotMutex);

  const LibraryLocation::Settings settings = LibraryLocation::LoadSettings();
  const auto root = settings.dataRoot.empty() ? LibraryLocation::DefaultRoot() : settings.dataRoot;
  const auto indexFile = root / "library.json";

  std::error_code error;
  const auto writeTime = std::filesystem::last_write_time(indexFile, error);
  const bool stampValid = !error;
  std::uintmax_t size = 0;

  if (stampValid)
  {
    size = std::filesystem::file_size(indexFile, error);

    if (error)
      size = 0;
  }

  const bool sameStamp =
    mLibrarySnapshotStampValid == stampValid &&
    (!stampValid || (mLibrarySnapshotWriteTime == writeTime && mLibrarySnapshotSize == size));

  if (mLibrarySnapshot && mLibrarySnapshotRoot == root && sameStamp)
    return mLibrarySnapshot;

  // (Re)read the index when the file changed or nothing is cached yet.
  LibraryIndex loaded;

  if (loaded.Load(indexFile, root))
    mLibrarySnapshot = std::make_shared<const LibraryIndex>(std::move(loaded));
  else
    mLibrarySnapshot = std::make_shared<const LibraryIndex>();

  StampLibrarySnapshot(root);
  return mLibrarySnapshot;
}

std::string DropbearLoader::ResolveLibraryPath(const std::string& path, const StateFormat::ContentHash& hash) const
{
  const auto snapshot = LibrarySnapshot();
  return ResolveContentPath(path, Sha256::ToHex(hash), *snapshot);
}

std::string DropbearLoader::FileDisplayName(const char* path) const
{
  if (path == nullptr || path[0] == '\0')
    return {};

  const std::string stored(path);
  const auto snapshot = LibrarySnapshot();

  if (const LibraryItem* item = snapshot->FindByPath(LibraryLocation::PathFromUtf8(stored)))
    return item->displayName;

  // The index may be missing or stale: never show the physical hash suffix.
  return LibraryIndexDetail::DisplayNameFromFileName(
    LibraryLocation::PathToUtf8(std::filesystem::u8path(stored).stem()));
}
