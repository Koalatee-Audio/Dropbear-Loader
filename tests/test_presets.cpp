// Preset naming, browsing and storage tests.


#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "AutoLevel.h"
#include "BandCompressor.h"
#include "BandSplitter.h"
#include "DspUtils.h"
#include "FxHandoff.h"
#include "GainRange.h"
#include "IPlugParameter.h"
#include "MeterMath.h"
#include "config.h"
#include "ModelSweep.h"
#include "NameUtils.h"
#include "NoiseGate.h"
#include "PresetManager.h"
#include "PresetList.h"
#include "ReverbMix.h"
#include "ReverbNormalizer.h"
#include "ReverbStage.h"
#include "StateFormat.h"
#include "ToneEq.h"
#include "UiListingCache.h"

#include "test_harness.h"

namespace
{
std::string RepeatedCodePoints(char32_t codePoint, int count)
{
  std::string result;
  for (int i = 0; i < count; i++)
    NameUtils::AppendUtf8(result, codePoint);

  return result;
}

/** Owns a unique temporary root and always restores the global test-root override. */
class ScopedPresetTestRoot
{
public:
  ScopedPresetTestRoot()
  {
    const auto base = std::filesystem::temp_directory_path();
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();

    for (int attempt = 0; attempt < 100; attempt++)
    {
      mPath = base / ("dropbear_loader_preset_tests_" + std::to_string(stamp) + "_" + std::to_string(attempt));
      std::error_code error;
      if (std::filesystem::create_directory(mPath, error) && !error)
      {
        mOwned = true;
        break;
      }
    }

    PresetManager::SetRootPathForTesting(mPath);
  }

  ~ScopedPresetTestRoot()
  {
    PresetManager::ClearRootPathForTesting();

    if (mOwned)
    {
      std::error_code error;
      std::filesystem::remove_all(mPath, error);
    }
  }

  const std::filesystem::path& Path() const { return mPath; }

private:
  std::filesystem::path mPath;
  bool mOwned = false;
};
void TestPresetNameSanitizing()
{
  CHECK(PresetManager::SanitizeName("  Warm   Clean  ") == "Warm Clean");
  CHECK(PresetManager::SanitizeName("folder\\name") == "foldername");
  CHECK(PresetManager::SanitizeName("A/B:C*D?") == "ABCD");
  CHECK(PresetManager::SanitizeName("..") == "");
  CHECK(PresetManager::SanitizeName("CON") == "");
  CHECK(PresetManager::SanitizeName("LPT2") == "");
  CHECK(PresetManager::SanitizeName("My Amp") == "My Amp");
  CHECK(PresetManager::SanitizeName("Warm Clean.") == "Warm Clean");
  CHECK(PresetManager::SanitizeName("Bank.A") == "Bank.A");

  // Length is counted in code points, not UTF-8 bytes.
  const std::string maxName = RepeatedCodePoints(U'\u00E9', static_cast<int>(PresetManager::kMaxNameLength));
  const std::string tooLong = RepeatedCodePoints(U'\u00E9', static_cast<int>(PresetManager::kMaxNameLength) + 1);

  CHECK(maxName.size() == 2 * PresetManager::kMaxNameLength);
  CHECK(NameUtils::IsValidUtf8(maxName));
  CHECK(PresetManager::IsValidName(maxName));
  CHECK(!PresetManager::IsValidName(tooLong));

  // Malformed UTF-8 is never a valid name.
  const std::string truncatedUtf8 = std::string("Amp") + static_cast<char>(0xC3);
  const std::string badContinuation =
    std::string("Amp") + static_cast<char>(0xC3) + static_cast<char>(0x28);
  const std::string surrogate =
    std::string("Amp") + static_cast<char>(0xED) + static_cast<char>(0xA0) + static_cast<char>(0x80);

  CHECK(!PresetManager::IsValidName(truncatedUtf8));
  CHECK(!PresetManager::IsValidName(badContinuation));
  CHECK(!PresetManager::IsValidName(surrogate));

  // Device names, separators and Windows-hostile endings are rejected.
  for (const char* name : {"CON", "con", "LPT2", "COM9", "NUL.txt", "CLOCK$"})
    CHECK(!PresetManager::IsValidName(name));

  for (const char* name : {"folder/name", "folder\\name", "a:b", "a*?", "a|b", "a<b>c", "a\"b"})
    CHECK(!PresetManager::IsValidName(name));

  for (const char* name : {".Hidden", "Bank.", "Bank ", "  Bank", "Bank\t"})
    CHECK(!PresetManager::IsValidName(name));

  CHECK(PresetManager::IsValidName("Bank.A"));
  CHECK(PresetManager::IsValidName("My Amp"));

  CHECK(PresetManager::IsValidFolder(""));
  CHECK(PresetManager::IsValidFolder("Cabinet"));
  CHECK(!PresetManager::IsValidFolder("Bad/Folder"));
  CHECK(!PresetManager::IsValidFolder("CON"));

  // Sanitizing drops whole code points: a 256th two-byte code point becomes
  // exactly 255 complete code points, never a split UTF-8 sequence.
  const std::string truncatedName = PresetManager::SanitizeName(tooLong);
  CHECK(truncatedName == maxName);
  CHECK(NameUtils::IsValidUtf8(truncatedName));
  CHECK(PresetManager::IsValidName(truncatedName));

  std::string withEmoji = maxName;
  NameUtils::AppendUtf8(withEmoji, U'\U0001F600');
  const std::string truncatedEmoji = PresetManager::SanitizeName(withEmoji);
  CHECK(truncatedEmoji == maxName);
  CHECK(NameUtils::IsValidUtf8(truncatedEmoji));
  CHECK(PresetManager::IsValidName(truncatedEmoji));

  CHECK(PresetManager::SanitizeName(truncatedUtf8) == "Amp");
  CHECK(PresetManager::SanitizeName(badContinuation) == "Amp(");
}

void TestPresetListScrollMapping()
{
  const PresetItem root("", "Warm");
  const PresetItem nested("Bank.A", "Warm");
  CHECK(root.Label() == "Warm");
  CHECK(nested.Label() == "Bank.A / Warm");
  CHECK(PresetList::Key(nested) == std::string("Bank.A\nWarm"));
  CHECK(PresetList::Key(root) != PresetList::Key(nested));

  // The browser shows 9 rows of 22 px; the save-copy folder picker shows 6 of 20.
  CHECK(PresetList::MaxFirst(9, 12) == 3);
  CHECK(PresetList::MaxFirst(9, 9) == 0);
  CHECK(PresetList::MaxFirst(6, 0) == 0);
  CHECK(PresetList::ClampFirst(5, 9, 12) == 3);
  CHECK(PresetList::ClampFirst(1, 9, 9) == 0);
  CHECK(PresetList::ClampFirst(-1, 9, 12) == 0);
  CHECK(PresetList::FirstForItem(10, 9, 12) == 3);
  CHECK(PresetList::FirstForItem(2, 9, 12) == 0);
  CHECK(PresetList::ItemIndex(3, 1) == 4);

  CHECK(PresetList::RowForY(22.f * 1.5f, 0.f, 22.f, 3, 9, 12) == 1);
  CHECK(PresetList::RowForY(20.f * 2.5f, 0.f, 20.f, 2, 6, 9) == 2);
  CHECK(PresetList::RowsForWheel(1.f) == -3);
  CHECK(PresetList::RowsForWheel(-1.f) == 3);
  CHECK(PresetList::RowsForWheel(0.f) == 0);

  // Fractional wheel deltas accumulate until a full notch is reached.
  float accumulator = 0.f;
  CHECK(PresetList::RowsForWheel(0.25f, accumulator) == 0);
  CHECK_CLOSE(accumulator, 0.25f, 1e-6);
  CHECK(PresetList::RowsForWheel(0.25f, accumulator) == 0);
  CHECK_CLOSE(accumulator, 0.5f, 1e-6);
  CHECK(PresetList::RowsForWheel(0.25f, accumulator) == 0);
  CHECK_CLOSE(accumulator, 0.75f, 1e-6);
  CHECK(PresetList::RowsForWheel(0.25f, accumulator) == -3);
  CHECK_CLOSE(accumulator, 0.f, 1e-6);

  accumulator = 0.f;
  CHECK(PresetList::RowsForWheel(-0.5f, accumulator) == 0);
  CHECK_CLOSE(accumulator, -0.5f, 1e-6);
  CHECK(PresetList::RowsForWheel(-0.5f, accumulator) == 3);
  CHECK_CLOSE(accumulator, 0.f, 1e-6);

  // Two notches is the per-event limit; any residual is discarded.
  accumulator = 0.f;
  CHECK(PresetList::RowsForWheel(2.5f, accumulator) == -6);
  CHECK_CLOSE(accumulator, 0.f, 1e-6);
  accumulator = 0.f;
  CHECK(PresetList::RowsForWheel(-2.5f, accumulator) == 6);
  CHECK_CLOSE(accumulator, 0.f, 1e-6);

  accumulator = 0.f;
  CHECK(PresetList::RowsForWheel(1.f, accumulator, 4) == -4);
  CHECK(PresetList::RowsForWheel(0.f, accumulator, 4) == 0);

  // Scrollbar thumb geometry used by click-and-drag.
  CHECK(PresetList::ThumbHeight(100.f, 9, 9) == 100.f);
  CHECK(PresetList::ThumbHeight(100.f, 9, 18) == 50.f);
  CHECK(PresetList::ThumbHeight(100.f, 9, 1000) == 18.f);
  CHECK(PresetList::ThumbTop(0.f, 100.f, 0, 9, 18) == 0.f);
  CHECK(PresetList::ThumbTop(0.f, 100.f, 9, 9, 18) == 50.f);
  CHECK(PresetList::FirstForThumbTop(50.f, 0.f, 100.f, 9, 18) == 9);
  CHECK(PresetList::FirstForThumbTop(-100.f, 0.f, 100.f, 9, 18) == 0);
  CHECK(PresetList::FirstForThumbTop(1000.f, 0.f, 100.f, 9, 18) == 9);

  // Rows outside the window, or past a shortened list, must be ignored instead
  // of indexing past the vector (the reported crash after copying/deleting).
  CHECK(PresetList::RowForY(22.f * 9.5f, 0.f, 22.f, 3, 9, 12) == -1);
  CHECK(PresetList::RowForY(20.f * 6.5f, 0.f, 20.f, 3, 6, 9) == -1);
  CHECK(PresetList::RowForY(22.f * 0.5f, 0.f, 22.f, 0, 9, 0) == -1);
  CHECK(PresetList::RowForY(-1.f, 0.f, 22.f, 0, 9, 9) == -1);

  // Exhaustively verify that every accepted click maps inside the current list,
  // including empty/shrunken lists and scrolled windows.
  for (int count = 0; count <= 25; count++)
  {
    for (int first = 0; first < 4; first++)
    {
      const int clamped = PresetList::ClampFirst(first, 9, static_cast<size_t>(count));

      for (float y = 0.f; y < 9.f * 22.f; y += 1.f)
      {
        const int row = PresetList::RowForY(y, 0.f, 22.f, clamped, 9, static_cast<size_t>(count));

        if (row >= 0)
          CHECK(PresetList::ItemIndex(clamped, row) < count);
      }
    }
  }
}

void TestListingCache()
{
  ListingCache<int> cache;
  int loads = 0;
  const auto load = [&loads](const std::string& key) {
    ++loads;
    return std::vector<int>{ static_cast<int>(key.size()) };
  };

  CHECK(cache.Get("abc", load) == std::vector<int>{3});
  CHECK(cache.Get("abc", load) == std::vector<int>{3});
  CHECK(loads == 1); // second hit comes from the cache

  CHECK(cache.Get("de", load) == std::vector<int>{2});
  CHECK(loads == 2);

  cache.Invalidate();
  CHECK(cache.Get("abc", load) == std::vector<int>{3});
  CHECK(loads == 3);
}

void TestPresetStorageOnTempRoot()
{
  ScopedPresetTestRoot tempRoot;
  CHECK(PresetManager::EnsureRoot());

  std::error_code dirError;
  CHECK(std::filesystem::is_directory(PresetManager::PresetDirectory(""), dirError) && !dirError);

  // use StateFormat::kNumParams
  std::array<double, StateFormat::kNumParams> params{};
  for (int i = 0; i < StateFormat::kNumParams; i++) params[static_cast<size_t>(i)] = 0.1 * static_cast<double>(i);

  const std::array<std::string, StateFormat::kNumModelPaths> modelPaths = {"model-a", "model-b", "model-c"};
  const std::array<std::string, StateFormat::kNumIRPaths> irPaths = {"ir-a", "ir-b", "ir-c"};
  StateFormat::ChainSet chains;

  iplug::IByteChunk chunk;
  CHECK(StateFormat::WriteState(chunk, params.data(), modelPaths, irPaths, chains));

  CHECK(!PresetManager::Exists("", "Root Preset"));
  CHECK(PresetManager::Write("", "Root Preset", chunk));
  CHECK(PresetManager::Exists("", "Root Preset"));

  iplug::IByteChunk loaded;
  CHECK(PresetManager::Read("", "Root Preset", loaded));
  CHECK(loaded.Size() == chunk.Size());

  std::array<double, StateFormat::kNumParams> read{};
  read.fill(-1.0);
  std::array<std::string, StateFormat::kNumModelPaths> readModels;
  std::array<std::string, StateFormat::kNumIRPaths> readIRs;
  StateFormat::ChainSet readChains;
  CHECK(StateFormat::ReadState(loaded, 0, read.data(), readModels, readIRs, readChains) == loaded.Size());
  CHECK_CLOSE(read[0], params[0], 1e-12);
  CHECK(readModels[0] == modelPaths[0]);
  CHECK(readIRs[2] == irPaths[2]);

  const auto rootPresets = PresetManager::ListPresets("");
  CHECK(rootPresets.size() == 1);
  CHECK(!rootPresets.empty() && rootPresets[0] == "Root Preset");

  // Invalid names/folders never reach the filesystem.
  CHECK(!PresetManager::Write("", "CON", chunk));
  CHECK(!PresetManager::Write("", "Root Preset.", chunk));
  CHECK(!PresetManager::Write("", "../Escape", chunk));
  CHECK(!PresetManager::Write("Bad/Folder", "Valid", chunk));
  CHECK(!PresetManager::Read("", "Bad/Name", loaded));

  // PresetManager::Read loads raw bytes; the state reader rejects a truncated
  // file written manually underneath it without changing the current state.
  const auto truncatedPath = PresetManager::PresetFilePath("", "Truncated");
  CHECK(!truncatedPath.empty());
  {
    std::ofstream file(truncatedPath, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(chunk.GetData()), chunk.Size() - 1);
    CHECK(file.good());
  }
  CHECK(PresetManager::Exists("", "Truncated"));

  iplug::IByteChunk raw;
  CHECK(PresetManager::Read("", "Truncated", raw));
  CHECK(raw.Size() == chunk.Size() - 1);
  for (int i = 0; i < StateFormat::kNumParams; i++) read[static_cast<size_t>(i)] = -1.0;
  CHECK(StateFormat::ReadState(raw, 0, read.data(), readModels, readIRs, readChains) < 0);

  // Files larger than the preset cap are refused before allocating.
  const auto oversizedPath = PresetManager::PresetFilePath("", "Oversized");
  CHECK(!oversizedPath.empty());
  {
    std::ofstream file(oversizedPath, std::ios::binary | std::ios::trunc);
    const std::vector<char> zeros(1024 * 1024, 0);
    for (int i = 0; i <= PresetManager::kMaxPresetBytes / static_cast<int>(zeros.size()); i++)
      file.write(zeros.data(), static_cast<std::streamsize>(zeros.size()));
    CHECK(file.good());
  }
  iplug::IByteChunk oversized;
  CHECK(!PresetManager::Read("", "Oversized", oversized));

  // Rename refuses to overwrite another preset, but a case-only rename of the
  // same file is allowed.
  CHECK(PresetManager::Write("", "Other", chunk));
  CHECK(!PresetManager::Rename("", "Root Preset", "Other"));
  CHECK(PresetManager::Exists("", "Root Preset"));
  CHECK(PresetManager::Rename("", "Other", "other"));
  {
    const auto names = PresetManager::ListPresets("");
    CHECK(std::find(names.begin(), names.end(), "other") != names.end());
  }

  // Windows path limits: the component cap counts UTF-16 units and the whole
  // path must leave room for the atomic-save temp suffix.
  CHECK(PresetManager::IsValidName(std::string(255, 'a')));
  CHECK(!PresetManager::IsValidName(std::string(256, 'a')));
  CHECK(PresetManager::PresetFilePath("", std::string(255, 'a')).empty());

  // Renames are filesystem-only: no identity bytes are rewritten.
  CHECK(PresetManager::Rename("", "Root Preset", "Renamed Root"));
  CHECK(!PresetManager::Exists("", "Root Preset"));
  CHECK(PresetManager::Exists("", "Renamed Root"));
  iplug::IByteChunk renamed;
  CHECK(PresetManager::Read("", "Renamed Root", renamed));
  CHECK(renamed.Size() == chunk.Size());
  CHECK(!PresetManager::Rename("", "Renamed Root", "CON"));

  CHECK(PresetManager::Write("Old Cabinet", "Kept", chunk));
  CHECK(PresetManager::RenameFolder("Old Cabinet", "New Cabinet"));
  CHECK(!PresetManager::FolderExists("Old Cabinet"));
  CHECK(PresetManager::FolderExists("New Cabinet"));
  CHECK(PresetManager::Exists("New Cabinet", "Kept"));
  CHECK(!PresetManager::RenameFolder("New Cabinet", "Bad/Folder"));

  // Folder writes, reads and deletes round-trip through the same temporary root.
  CHECK(PresetManager::Write("Cabinet", "Folder Preset", chunk));
  CHECK(PresetManager::FolderExists("Cabinet"));
  CHECK(PresetManager::Exists("Cabinet", "Folder Preset"));

  const auto folders = PresetManager::ListFolders();
  CHECK(std::find(folders.begin(), folders.end(), "Cabinet") != folders.end());

  const auto folderPresets = PresetManager::ListPresets("Cabinet");
  CHECK(folderPresets.size() == 1);
  CHECK(!folderPresets.empty() && folderPresets[0] == "Folder Preset");

  iplug::IByteChunk folderChunk;
  CHECK(PresetManager::Read("Cabinet", "Folder Preset", folderChunk));
  CHECK(folderChunk.Size() == chunk.Size());
  CHECK(PresetManager::Delete("Cabinet", "Folder Preset"));
  CHECK(!PresetManager::Exists("Cabinet", "Folder Preset"));
  CHECK(PresetManager::ListPresets("Cabinet").empty());

  CHECK(PresetManager::Write("Cabinet", "First", chunk));
  CHECK(PresetManager::Write("Cabinet", "Second", chunk));

  const auto folderDir = PresetManager::PresetDirectory("Cabinet");
  CHECK(std::filesystem::is_directory(folderDir, dirError) && !dirError);
  CHECK(PresetManager::DeleteFolder("Cabinet"));
  CHECK(!PresetManager::FolderExists("Cabinet"));
  CHECK(PresetManager::ListPresets("Cabinet").empty());
  CHECK(!std::filesystem::exists(folderDir, dirError) && !dirError);
  CHECK(PresetManager::Exists("", "Renamed Root"));
}
} // namespace

void RunPresetTests()
{
  TestPresetNameSanitizing();
  TestListingCache();
  TestPresetStorageOnTempRoot();
  TestPresetListScrollMapping();
}

