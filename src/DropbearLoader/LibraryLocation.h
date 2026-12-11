#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "IPlugPaths.h"
#include "json.hpp"

#if defined(_WIN32)
#include <shlobj.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

/**
 * Shared locations and small file helpers for the user library.
 *
 * The library root is machine configuration, not preset state. Both the
 * standalone app and the VST3 read it from
 * %LOCALAPPDATA%\Dropbear Loader\settings.json on Windows (Application Support
 * on macOS).
 */
namespace LibraryLocation
{
constexpr const char* kDataFolderName = "Dropbear Loader";
constexpr const char* kSettingsFileName = "settings.json";
constexpr int kSettingsSchemaVersion = 1;

// MAX_PATH is 260 including the terminator. Leave room for "Models\",
// a readable name, the hash suffix, the extension and an atomic temp suffix.
constexpr std::size_t kMaxLibraryPathUnits = 232;
// The root itself must leave room for the per-file budget above.
constexpr std::size_t kMaxRootPathUnits = 180;
constexpr std::uintmax_t kMaxSettingsBytes = 1024 * 1024;

struct Settings
{
  std::filesystem::path dataRoot;
  std::string lastImportDir;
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

inline std::int64_t UnixTimeNow()
{
  return std::chrono::duration_cast<std::chrono::seconds>(
           std::chrono::system_clock::now().time_since_epoch())
    .count();
}

/** %LOCALAPPDATA%\Dropbear Loader (Application Support on macOS). */
inline std::filesystem::path AppDataDirectory()
{
  WDL_String support;
  iplug::AppSupportPath(support);

  if (support.GetLength() == 0)
    return {};

  return std::filesystem::u8path(support.Get()) / "Dropbear Loader";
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

  if (root.wstring().size() > kMaxRootPathUnits)
    return fail("The data folder path is too long.");

  return true;
}

/**
 * Fits "<baseName>-<hash><extension>" inside maxPathUnits including the
 * directory. The base name is truncated on a UTF-8 code point boundary.
 *
 * Byte length is a conservative upper bound for Windows' UTF-16 unit count, so
 * truncating to an available byte budget can never exceed the unit budget.
 * Returns an empty string when even the hash and extension do not fit.
 */
inline std::string FitFileName(const std::filesystem::path& directory,
                               const std::string& baseName,
                               const std::string& hashSuffix,
                               const std::string& extension,
                               std::size_t maxPathUnits = kMaxLibraryPathUnits)
{
  const std::size_t directoryUnits = directory.wstring().size();

  if (directoryUnits + 1 >= maxPathUnits)
    return {};

  // separator + "-" + hash + extension
  const std::size_t reserved = directoryUnits + 1 + 1 + hashSuffix.size() + extension.size();

  if (reserved >= maxPathUnits)
    return {};

  const std::size_t available = maxPathUnits - reserved;
  std::string stem = baseName.empty() ? std::string("File") : baseName;

  while (stem.size() > available)
  {
    std::size_t index = stem.size();

    while (index > 0 && (static_cast<unsigned char>(stem[index - 1]) & 0xC0u) == 0x80u)
      --index;

    if (index > 0)
      --index;

    stem.erase(index);
  }

  while (!stem.empty() && (stem.back() == ' ' || stem.back() == '.'))
    stem.pop_back();

  if (stem.empty())
    return {};

  return stem + "-" + hashSuffix + extension;
}

inline bool ReadSettingsFile(const std::filesystem::path& file, Settings& out)
{
  out = {};

  std::string text;

  if (!ReadFileToString(file, text, kMaxSettingsBytes))
    return false;

  try
  {
    const nlohmann::json document = nlohmann::json::parse(text);

    if (!document.is_object())
      return false;

    if (document.contains("dataRoot") && document["dataRoot"].is_string())
      out.dataRoot = PathFromUtf8(document["dataRoot"].get<std::string>());
    else if (document.contains("libraryRoot") && document["libraryRoot"].is_string())
      out.dataRoot = PathFromUtf8(document["libraryRoot"].get<std::string>()); // pre-1.5 settings

    if (document.contains("lastImportDir") && document["lastImportDir"].is_string())
      out.lastImportDir = document["lastImportDir"].get<std::string>();

    return true;
  }
  catch (...)
  {
    out = {};
    return false;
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

/** Reads the shared settings, falling back to the default library root. */
inline Settings LoadSettings()
{
  Settings settings;

  if (!ReadSettingsFile(SettingsFilePath(), settings) || settings.dataRoot.empty())
    settings.dataRoot = DefaultRoot();

  return settings;
}

inline bool SaveSettings(const Settings& settings)
{
  return WriteSettingsFile(SettingsFilePath(), settings);
}
} // namespace LibraryLocation
