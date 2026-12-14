#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <functional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "LibraryLocation.h"
#include "Sha256.h"
#include "json.hpp"

enum class LibraryKind
{
  Model,
  Ir
};

enum class IrRole
{
  Cab,
  Reverb
};

struct LibraryItem
{
  std::string hash;         // full SHA-256, lowercase hex
  std::filesystem::path path; // absolute path on disk
  std::string displayName;  // user-facing alias, editable
  LibraryKind kind = LibraryKind::Model;
  IrRole irRole = IrRole::Cab; // meaningful for Ir items only
  std::string category;     // Amp / Cab / Reverb / Other
  std::string modelType;    // Head / Full Rig (models)
  std::string instrument;   // Guitar / Bass / Other
  std::string gearType;     // NAM metadata gear_type
  std::string toneType;     // NAM metadata tone_type
  std::uint64_t size = 0;
  std::int64_t importedAt = 0;
  double sampleRate = 0.0;
  int channels = 0;
  bool favourite = false;
  std::int64_t lastUsedAt = 0;
};

namespace LibraryIndexDetail
{
inline std::string ToLowerAscii(std::string value)
{
  std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return value;
}

inline bool IsHexString(const std::string& value)
{
  return std::all_of(value.begin(), value.end(), [](unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
  });
}

inline bool IsValidContentHash(const std::string& hash)
{
  return hash.size() == Sha256::kDigestSize * 2 && IsHexString(hash);
}

inline const char* KindToString(LibraryKind kind)
{
  return kind == LibraryKind::Model ? "model" : "ir";
}

inline const char* IrRoleToString(IrRole role)
{
  return role == IrRole::Reverb ? "reverb" : "cab";
}

inline bool IrRoleFromString(const std::string& text, IrRole& role)
{
  if (text == "cab")
  {
    role = IrRole::Cab;
    return true;
  }

  if (text == "reverb")
  {
    role = IrRole::Reverb;
    return true;
  }

  return false;
}

inline bool KindFromString(const std::string& text, LibraryKind& kind)
{
  if (text == "model")
  {
    kind = LibraryKind::Model;
    return true;
  }

  if (text == "ir")
  {
    kind = LibraryKind::Ir;
    return true;
  }

  return false;
}

/**
 * Strips the trailing "-<16 hex>" suffix from an imported file name.
 *
 * This is a heuristic for display only: a hand-named file that genuinely ends
 * in "-<16 hex>" loses that tail too. The physical path is never touched.
 */
inline std::string DisplayNameFromFileName(const std::string& stem)
{
  const std::size_t dash = stem.rfind('-');

  if (dash != std::string::npos && dash > 0 && dash + 1 < stem.size())
  {
    const std::string suffix = stem.substr(dash + 1);

    if (suffix.size() == 16 && IsHexString(suffix))
      return stem.substr(0, dash);
  }

  return stem;
}

inline bool PathsEqual(const std::filesystem::path& a, const std::filesystem::path& b)
{
  const auto left = a.lexically_normal();
  const auto right = b.lexically_normal();

#if defined(_WIN32)
  const std::wstring leftText = left.wstring();
  const std::wstring rightText = right.wstring();

  if (leftText.size() != rightText.size())
    return false;

  for (std::size_t i = 0; i < leftText.size(); i++)
  {
    if (std::towlower(leftText[i]) != std::towlower(rightText[i]))
      return false;
  }

  return true;
#else
  return left == right;
#endif
}

inline bool ItemsEqual(const LibraryItem& a, const LibraryItem& b)
{
  return a.hash == b.hash && PathsEqual(a.path, b.path) && a.displayName == b.displayName && a.kind == b.kind &&
         a.irRole == b.irRole && a.category == b.category && a.modelType == b.modelType &&
         a.instrument == b.instrument && a.gearType == b.gearType && a.toneType == b.toneType &&
         a.size == b.size && a.importedAt == b.importedAt &&
         a.sampleRate == b.sampleRate && a.channels == b.channels && a.favourite == b.favourite &&
         a.lastUsedAt == b.lastUsedAt;
}

inline std::string StorePath(const std::filesystem::path& path, const std::filesystem::path& root)
{
  std::error_code error;
  const auto relative = std::filesystem::relative(path, root, error);

  if (!error && !relative.empty())
  {
    const std::string generic = relative.generic_string();

    if (!generic.empty() && generic.rfind("..", 0) != 0)
    {
      const auto utf8 = relative.generic_u8string();
      return std::string(reinterpret_cast<const char*>(utf8.data()), utf8.size());
    }
  }

  std::string absolute = LibraryLocation::PathToUtf8(path);
  std::replace(absolute.begin(), absolute.end(), '\\', '/');
  return absolute;
}

inline std::filesystem::path LoadPath(const std::string& text, const std::filesystem::path& root)
{
  const auto path = LibraryLocation::PathFromUtf8(text);
  return path.is_absolute() ? path : root / path;
}

inline bool ItemFromJson(const nlohmann::json& entry, const std::filesystem::path& root, LibraryItem& item)
{
  try
  {
    if (!entry.is_object())
      return false;

    if (!entry.contains("hash") || !entry["hash"].is_string())
      return false;

    const std::string hash = ToLowerAscii(entry["hash"].get<std::string>());

    if (!IsValidContentHash(hash))
      return false;

    if (!entry.contains("path") || !entry["path"].is_string() || entry["path"].get<std::string>().empty())
      return false;

    item = {};
    item.hash = hash;
    item.path = LoadPath(entry["path"].get<std::string>(), root);

    if (entry.contains("displayName") && entry["displayName"].is_string())
      item.displayName = entry["displayName"].get<std::string>();

    if (entry.contains("kind") && entry["kind"].is_string())
    {
      if (!KindFromString(entry["kind"].get<std::string>(), item.kind))
        return false;
    }

    if (entry.contains("irRole") && entry["irRole"].is_string())
    {
      IrRole role = IrRole::Cab;
      if (IrRoleFromString(entry["irRole"].get<std::string>(), role))
        item.irRole = role;
    }

    if (entry.contains("category") && entry["category"].is_string())
      item.category = entry["category"].get<std::string>();

    if (entry.contains("modelType") && entry["modelType"].is_string())
      item.modelType = entry["modelType"].get<std::string>();

    if (entry.contains("instrument") && entry["instrument"].is_string())
      item.instrument = entry["instrument"].get<std::string>();

    if (entry.contains("gearType") && entry["gearType"].is_string())
      item.gearType = entry["gearType"].get<std::string>();

    if (entry.contains("toneType") && entry["toneType"].is_string())
      item.toneType = entry["toneType"].get<std::string>();

    if (entry.contains("size") && entry["size"].is_number_unsigned())
      item.size = entry["size"].get<std::uint64_t>();

    if (entry.contains("importedAt") && entry["importedAt"].is_number_integer())
      item.importedAt = entry["importedAt"].get<std::int64_t>();

    if (entry.contains("sampleRate") && entry["sampleRate"].is_number())
    {
      const double value = entry["sampleRate"].get<double>();
      if (std::isfinite(value) && value >= 0.0)
        item.sampleRate = value;
    }

    if (entry.contains("channels") && entry["channels"].is_number_integer())
      item.channels = std::max(0, entry["channels"].get<int>());

    if (entry.contains("favourite") && entry["favourite"].is_boolean())
      item.favourite = entry["favourite"].get<bool>();

    if (entry.contains("lastUsedAt") && entry["lastUsedAt"].is_number_integer())
      item.lastUsedAt = entry["lastUsedAt"].get<std::int64_t>();

    if (item.displayName.empty())
      item.displayName = DisplayNameFromFileName(
        LibraryLocation::PathToUtf8(item.path.stem()));

    return true;
  }
  catch (...)
  {
    return false;
  }
}

inline nlohmann::json ItemToJson(const LibraryItem& item, const std::filesystem::path& root)
{
  nlohmann::json entry;
  entry["hash"] = item.hash;
  entry["path"] = StorePath(item.path, root);
  entry["displayName"] = item.displayName;
  entry["kind"] = KindToString(item.kind);
  entry["irRole"] = IrRoleToString(item.irRole);
  entry["category"] = item.category;
  entry["modelType"] = item.modelType;
  entry["instrument"] = item.instrument;
  entry["gearType"] = item.gearType;
  entry["toneType"] = item.toneType;
  entry["size"] = item.size;
  entry["importedAt"] = item.importedAt;
  entry["sampleRate"] = item.sampleRate;
  entry["channels"] = item.channels;
  entry["favourite"] = item.favourite;
  entry["lastUsedAt"] = item.lastUsedAt;
  return entry;
}
} // namespace LibraryIndexDetail

/**
 * Disk-backed index of the user library.
 *
 * The filesystem is the source of truth: the index is a metadata cache that can
 * always be rebuilt by scanning Models/ and IRs/. Paths are stored relative to
 * the library root so moving the root does not invalidate the cache.
 *
 * Not thread-safe. The UI thread owns the live instance; the library worker
 * only reads files and returns results.
 */
class LibraryIndex
{
public:
  static constexpr int kSchemaVersion = 1;
  static constexpr std::uintmax_t kMaxIndexBytes = 64ull * 1024ull * 1024ull;

  using ItemList = std::vector<LibraryItem>;

  void Clear() { mItems.clear(); }
  bool Empty() const { return mItems.empty(); }
  const ItemList& Items() const { return mItems; }

  const LibraryItem* FindByHash(const std::string& hash) const
  {
    const std::string wanted = LibraryIndexDetail::ToLowerAscii(hash);

    for (const auto& item : mItems)
    {
      if (item.hash == wanted)
        return &item;
    }

    return nullptr;
  }

  const LibraryItem* FindByPath(const std::filesystem::path& path) const
  {
    for (const auto& item : mItems)
    {
      if (LibraryIndexDetail::PathsEqual(item.path, path))
        return &item;
    }

    return nullptr;
  }

  /** Adds a new hash or refreshes an existing entry. Returns true when changed. */
  bool AddOrUpdate(LibraryItem item)
  {
    if (!LibraryIndexDetail::IsValidContentHash(item.hash) || item.path.empty())
      return false;

    item.hash = LibraryIndexDetail::ToLowerAscii(item.hash);

    if (item.displayName.empty())
      item.displayName = LibraryIndexDetail::DisplayNameFromFileName(
        LibraryLocation::PathToUtf8(item.path.stem()));

    for (auto& existing : mItems)
    {
      if (existing.hash != item.hash)
        continue;

      LibraryItem merged = existing;

      if (!item.displayName.empty())
        merged.displayName = item.displayName;

      if (!item.path.empty())
        merged.path = item.path;

      if (!item.category.empty())
        merged.category = item.category;

      if (!item.modelType.empty())
        merged.modelType = item.modelType;

      if (!item.instrument.empty())
        merged.instrument = item.instrument;

      if (!item.gearType.empty())
        merged.gearType = item.gearType;

      if (!item.toneType.empty())
        merged.toneType = item.toneType;

      // Identity comes from the existing entry: a partially filled incoming
      // item must not turn an IR into a model or shrink its size.
      if (merged.size == 0)
        merged.size = item.size;

      merged.importedAt = item.importedAt != 0 ? item.importedAt : existing.importedAt;
      merged.sampleRate = item.sampleRate;
      merged.channels = item.channels;
      merged.favourite = existing.favourite || item.favourite;
      merged.lastUsedAt = std::max(existing.lastUsedAt, item.lastUsedAt);

      const bool changed = !LibraryIndexDetail::ItemsEqual(existing, merged);
      existing = std::move(merged);
      return changed;
    }

    mItems.push_back(std::move(item));
    return true;
  }

  bool RemoveByHash(const std::string& hash)
  {
    const std::string wanted = LibraryIndexDetail::ToLowerAscii(hash);
    const auto it = std::find_if(mItems.begin(), mItems.end(), [&wanted](const LibraryItem& item) {
      return item.hash == wanted;
    });

    if (it == mItems.end())
      return false;

    mItems.erase(it);
    return true;
  }

  /** Overwrites one entry exactly (used by metadata edits such as favourite). */
  bool Replace(const LibraryItem& item)
  {
    const std::string wanted = LibraryIndexDetail::ToLowerAscii(item.hash);

    for (auto& existing : mItems)
    {
      if (existing.hash == wanted)
      {
        existing = item;
        return true;
      }
    }

    return false;
  }

  /**
   * Unions another instance's items into this one. Used when two plugin
   * instances import concurrently: the newest lastUsedAt wins for display
   * metadata and favourites are never lost.
   */
  std::size_t MergeFrom(const LibraryIndex& other)
  {
    std::size_t added = 0;
    std::unordered_map<std::string, std::size_t> positions;
    positions.reserve(mItems.size());

    for (std::size_t i = 0; i < mItems.size(); i++)
      positions.emplace(mItems[i].hash, i);

    for (const auto& incoming : other.mItems)
    {
      const auto found = positions.find(incoming.hash);

      if (found == positions.end())
      {
        positions.emplace(incoming.hash, mItems.size());
        mItems.push_back(incoming);
        ++added;
        continue;
      }

      LibraryItem& existing = mItems[found->second];

      if (incoming.lastUsedAt > existing.lastUsedAt)
      {
        existing.displayName = incoming.displayName.empty() ? existing.displayName : incoming.displayName;
        existing.category = incoming.category.empty() ? existing.category : incoming.category;
        existing.modelType = incoming.modelType.empty() ? existing.modelType : incoming.modelType;
        existing.instrument = incoming.instrument.empty() ? existing.instrument : incoming.instrument;
        existing.gearType = incoming.gearType.empty() ? existing.gearType : incoming.gearType;
        existing.toneType = incoming.toneType.empty() ? existing.toneType : incoming.toneType;
        existing.irRole = incoming.irRole;
        existing.lastUsedAt = incoming.lastUsedAt;

        std::error_code error;
        if (!incoming.path.empty() &&
            (existing.path.empty() || !std::filesystem::exists(existing.path, error) || error))
          existing.path = incoming.path;
      }

      if (existing.displayName.empty())
        existing.displayName = incoming.displayName;

      if (existing.category.empty())
        existing.category = incoming.category;

      if (existing.path.empty())
        existing.path = incoming.path;

      existing.favourite = existing.favourite || incoming.favourite;
    }

    return added;
  }

  /**
   * Copies user-editable metadata from \p other for matching hashes. Used when
   * a background rescan finishes: the scan snapshot is old, but names, tags,
   * favourites and IR-role moves made meanwhile must survive.
   */
  void PreserveMetadataFrom(const LibraryIndex& other)
  {
    std::unordered_map<std::string, const LibraryItem*> byHash;
    byHash.reserve(other.mItems.size());

    for (const auto& item : other.mItems)
      byHash.emplace(item.hash, &item);

    for (auto& item : mItems)
    {
      const auto found = byHash.find(item.hash);

      if (found == byHash.end())
        continue;

      const LibraryItem* live = found->second;

      item.displayName = live->displayName.empty() ? item.displayName : live->displayName;
      item.category = live->category.empty() ? item.category : live->category;
      item.modelType = live->modelType.empty() ? item.modelType : live->modelType;
      item.instrument = live->instrument.empty() ? item.instrument : live->instrument;
      item.gearType = live->gearType.empty() ? item.gearType : live->gearType;
      item.toneType = live->toneType.empty() ? item.toneType : live->toneType;
      item.favourite = live->favourite;
      item.lastUsedAt = std::max(item.lastUsedAt, live->lastUsedAt);

      if (live->importedAt != 0)
        item.importedAt = live->importedAt;

      // A role change moves the file; prefer the live path when it exists.
      std::error_code error;
      if (!live->path.empty() && std::filesystem::exists(live->path, error) && !error)
      {
        item.path = live->path;
        item.irRole = live->irRole;
      }
    }
  }

  /** Drops entries whose file no longer exists (disk state before a merge). */
  std::size_t RemoveMissingFiles()
  {
    const std::size_t before = mItems.size();

    mItems.erase(std::remove_if(mItems.begin(), mItems.end(), [](const LibraryItem& item) {
                   std::error_code error;
                   return item.path.empty() || !std::filesystem::exists(item.path, error) || error;
                 }),
                 mItems.end());

    return before - mItems.size();
  }

  bool Load(const std::filesystem::path& file, const std::filesystem::path& root)
  {
    mItems.clear();

    std::string text;

    if (!LibraryLocation::ReadFileToString(file, text, kMaxIndexBytes))
      return false;

    try
    {
      const nlohmann::json document = nlohmann::json::parse(text);

      if (!document.is_object())
        return false;

      if (!document.contains("schemaVersion") || !document["schemaVersion"].is_number_integer() ||
          document["schemaVersion"].get<int>() != kSchemaVersion)
        return false;

      if (!document.contains("items") || !document["items"].is_array())
        return false;

      for (const auto& entry : document["items"])
      {
        LibraryItem item;

        if (LibraryIndexDetail::ItemFromJson(entry, root, item))
          AddOrUpdate(std::move(item));
      }

      return true;
    }
    catch (...)
    {
      mItems.clear();
      return false;
    }
  }

  bool Save(const std::filesystem::path& file, const std::filesystem::path& root) const
  {
    try
    {
      std::vector<const LibraryItem*> sorted;
      sorted.reserve(mItems.size());

      for (const auto& item : mItems)
        sorted.push_back(&item);

      std::sort(sorted.begin(), sorted.end(), [](const LibraryItem* a, const LibraryItem* b) {
        const std::string left = LibraryIndexDetail::ToLowerAscii(a->displayName);
        const std::string right = LibraryIndexDetail::ToLowerAscii(b->displayName);

        if (left != right)
          return left < right;

        return a->hash < b->hash;
      });

      nlohmann::json document;
      document["schemaVersion"] = kSchemaVersion;
      document["items"] = nlohmann::json::array();

      for (const LibraryItem* item : sorted)
        document["items"].push_back(LibraryIndexDetail::ItemToJson(*item, root));

      const std::string text = document.dump(2);

      // Refuse to write an index the next launch could not read back.
      if (text.size() > kMaxIndexBytes)
        return false;

      return LibraryLocation::WriteFileAtomically(file, text);
    }
    catch (...)
    {
      return false;
    }
  }

  using FileProgress = std::function<void(std::size_t done, std::size_t total)>;

  /**
   * Rebuilds the index from the library folders. hashFile returns the lowercase
   * or uppercase hex SHA-256 for a path, or an empty string on failure. The
   * worker supplies a streaming file hasher; tests supply a fake. progress is
   * called once per scanned file so a long rescan can report its position.
   *
   * Existing display names, categories, favourites and timestamps are kept for
   * hashes that are already indexed.
   */
  template <typename HashFileFn>
  std::size_t RebuildFromFiles(const std::filesystem::path& root, HashFileFn&& hashFile,
                               const FileProgress& progress = {})
  {
    LibraryIndex rebuilt;
    const LibraryIndex& previous = *this;

    struct ScanTarget
    {
      const char* folder;
      LibraryKind kind;
      IrRole irRole;
      const char* extension;
    };

    static constexpr ScanTarget kTargets[] = {
      {"Models", LibraryKind::Model, IrRole::Cab, ".nam"},
      {"Cab IRs", LibraryKind::Ir, IrRole::Cab, ".wav"},
      {"Reverb IRs", LibraryKind::Ir, IrRole::Reverb, ".wav"},
    };

    struct ScanFile
    {
      std::filesystem::path path;
      LibraryKind kind = LibraryKind::Model;
      IrRole irRole = IrRole::Cab;
      std::uintmax_t size = 0;
    };

    std::vector<ScanFile> files;

    for (const ScanTarget& target : kTargets)
    {
      const auto directory = root / target.folder;
      std::error_code error;

      if (!std::filesystem::is_directory(directory, error) || error)
        continue;

      for (const auto& entry : std::filesystem::recursive_directory_iterator(directory, error))
      {
        if (error)
          break;

        if (!entry.is_regular_file(error) || error)
          continue;

        std::string extension = LibraryLocation::PathToUtf8(entry.path().extension());
        extension = LibraryIndexDetail::ToLowerAscii(extension);

        if (extension != target.extension)
          continue;

        files.push_back({entry.path(), target.kind, target.irRole, entry.file_size(error)});
      }
    }

    if (progress)
      progress(0, files.size());

    for (std::size_t done = 0; done < files.size(); done++)
    {
      const ScanFile& file = files[done];
      const std::string hash = LibraryIndexDetail::ToLowerAscii(hashFile(file.path));

      if (LibraryIndexDetail::IsValidContentHash(hash))
      {
        LibraryItem item;
        item.hash = hash;
        item.path = file.path;
        item.kind = file.kind;
        item.irRole = file.irRole;
        item.size = file.size;
        item.displayName =
          LibraryIndexDetail::DisplayNameFromFileName(LibraryLocation::PathToUtf8(file.path.stem()));

        if (const LibraryItem* old = previous.FindByHash(hash))
        {
          item.displayName = old->displayName.empty() ? item.displayName : old->displayName;
          item.category = old->category;
          item.modelType = old->modelType;
          item.instrument = old->instrument;
          item.gearType = old->gearType;
          item.toneType = old->toneType;
          item.importedAt = old->importedAt;
          item.favourite = old->favourite;
          item.lastUsedAt = old->lastUsedAt;
        }

        if (item.importedAt == 0)
          item.importedAt = LibraryLocation::UnixTimeNow();

        rebuilt.AddOrUpdate(std::move(item));
      }

      if (progress)
        progress(done + 1, files.size());
    }

    mItems = std::move(rebuilt.mItems);
    return mItems.size();
  }

private:
  ItemList mItems;
};

/**
 * Resolves a stored reference: the path wins when it still exists, otherwise the
 * same content is looked up in the library by SHA-256. Returns \p path
 * unchanged when neither works.
 */
inline std::string ResolveContentPath(const std::string& path,
                                      const std::string& hashHex,
                                      const LibraryIndex& index)
{
  if (path.empty())
    return path;

  std::error_code error;
  const auto stored = LibraryLocation::PathFromUtf8(path);

  if (std::filesystem::exists(stored, error) && !error)
    return path;

  const LibraryItem* item = index.FindByHash(hashHex);

  if (item == nullptr)
    return path;

  if (std::filesystem::exists(item->path, error) && !error)
    return LibraryLocation::PathToUtf8(item->path);

  return path;
}
