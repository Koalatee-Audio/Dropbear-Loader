#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

#include "LibraryIndex.h"
#include "LibraryLocation.h"
#include "NameUtils.h"
#include "Sha256.h"
#include "json.hpp"

/**
 * Synchronous import/organise operations for the user library.
 *
 * The manager performs file I/O only: it copies sources into the library,
 * hashes them while copying and returns one result per source. The UI thread
 * owns the index and commits the returned LibraryItems, so nothing here touches
 * plugin state. LibraryWorker wraps these calls on a background thread.
 */
namespace LibraryManager
{
enum class ImportStatus
{
  Imported,
  AlreadyPresent,
  Invalid,
  Failed,
  Cancelled
};

struct ImportResult
{
  ImportStatus status = ImportStatus::Failed;
  std::filesystem::path source;
  std::filesystem::path installed;
  std::string hash;
  std::string message;
  LibraryItem item;
};

struct ImportProgress
{
  std::size_t filesDone = 0;
  std::size_t filesTotal = 0;
  std::uintmax_t bytesDone = 0;
  std::uintmax_t bytesTotal = 0;
};

using ProgressCallback = std::function<void(const ImportProgress&)>;

struct ImportSummary
{
  std::vector<ImportResult> results;
  std::size_t imported = 0;
  std::size_t alreadyPresent = 0;
  std::size_t invalid = 0;
  std::size_t failed = 0;
  std::size_t cancelled = 0;

  void Add(ImportResult result)
  {
    switch (result.status)
    {
      case ImportStatus::Imported: ++imported; break;
      case ImportStatus::AlreadyPresent: ++alreadyPresent; break;
      case ImportStatus::Invalid: ++invalid; break;
      case ImportStatus::Failed: ++failed; break;
      case ImportStatus::Cancelled: ++cancelled; break;
    }

    results.push_back(std::move(result));
  }

  bool WasCancelled() const { return cancelled > 0; }
  std::size_t Total() const { return results.size(); }
};

namespace Detail
{
constexpr std::size_t kCopyChunkBytes = 1 << 20;
constexpr std::size_t kHeaderProbeBytes = 64;
constexpr std::size_t kWavProbeBytes = 64 * 1024;

inline std::string LowerExtension(const std::filesystem::path& path)
{
  return LibraryIndexDetail::ToLowerAscii(LibraryLocation::PathToUtf8(path.extension()));
}

inline bool IsSupportedExtension(const std::string& extension)
{
  return extension == ".nam" || extension == ".wav";
}

/** NAM files are JSON: optional UTF-8 BOM, whitespace, then '{'. */
inline bool LooksLikeNam(const std::array<unsigned char, kHeaderProbeBytes>& header, std::size_t size)
{
  std::size_t pos = 0;

  if (size >= 3 && header[0] == 0xEF && header[1] == 0xBB && header[2] == 0xBF)
    pos = 3;

  while (pos < size && (header[pos] == ' ' || header[pos] == '\t' || header[pos] == '\r' || header[pos] == '\n'))
    ++pos;

  return pos < size && header[pos] == '{';
}

inline bool LooksLikeWav(const std::array<unsigned char, kHeaderProbeBytes>& header, std::size_t size)
{
  return size >= 12 && std::memcmp(header.data(), "RIFF", 4) == 0 && std::memcmp(header.data() + 8, "WAVE", 4) == 0;
}

inline std::uint16_t ReadU16(const unsigned char* data)
{
  return static_cast<std::uint16_t>(data[0] | (static_cast<std::uint16_t>(data[1]) << 8));
}

inline std::uint32_t ReadU32(const unsigned char* data)
{
  return static_cast<std::uint32_t>(data[0]) | (static_cast<std::uint32_t>(data[1]) << 8) |
         (static_cast<std::uint32_t>(data[2]) << 16) | (static_cast<std::uint32_t>(data[3]) << 24);
}

/** Reads the fmt chunk of a WAV for display metadata. Failure leaves zeros. */
inline void ProbeWav(const std::filesystem::path& path, double& sampleRate, int& channels)
{
  sampleRate = 0.0;
  channels = 0;

  try
  {
    std::ifstream file(path, std::ios::binary);
    std::vector<unsigned char> data(kWavProbeBytes);

    if (!file.good())
      return;

    file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    const std::size_t size = static_cast<std::size_t>(file.gcount());

    if (size < 12 || std::memcmp(data.data(), "RIFF", 4) != 0 || std::memcmp(data.data() + 8, "WAVE", 4) != 0)
      return;

    std::size_t pos = 12;

    while (pos + 8 <= size)
    {
      const std::uint32_t chunkSize = ReadU32(data.data() + pos + 4);

      if (std::memcmp(data.data() + pos, "fmt ", 4) == 0 && chunkSize >= 16 && pos + 8 + 16 <= size)
      {
        channels = ReadU16(data.data() + pos + 10);
        sampleRate = static_cast<double>(ReadU32(data.data() + pos + 12));
        return;
      }

      const std::uint64_t next = static_cast<std::uint64_t>(pos) + 8u + chunkSize + (chunkSize & 1u);

      if (next <= pos)
        return;

      pos = static_cast<std::size_t>(next);
    }
  }
  catch (...)
  {
    sampleRate = 0.0;
    channels = 0;
  }
}

inline void RemoveQuietly(const std::filesystem::path& path)
{
  std::error_code error;
  std::filesystem::remove(path, error);
}

struct NamMetadata
{
  std::string name;
  std::string gearType;
  std::string toneType;
  std::string modelType; // Head / Full Rig suggestion
};

inline std::string MetadataField(const nlohmann::json& object, const char* key)
{
  if (!object.contains(key) || !object[key].is_string())
    return {};

  return object[key].get<std::string>();
}

/**
 * Reads the metadata object from the end of a NAM file without parsing the
 * weights. The file is JSON with the metadata near the end; only the last
 * 512 KB are read. Missing or unparsable metadata returns empty fields.
 */
inline NamMetadata ProbeNamMetadata(const std::filesystem::path& path)
{
  NamMetadata result;

  try
  {
    constexpr std::streamoff kTailBytes = 512 * 1024;
    std::ifstream input(path, std::ios::binary | std::ios::ate);

    if (!input.good())
      return result;

    const std::streamoff size = input.tellg();

    if (size <= 0)
      return result;

    const std::streamoff start = std::max<std::streamoff>(0, size - kTailBytes);
    input.seekg(start, std::ios::beg);

    std::string text;
    text.resize(static_cast<std::size_t>(size - start));
    input.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<std::size_t>(input.gcount()));

    const std::string key = "\"metadata\"";
    const std::size_t keyPos = text.rfind(key);

    if (keyPos == std::string::npos)
      return result;

    const std::size_t brace = text.find('{', keyPos + key.size());

    if (brace == std::string::npos)
      return result;

    int depth = 0;
    bool inString = false;
    bool escape = false;
    std::size_t end = std::string::npos;

    for (std::size_t i = brace; i < text.size(); i++)
    {
      const char c = text[i];

      if (inString)
      {
        if (escape)
          escape = false;
        else if (c == '\\')
          escape = true;
        else if (c == '"')
          inString = false;
      }
      else if (c == '"')
      {
        inString = true;
      }
      else if (c == '{')
      {
        ++depth;
      }
      else if (c == '}')
      {
        if (--depth == 0)
        {
          end = i + 1;
          break;
        }
      }
    }

    if (end == std::string::npos)
      return result;

    const nlohmann::json metadata = nlohmann::json::parse(text.substr(brace, end - brace));

    if (!metadata.is_object())
      return result;

    result.name = MetadataField(metadata, "name");
    result.gearType = MetadataField(metadata, "gear_type");
    result.toneType = MetadataField(metadata, "tone_type");

    if (result.gearType == "amp_cab" || result.gearType == "amp_pedal_cab")
      result.modelType = "Full Rig";
    else if (result.gearType == "amp" || result.gearType == "pedal_amp" || result.gearType == "preamp")
      result.modelType = "Head";
  }
  catch (...)
  {
    // Metadata is optional; never fail an import because of it.
  }

  return result;
}
} // namespace Detail

/** Streams a file through SHA-256. Returns empty on failure or cancellation. */
inline std::string HashFile(const std::filesystem::path& path, std::atomic<bool>* cancel = nullptr)
{
  try
  {
    std::ifstream file(path, std::ios::binary);

    if (!file.good())
      return {};

    Sha256 hasher;
    std::vector<char> buffer(Detail::kCopyChunkBytes);

    while (file)
    {
      if (cancel != nullptr && cancel->load(std::memory_order_acquire))
        return {};

      file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
      const std::streamsize count = file.gcount();

      if (count > 0)
        hasher.Update(buffer.data(), static_cast<std::size_t>(count));
    }

    if (file.bad())
      return {};

    return Sha256::ToHex(hasher.Final());
  }
  catch (...)
  {
    return {};
  }
}

/** Recursively collects .nam/.wav files from a folder, sorted for determinism. */
inline std::vector<std::filesystem::path> CollectFolderSources(const std::filesystem::path& folder)
{
  std::vector<std::filesystem::path> sources;
  std::error_code error;

  if (!std::filesystem::is_directory(folder, error) || error)
    return sources;

  for (std::filesystem::recursive_directory_iterator it(folder, error), end; !error && it != end;
       it.increment(error))
  {
    if (!it->is_regular_file(error) || error)
      continue;

    if (Detail::IsSupportedExtension(Detail::LowerExtension(it->path())))
      sources.push_back(it->path());
  }

  std::sort(sources.begin(), sources.end());
  return sources;
}

/**
 * Removes leftover import temp files older than \p maxAge. A running import in
 * another instance may still own a recent temp file, so age is the guard.
 */
inline std::size_t SweepStaleTempFiles(const std::filesystem::path& dataRoot,
                                      std::chrono::hours maxAge = std::chrono::hours(24))
{
  std::size_t removed = 0;
  const auto now = std::filesystem::file_time_type::clock::now();
  const char* folders[] = {"Models", "Cab IRs", "Reverb IRs"};

  for (const char* folder : folders)
  {
    std::error_code error;
    const auto directory = dataRoot / folder;

    if (!std::filesystem::is_directory(directory, error) || error)
      continue;

    for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
    {
      if (!it->is_regular_file(error) || error)
        continue;

      const std::string name = LibraryLocation::PathToUtf8(it->path().filename());

      if (name.find(".tmp-") == std::string::npos)
        continue;

      const auto writeTime = it->last_write_time(error);

      if (error || now - writeTime < maxAge)
        continue;

      std::filesystem::remove(it->path(), error);

      if (!error)
        ++removed;
    }
  }

  return removed;
}

struct ImportTags
{
  std::string instrument;
  std::string modelType;
  std::string gearType;
  std::string toneType;
};

struct ImportOptions
{
  IrRole irRole = IrRole::Cab; // destination for WAV files
  ImportTags tags;             // tags applied to imported items
  std::atomic<bool>* cancel = nullptr;
  ProgressCallback progress;
};

/**
 * Imports each source into Models/, Cab IRs/ or Reverb IRs/.
 *
 * knownHashes is the dedupe set (from the index); hashes imported during this
 * batch are added to it as well. The caller commits the returned items.
 */
inline ImportSummary ImportFiles(const std::filesystem::path& dataRoot,
                                 const std::vector<std::filesystem::path>& sources,
                                 const std::unordered_set<std::string>& knownHashes,
                                 ImportOptions options = {})
{
  std::atomic<bool>* cancel = options.cancel;
  const ProgressCallback& progress = options.progress;
  const IrRole irRole = options.irRole;
  ImportSummary summary;
  std::unordered_set<std::string> hashes = knownHashes;
  ImportProgress state;
  state.filesTotal = sources.size();

  for (const auto& source : sources)
  {
    std::error_code error;
    const auto size = std::filesystem::file_size(source, error);

    if (!error)
      state.bytesTotal += size;
  }

  if (progress)
    progress(state);

  for (const auto& source : sources)
  {
    ImportResult result;
    result.source = source;
    std::error_code error;

    if (cancel != nullptr && cancel->load(std::memory_order_acquire))
    {
      result.status = ImportStatus::Cancelled;
      result.message = "Import cancelled.";
      summary.Add(std::move(result));
      ++state.filesDone;
      if (progress)
        progress(state);
      continue;
    }

    const std::string extension = Detail::LowerExtension(source);

    if (!Detail::IsSupportedExtension(extension))
    {
      result.status = ImportStatus::Invalid;
      result.message = "Only .nam and .wav files can be imported.";
      summary.Add(std::move(result));
      ++state.filesDone;
      if (progress)
        progress(state);
      continue;
    }

    if (!std::filesystem::is_regular_file(source, error) || error)
    {
      result.status = ImportStatus::Failed;
      result.message = "The source file could not be read.";
      summary.Add(std::move(result));
      ++state.filesDone;
      if (progress)
        progress(state);
      continue;
    }

    const bool isNam = extension == ".nam";
    const auto directory = dataRoot / (isNam ? "Models" : (irRole == IrRole::Reverb ? "Reverb IRs" : "Cab IRs"));

    if (!LibraryLocation::EnsureDirectory(directory))
    {
      result.status = ImportStatus::Failed;
      result.message = "The library folder could not be created.";
      summary.Add(std::move(result));
      ++state.filesDone;
      if (progress)
        progress(state);
      continue;
    }

    const auto tempPath = LibraryLocation::UniqueTempPath(directory / "import");
    Sha256 hasher;
    std::array<unsigned char, Detail::kHeaderProbeBytes> header{};
    std::size_t headerSize = 0;
    bool copyOk = true;
    bool wasCancelled = false;

    {
      std::ifstream input(source, std::ios::binary);
      std::ofstream output(tempPath, std::ios::binary | std::ios::trunc);

      if (!input.good() || !output.good())
      {
        copyOk = false;
      }
      else
      {
        std::vector<char> buffer(Detail::kCopyChunkBytes);

        while (input)
        {
          if (cancel != nullptr && cancel->load(std::memory_order_acquire))
          {
            wasCancelled = true;
            break;
          }

          input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
          const std::streamsize count = input.gcount();

          if (count <= 0)
            break;

          hasher.Update(buffer.data(), static_cast<std::size_t>(count));
          output.write(buffer.data(), count);

          if (!output.good())
          {
            copyOk = false;
            break;
          }

          if (headerSize < header.size())
          {
            const std::size_t copy = std::min(header.size() - headerSize, static_cast<std::size_t>(count));
            std::memcpy(header.data() + headerSize, buffer.data(), copy);
            headerSize += copy;
          }

          state.bytesDone += static_cast<std::uintmax_t>(count);

          if (progress)
            progress(state);
        }

        if (input.bad())
          copyOk = false;

        output.flush();

        if (!output.good())
          copyOk = false;
      }
    }

    if (wasCancelled)
    {
      Detail::RemoveQuietly(tempPath);
      result.status = ImportStatus::Cancelled;
      result.message = "Import cancelled.";
    }
    else if (!copyOk)
    {
      Detail::RemoveQuietly(tempPath);
      result.status = ImportStatus::Failed;
      result.message = "The file could not be copied into the library.";
    }
    else
    {
      const std::string hash = Sha256::ToHex(hasher.Final());
      result.hash = hash;

      const bool validContent = isNam ? Detail::LooksLikeNam(header, headerSize)
                                      : Detail::LooksLikeWav(header, headerSize);

      if (headerSize == 0 || !validContent)
      {
        Detail::RemoveQuietly(tempPath);
        result.status = ImportStatus::Invalid;
        result.message = isNam ? "The NAM file is empty or not valid JSON."
                               : "The WAV file has no readable RIFF/WAVE header.";
      }
      else if (hashes.count(hash) != 0)
      {
        Detail::RemoveQuietly(tempPath);
        result.status = ImportStatus::AlreadyPresent;
        result.message = "This file is already in the library.";
      }
      else
      {
        std::string displayName = NameUtils::SanitizeName(
          LibraryLocation::PathToUtf8(source.stem()));

        if (displayName.empty())
          displayName = "File";

        const std::string hashPrefix = hash.substr(0, 16);
        const std::string fileName = LibraryLocation::FitFileName(directory, displayName, hashPrefix, extension);

        if (fileName.empty())
        {
          Detail::RemoveQuietly(tempPath);
          result.status = ImportStatus::Failed;
          result.message = "The library path is too long for this file name.";
        }
        else
        {
          const auto finalPath = directory / fileName;
          std::error_code renameError;

          // Never replace an existing file (POSIX rename would): treat an
          // existing target like a failed rename and verify its content below.
          if (std::filesystem::exists(finalPath, error) && !error)
            renameError = std::make_error_code(std::errc::file_exists);
          else
            std::filesystem::rename(tempPath, finalPath, renameError);

          if (renameError)
          {
            Detail::RemoveQuietly(tempPath);

            if (std::filesystem::exists(finalPath, error) && !error)
            {
              // Same name, possibly stale dedupe data: only call it a
              // duplicate when the bytes really match.
              if (HashFile(finalPath) == hash)
              {
                result.status = ImportStatus::AlreadyPresent;
                result.message = "This file is already in the library.";
              }
              else
              {
                result.status = ImportStatus::Failed;
                result.message = "A different file with the same name is already in the library.";
              }
            }
            else
            {
              result.status = ImportStatus::Failed;
              result.message = "The file could not be moved into the library.";
            }
          }
          else
          {
            hashes.insert(hash);

            LibraryItem item;
            item.hash = hash;
            item.path = finalPath;
            item.displayName = displayName;
            item.kind = isNam ? LibraryKind::Model : LibraryKind::Ir;
            item.irRole = isNam ? IrRole::Cab : irRole;
            item.category = isNam ? "Amp" : "";
            item.instrument = options.tags.instrument;
            item.size = std::filesystem::file_size(finalPath, error);
            item.importedAt = LibraryLocation::UnixTimeNow();

            if (!isNam)
              Detail::ProbeWav(finalPath, item.sampleRate, item.channels);
            else
            {
              const Detail::NamMetadata metadata = Detail::ProbeNamMetadata(finalPath);
              item.gearType = metadata.gearType.empty() ? options.tags.gearType : metadata.gearType;
              item.toneType = metadata.toneType.empty() ? options.tags.toneType : metadata.toneType;
              item.modelType = metadata.modelType.empty() ? options.tags.modelType : metadata.modelType;
            }

            result.status = ImportStatus::Imported;
            result.installed = finalPath;
            result.item = item;
            result.message = "Imported.";
          }
        }
      }
    }

    summary.Add(std::move(result));
    ++state.filesDone;

    if (progress)
      progress(state);
  }

  return summary;
}

/** Expands a folder recursively and imports every .nam/.wav inside it. */
inline ImportSummary ImportFolder(const std::filesystem::path& dataRoot,
                                  const std::filesystem::path& folder,
                                  const std::unordered_set<std::string>& knownHashes,
                                  ImportOptions options = {})
{
  return ImportFiles(dataRoot, CollectFolderSources(folder), knownHashes, options);
}
} // namespace LibraryManager
