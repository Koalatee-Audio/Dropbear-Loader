#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "StateFormat.h"
#include "wdlstring.h"

namespace iplug
{
namespace igraphics
{
class IGraphics;
} // namespace igraphics
} // namespace iplug

class LibraryBrowserPopupControl;
class LibraryDetailsPopupControl;
class LibraryIndex;
class LibrarySession;
struct PresetCallbackGuard;

/**
 * Shell services a library operation needs: the UI, an error report and the
 * cross-subsystem flags it sets. Implemented by DropbearLoader so the
 * controller never includes the plugin header.
 */
struct LibraryHost
{
  virtual ~LibraryHost() = default;

  virtual iplug::igraphics::IGraphics* Ui() = 0;
  virtual void ReportError(const char* title, const std::string& message) = 0;
  // Slot labels show library display names, so a library change dirties them.
  virtual void MarkLabelsDirty() = 0;
  // A library change can invalidate the preset's file identity view.
  virtual void MarkPresetUiDirty() = 0;
  // The preset callback guard shared with deferred preset dialogs.
  virtual std::shared_ptr<PresetCallbackGuard> PresetGuard() = 0;
};

/**
 * Owns the user-library session, the lock-protected index snapshot that preset
 * save/restore can read from another thread, and the library UI flows. The
 * session type stays incomplete here (destructor is out of line) so including
 * this header does not pull the library implementation into every TU.
 */
class LibraryController
{
public:
  LibraryController();
  ~LibraryController();

  LibraryController(const LibraryController&) = delete;
  LibraryController& operator=(const LibraryController&) = delete;

  void Init(LibraryHost& host) { mHost = &host; }

  LibraryHost* mHost = nullptr;

  // Null until the first library open.
  std::unique_ptr<LibrarySession> mSession;

  mutable std::mutex mSnapshotMutex;
  mutable std::shared_ptr<const LibraryIndex> mSnapshot;
  mutable std::filesystem::path mSnapshotRoot;
  mutable std::filesystem::file_time_type mSnapshotWriteTime{};
  mutable std::uintmax_t mSnapshotSize = 0;
  mutable bool mSnapshotStampValid = false;

  // Library UI, attached by the editor layout and driven from here.
  LibraryBrowserPopupControl* mLibraryPopup = nullptr;
  LibraryDetailsPopupControl* mLibraryDetailsPopup = nullptr;
  // Sources chosen in the file dialog while the import-tags popup is open.
  std::vector<std::filesystem::path> mPendingLibraryImport;
  // UI-only: the library popup shows live progress only across a busy edge.
  bool mLibraryWasBusy = false;
  // Throttles progress-only refreshes while an import/rescan runs.
  std::chrono::steady_clock::time_point mLibraryProgressStamp{};

  /** Records the snapshot's root and library.json stamp (caller holds the mutex). */
  void StampSnapshot(const std::filesystem::path& root) const;
  /** Cached index, re-read when library.json changed on disk. */
  std::shared_ptr<const LibraryIndex> Snapshot() const;
  std::string ResolvePath(const std::string& path, const StateFormat::ContentHash& hash) const;
  /** Library display name for a loaded path, or its filename when not in the library. */
  std::string FileDisplayName(const char* path) const;

  // Import, browse and manage flows.
  void OpenLibrary();
  /** Opens the browser in pick mode; onSelected receives an absolute path. */
  void OpenLibraryPicker(bool allowModels,
                         bool allowIRs,
                         bool reverbIRsOnly,
                         const char* title,
                         std::function<void(const std::string&)> onSelected,
                         std::function<void()> onBrowse);
  /**
   * Opens the library picker and falls back to the native file dialog from
   * BROWSE FILES. onPath runs with an absolute path that is valid only for the
   * duration of the call.
   */
  void OpenLibraryOrBrowse(bool allowModels,
                           bool allowIRs,
                           bool reverbIRsOnly,
                           const char* title,
                           const WDL_String& initialDir,
                           std::function<void(const char*)> onPath);
  void PumpLibraryWorker();
  void PollLibrarySearchEntry();
  void RefreshLibraryUi();
  void RefreshLibraryItems();
  void RefreshLibraryProgress();
  void ImportLibraryFiles(bool reverbIr);
  void ImportLibraryFolder(bool reverbIr);
  void ImportLibraryFolderSources(const std::filesystem::path& folder, bool reverbIr);
  /** Holds chosen sources and opens the tag editor before importing. */
  void BeginLibraryImport(std::vector<std::filesystem::path> sources, bool reverbIr);
  void ApplyLibraryImport(const std::string& instrument,
                          const std::string& modelType,
                          const std::string& gearType,
                          const std::string& toneType,
                          bool reverbIr);
  void RescanLibrary();
  void CancelLibraryImport();
  void ChooseLibraryFolder();
  void ChooseLibraryFolderAt(const std::filesystem::path& root);
  void RenameLibraryItem(const std::string& hash, const std::string& displayName);
  void ToggleLibraryFavourite(const std::string& hash);
  void OpenLibraryDetails(const std::string& hash);
  void SaveLibraryDetails(const std::string& hash,
                          const std::string& instrument,
                          const std::string& modelType,
                          const std::string& gear,
                          const std::string& tone,
                          const std::string& role);
  void DeleteLibraryItem(const std::string& hash);
  /** Confirms and deletes library files whose content exists twice. */
  void RemoveLibraryDuplicates();
};
