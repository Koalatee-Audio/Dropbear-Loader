#pragma once

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <random>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

#include "DataRoot.h"
#include "NameUtils.h"
#include "IPlugPaths.h"
#include "IPlugStructs.h"
#include "PresetList.h"

/**
 * Disk-backed storage for named presets.
 *
 * Both formats use the same per-user root so standalone and VST3 see the same
 * folders: AppSupportPath() is %LOCALAPPDATA% on Windows and Application
 * Support on macOS. Layout:
 *
 *   <root>/Dropbear Loader/Presets/<Folder>/<Preset>.dlpreset
 *
 * An empty folder is the root itself. A preset file is the plugin's normal
 * state chunk, so it contains every parameter plus the model/IR paths.
 */
namespace PresetManager
{
constexpr const char* kExtension = ".dlpreset";

using NameUtils::IsValidName;
using NameUtils::kMaxNameLength;
using NameUtils::SanitizeName;
// MAX_PATH is 260 including the terminator; atomic save appends a
// ".tmp-<pid>-<counter>" suffix, so the preset path itself must stay short.
constexpr size_t kMaxPathLength = 232; // UTF-16 units
// Presets are a few hundred KB at most (a parameter block, paths and 24 chain
// descriptions). Refuse anything absurd before handing the size to IByteChunk.
constexpr int kMaxPresetBytes = 8 * 1024 * 1024;

/** path::u8string() is char8_t in C++20; WDL and IGraphics take UTF-8 char*. */
inline std::string ToUtf8(const std::filesystem::path& path)
{
  const auto utf8 = path.u8string();
  return std::string(reinterpret_cast<const char*>(utf8.data()), utf8.size());
}

inline std::filesystem::path& TestRootPathStorage()
{
  static std::filesystem::path root;
  return root;
}

inline bool& HasTestRootPath()
{
  static bool hasRoot = false;
  return hasRoot;
}

inline void SetRootPathForTesting(const std::filesystem::path& root)
{
  TestRootPathStorage() = root;
  HasTestRootPath() = true;
}

inline void ClearRootPathForTesting()
{
  TestRootPathStorage().clear();
  HasTestRootPath() = false;
}
inline bool IsValidFolder(const std::string& folder)
{
  return folder.empty() || IsValidName(folder);
}

inline bool GetRootPath(WDL_String& path)
{
  if (HasTestRootPath())
  {
    const auto root = TestRootPathStorage() / "Dropbear Loader" / "Presets";
    path.Set(ToUtf8(root).c_str());
    return path.GetLength() > 0;
  }

  // Presets live beside the library under the one configurable data root.
  const auto settings = DataRoot::LoadSettings();
  const auto root = settings.dataRoot / "Presets";
  path.Set(ToUtf8(root).c_str());
  return path.GetLength() > 0;
}

inline std::filesystem::path PresetDirectory(const std::string& folder)
{
  WDL_String root;

  if (!GetRootPath(root))
    return {};

  const auto rootPath = std::filesystem::u8path(root.Get() == nullptr ? "" : root.Get());

  if (folder.empty())
    return rootPath;

  if (!IsValidFolder(folder))
    return {};

  return rootPath / std::filesystem::u8path(folder);
}

inline std::filesystem::path PresetFilePath(const std::string& folder, const std::string& name)
{
  if (!IsValidFolder(folder) || !IsValidName(name))
    return {};

  const auto path = PresetDirectory(folder) / std::filesystem::u8path(name + kExtension);

  // Leave room for the atomic-save temp suffix inside MAX_PATH.
  if (path.empty() || path.wstring().size() > kMaxPathLength)
    return {};

  return path;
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

inline bool EnsureRoot()
{
  WDL_String root;

  if (!GetRootPath(root))
    return false;

  return EnsureDirectory(std::filesystem::u8path(root.Get() == nullptr ? "" : root.Get()));
}

// Unique per process and per write, so concurrent instances never share a temp
// file. The Windows path also opens it with CREATE_NEW to close the race.
inline std::filesystem::path UniqueTempPath(const std::filesystem::path& target)
{
  static std::atomic<unsigned> counter{0};
#if defined(_WIN32)
  const unsigned long processId = GetCurrentProcessId();
#else
  static const unsigned long processId = std::random_device{}();
#endif
  return std::filesystem::u8path(ToUtf8(target) + ".tmp-" + std::to_string(processId) + "-" +
                                std::to_string(counter.fetch_add(1, std::memory_order_relaxed)));
}

// Writes the chunk to a temp file, flushes it to disk and atomically replaces
// the target. The old preset is never deleted first: a failure leaves it intact.
inline bool WriteAtomically(const std::filesystem::path& path, const void* data, int size)
{
#if defined(_WIN32)
  HANDLE handle = INVALID_HANDLE_VALUE;
  std::filesystem::path tempPath;

  for (int attempt = 0; attempt < 32 && handle == INVALID_HANDLE_VALUE; ++attempt)
  {
    tempPath = UniqueTempPath(path);
    handle = CreateFileW(tempPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  }

  if (handle == INVALID_HANDLE_VALUE)
    return false;

  bool ok = true;
  const auto* bytes = static_cast<const std::uint8_t*>(data);
  int remaining = size;

  while (ok && remaining > 0)
  {
    const DWORD toWrite = static_cast<DWORD>(std::min<int>(remaining, 1 << 20));
    DWORD written = 0;
    ok = WriteFile(handle, bytes, toWrite, &written, nullptr) != FALSE && written == toWrite;
    bytes += written;
    remaining -= static_cast<int>(written);
  }

  if (ok)
    ok = FlushFileBuffers(handle) != FALSE;

  CloseHandle(handle);

  if (!ok || !MoveFileExW(tempPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
  {
    std::error_code removeError;
    std::filesystem::remove(tempPath, removeError);
    return false;
  }

  return true;
#else
  const auto tempPath = UniqueTempPath(path);

  {
    std::ofstream file(tempPath, std::ios::binary | std::ios::trunc);
    if (!file.good())
      return false;

    if (size > 0)
      file.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));

    file.flush();
    if (!file.good())
    {
      file.close();
      std::error_code removeError;
      std::filesystem::remove(tempPath, removeError);
      return false;
    }
  }

  std::error_code renameError;
  std::filesystem::rename(tempPath, path, renameError); // POSIX replaces atomically
  if (renameError)
  {
    std::error_code removeError;
    std::filesystem::remove(tempPath, removeError);
    return false;
  }

  return true;
#endif
}

inline bool Write(const std::string& folder, const std::string& name, const iplug::IByteChunk& chunk)
{
  try
  {
    if (!IsValidFolder(folder) || !IsValidName(name))
      return false;

    if (!EnsureRoot())
      return false;

    const auto dir = PresetDirectory(folder);
    if (dir.empty())
      return false;

    if (!folder.empty() && !EnsureDirectory(dir))
      return false;

    const auto path = PresetFilePath(folder, name);
    if (path.empty())
      return false;

    return WriteAtomically(path, chunk.GetData(), chunk.Size());
  }
  catch (...)
  {
    // Preset I/O runs inside UI callbacks; never let a filesystem exception
    // escape into the message loop.
    return false;
  }
}

inline bool Read(const std::string& folder, const std::string& name, iplug::IByteChunk& chunk)
{
  try
  {
    if (!IsValidFolder(folder) || !IsValidName(name))
      return false;

    const auto path = PresetFilePath(folder, name);
    if (path.empty())
      return false;

    std::ifstream file(path, std::ios::binary | std::ios::ate);

    if (!file.good())
      return false;

    const std::streamoff size = file.tellg();

    if (size < 0 || size > kMaxPresetBytes)
      return false;

    file.seekg(0, std::ios::beg);
    chunk.Resize(static_cast<int>(size));

    if (chunk.Size() != static_cast<int>(size))
      return false;

    if (size > 0)
      file.read(reinterpret_cast<char*>(chunk.GetData()), static_cast<std::streamsize>(size));

    return !file.bad() && file.gcount() == static_cast<std::streamsize>(size);
  }
  catch (...)
  {
    return false;
  }
}

inline bool Exists(const std::string& folder, const std::string& name)
{
  try
  {
    if (!IsValidFolder(folder) || !IsValidName(name))
      return false;

    const auto path = PresetFilePath(folder, name);
    if (path.empty())
      return false;

    std::error_code error;
    return std::filesystem::exists(path, error) && !error;
  }
  catch (...)
  {
    return false;
  }
}

/** True only for a real first-level folder below the preset root. */
inline bool FolderExists(const std::string& folder)
{
  try
  {
    if (!IsValidFolder(folder) || folder.empty())
      return false;

    WDL_String root;

    if (!GetRootPath(root))
      return false;

    const auto rootPath = std::filesystem::u8path(root.Get());
    const auto target = rootPath / std::filesystem::u8path(folder);
    std::error_code error;
    return std::filesystem::is_directory(target, error) && !error && target.parent_path() == rootPath;
  }
  catch (...)
  {
    return false;
  }
}

inline bool Delete(const std::string& folder, const std::string& name)
{
  try
  {
    if (!IsValidFolder(folder) || !IsValidName(name))
      return false;

    const auto path = PresetFilePath(folder, name);
    if (path.empty())
      return false;

    std::error_code error;

    if (!std::filesystem::is_regular_file(path, error) || error)
      return false;

    return std::filesystem::remove(path, error) && !error;
  }
  catch (...)
  {
    return false;
  }
}

/**
 * Windows file systems are case-insensitive, so a rename that only changes the
 * case of a name is valid even though Exists() sees the old file.
 */
inline bool NamesEqualCaseInsensitive(const std::string& a, const std::string& b)
{
#if defined(_WIN32)
  const std::wstring wa = std::filesystem::u8path(a).wstring();
  const std::wstring wb = std::filesystem::u8path(b).wstring();
  return CompareStringOrdinal(wa.c_str(), -1, wb.c_str(), -1, TRUE) == CSTR_EQUAL;
#else
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); i++)
    if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
      return false;
  return true;
#endif
}

inline bool Rename(const std::string& folder, const std::string& oldName, const std::string& newName)
{
  try
  {
    if (!IsValidFolder(folder) || !IsValidName(oldName) || !IsValidName(newName) || oldName == newName)
      return false;

    const auto from = PresetFilePath(folder, oldName);
    const auto to = PresetFilePath(folder, newName);
    if (from.empty() || to.empty())
      return false;

    std::error_code error;
    if (!std::filesystem::is_regular_file(from, error) || error)
      return false;

    // Re-check here: the caller's Exists() is TOCTOU and the CRT rename would
    // happily replace the target. A case-only rename points at the same file.
    const bool sameFile = std::filesystem::equivalent(from, to, error) && !error;
    if (!sameFile && std::filesystem::exists(to, error) && !error)
      return false;

#if defined(_WIN32)
    // No MOVEFILE_REPLACE_EXISTING unless we are only re-casing the same file:
    // MoveFileExW then fails if the target appeared after the check above.
    const DWORD flags = sameFile ? MOVEFILE_REPLACE_EXISTING : 0;
    return MoveFileExW(from.c_str(), to.c_str(), flags) != FALSE;
#else
    std::filesystem::rename(from, to, error); // POSIX replaces atomically
    return !error;
#endif
  }
  catch (...)
  {
    return false;
  }
}

inline bool RenameFolder(const std::string& oldFolder, const std::string& newFolder)
{
  try
  {
    if (!IsValidFolder(oldFolder) || !IsValidFolder(newFolder) || oldFolder.empty() || newFolder.empty() ||
        oldFolder == newFolder)
      return false;

    WDL_String root;
    if (!GetRootPath(root))
      return false;

    const auto rootPath = std::filesystem::u8path(root.Get());
    const auto from = rootPath / std::filesystem::u8path(oldFolder);
    const auto to = rootPath / std::filesystem::u8path(newFolder);
    std::error_code error;

    if (!std::filesystem::is_directory(from, error) || error || from.parent_path() != rootPath ||
        to.parent_path() != rootPath)
      return false;

    std::filesystem::rename(from, to, error);
    return !error;
  }
  catch (...)
  {
    return false;
  }
}

/** Deletes a named folder and everything in it. The root folder is protected. */
inline bool DeleteFolder(const std::string& folder)
{
  try
  {
    if (!IsValidFolder(folder) || folder.empty())
      return false;

    WDL_String root;

    if (!GetRootPath(root))
      return false;

    const auto rootPath = std::filesystem::u8path(root.Get());
    const auto target = rootPath / std::filesystem::u8path(folder);
    std::error_code error;

    if (!std::filesystem::is_directory(target, error) || error || target.parent_path() != rootPath)
      return false;

    std::filesystem::remove_all(target, error);
    return !error;
  }
  catch (...)
  {
    return false;
  }
}

inline std::vector<std::string> ListFolders()
{
  std::vector<std::string> folders;

  try
  {
    WDL_String root;

    if (!GetRootPath(root))
      return folders;

    std::error_code error;
    std::filesystem::directory_iterator it(std::filesystem::u8path(root.Get()), error);

    if (error)
      return folders;

    for (const auto& entry : it)
    {
      if (!entry.is_directory(error) || error)
        continue;

      // Folders are stored by their full sanitized name, which may contain dots.
      // stem() would truncate "Bank.A" to "Bank" and make it unreachable.
      const std::string name = ToUtf8(entry.path().filename());

      if (IsValidName(name))
        folders.push_back(name);
    }

    std::sort(folders.begin(), folders.end(), [](const std::string& a, const std::string& b) {
      return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) < std::tolower(static_cast<unsigned char>(y));
      });
    });
  }
  catch (...)
  {
    // Return what was read so far instead of throwing through a UI callback.
  }

  return folders;
}

inline std::vector<std::string> ListPresets(const std::string& folder)
{
  std::vector<std::string> presets;

  try
  {
    if (!IsValidFolder(folder))
      return presets;

    const auto dir = PresetDirectory(folder);
    if (dir.empty())
      return presets;

    std::error_code error;
    std::filesystem::directory_iterator it(dir, error);

    if (error)
      return presets;

    for (const auto& entry : it)
    {
      if (!entry.is_regular_file(error) || error)
        continue;

      std::string ext = ToUtf8(entry.path().extension());
      std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

      if (ext != kExtension)
        continue;

      const std::string name = ToUtf8(entry.path().stem());

      if (IsValidName(name))
        presets.push_back(name);
    }

    std::sort(presets.begin(), presets.end(), [](const std::string& a, const std::string& b) {
      return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) < std::tolower(static_cast<unsigned char>(y));
      });
    });
  }
  catch (...)
  {
    // Return what was read so far instead of throwing through a UI callback.
  }

  return presets;
}

/**
 * Every preset in every folder, used only by the browser's All Presets row.
 * Saving and deleting still address a concrete folder, so the entry keeps its
 * folder alongside the name instead of flattening them into one filename.
 */
inline std::vector<PresetItem> ListAllPresets()
{
  std::vector<PresetItem> all;

  for (const std::string& name : ListPresets(""))
    all.push_back({"", name});

  for (const std::string& folder : ListFolders())
  {
    for (const std::string& name : ListPresets(folder))
      all.push_back({folder, name});
  }

  std::sort(all.begin(), all.end(), [](const PresetItem& a, const PresetItem& b) {
    const std::string labelA = a.Label();
    const std::string labelB = b.Label();
    return std::lexicographical_compare(labelA.begin(), labelA.end(), labelB.begin(), labelB.end(),
                                        [](char x, char y) {
                                          return std::tolower(static_cast<unsigned char>(x)) <
                                                 std::tolower(static_cast<unsigned char>(y));
                                        });
  });

  return all;
}
} // namespace PresetManager