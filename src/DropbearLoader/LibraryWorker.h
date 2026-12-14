#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

#include "LibraryIndex.h"
#include "LibraryManager.h"

/**
 * Owns one background thread for library file work.
 *
 * The UI thread submits an import or rescan request, polls Progress (lock-free
 * atomics) and drains finished results from OnIdle(). The worker only performs
 * file I/O; the index stays on the UI thread.
 */
class LibraryWorker
{
public:
  struct ImportRequest
  {
    std::filesystem::path dataRoot;
    std::vector<std::filesystem::path> sources;
    std::unordered_set<std::string> knownHashes;
    IrRole irRole = IrRole::Cab;
    LibraryManager::ImportTags tags;
  };

  struct RescanRequest
  {
    std::filesystem::path dataRoot;
    LibraryIndex current; // metadata (names, favourites) is preserved
  };

  struct Progress
  {
    bool busy = false;
    std::size_t filesDone = 0;
    std::size_t filesTotal = 0;
    std::uintmax_t bytesDone = 0;
    std::uintmax_t bytesTotal = 0;
  };

  LibraryWorker() : mThread([this]() { Run(); }) {}
  ~LibraryWorker() { Stop(); }

  LibraryWorker(const LibraryWorker&) = delete;
  LibraryWorker& operator=(const LibraryWorker&) = delete;

  bool StartImport(ImportRequest request)
  {
    {
      std::lock_guard<std::mutex> lock(mMutex);

      if (mStopping || mBusy.load(std::memory_order_acquire))
        return false;

      // A result from an earlier job must not be applied after this one.
      DiscardResults();

      mJobKind = JobKind::Import;
      mImportRequest = std::move(request);
      mRescanRequest = {};
      ResetProgressLocked();
      mCancel.store(false, std::memory_order_release);
      mBusy.store(true, std::memory_order_release);
    }

    mCv.notify_one();
    return true;
  }

  bool StartRescan(RescanRequest request)
  {
    {
      std::lock_guard<std::mutex> lock(mMutex);

      if (mStopping || mBusy.load(std::memory_order_acquire))
        return false;

      DiscardResults();

      mJobKind = JobKind::Rescan;
      mRescanRequest = std::move(request);
      mImportRequest = {};
      ResetProgressLocked();
      mCancel.store(false, std::memory_order_release);
      mBusy.store(true, std::memory_order_release);
    }

    mCv.notify_one();
    return true;
  }

  void Cancel() { mCancel.store(true, std::memory_order_release); }

  bool IsBusy() const { return mBusy.load(std::memory_order_acquire); }

  Progress CurrentProgress() const
  {
    Progress progress;
    progress.busy = mBusy.load(std::memory_order_acquire);
    progress.filesDone = mFilesDone.load(std::memory_order_relaxed);
    progress.filesTotal = mFilesTotal.load(std::memory_order_relaxed);
    progress.bytesDone = mBytesDone.load(std::memory_order_relaxed);
    progress.bytesTotal = mBytesTotal.load(std::memory_order_relaxed);
    return progress;
  }

  /** Called on the UI thread; returns the next completed import, if any. */
  std::optional<LibraryManager::ImportSummary> TakeCompletedImport()
  {
    std::lock_guard<std::mutex> lock(mResultMutex);

    if (!mHasImportResult)
      return std::nullopt;

    mHasImportResult = false;
    auto result = std::move(mImportResult);
    mImportResult = {};
    return result;
  }

  /** Called on the UI thread; returns the next completed rescan, if any. */
  std::optional<LibraryIndex> TakeCompletedRescan()
  {
    std::lock_guard<std::mutex> lock(mResultMutex);

    if (!mHasRescanResult)
      return std::nullopt;

    mHasRescanResult = false;
    auto result = std::move(mRescanResult);
    mRescanResult = {};
    return result;
  }

  /** Cancels any running job and joins the thread. */
  void Stop()
  {
    {
      std::lock_guard<std::mutex> lock(mMutex);

      if (mStopping)
        return;

      mStopping = true;
      mCancel.store(true, std::memory_order_release);
    }

    mCv.notify_one();

    if (mThread.joinable())
      mThread.join();
  }

private:
  enum class JobKind
  {
    Import,
    Rescan
  };

  void ResetProgressLocked()
  {
    mFilesDone.store(0, std::memory_order_relaxed);
    mFilesTotal.store(0, std::memory_order_relaxed);
    mBytesDone.store(0, std::memory_order_relaxed);
    mBytesTotal.store(0, std::memory_order_relaxed);
  }

  /** Drops any finished-but-unpumped result. Caller holds mMutex. */
  void DiscardResults()
  {
    std::lock_guard<std::mutex> lock(mResultMutex);
    mImportResult = {};
    mHasImportResult = false;
    mRescanResult = {};
    mHasRescanResult = false;
  }

  void Run()
  {
    for (;;)
    {
      JobKind kind = JobKind::Import;
      ImportRequest importRequest;
      RescanRequest rescanRequest;

      {
        std::unique_lock<std::mutex> lock(mMutex);
        mCv.wait(lock, [this]() {
          return mStopping || mBusy.load(std::memory_order_acquire);
        });

        if (mStopping)
          break;

        kind = mJobKind;

        if (kind == JobKind::Import)
        {
          importRequest = std::move(mImportRequest);
          mImportRequest = {};
        }
        else
        {
          rescanRequest = std::move(mRescanRequest);
          mRescanRequest = {};
        }
      }

      if (kind == JobKind::Import)
      {
        const auto progress = [this](const LibraryManager::ImportProgress& state) {
          mFilesDone.store(state.filesDone, std::memory_order_relaxed);
          mFilesTotal.store(state.filesTotal, std::memory_order_relaxed);
          mBytesDone.store(state.bytesDone, std::memory_order_relaxed);
          mBytesTotal.store(state.bytesTotal, std::memory_order_relaxed);
        };

        LibraryManager::ImportOptions options;
        options.irRole = importRequest.irRole;
        options.tags = importRequest.tags;
        options.cancel = &mCancel;
        options.progress = progress;

        auto summary = LibraryManager::ImportFiles(importRequest.dataRoot, importRequest.sources,
                                                  importRequest.knownHashes, options);

        {
          std::lock_guard<std::mutex> lock(mResultMutex);
          mImportResult = std::move(summary);
          mHasImportResult = true;
        }
      }
      else
      {
        LibraryIndex rebuilt = std::move(rescanRequest.current);
        const auto progress = [this](std::size_t done, std::size_t total) {
          mFilesDone.store(done, std::memory_order_relaxed);
          mFilesTotal.store(total, std::memory_order_relaxed);
        };

        rebuilt.RebuildFromFiles(rescanRequest.dataRoot, [this](const std::filesystem::path& path) {
          return LibraryManager::HashFile(path, &mCancel);
        }, progress);

        // A cancelled scan is partial: discard it instead of dropping entries.
        if (!mCancel.load(std::memory_order_acquire))
        {
          std::lock_guard<std::mutex> lock(mResultMutex);
          mRescanResult = std::move(rebuilt);
          mHasRescanResult = true;
        }
      }

      mBusy.store(false, std::memory_order_release);
    }
  }

  std::atomic<bool> mBusy{false};
  std::atomic<bool> mCancel{false};
  std::atomic<std::size_t> mFilesDone{0};
  std::atomic<std::size_t> mFilesTotal{0};
  std::atomic<std::uintmax_t> mBytesDone{0};
  std::atomic<std::uintmax_t> mBytesTotal{0};

  mutable std::mutex mMutex;
  std::condition_variable mCv;
  bool mStopping = false; // guarded by mMutex
  JobKind mJobKind = JobKind::Import; // guarded by mMutex
  ImportRequest mImportRequest;      // guarded by mMutex
  RescanRequest mRescanRequest;      // guarded by mMutex

  std::mutex mResultMutex;
  LibraryManager::ImportSummary mImportResult; // guarded by mResultMutex
  LibraryIndex mRescanResult;                  // guarded by mResultMutex
  bool mHasImportResult = false;                // guarded by mResultMutex
  bool mHasRescanResult = false;                // guarded by mResultMutex

  std::thread mThread; // declared last so all state is constructed before it starts
};
