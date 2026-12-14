#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>

#include "StateFormat.h"

class LibraryIndex;
class LibrarySession;

/**
 * Owns the user-library session and the lock-protected index snapshot that
 * preset save/restore can read from another thread. The session type stays
 * incomplete here (destructor is out of line) so including this header does not
 * pull the library implementation into every TU.
 */
class LibraryController
{
public:
  LibraryController();
  ~LibraryController();

  LibraryController(const LibraryController&) = delete;
  LibraryController& operator=(const LibraryController&) = delete;

  // Null until the first library open.
  std::unique_ptr<LibrarySession> mSession;

  mutable std::mutex mSnapshotMutex;
  mutable std::shared_ptr<const LibraryIndex> mSnapshot;
  mutable std::filesystem::path mSnapshotRoot;
  mutable std::filesystem::file_time_type mSnapshotWriteTime{};
  mutable std::uintmax_t mSnapshotSize = 0;
  mutable bool mSnapshotStampValid = false;

  /** Records the snapshot's root and library.json stamp (caller holds the mutex). */
  void StampSnapshot(const std::filesystem::path& root) const;
  /** Cached index, re-read when library.json changed on disk. */
  std::shared_ptr<const LibraryIndex> Snapshot() const;
  std::string ResolvePath(const std::string& path, const StateFormat::ContentHash& hash) const;
  /** Library display name for a loaded path, or its filename when not in the library. */
  std::string FileDisplayName(const char* path) const;
};
