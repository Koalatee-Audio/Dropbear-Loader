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

#include "LibraryManager.h"

/**
 * Owns one background thread for library file work.
 *
 * The UI thread submits an import request, polls Progress (lock-free atomics)
 * and drains the finished ImportSummary from OnIdle(). The worker only performs
 * file I/O; the index stays on the UI thread.
 */
class LibraryWorker
{
public:
  struct ImportRequest
  {
    std::filesystem::path libraryRoot;
    std::vector<std::filesystem::path> sources;
    std::unordered_set<std::string> knownHashes;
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

      mRequest = std::move(request);
      mFilesDone.store(0, std::memory_order_relaxed);
      mFilesTotal.store(0, std::memory_order_relaxed);
      mBytesDone.store(0, std::memory_order_relaxed);
      mBytesTotal.store(0, std::memory_order_relaxed);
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

  /** Called on the UI thread; returns the next completed batch, if any. */
  std::optional<LibraryManager::ImportSummary> TakeCompleted()
  {
    std::lock_guard<std::mutex> lock(mResultMutex);

    if (!mHasResult)
      return std::nullopt;

    mHasResult = false;
    auto result = std::move(mResult);
    mResult = {};
    return result;
  }

  /** Cancels any running import and joins the thread. */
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
  void Run()
  {
    for (;;)
    {
      ImportRequest request;

      {
        std::unique_lock<std::mutex> lock(mMutex);
        mCv.wait(lock, [this]() {
          return mStopping || mBusy.load(std::memory_order_acquire);
        });

        if (mStopping)
          break;

        request = std::move(mRequest);
        mRequest = {};
      }

      const auto progress = [this](const LibraryManager::ImportProgress& state) {
        mFilesDone.store(state.filesDone, std::memory_order_relaxed);
        mFilesTotal.store(state.filesTotal, std::memory_order_relaxed);
        mBytesDone.store(state.bytesDone, std::memory_order_relaxed);
        mBytesTotal.store(state.bytesTotal, std::memory_order_relaxed);
      };

      auto summary = LibraryManager::ImportFiles(request.libraryRoot, request.sources, request.knownHashes,
                                                &mCancel, progress);

      {
        std::lock_guard<std::mutex> lock(mResultMutex);
        mResult = std::move(summary);
        mHasResult = true;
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
  ImportRequest mRequest; // guarded by mMutex

  std::mutex mResultMutex;
  LibraryManager::ImportSummary mResult; // guarded by mResultMutex
  bool mHasResult = false;                // guarded by mResultMutex

  std::thread mThread; // declared last so all state is constructed before it starts
};
