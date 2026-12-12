#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "LibraryIndex.h"
#include "LibraryLocation.h"
#include "LibraryManager.h"
#include "LibraryWorker.h"

/**
 * UI-thread owner of the library state: the index, its root and the background
 * worker. The plugin keeps one instance and drives it from OnIdle().
 *
 * All index mutations happen on the UI thread. The worker only reads/writes
 * files and hands finished results back through Pump().
 */
struct LibraryImportTags
{
  std::string instrument;
  std::string modelType;
  std::string gearType;
  std::string toneType;
};

class LibrarySession
{
public:
  /**
   * Overrides for tests and embedders. Empty fields use the per-user settings
   * file and the default Documents root.
   */
  struct Config
  {
    std::filesystem::path settingsFile;
    std::filesystem::path defaultRoot;
  };

  LibrarySession() = default;
  explicit LibrarySession(Config config) : mConfig(std::move(config)) {}
  ~LibrarySession() { mWorker.Stop(); }

  LibrarySession(const LibrarySession&) = delete;
  LibrarySession& operator=(const LibrarySession&) = delete;

  bool Load()
  {
    if (mLoaded)
      return true;

    const LibraryLocation::Settings settings = LoadSettings();
    mRoot = settings.dataRoot;

    if (mRoot.empty())
      mRoot = DefaultRoot();

    if (mRoot.empty())
      return false;

    mIndexFile = mRoot / "library.json";

    if (!mIndex.Load(mIndexFile, mRoot))
    {
      mIndex.Clear(); // the Rescan action rebuilds it from the files

      std::error_code error;

      if (std::filesystem::is_directory(mRoot, error) && !error)
        Rescan();
    }

    mLoaded = true;
    return true;
  }

  bool Loaded() const { return mLoaded; }
  const std::filesystem::path& Root() const { return mRoot; }
  const LibraryIndex& Index() const { return mIndex; }

  /**
   * Repoints the library at another folder and persists it in settings.json.
   * Existing presets resolve library files by content hash, so no preset
   * rewrite is needed; files outside any library keep their absolute paths.
   */
  bool SetRoot(const std::filesystem::path& root)
  {
    if (root.empty() || LibraryIndexDetail::PathsEqual(root, mRoot))
      return false;

    if (mWorker.IsBusy())
      return false;

    // Discard finished-but-unpumped work from the old root so it cannot be
    // applied to the new index.
    mWorker.TakeCompletedImport();
    mWorker.TakeCompletedRescan();
    mLastImport.reset();

    if (!UpdateSettings([&root](LibraryLocation::Settings& settings) { settings.dataRoot = root; }))
      return false;

    mRoot = root;
    mIndexFile = root / "library.json";

    if (!mIndex.Load(mIndexFile, mRoot))
    {
      mIndex.Clear();

      std::error_code error;

      if (std::filesystem::is_directory(mRoot, error) && !error)
        Rescan();
    }

    return true;
  }

  std::unordered_set<std::string> KnownHashes() const
  {
    std::unordered_set<std::string> hashes;

    for (const auto& item : mIndex.Items())
      hashes.insert(item.hash);

    return hashes;
  }

  const LibraryItem* FindByHash(const std::string& hash) const { return mIndex.FindByHash(hash); }

  bool ImportFiles(const std::vector<std::filesystem::path>& sources,
                   IrRole irRole = IrRole::Cab,
                   const LibraryImportTags& tags = {})
  {
    if (sources.empty())
      return false;

    LibraryWorker::ImportRequest request;
    request.dataRoot = mRoot;
    request.sources = sources;
    request.knownHashes = KnownHashes();
    request.irRole = irRole;
    request.instrument = tags.instrument;
    request.modelType = tags.modelType;
    request.gearType = tags.gearType;
    request.toneType = tags.toneType;
    return mWorker.StartImport(std::move(request));
  }

  bool ImportFolder(const std::filesystem::path& folder,
                    IrRole irRole = IrRole::Cab,
                    const LibraryImportTags& tags = {})
  {
    return ImportFiles(LibraryManager::CollectFolderSources(folder), irRole, tags);
  }

  bool Rescan()
  {
    LibraryWorker::RescanRequest request;
    request.dataRoot = mRoot;
    request.current = mIndex;
    return mWorker.StartRescan(std::move(request));
  }

  void Cancel() { mWorker.Cancel(); }
  LibraryWorker::Progress Progress() const { return mWorker.CurrentProgress(); }
  bool Busy() const { return mWorker.IsBusy(); }

  /** Drains finished work and persists the index. Returns true if it changed. */
  bool Pump()
  {
    bool changed = false;

    if (auto import = mWorker.TakeCompletedImport())
    {
      for (const auto& result : import->results)
      {
        if (result.status == LibraryManager::ImportStatus::Imported && mIndex.AddOrUpdate(result.item))
          changed = true;
      }

      mLastImport = std::move(*import);
    }

    if (auto rescan = mWorker.TakeCompletedRescan())
    {
      // The scan ran against an older snapshot: keep edits made meanwhile.
      rescan->PreserveMetadataFrom(mIndex);
      mIndex = std::move(*rescan);
      changed = true;
    }

    if (changed)
      Save();

    return changed;
  }

  /**
   * Merges items another instance wrote since this one loaded, then saves.
   * Disk entries whose file is gone are dropped first so a delete cannot be
   * resurrected by the merge.
   */
  bool Save()
  {
    LibraryIndex onDisk;

    if (onDisk.Load(mIndexFile, mRoot))
    {
      onDisk.RemoveMissingFiles();
      mIndex.MergeFrom(onDisk);
    }

    return mIndex.Save(mIndexFile, mRoot);
  }

  const std::optional<LibraryManager::ImportSummary>& LastImport() const { return mLastImport; }
  void ClearLastImport() { mLastImport.reset(); }

  bool Remove(const std::string& hash, std::string& error)
  {
    const LibraryItem* item = mIndex.FindByHash(hash);

    if (item == nullptr)
    {
      error = "The library item no longer exists.";
      return false;
    }

    std::error_code removeError;
    std::filesystem::remove(item->path, removeError);

    if (removeError)
    {
      error = "The file could not be deleted: " + removeError.message();
      return false;
    }

    mIndex.RemoveByHash(hash);
    Save();
    return true;
  }

  bool Rename(const std::string& hash, const std::string& displayName)
  {
    const LibraryItem* item = mIndex.FindByHash(hash);

    if (item == nullptr)
      return false;

    LibraryItem updated = *item;
    updated.displayName = displayName;
    // lastUsedAt doubles as the merge stamp between running instances.
    updated.lastUsedAt = LibraryLocation::UnixTimeNow();
    const bool changed = mIndex.Replace(updated);

    if (changed)
      Save();

    return changed;
  }

  bool ToggleFavourite(const std::string& hash)
  {
    const LibraryItem* item = mIndex.FindByHash(hash);

    if (item == nullptr)
      return false;

    LibraryItem updated = *item;
    updated.favourite = !updated.favourite;
    updated.lastUsedAt = LibraryLocation::UnixTimeNow();
    const bool changed = mIndex.Replace(updated);

    if (changed)
      Save();

    return changed;
  }

  /** Toggles Cab/Reverb for an IR and moves the file to the matching folder. */
  bool CycleIrRole(const std::string& hash)
  {
    const LibraryItem* item = mIndex.FindByHash(hash);

    if (item == nullptr || item->kind != LibraryKind::Ir)
      return false;

    return SetIrRole(hash, item->irRole == IrRole::Cab ? IrRole::Reverb : IrRole::Cab);
  }

  /** Moves an IR between the cab and reverb folders. Presets resolve by hash. */
  bool SetIrRole(const std::string& hash, IrRole role)
  {
    const LibraryItem* item = mIndex.FindByHash(hash);

    if (item == nullptr || item->kind != LibraryKind::Ir || item->irRole == role)
      return false;

    LibraryItem updated = *item;
    updated.irRole = role;
    updated.lastUsedAt = LibraryLocation::UnixTimeNow();

    const auto folder = mRoot / (role == IrRole::Reverb ? "Reverb IRs" : "Cab IRs");

    if (!LibraryLocation::EnsureDirectory(folder))
      return false;

    const auto target = folder / item->path.filename();

    if (!LibraryIndexDetail::PathsEqual(item->path, target))
    {
      std::error_code error;

      if (std::filesystem::exists(target, error) && !error)
      {
        // Content-addressed names mean an existing target is the same bytes;
        // drop the duplicate copy.
        std::filesystem::remove(item->path, error);
      }
      else
      {
        std::filesystem::rename(item->path, target, error);

        if (error)
          return false;
      }
    }

    updated.path = target;
    const bool changed = mIndex.Replace(updated);

    if (changed)
      Save();

    return changed;
  }

  bool SetInstrument(const std::string& hash, const std::string& value)
  {
    return SetStringTag(hash, &LibraryItem::instrument, value);
  }

  bool SetModelType(const std::string& hash, const std::string& value)
  {
    return SetStringTag(hash, &LibraryItem::modelType, value);
  }

  bool SetGear(const std::string& hash, const std::string& value)
  {
    return SetStringTag(hash, &LibraryItem::gearType, value);
  }

  bool SetTone(const std::string& hash, const std::string& value)
  {
    return SetStringTag(hash, &LibraryItem::toneType, value);
  }

  bool CycleInstrument(const std::string& hash)
  {
    static constexpr const char* kValues[] = {"Guitar", "Bass", "Other"};
    return CycleStringTag(hash, &LibraryItem::instrument, kValues, 3);
  }

  bool CycleModelType(const std::string& hash)
  {
    static constexpr const char* kValues[] = {"Head", "Full Rig"};
    return CycleStringTag(hash, &LibraryItem::modelType, kValues, 2);
  }

  bool CycleGear(const std::string& hash)
  {
    static constexpr const char* kValues[] = {"amp", "pedal", "pedal_amp", "amp_cab", "amp_pedal_cab", "preamp", "studio"};
    return CycleStringTag(hash, &LibraryItem::gearType, kValues, 7);
  }

  bool CycleTone(const std::string& hash)
  {
    static constexpr const char* kValues[] = {"clean", "overdrive", "crunch", "hi_gain", "fuzz"};
    return CycleStringTag(hash, &LibraryItem::toneType, kValues, 5);
  }

private:
  template <typename Member>
  bool SetStringTag(const std::string& hash, Member LibraryItem::*member, const std::string& value)
  {
    const LibraryItem* item = mIndex.FindByHash(hash);

    if (item == nullptr)
      return false;

    LibraryItem updated = *item;
    std::string& field = updated.*member;

    if (field == value)
      return false;

    field = value;
    updated.lastUsedAt = LibraryLocation::UnixTimeNow();
    const bool changed = mIndex.Replace(updated);

    if (changed)
      Save();

    return changed;
  }

  template <typename Member>
  bool CycleStringTag(const std::string& hash, Member LibraryItem::*member, const char* const* values, int count)
  {
    const LibraryItem* item = mIndex.FindByHash(hash);

    if (item == nullptr || count <= 0)
      return false;

    LibraryItem updated = *item;
    std::string& field = updated.*member;
    int current = -1;

    for (int i = 0; i < count; i++)
    {
      if (field == values[i])
      {
        current = i;
        break;
      }
    }

    field = values[(current + 1) % count];
    updated.lastUsedAt = LibraryLocation::UnixTimeNow();
    const bool changed = mIndex.Replace(updated);

    if (changed)
      Save();

    return changed;
  }

public:

private:
  LibraryLocation::Settings LoadSettings() const
  {
    if (mConfig.settingsFile.empty())
      return LibraryLocation::LoadSettings();

    return LibraryLocation::LoadSettingsFrom(mConfig.settingsFile, DefaultRoot());
  }

  std::filesystem::path DefaultRoot() const
  {
    return mConfig.defaultRoot.empty() ? LibraryLocation::DefaultRoot() : mConfig.defaultRoot;
  }

  bool UpdateSettings(const std::function<void(LibraryLocation::Settings&)>& mutate) const
  {
    if (mConfig.settingsFile.empty())
      return LibraryLocation::UpdateSettings(mutate);

    LibraryLocation::Settings fallback;
    fallback.dataRoot = mRoot.empty() ? DefaultRoot() : mRoot;
    return LibraryLocation::UpdateSettingsFile(mConfig.settingsFile, fallback, mutate);
  }

  Config mConfig;
  std::filesystem::path mRoot;
  std::filesystem::path mIndexFile;
  LibraryIndex mIndex;
  LibraryWorker mWorker;
  std::optional<LibraryManager::ImportSummary> mLastImport;
  bool mLoaded = false;
};
