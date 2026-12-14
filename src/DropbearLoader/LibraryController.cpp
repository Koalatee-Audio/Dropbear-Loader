#include "LibraryController.h"

#include <cstddef>
#include <utility>

#include "LibraryIndex.h"
#include "LibraryLocation.h"
#include "LibrarySession.h"
#include "Sha256.h"

LibraryController::LibraryController() = default;
LibraryController::~LibraryController() = default;

void LibraryController::StampSnapshot(const std::filesystem::path& root) const
{
  mSnapshotRoot = root;

  std::error_code error;
  const auto indexFile = root / "library.json";
  const auto writeTime = std::filesystem::last_write_time(indexFile, error);

  if (error)
  {
    mSnapshotStampValid = false;
    mSnapshotWriteTime = {};
    mSnapshotSize = 0;
    return;
  }

  const auto size = std::filesystem::file_size(indexFile, error);
  mSnapshotStampValid = !error;
  mSnapshotWriteTime = writeTime;
  mSnapshotSize = error ? 0 : size;
}

std::shared_ptr<const LibraryIndex> LibraryController::Snapshot() const
{
  std::lock_guard<std::mutex> lock(mSnapshotMutex);

  const LibraryLocation::Settings settings = LibraryLocation::LoadSettings();
  const auto root = settings.dataRoot.empty() ? LibraryLocation::DefaultRoot() : settings.dataRoot;
  const auto indexFile = root / "library.json";

  std::error_code error;
  const auto writeTime = std::filesystem::last_write_time(indexFile, error);
  const bool stampValid = !error;
  std::uintmax_t size = 0;

  if (stampValid)
  {
    size = std::filesystem::file_size(indexFile, error);

    if (error)
      size = 0;
  }

  const bool sameStamp =
    mSnapshotStampValid == stampValid &&
    (!stampValid || (mSnapshotWriteTime == writeTime && mSnapshotSize == size));

  if (mSnapshot && mSnapshotRoot == root && sameStamp)
    return mSnapshot;

  // (Re)read the index when the file changed or nothing is cached yet.
  LibraryIndex loaded;

  if (loaded.Load(indexFile, root))
    mSnapshot = std::make_shared<const LibraryIndex>(std::move(loaded));
  else
    mSnapshot = std::make_shared<const LibraryIndex>();

  StampSnapshot(root);
  return mSnapshot;
}

std::string LibraryController::ResolvePath(const std::string& path, const StateFormat::ContentHash& hash) const
{
  const auto snapshot = Snapshot();
  return ResolveContentPath(path, Sha256::ToHex(hash), *snapshot);
}

std::string LibraryController::FileDisplayName(const char* path) const
{
  if (path == nullptr || path[0] == '\0')
    return {};

  const std::string stored(path);
  const auto snapshot = Snapshot();

  if (const LibraryItem* item = snapshot->FindByPath(LibraryLocation::PathFromUtf8(stored)))
    return item->displayName;

  // The index may be missing or stale: never show the physical hash suffix.
  return LibraryIndexDetail::DisplayNameFromFileName(
    LibraryLocation::PathToUtf8(std::filesystem::u8path(stored).stem()));
}
