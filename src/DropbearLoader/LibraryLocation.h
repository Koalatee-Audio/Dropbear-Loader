#pragma once

// Library-specific locations and file-name helpers.
//
// The shared data root and settings live in DataRoot.h; this header re-exports
// them under the LibraryLocation name the library code already uses, and adds
// the library-only pieces (content folder names and MAX_PATH budgeting).

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>

#include "DataRoot.h"

namespace LibraryLocation
{
using DataRoot::AppDataDirectory;
using DataRoot::DefaultRoot;
using DataRoot::DefaultRootFor;
using DataRoot::DocumentsPath;
using DataRoot::EnsureDirectory;
using DataRoot::IsValidRoot;
using DataRoot::kDataFolderName;
using DataRoot::kMaxRootPathUnits;
using DataRoot::kMaxSettingsBytes;
using DataRoot::kSettingsFileName;
using DataRoot::kSettingsSchemaVersion;
using DataRoot::LoadSettings;
using DataRoot::LoadSettingsFrom;
using DataRoot::PathFromUtf8;
using DataRoot::PathLengthUnits;
using DataRoot::PathToUtf8;
using DataRoot::ReadFileToString;
using DataRoot::ReadResult;
using DataRoot::ReadSettingsFile;
using DataRoot::SaveSettings;
using DataRoot::Settings;
using DataRoot::SettingsFilePath;
using DataRoot::UniqueTempPath;
using DataRoot::UpdateSettings;
using DataRoot::UpdateSettingsFile;
using DataRoot::WriteFileAtomically;
using DataRoot::WriteSettingsFile;

// MAX_PATH is 260 including the terminator. Leave room for "Models\",
// a readable name, the hash suffix, the extension and an atomic temp suffix.
constexpr std::size_t kMaxLibraryPathUnits = 232;

inline std::int64_t UnixTimeNow()
{
  return std::chrono::duration_cast<std::chrono::seconds>(
           std::chrono::system_clock::now().time_since_epoch())
    .count();
}

/**
 * Fits "<baseName>-<hash><extension>" inside maxPathUnits including the
 * directory. The base name is truncated on a UTF-8 code point boundary.
 *
 * Length is measured in the units the platform's path limit uses (UTF-16 units
 * on Windows, bytes elsewhere), so truncating to an available budget can never
 * exceed the limit. Returns an empty string when even the hash and extension do
 * not fit.
 */
inline std::string FitFileName(const std::filesystem::path& directory,
                               const std::string& baseName,
                               const std::string& hashSuffix,
                               const std::string& extension,
                               std::size_t maxPathUnits = kMaxLibraryPathUnits)
{
  const std::size_t directoryUnits = PathLengthUnits(directory);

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

  // A multibyte name can truncate to nothing even when the fallback fits.
  if (stem.empty() && available >= 4)
    stem = "File";

  if (stem.empty())
    return {};

  return stem + "-" + hashSuffix + extension;
}
} // namespace LibraryLocation
