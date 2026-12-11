// Library foundations: SHA-256, library locations/settings and the index.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

#include "LibraryIndex.h"
#include "LibraryLocation.h"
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

void TestSha256Vectors()
{
  CHECK(Sha256::ToHex(Sha256::Hash("", 0)) ==
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(Sha256::ToHex(Sha256::Hash("abc", 3)) ==
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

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
  const auto appData = directory.Path() / "AppData" / "Dropbear Loader";

  CHECK(LibraryLocation::DefaultRootFor(appData) == appData / "Library");

  const auto settingsFile = directory.Path() / "settings.json";
  LibraryLocation::Settings settings;
  settings.libraryRoot = directory.Path() / "M\u00FAsica" / "Library";
  settings.lastImportDir = "C:/Users/Numy/Music/Captures";

  CHECK(LibraryLocation::WriteSettingsFile(settingsFile, settings));

  LibraryLocation::Settings loaded;
  CHECK(LibraryLocation::ReadSettingsFile(settingsFile, loaded));
  CHECK(loaded.libraryRoot == settings.libraryRoot);
  CHECK(loaded.lastImportDir == settings.lastImportDir);

  // Missing and corrupt files fail without throwing.
  LibraryLocation::Settings fallback;
  CHECK(!LibraryLocation::ReadSettingsFile(directory.Path() / "missing.json", fallback));

  CHECK(WriteTextFile(settingsFile, "{ not json"));
  CHECK(!LibraryLocation::ReadSettingsFile(settingsFile, fallback));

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
  CHECK(WriteTextFile(rebuildRoot / "IRs" / "Cab - cccccccccccccccc.wav", "cab"));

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
}
} // namespace

void RunLibraryTests()
{
  TestSha256Vectors();
  TestLibraryLocation();
  TestLibraryIndex();
}
