#pragma once

// Machine-wide data root shared by presets and the user library.
//
// The root lives in settings.json under %LOCALAPPDATA%\Dropbear Loader
// (Application Support on macOS). It is configuration, not preset state: the
// preset browser and the library both resolve their folders from it.
//
// This header deliberately has no dependency on the library headers so preset
// code can include it on its own.

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <system_error>
#include <utility>

#include "IPlugPaths.h"
#include "json.hpp"

#if defined(_WIN32)
#include <shlobj.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace DataRoot
{
constexpr const char* kDataFolderName = "Dropbear Loader";
constexpr const char* kSettingsFileName = "settings.json";
constexpr int kSettingsSchemaVersion = 1;

// MAX_PATH is 260 including the terminator. The root leaves room for the
// per-file budget in LibraryLocation::FitFileName.
constexpr std::size_t kMaxRootPathUnits = 180;
constexpr std::uintmax_t kMaxSettingsBytes = 1024 * 1024;

struct Settings
{
  std::filesystem::path dataRoot;
  std::string lastImportDir;
};

/** Result of reading settings.json. Missing is not an error; Unreadable is. */
enum class ReadResult
{
  Loaded,
  Missing,
  Unreadable
};

/** path::u8string() is char8_t in C++20; WDL and the JSON layer take UTF-8 char*. */
inline std::string PathToUtf8(const std::filesystem::path& path)
{
  const auto utf8 = path.u8string();
  return std::string(reinterpret_cast<const char*>(utf8.data()), utf8.size());
}

inline std::filesystem::path PathFromUtf8(const std::string& text)
{
  return std::filesystem::u8path(text);
}

/** %LOCALAPPDATA%\Dropbear Loader (Application Support on macOS). */
inline std::filesystem::path AppDataDirectory()
{
  WDL_String support;
  iplug::AppSupportPath(support);

  if (support.GetLength() == 0)
    return {};

  return std::filesystem::u8path(support.Get()) / kDataFolderName;
}

inline std::filesystem::path DefaultRootFor(const std::filesystem::path& documentsDirectory)
{
  return documentsDirectory / kDataFolderName;
}

/** The user's Documents folder, resolved through the Windows known folder. */
inline std::filesystem::path DocumentsPath()
{
#if defined(_WIN32)
  PWSTR raw = nullptr;

  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, KF_FLAG_DEFAULT, nullptr, &raw)) && raw != nullptr)
  {
    const std::filesystem::path result(raw);
    CoTaskMemFree(raw);
    return result;
  }

  if (raw != nullptr)
    CoTaskMemFree(raw);

  if (const char* profile = std::getenv("USERPROFILE"))
    return std::filesystem::u8path(profile) / "Documents";

  return {};
#else
  const char* home = std::getenv("HOME");
  return home != nullptr ? std::filesystem::path(home) / "Documents" : std::filesystem::path();
#endif
}

inline std::filesystem::path DefaultRoot()
{
  return DefaultRootFor(DocumentsPath());
}

inline std::filesystem::path SettingsFilePath()
{
  return AppDataDirectory() / kSettingsFileName;
}

/**
 * Length in the units the platform's path limit counts. Windows limits UTF-16
 * units; POSIX limits bytes.
 */
inline std::size_t PathLengthUnits(const std::filesystem::path& path)
{
#if defined(_WIN32)
  return path.wstring().size();
#else
  return path.native().size();
#endif
}

inline bool IsValidRoot(const std::filesystem::path& root, std::string* reason = nullptr)
{
  const auto fail = [reason](const char* why) {
    if (reason != nullptr)
      *reason = why;
    return false;
  };

  if (root.empty())
    return fail("Choose a data folder.");

  if (!root.is_absolute())
    return fail("The data folder must be an absolute path.");

  std::error_code error;

  if (std::filesystem::exists(root, error) && !error && !std::filesystem::is_directory(root, error))
    return fail("The data path points at a file, not a folder.");

  if (PathLengthUnits(root) > kMaxRootPathUnits)
    return fail("The data folder path is too long.");

  return true;
}

inline bool ReadFileToString(const std::filesystem::path& path, std::string& out, std::uintmax_t maxBytes)
{
  out.clear();

  try
  {
    std::ifstream file(path, std::ios::binary | std::ios::ate);

    if (!file.good())
      return false;

    const std::streamoff size = file.tellg();

    if (size < 0 || static_cast<std::uintmax_t>(size) > maxBytes)
      return false;

    file.seekg(0, std::ios::beg);
    out.resize(static_cast<std::size_t>(size));

    if (size > 0)
      file.read(out.data(), size);

    return !file.bad() && file.gcount() == size;
  }
  catch (...)
  {
    out.clear();
    return false;
  }
}

inline std::filesystem::path UniqueTempPath(const std::filesystem::path& target)
{
  static std::atomic<unsigned> counter{0};
#if defined(_WIN32)
  const unsigned long processId = GetCurrentProcessId();
#else
  const unsigned long processId = static_cast<unsigned long>(::getpid());
#endif

#if defined(_WIN32)
  return std::filesystem::path(target.wstring() + L".tmp-" + std::to_wstring(processId) + L"-" +
                               std::to_wstring(counter.fetch_add(1, std::memory_order_relaxed)));
#else
  return std::filesystem::path(target.string() + ".tmp-" + std::to_string(processId) + "-" +
                               std::to_string(counter.fetch_add(1, std::memory_order_relaxed)));
#endif
}

/**
 * Writes through a temp file and replaces the target atomically.
 * The old file is never deleted first: a failure leaves it intact.
 */
inline bool WriteFileAtomically(const std::filesystem::path& path, const std::string& contents)
{
  try
  {
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);

    const auto tempPath = UniqueTempPath(path);

    {
      std::ofstream file(tempPath, std::ios::binary | std::ios::trunc);

      if (!file.good())
        return false;

      if (!contents.empty())
        file.write(contents.data(), static_cast<std::streamsize>(contents.size()));

      file.flush();

      if (!file.good())
      {
        file.close();
        std::filesystem::remove(tempPath, error);
        return false;
      }
    }

#if defined(_WIN32)
    if (!MoveFileExW(tempPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
      std::filesystem::remove(tempPath, error);
      return false;
    }
#else
    std::filesystem::rename(tempPath, path, error);

    if (error)
    {
      std::filesystem::remove(tempPath, error);
      return false;
    }
#endif

    return true;
  }
  catch (...)
  {
    return false;
  }
}

inline bool EnsureDirectory(const std::filesystem::path& path)
{
  try
  {
    if (path.empty())
      return false;

    std::error_code error;
    std::filesystem::create_directories(path, error);
    return !error;
  }
  catch (...)
  {
    return false;
  }
}

inline ReadResult ReadSettingsFile(const std::filesystem::path& file, Settings& out)
{
  out = {};

  std::string text;

  if (!ReadFileToString(file, text, kMaxSettingsBytes))
  {
    std::error_code error;
    return std::filesystem::exists(file, error) && !error ? ReadResult::Unreadable : ReadResult::Missing;
  }

  try
  {
    const nlohmann::json document = nlohmann::json::parse(text);

    if (!document.is_object())
      return ReadResult::Unreadable;

    if (document.contains("dataRoot") && document["dataRoot"].is_string())
      out.dataRoot = PathFromUtf8(document["dataRoot"].get<std::string>());
    else if (document.contains("libraryRoot") && document["libraryRoot"].is_string())
      out.dataRoot = PathFromUtf8(document["libraryRoot"].get<std::string>()); // pre-1.5 settings

    if (document.contains("lastImportDir") && document["lastImportDir"].is_string())
      out.lastImportDir = document["lastImportDir"].get<std::string>();

    return ReadResult::Loaded;
  }
  catch (...)
  {
    out = {};
    return ReadResult::Unreadable;
  }
}

inline bool WriteSettingsFile(const std::filesystem::path& file, const Settings& settings)
{
  try
  {
    nlohmann::json document;
    document["schemaVersion"] = kSettingsSchemaVersion;
    document["dataRoot"] = PathToUtf8(settings.dataRoot);
    document["lastImportDir"] = settings.lastImportDir;

    return WriteFileAtomically(file, document.dump(2));
  }
  catch (...)
  {
    return false;
  }
}

/** Validated settings for a specific file, without the shared cache. */
inline Settings LoadSettingsFrom(const std::filesystem::path& file,
                                 const std::filesystem::path& fallbackRoot = DefaultRoot())
{
  Settings settings;

  if (ReadSettingsFile(file, settings) == ReadResult::Loaded && IsValidRoot(settings.dataRoot))
    return settings;

  Settings fallback;
  fallback.dataRoot = fallbackRoot.empty() ? DefaultRoot() : fallbackRoot;
  return fallback;
}

namespace Detail
{
struct SettingsCache
{
  std::mutex mutex;
  std::filesystem::path file;
  Settings settings;
  bool valid = false;
};

inline SettingsCache& Cache()
{
  static SettingsCache cache;
  return cache;
}

inline void Store(const std::filesystem::path& file, const Settings& settings)
{
  SettingsCache& cache = Cache();
  std::lock_guard<std::mutex> lock(cache.mutex);
  cache.file = file;
  cache.settings = settings;
  cache.valid = true;
}
} // namespace Detail

/**
 * The shared settings, falling back to the default root when the file is
 * missing. An unreadable file keeps the last successfully loaded value, so a
 * transient lock cannot silently repoint the library.
 */
inline Settings LoadSettings()
{
  const auto file = SettingsFilePath();
  Settings loaded;

  switch (ReadSettingsFile(file, loaded))
  {
    case ReadResult::Loaded:
      if (IsValidRoot(loaded.dataRoot))
      {
        Detail::Store(file, loaded);
        return loaded;
      }
      break;
    case ReadResult::Missing:
      return Settings{DefaultRoot(), {}};
    case ReadResult::Unreadable:
      break;
  }

  Detail::SettingsCache& cache = Detail::Cache();
  std::lock_guard<std::mutex> lock(cache.mutex);

  if (cache.valid && cache.file == file)
    return cache.settings;

  return Settings{DefaultRoot(), {}};
}

/**
 * Read-modify-write of a settings file. Refuses to touch an unreadable file and
 * validates the root after the mutation, so a corrupt setting is never
 * overwritten by a routine update.
 *
 * fallback seeds a missing file (typically the root currently in use).
 */
inline bool UpdateSettingsFile(const std::filesystem::path& file,
                               const Settings& fallback,
                               const std::function<void(Settings&)>& mutate)
{
  if (!mutate)
    return false;

  Settings settings;

  switch (ReadSettingsFile(file, settings))
  {
    case ReadResult::Loaded: break;
    case ReadResult::Missing: settings = fallback; break;
    case ReadResult::Unreadable: return false;
  }

  mutate(settings);

  if (!IsValidRoot(settings.dataRoot))
    return false;

  if (!WriteSettingsFile(file, settings))
    return false;

  Detail::Store(file, settings);
  return true;
}

inline bool UpdateSettings(const std::function<void(Settings&)>& mutate)
{
  return UpdateSettingsFile(SettingsFilePath(), LoadSettings(), mutate);
}

inline bool SaveSettings(const Settings& settings)
{
  const auto file = SettingsFilePath();
  Settings existing;

  if (ReadSettingsFile(file, existing) == ReadResult::Unreadable)
    return false;

  if (!IsValidRoot(settings.dataRoot))
    return false;

  if (!WriteSettingsFile(file, settings))
    return false;

  Detail::Store(file, settings);
  return true;
}
} // namespace DataRoot
