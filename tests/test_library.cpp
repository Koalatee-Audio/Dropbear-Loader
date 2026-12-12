// Library foundations: SHA-256, library locations/settings and the index.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_set>
#include <vector>

#include "LibraryIndex.h"
#include "LibraryLocation.h"
#include "LibraryManager.h"
#include "LibrarySession.h"
#include "LibraryWorker.h"
#include "Sha256.h"

#include "test_harness.h"

namespace
{
class ScopedTempDir
{
public:
  ScopedTempDir()
  {
    const auto base = std::filesystem::temp_directory_path();
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();

    for (int attempt = 0; attempt < 100; attempt++)
    {
      const auto candidate =
        base / ("dropbear_loader_library_tests_" + std::to_string(stamp) + "_" + std::to_string(attempt));
      std::error_code error;

      if (std::filesystem::create_directory(candidate, error) && !error)
      {
        mPath = candidate;
        mOwned = true;
        break;
      }
    }
  }

  ~ScopedTempDir()
  {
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

bool WriteTextFile(const std::filesystem::path& path, const std::string& text)
{
  std::error_code error;
  std::filesystem::create_directories(path.parent_path(), error);

  std::ofstream file(path, std::ios::binary | std::ios::trunc);

  if (!file.good())
    return false;

  file.write(text.data(), static_cast<std::streamsize>(text.size()));
  return file.good();
}

bool IsValidUtf8(const std::string& text)
{
  for (std::size_t i = 0; i < text.size();)
  {
    const unsigned char lead = static_cast<unsigned char>(text[i]);
    std::size_t length = 0;

    if (lead < 0x80)
      length = 1;
    else if ((lead & 0xE0u) == 0xC0u)
      length = 2;
    else if ((lead & 0xF0u) == 0xE0u)
      length = 3;
    else if ((lead & 0xF8u) == 0xF0u)
      length = 4;
    else
      return false;

    if (i + length > text.size())
      return false;

    for (std::size_t j = 1; j < length; j++)
    {
      if ((static_cast<unsigned char>(text[i + j]) & 0xC0u) != 0x80u)
        return false;
    }

    i += length;
  }

  return true;
}

std::string MakeWav(int channels, int sampleRate, std::size_t frames)
{
  const std::size_t dataSize = frames * static_cast<std::size_t>(channels) * 2;
  std::string wav;

  const auto append16 = [&wav](std::uint16_t value) {
    wav.push_back(static_cast<char>(value & 0xFFu));
    wav.push_back(static_cast<char>((value >> 8) & 0xFFu));
  };

  const auto append32 = [&wav](std::uint32_t value) {
    for (int i = 0; i < 4; i++)
      wav.push_back(static_cast<char>((value >> (8 * i)) & 0xFFu));
  };

  wav += "RIFF";
  append32(static_cast<std::uint32_t>(36 + dataSize));
  wav += "WAVE";
  wav += "fmt ";
  append32(16);
  append16(1);
  append16(static_cast<std::uint16_t>(channels));
  append32(static_cast<std::uint32_t>(sampleRate));
  append32(static_cast<std::uint32_t>(sampleRate * channels * 2));
  append16(static_cast<std::uint16_t>(channels * 2));
  append16(16);
  wav += "data";
  append32(static_cast<std::uint32_t>(dataSize));
  wav.append(dataSize, '\0');
  return wav;
}

void TestSha256Vectors()
{
  CHECK(Sha256::ToHex(Sha256::Hash("", 0)) ==
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(Sha256::ToHex(Sha256::Hash("abc", 3)) ==
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

  Sha256::Digest parsed{};
  CHECK(Sha256::FromHex("BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD", parsed));
  CHECK(Sha256::ToHex(parsed) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(!Sha256::FromHex("bad", parsed));
  CHECK(!Sha256::FromHex(std::string(64, 'z'), parsed));

  const std::string longInput = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
  CHECK(Sha256::ToHex(Sha256::Hash(longInput.data(), longInput.size())) ==
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

  // Incremental updates must match a one-shot hash.
  const std::string payload(1000, 'x');
  const std::string expected = Sha256::ToHex(Sha256::Hash(payload.data(), payload.size()));
  Sha256 incremental;

  for (std::size_t offset = 0; offset < payload.size();)
  {
    const std::size_t chunk = std::min<std::size_t>(37, payload.size() - offset);
    incremental.Update(payload.data() + offset, chunk);
    offset += chunk;
  }

  CHECK(Sha256::ToHex(incremental.Final()) == expected);

  // A second Final() returns the same digest.
  CHECK(Sha256::ToHex(incremental.Final()) == expected);

  // Multi-block input: one million 'a'.
  Sha256 million;
  const std::string block(1000, 'a');

  for (int i = 0; i < 1000; i++)
    million.Update(block);

  CHECK(Sha256::ToHex(million.Final()) ==
        "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

void TestLibraryLocation()
{
  ScopedTempDir directory;
  const auto documents = directory.Path() / "Documents";

  CHECK(LibraryLocation::DefaultRootFor(documents) == documents / "Dropbear Loader");

  const auto settingsFile = directory.Path() / "settings.json";
  LibraryLocation::Settings settings;
  settings.dataRoot = directory.Path() / "M\u00FAsica" / "Dropbear Loader";
  settings.lastImportDir = "C:/Users/Numy/Music/Captures";

  CHECK(LibraryLocation::WriteSettingsFile(settingsFile, settings));

  LibraryLocation::Settings loaded;
  CHECK(LibraryLocation::ReadSettingsFile(settingsFile, loaded) == LibraryLocation::ReadResult::Loaded);
  CHECK(loaded.dataRoot == settings.dataRoot);
  CHECK(loaded.lastImportDir == settings.lastImportDir);

  // Missing and corrupt files are distinguished without throwing.
  LibraryLocation::Settings fallback;
  CHECK(LibraryLocation::ReadSettingsFile(directory.Path() / "missing.json", fallback) ==
        LibraryLocation::ReadResult::Missing);

  CHECK(WriteTextFile(settingsFile, "{ not json"));
  CHECK(LibraryLocation::ReadSettingsFile(settingsFile, fallback) ==
        LibraryLocation::ReadResult::Unreadable);

  // A routine update never overwrites an unreadable settings file.
  CHECK(!LibraryLocation::UpdateSettingsFile(
    settingsFile, LibraryLocation::Settings{},
    [](LibraryLocation::Settings& current) { current.lastImportDir = "C:/Elsewhere"; }));
  std::string untouched;
  CHECK(LibraryLocation::ReadFileToString(settingsFile, untouched, LibraryLocation::kMaxSettingsBytes));
  CHECK(untouched == "{ not json");

  // Read-modify-write keeps the existing root and only changes the field.
  CHECK(LibraryLocation::WriteSettingsFile(settingsFile, settings));
  CHECK(LibraryLocation::UpdateSettingsFile(
    settingsFile, LibraryLocation::Settings{},
    [](LibraryLocation::Settings& current) { current.lastImportDir = "D:/New Imports"; }));
  CHECK(LibraryLocation::ReadSettingsFile(settingsFile, loaded) == LibraryLocation::ReadResult::Loaded);
  CHECK(loaded.dataRoot == settings.dataRoot);
  CHECK(loaded.lastImportDir == "D:/New Imports");

  // A missing file is seeded from the fallback root.
  const auto freshFile = directory.Path() / "Fresh" / "settings.json";
  const auto fallbackRoot = documents / "Dropbear Loader";
  CHECK(LibraryLocation::UpdateSettingsFile(
    freshFile, LibraryLocation::Settings{fallbackRoot, {}},
    [](LibraryLocation::Settings& current) { current.lastImportDir = "E:/Captures"; }));
  CHECK(LibraryLocation::ReadSettingsFile(freshFile, loaded) == LibraryLocation::ReadResult::Loaded);
  CHECK(loaded.dataRoot == fallbackRoot);
  CHECK(loaded.lastImportDir == "E:/Captures");

  // Relative roots are rejected when loaded, falling back to the given root.
  CHECK(LibraryLocation::WriteSettingsFile(settingsFile, LibraryLocation::Settings{"relative", {}}));
  CHECK(LibraryLocation::LoadSettingsFrom(settingsFile, fallbackRoot).dataRoot == fallbackRoot);

  // Root validation.
  std::string reason;
  CHECK(!LibraryLocation::IsValidRoot({}, &reason));
  CHECK(!reason.empty());
  CHECK(!LibraryLocation::IsValidRoot(std::filesystem::path("relative"), &reason));

  const auto filePath = directory.Path() / "not-a-folder.txt";
  CHECK(WriteTextFile(filePath, "x"));
  CHECK(!LibraryLocation::IsValidRoot(filePath, &reason));
  CHECK(LibraryLocation::IsValidRoot(directory.Path(), &reason));

  std::filesystem::path tooLong = directory.Path();
  for (int i = 0; i < 20; i++)
    tooLong /= "0123456789abcdef";

  CHECK(!LibraryLocation::IsValidRoot(tooLong, &reason));

  // File name budgeting.
  const auto models = directory.Path() / "Models";
  const std::string hash = "0123456789abcdef";
  const std::string longName(300, 'A');
  const std::string fitted = LibraryLocation::FitFileName(models, longName, hash, ".nam");

  CHECK(!fitted.empty());
  CHECK(fitted.size() > hash.size() + 4);
  CHECK(fitted.compare(fitted.size() - (hash.size() + 4), hash.size() + 4, hash + ".nam") == 0);
  CHECK((models / fitted).wstring().size() <= LibraryLocation::kMaxLibraryPathUnits);

  // Unicode truncation stays on a code point boundary.
  std::string unicodeName;
  for (int i = 0; i < 200; i++)
    unicodeName += "\xC3\xA9";

  const std::string unicodeFitted = LibraryLocation::FitFileName(models, unicodeName, hash, ".wav");
  CHECK(!unicodeFitted.empty());
  CHECK(IsValidUtf8(unicodeFitted));

  // An impossible budget returns empty instead of a partial name.
  CHECK(LibraryLocation::FitFileName(models, longName, hash, ".nam", 10).empty());

  // An empty base name still produces a usable file name.
  const std::string fallbackName = LibraryLocation::FitFileName(models, "", hash, ".nam");
  CHECK(!fallbackName.empty());
  CHECK(fallbackName.rfind("File-", 0) == 0);
}

LibraryItem MakeItem(const std::filesystem::path& root, char hashChar, const std::string& name)
{
  LibraryItem item;
  item.hash = std::string(64, hashChar);
  item.path = root / "Models" / (name + "-" + std::string(16, hashChar) + ".nam");
  item.displayName = name;
  item.kind = LibraryKind::Model;
  item.category = "Amp";
  item.size = 1234;
  item.importedAt = 100;
  return item;
}

void TestLibraryIndex()
{
  ScopedTempDir directory;
  const auto root = directory.Path() / "Library";
  const auto indexFile = root / "library.json";

  LibraryIndex index;
  const LibraryItem amp = MakeItem(root, 'a', "Amp");
  CHECK(index.AddOrUpdate(amp));
  CHECK(index.Items().size() == 1);

  // Hashes are normalised to lowercase for lookup.
  CHECK(index.FindByHash(std::string(64, 'A')) != nullptr);
  CHECK(index.FindByPath(amp.path) != nullptr);

#if defined(_WIN32)
  // Windows paths compare case-insensitively.
  std::wstring upper = amp.path.wstring();
  std::transform(upper.begin(), upper.end(), upper.begin(), std::towupper);
  CHECK(index.FindByPath(std::filesystem::path(upper)) != nullptr);
#endif

  CHECK(index.Save(indexFile, root));

  std::string stored;
  CHECK(LibraryLocation::ReadFileToString(indexFile, stored, LibraryIndex::kMaxIndexBytes));
  CHECK(stored.find("Models/") != std::string::npos);
  CHECK(stored.find(LibraryLocation::PathToUtf8(root)) == std::string::npos);

  // Relative paths resolve against a moved library root.
  const auto movedRoot = directory.Path() / "MovedLibrary";
  LibraryIndex loaded;
  CHECK(loaded.Load(indexFile, movedRoot));
  CHECK(loaded.Items().size() == 1);
  CHECK(loaded.Items()[0].path ==
        (movedRoot / "Models" / amp.path.filename()).lexically_normal());

  // Re-adding the same hash refreshes metadata instead of duplicating.
  LibraryItem update = amp;
  update.favourite = true;
  update.lastUsedAt = 50;
  CHECK(index.AddOrUpdate(update));
  CHECK(index.Items().size() == 1);
  CHECK(index.Items()[0].favourite);
  CHECK(index.Items()[0].lastUsedAt == 50);

  // Replace overwrites exactly, so a metadata toggle can turn a flag off.
  LibraryItem toggled = index.Items()[0];
  toggled.favourite = false;
  CHECK(index.Replace(toggled));
  CHECK(!index.FindByHash(amp.hash)->favourite);

  // Merge unions another instance.
  const LibraryItem cab = MakeItem(root, 'c', "Cab");
  LibraryIndex other;
  CHECK(other.AddOrUpdate(cab));
  CHECK(index.MergeFrom(other) == 1);
  CHECK(index.Items().size() == 2);
  CHECK(index.FindByHash(cab.hash) != nullptr);

  CHECK(index.RemoveByHash(cab.hash));
  CHECK(index.FindByHash(cab.hash) == nullptr);

  // Corrupt and wrong-schema files are rejected, not partially loaded.
  CHECK(WriteTextFile(indexFile, "garbage"));
  CHECK(!loaded.Load(indexFile, root));

  CHECK(WriteTextFile(indexFile, "{\"schemaVersion\": 99, \"items\": []}"));
  CHECK(!loaded.Load(indexFile, root));

  // Invalid items are skipped while valid ones load.
  CHECK(WriteTextFile(indexFile,
                      "{\"schemaVersion\": 1, \"items\": ["
                      "{\"hash\": \"bad\", \"path\": \"Models/x.nam\"},"
                      "{\"hash\": \"" +
                        std::string(64, 'd') +
                        "\", \"path\": \"Models/Good-0123456789abcdef.nam\", \"kind\": \"model\"}]}"));
  CHECK(loaded.Load(indexFile, root));
  CHECK(loaded.Items().size() == 1);
  CHECK(loaded.Items()[0].displayName == "Good");

  // Rebuild from the filesystem preserves metadata for known hashes.
  const auto rebuildRoot = directory.Path() / "Rebuild";
  CHECK(WriteTextFile(rebuildRoot / "Models" / "Amp - aaaaaaaaaaaaaaaa.nam", "amp"));
  CHECK(WriteTextFile(rebuildRoot / "Cab IRs" / "Cab - cccccccccccccccc.wav", "cab"));

  LibraryIndex rebuilt;
  LibraryItem knownAmp = MakeItem(rebuildRoot, 'a', "My Amp");
  knownAmp.favourite = true;
  knownAmp.category = "Amp";
  CHECK(rebuilt.AddOrUpdate(knownAmp));

  const auto hashFile = [](const std::filesystem::path& path) -> std::string {
    const std::string name = LibraryLocation::PathToUtf8(path.filename());
    return name.find("Amp") != std::string::npos ? std::string(64, 'a') : std::string(64, 'c');
  };

  CHECK(rebuilt.RebuildFromFiles(rebuildRoot, hashFile) == 2);
  const LibraryItem* rebuiltAmp = rebuilt.FindByHash(std::string(64, 'a'));
  CHECK(rebuiltAmp != nullptr);
  CHECK(rebuiltAmp->displayName == "My Amp");
  CHECK(rebuiltAmp->favourite);
  CHECK(rebuilt.FindByHash(std::string(64, 'c')) != nullptr);

  // Progress reports the total up front and advances once per file.
  std::size_t lastDone = 0;
  std::size_t lastTotal = 0;
  int progressCalls = 0;
  CHECK(rebuilt.RebuildFromFiles(rebuildRoot, hashFile, [&](std::size_t done, std::size_t total) {
    lastDone = done;
    lastTotal = total;
    ++progressCalls;
  }) == 2);
  CHECK(lastTotal == 2);
  CHECK(lastDone == 2);
  CHECK(progressCalls == 3);
}
void TestLibraryIndexMerge()
{
  ScopedTempDir directory;
  const auto root = directory.Path() / "Library";

  LibraryItem first = MakeItem(root, 'a', "Amp");
  first.gearType = "amp";
  first.lastUsedAt = 10;

  LibraryItem renamed = first;
  renamed.displayName = "My Amp";
  renamed.gearType = "amp_cab";
  renamed.favourite = true;
  renamed.lastUsedAt = 20;

  LibraryIndex local;
  CHECK(local.AddOrUpdate(first));

  LibraryIndex disk;
  CHECK(disk.AddOrUpdate(renamed));
  CHECK(disk.AddOrUpdate(MakeItem(root, 'b', "Extra")));

  // The newer entry wins for editable metadata; the other instance's item is
  // added; favourites are never lost.
  CHECK(local.MergeFrom(disk) == 1);
  CHECK(local.Items().size() == 2);

  const LibraryItem* merged = local.FindByHash(first.hash);
  CHECK(merged != nullptr);
  if (merged != nullptr)
  {
    CHECK(merged->displayName == "My Amp");
    CHECK(merged->gearType == "amp_cab");
    CHECK(merged->favourite);
  }

  // Disk entries whose file disappeared are dropped before merging, so a
  // delete cannot be resurrected.
  CHECK(local.RemoveMissingFiles() == 2);
}

void TestLibraryRescanMetadata()
{
  ScopedTempDir directory;
  const auto root = directory.Path() / "Library";
  const auto oldPath = root / "Cab IRs" / "Room-aaaaaaaaaaaaaaaa.wav";
  const auto newPath = root / "Reverb IRs" / "Room-aaaaaaaaaaaaaaaa.wav";
  CHECK(WriteTextFile(newPath, "room"));

  // The scan snapshot saw the old folder and the old name.
  LibraryItem scanned = MakeItem(root, 'a', "Room");
  scanned.kind = LibraryKind::Ir;
  scanned.irRole = IrRole::Cab;
  scanned.path = oldPath;

  LibraryIndex rescan;
  CHECK(rescan.AddOrUpdate(scanned));

  // Meanwhile the user renamed it, tagged it, favourited it and moved it.
  LibraryItem live = scanned;
  live.displayName = "My Room";
  live.instrument = "Bass";
  live.favourite = true;
  live.irRole = IrRole::Reverb;
  live.path = newPath;

  LibraryIndex current;
  CHECK(current.AddOrUpdate(live));

  rescan.PreserveMetadataFrom(current);

  const LibraryItem* item = rescan.FindByHash(scanned.hash);
  CHECK(item != nullptr);
  if (item != nullptr)
  {
    CHECK(item->displayName == "My Room");
    CHECK(item->instrument == "Bass");
    CHECK(item->favourite);
    CHECK(item->irRole == IrRole::Reverb);
    CHECK(item->path == newPath);
  }
}

void TestLibraryImportCollisionAndSweep()
{
  ScopedTempDir directory;
  const auto root = directory.Path() / "Library";
  const auto source = directory.Path() / "Sources" / "Collide.nam";
  const std::string content = "{\"collide\":1}";
  CHECK(WriteTextFile(source, content));

  const std::string hash = Sha256::ToHex(Sha256::Hash(content.data(), content.size()));
  const auto target = root / "Models" / ("Collide-" + hash.substr(0, 16) + ".nam");

  // Same name, different bytes: never overwrite or report a duplicate.
  CHECK(WriteTextFile(target, "{\"different\":1}"));
  const auto collision = LibraryManager::ImportFiles(root, {source}, {});
  CHECK(collision.failed == 1);
  std::string stored;
  CHECK(LibraryLocation::ReadFileToString(target, stored, 1024));
  CHECK(stored == "{\"different\":1}");

  // Same bytes at the target path: genuinely already present.
  CHECK(WriteTextFile(target, content));
  const auto present = LibraryManager::ImportFiles(root, {source}, {});
  CHECK(present.alreadyPresent == 1);

  // Old temp files are swept; a fresh one may belong to a running import.
  const auto oldTemp = root / "Models" / "import.tmp-1-1";
  const auto newTemp = root / "Models" / "import.tmp-1-2";
  CHECK(WriteTextFile(oldTemp, "x"));
  CHECK(WriteTextFile(newTemp, "x"));
  std::error_code error;
  std::filesystem::last_write_time(
    oldTemp, std::filesystem::file_time_type::clock::now() - std::chrono::hours(48), error);
  CHECK(!error);
  CHECK(LibraryManager::SweepStaleTempFiles(root, std::chrono::hours(24)) == 1);
  CHECK(!std::filesystem::exists(oldTemp));
  CHECK(std::filesystem::exists(newTemp));
}

void TestLibrarySessionDuplicates()
{
  ScopedTempDir directory;
  const auto root = directory.Path() / "Data";
  const auto settingsFile = directory.Path() / "settings.json";
  CHECK(LibraryLocation::WriteSettingsFile(settingsFile, LibraryLocation::Settings{root, {}}));

  const auto indexed = root / "Models" / "Amp-aaaaaaaaaaaaaaaa.nam";
  const auto duplicate = root / "Models" / "Copy-bbbbbbbbbbbbbbbb.nam";
  const auto unique = root / "Models" / "Other-cccccccccccccccc.nam";
  CHECK(WriteTextFile(indexed, "same"));
  CHECK(WriteTextFile(duplicate, "same"));
  CHECK(WriteTextFile(unique, "different"));

  LibraryItem item = MakeItem(root, 'a', "Amp");
  item.path = indexed;
  LibraryIndex index;
  CHECK(index.AddOrUpdate(item));
  CHECK(index.Save(root / "library.json", root));

  LibrarySession session(LibrarySession::Config{settingsFile, root});
  CHECK(session.Load());

  const auto duplicates = session.FindDuplicateFiles();
  CHECK(duplicates.size() == 1);

  if (!duplicates.empty())
    CHECK(duplicates[0] == duplicate);

  std::string error;
  CHECK(session.RemoveFiles(duplicates, error));
  CHECK(!std::filesystem::exists(duplicate));
  CHECK(std::filesystem::exists(indexed));
}

void TestLibrarySessionIrRoleMove()
{
  ScopedTempDir directory;
  const auto root = directory.Path() / "Data";
  const auto settingsFile = directory.Path() / "settings.json";
  CHECK(LibraryLocation::WriteSettingsFile(settingsFile, LibraryLocation::Settings{root, {}}));

  LibraryItem first = MakeItem(root, 'a', "Room");
  first.kind = LibraryKind::Ir;
  first.irRole = IrRole::Cab;
  first.path = root / "Cab IRs" / "Room-aaaaaaaaaaaaaaaa.wav";
  CHECK(WriteTextFile(first.path, "room"));

  LibraryItem second = MakeItem(root, 'b', "Room2");
  second.kind = LibraryKind::Ir;
  second.irRole = IrRole::Cab;
  second.path = root / "Cab IRs" / "Room2-bbbbbbbbbbbbbbbb.wav";
  CHECK(WriteTextFile(second.path, "room2"));

  LibraryIndex index;
  CHECK(index.AddOrUpdate(first));
  CHECK(index.AddOrUpdate(second));
  CHECK(index.Save(root / "library.json", root));

  LibrarySession session(LibrarySession::Config{settingsFile, root});
  CHECK(session.Load());

  // A same-named target with different bytes is never treated as a duplicate.
  const auto collisionTarget = root / "Reverb IRs" / second.path.filename();
  CHECK(WriteTextFile(collisionTarget, "different"));
  CHECK(!session.SetIrRole(second.hash, IrRole::Reverb));
  CHECK(std::filesystem::exists(second.path));
  std::string collisionContent;
  CHECK(LibraryLocation::ReadFileToString(collisionTarget, collisionContent, 1024));
  CHECK(collisionContent == "different");

  // A normal role change moves the file and updates the entry.
  CHECK(session.SetIrRole(first.hash, IrRole::Reverb));
  const auto moved = root / "Reverb IRs" / first.path.filename();
  CHECK(std::filesystem::exists(moved));
  CHECK(!std::filesystem::exists(first.path));
  const LibraryItem* updated = session.FindByHash(first.hash);
  CHECK(updated != nullptr);

  if (updated != nullptr)
    CHECK(updated->irRole == IrRole::Reverb);
}

void TestLibrarySessionEdits()
{
  ScopedTempDir directory;
  const auto firstRoot = directory.Path() / "First";
  const auto secondRoot = directory.Path() / "Second";
  const auto settingsFile = directory.Path() / "settings.json";
  CHECK(LibraryLocation::WriteSettingsFile(settingsFile, LibraryLocation::Settings{firstRoot, {}}));

  LibraryItem item = MakeItem(firstRoot, 'a', "Amp");
  CHECK(WriteTextFile(item.path, "amp"));
  LibraryIndex index;
  CHECK(index.AddOrUpdate(item));
  CHECK(index.Save(firstRoot / "library.json", firstRoot));

  LibrarySession session(LibrarySession::Config{settingsFile, firstRoot});
  CHECK(session.Load());

  CHECK(session.Rename(item.hash, "Renamed Amp"));
  const LibraryItem* renamed = session.FindByHash(item.hash);
  CHECK(renamed != nullptr);

  if (renamed != nullptr)
    CHECK(renamed->displayName == "Renamed Amp");

  // Invalid names are rejected before touching the index.
  CHECK(!session.Rename(item.hash, ""));

  // Choosing the current root is a no-op, not a failed settings write.
  CHECK(session.SetRoot(session.Root()));

  // Root changes persist to settings and load the new index.
  CHECK(session.SetRoot(secondRoot));
  LibraryLocation::Settings settings;
  CHECK(LibraryLocation::ReadSettingsFile(settingsFile, settings) == LibraryLocation::ReadResult::Loaded);
  CHECK(settings.dataRoot == secondRoot);
  CHECK(session.Root() == secondRoot);

  // Removing an item deletes both the file and the entry.
  CHECK(session.SetRoot(firstRoot));
  std::string error;
  CHECK(session.Remove(item.hash, error));
  CHECK(!std::filesystem::exists(item.path));
  CHECK(session.FindByHash(item.hash) == nullptr);
}

void TestLibrarySessionConcurrentSave()
{
  ScopedTempDir directory;
  const auto root = directory.Path() / "Data";
  const auto settingsFile = directory.Path() / "settings.json";
  CHECK(LibraryLocation::WriteSettingsFile(settingsFile, LibraryLocation::Settings{root, {}}));

  LibraryItem one = MakeItem(root, 'a', "One");
  LibraryItem two = MakeItem(root, 'b', "Two");
  CHECK(WriteTextFile(one.path, "one"));
  CHECK(WriteTextFile(two.path, "two"));

  LibraryIndex seed;
  CHECK(seed.AddOrUpdate(one));
  CHECK(seed.AddOrUpdate(two));
  CHECK(seed.Save(root / "library.json", root));

  {
    LibrarySession first(LibrarySession::Config{settingsFile, root});
    LibrarySession second(LibrarySession::Config{settingsFile, root});
    CHECK(first.Load());
    CHECK(second.Load());

    CHECK(first.Rename(one.hash, "First Name"));
    CHECK(second.Rename(two.hash, "Second Name"));

    // The second instance still had the old name for `one`; saving merges the
    // disk copy instead of clobbering it.
    LibraryIndex finalIndex;
    CHECK(finalIndex.Load(root / "library.json", root));
    const LibraryItem* mergedOne = finalIndex.FindByHash(one.hash);
    const LibraryItem* mergedTwo = finalIndex.FindByHash(two.hash);
    CHECK(mergedOne != nullptr);
    CHECK(mergedTwo != nullptr);

    if (mergedOne != nullptr)
      CHECK(mergedOne->displayName == "First Name");

    if (mergedTwo != nullptr)
      CHECK(mergedTwo->displayName == "Second Name");
  }
}

void TestLibraryImport()
{
  ScopedTempDir directory;
  const auto root = directory.Path() / "Library";
  const auto sourceDir = directory.Path() / "Sources";
  std::filesystem::create_directories(sourceDir);

  CHECK(WriteTextFile(sourceDir / "Amp One.nam", "{\"architecture\":\"WaveNet\"}"));
  CHECK(WriteTextFile(sourceDir / "Amp Copy.nam", "{\"architecture\":\"WaveNet\"}"));
  CHECK(WriteTextFile(sourceDir / "Cab.wav", MakeWav(2, 48000, 16)));
  CHECK(WriteTextFile(sourceDir / "Room.wav", MakeWav(1, 44100, 32)));
  CHECK(WriteTextFile(sourceDir / "Bad.wav", "not a wav"));
  CHECK(WriteTextFile(sourceDir / "Empty.nam", ""));
  CHECK(WriteTextFile(sourceDir / "Notes.txt", "ignore me"));

  const std::vector<std::filesystem::path> sources = {
    sourceDir / "Amp One.nam", sourceDir / "Amp Copy.nam", sourceDir / "Cab.wav",
    sourceDir / "Bad.wav",     sourceDir / "Empty.nam",    sourceDir / "Notes.txt",
  };

  std::unordered_set<std::string> known;
  const auto summary = LibraryManager::ImportFiles(root, sources, known);

  CHECK(summary.imported == 2);
  CHECK(summary.alreadyPresent == 1); // the second copy of the same NAM bytes
  CHECK(summary.invalid == 3);        // bad WAV, empty NAM, unsupported extension
  CHECK(summary.failed == 0);

  // No temp files remain after a successful batch.
  if (std::filesystem::exists(root))
  {
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
      CHECK(entry.path().filename().string().find(".tmp-") == std::string::npos);
  }

  // Imported items commit to the index and carry WAV metadata.
  LibraryIndex index;
  for (const auto& result : summary.results)
  {
    if (result.status == LibraryManager::ImportStatus::Imported)
      CHECK(index.AddOrUpdate(result.item));
  }

  CHECK(index.Items().size() == 2);

  const LibraryItem* wav = nullptr;
  for (const auto& item : index.Items())
  {
    if (item.kind == LibraryKind::Ir)
      wav = &item;
  }

  CHECK(wav != nullptr);
  if (wav != nullptr)
  {
    CHECK(wav->sampleRate == 48000.0);
    CHECK(wav->channels == 2);
    CHECK(wav->irRole == IrRole::Cab);
    CHECK(wav->path.parent_path().filename().string() == "Cab IRs");
  }

  // A WAV imported for the reverb role lands in Reverb IRs.
  LibraryManager::ImportOptions reverbOptions;
  reverbOptions.irRole = IrRole::Reverb;
  const auto reverbSummary = LibraryManager::ImportFiles(root, {sourceDir / "Room.wav"}, {}, reverbOptions);
  CHECK(reverbSummary.imported == 1);
  if (!reverbSummary.results.empty())
  {
    CHECK(reverbSummary.results[0].item.irRole == IrRole::Reverb);
    CHECK(reverbSummary.results[0].item.path.parent_path().filename().string() == "Reverb IRs");
  }

  // Re-importing against known hashes reports duplicates.
  std::unordered_set<std::string> hashes;
  for (const auto& item : index.Items())
    hashes.insert(item.hash);

  const auto again = LibraryManager::ImportFiles(root, sources, hashes);
  CHECK(again.imported == 0);
  CHECK(again.alreadyPresent == 3);
  CHECK(again.invalid == 3);

  // Folder import recurses and filters by extension.
  const auto packDir = directory.Path() / "Pack" / "Nested";
  CHECK(WriteTextFile(packDir / "Pack Amp.nam", "{\"pack\":1}"));
  CHECK(WriteTextFile(packDir / "Pack Cab.wav", MakeWav(1, 44100, 8)));
  CHECK(WriteTextFile(packDir / "readme.txt", "x"));

  CHECK(LibraryManager::CollectFolderSources(directory.Path() / "Pack").size() == 2);

  const auto folderSummary = LibraryManager::ImportFolder(root, directory.Path() / "Pack", hashes);
  CHECK(folderSummary.imported == 2);
}

void TestLibraryImportCancellation()
{
  ScopedTempDir directory;
  const auto root = directory.Path() / "Library";
  const auto source = directory.Path() / "Large.nam";

  std::string content(4 * 1024 * 1024, 'a');
  content[0] = '{';
  CHECK(WriteTextFile(source, content));

  // Pre-cancelled: nothing is copied.
  std::atomic<bool> cancel{true};
  LibraryManager::ImportOptions cancelOptions;
  cancelOptions.cancel = &cancel;
  const auto first = LibraryManager::ImportFiles(root, {source}, {}, cancelOptions);
  CHECK(first.cancelled == 1);
  CHECK(first.imported == 0);

  // Cancel from the progress callback after the first copied chunk.
  cancel.store(false);
  bool requested = false;
  const auto progress = [&](const LibraryManager::ImportProgress& state) {
    if (!requested && state.bytesDone > 0)
    {
      requested = true;
      cancel.store(true);
    }
  };

  LibraryManager::ImportOptions progressOptions;
  progressOptions.cancel = &cancel;
  progressOptions.progress = progress;
  const auto second = LibraryManager::ImportFiles(root, {source}, {}, progressOptions);
  CHECK(second.cancelled == 1);
  CHECK(second.imported == 0);

  // The partial temp file was cleaned up.
  if (std::filesystem::exists(root))
  {
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
      CHECK(entry.path().filename().string().rfind("import.tmp-", 0) != 0);
  }
}

void TestLibraryWorker()
{
  ScopedTempDir directory;
  const auto root = directory.Path() / "Library";
  const auto source = directory.Path() / "Worker Amp.nam";
  CHECK(WriteTextFile(source, "{\"worker\":true}"));

  LibraryWorker worker;
  LibraryWorker::ImportRequest request;
  request.dataRoot = root;
  request.sources = {source};
  CHECK(worker.StartImport(std::move(request)));

  std::optional<LibraryManager::ImportSummary> completed;

  for (int i = 0; i < 2000 && !completed; i++)
  {
    completed = worker.TakeCompletedImport();

    if (!completed)
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }

  CHECK(completed.has_value());
  if (completed)
    CHECK(completed->imported == 1);

  CHECK(!worker.IsBusy());

  // Rescan rebuilds the index from the files on the worker thread.
  LibraryIndex index;

  if (completed)
  {
    for (const auto& result : completed->results)
    {
      if (result.status == LibraryManager::ImportStatus::Imported)
        index.AddOrUpdate(result.item);
    }
  }

  LibraryWorker::RescanRequest rescan;
  rescan.dataRoot = root;
  rescan.current = index;
  CHECK(worker.StartRescan(std::move(rescan)));

  std::optional<LibraryIndex> rescanned;

  for (int i = 0; i < 2000 && !rescanned; i++)
  {
    rescanned = worker.TakeCompletedRescan();

    if (!rescanned)
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }

  CHECK(rescanned.has_value());
  if (rescanned)
    CHECK(rescanned->Items().size() == index.Items().size());

  // A second request can be cancelled without leaving the worker stuck.
  CHECK(WriteTextFile(source, "{\"worker\":2}"));
  LibraryWorker::ImportRequest second;
  second.dataRoot = root;
  second.sources = {source};
  CHECK(worker.StartImport(std::move(second)));
  worker.Cancel();

  std::optional<LibraryManager::ImportSummary> secondResult;

  for (int i = 0; i < 2000 && !secondResult; i++)
  {
    secondResult = worker.TakeCompletedImport();

    if (!secondResult)
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }

  CHECK(secondResult.has_value());
}
void TestResolveContentPath()
{
  ScopedTempDir directory;
  const auto root = directory.Path() / "Library";
  const auto file = root / "Models" / "Amp-aaaaaaaaaaaaaaaa.nam";
  CHECK(WriteTextFile(file, "amp"));

  LibraryIndex index;
  LibraryItem item = MakeItem(root, 'a', "Amp");
  item.path = file;
  CHECK(index.AddOrUpdate(item));

  // Missing path: fall back to the library copy by content hash.
  const auto missing = directory.Path() / "Moved" / "Amp.nam";
  CHECK(ResolveContentPath(LibraryLocation::PathToUtf8(missing), item.hash, index) ==
        LibraryLocation::PathToUtf8(file));

  // An existing path wins even when the hash points elsewhere.
  const auto other = directory.Path() / "Other.nam";
  CHECK(WriteTextFile(other, "other"));
  CHECK(ResolveContentPath(LibraryLocation::PathToUtf8(other), item.hash, index) ==
        LibraryLocation::PathToUtf8(other));

  // Unknown hash keeps the original path.
  CHECK(ResolveContentPath(LibraryLocation::PathToUtf8(missing), std::string(64, 'f'), index) ==
        LibraryLocation::PathToUtf8(missing));
}
void TestLibraryIrRolePersistence()
{
  ScopedTempDir directory;
  const auto root = directory.Path() / "Data";
  const auto file = root / "Reverb IRs" / "Room-aaaaaaaaaaaaaaaa.wav";
  CHECK(WriteTextFile(file, "room"));

  LibraryIndex index;
  LibraryItem item = MakeItem(root, 'a', "Room");
  item.kind = LibraryKind::Ir;
  item.irRole = IrRole::Reverb;
  item.instrument = "Bass";
  item.gearType = "amp";
  item.toneType = "clean";
  item.modelType = "Head";
  item.path = file;
  CHECK(index.AddOrUpdate(item));

  const auto indexFile = root / "library.json";
  CHECK(index.Save(indexFile, root));

  LibraryIndex loaded;
  CHECK(loaded.Load(indexFile, root));
  CHECK(loaded.Items().size() == 1);
  CHECK(loaded.Items()[0].irRole == IrRole::Reverb);
  CHECK(loaded.Items()[0].instrument == "Bass");
  CHECK(loaded.Items()[0].gearType == "amp");
  CHECK(loaded.Items()[0].toneType == "clean");
  CHECK(loaded.Items()[0].modelType == "Head");
}

void TestNamMetadataProbe()
{
  ScopedTempDir directory;
  const auto root = directory.Path() / "Data";
  const auto source = directory.Path() / "Rig.nam";

  std::string nam = "{\"architecture\":\"WaveNet\",\"weights\":[";

  for (int i = 0; i < 1000; i++)
    nam += "0.25,";

  nam += "0.25],\"metadata\":{\"name\":\"My Rig\",\"gear_type\":\"amp_cab\",\"tone_type\":\"hi_gain\"}}";
  CHECK(WriteTextFile(source, nam));

  const auto summary = LibraryManager::ImportFiles(root, {source}, {});
  CHECK(summary.imported == 1);

  if (!summary.results.empty())
  {
    const auto& item = summary.results[0].item;
    CHECK(item.gearType == "amp_cab");
    CHECK(item.toneType == "hi_gain");
    CHECK(item.modelType == "Full Rig");
  }
}
} // namespace

void RunLibraryTests()
{
  TestSha256Vectors();
  TestLibraryLocation();
  TestLibraryIndex();
  TestLibraryIndexMerge();
  TestLibraryRescanMetadata();
  TestLibraryIrRolePersistence();
  TestNamMetadataProbe();
  TestResolveContentPath();
  TestLibraryImport();
  TestLibraryImportCollisionAndSweep();
  TestLibrarySessionDuplicates();
  TestLibrarySessionIrRoleMove();
  TestLibrarySessionEdits();
  TestLibrarySessionConcurrentSave();
  TestLibraryImportCancellation();
  TestLibraryWorker();
}
