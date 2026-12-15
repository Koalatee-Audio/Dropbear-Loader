// Match scheduling: change detection, job requests and the worker loop. The
// measured DSP renders and their application stay in the shell (it owns the
// audio graph), so the worker hands each job back through MatchHost.

#include "MatchController.h"

#include <cstring>
#include <string>
#include <utility>

#include "ParamIds.h"

void MatchController::UpdateMatching()
{
  if (mHost->ShuttingDown())
    return;

  const double sampleRate = mHost->SampleRate();
  const bool namGainMatch = mHost->ParamValue(kNamGainMatch) > 0.5;
  const bool irGainMatch = mHost->ParamValue(kIRGainMatch) > 0.5;

  for (int b = 0; b < Dropbear::kNumBands; b++)
  {
    WDL_String path;
    int counter = 0;

    {
      std::lock_guard<std::mutex> lock(mPathMutex);
      path.Set(mModelPaths[b].Get());
      counter = mModelLoadCounter[b];
    }

    const bool lite = mHost->ParamValue(kNamLite) > 0.5;
    const bool changed = !mMatchKeyValid[b] || mMatchKeyCounter[b] != counter ||
                         mMatchKeySampleRate[b] != sampleRate || mMatchKeyLite[b] != lite ||
                         mNamMatchKeyEnabled[b] != namGainMatch ||
                         std::strcmp(mMatchKeyPath[b].Get(), path.Get()) != 0;

    if (!changed)
      continue;

    mMatchKeyPath[b].Set(path.Get());
    mMatchKeyCounter[b] = counter;
    mMatchKeySampleRate[b] = sampleRate;
    mMatchKeyLite[b] = lite;
    mNamMatchKeyEnabled[b] = namGainMatch;
    mMatchKeyValid[b] = true;

    if (!namGainMatch || path.GetLength() == 0)
    {
      // A load that was deferred for matching still has to land when the match
      // switch is turned off; stage it at unity before cancelling the job.
      if (!namGainMatch && path.GetLength() > 0 && mPendingModelApply[b].load(std::memory_order_acquire))
      {
        if (!mHost->StageMatchedModel(b, path.Get(), sampleRate, 1.0))
          mHost->ReportLoadFailure(true, b, path.Get(),
                                   "The model could not be staged after gain matching was disabled");
      }

      CancelModelMatch(b);
      mHost->MarkLabelsDirty();
    }
    else
    {
      RequestModelMatch(b, path.Get(), lite, mPendingModelApply[b].load(std::memory_order_acquire));
    }
  }

  for (int slot = 0; slot < Dropbear::kNumIRFiles; slot++)
  {
    WDL_String path;
    int counter = 0;

    {
      std::lock_guard<std::mutex> lock(mPathMutex);
      path.Set(mSharedIRPaths[slot].Get());
      counter = mIRLoadCounter[slot];
    }

    // Only the final reverb slot accepts a stereo IR. Include its channel count
    // in the key so swapping mono/stereo files retriggers gain matching. The
    // reverb is always measured; its own match flag only gates application.
    const bool isReverb = slot == Dropbear::kReverbIRSlot;
    const bool stereoIR = isReverb && mReverbIRStereo.load(std::memory_order_acquire);
    const bool matchEnabled = isReverb || irGainMatch;
    const bool changed = !mIRMatchKeyValid[slot] || mIRMatchKeyCounter[slot] != counter ||
                         mIRMatchKeySampleRate[slot] != sampleRate || mIRMatchKeyEnabled[slot] != matchEnabled ||
                         mIRMatchKeyStereo[slot] != stereoIR ||
                         std::strcmp(mIRMatchKeyPath[slot].Get(), path.Get()) != 0;

    if (!changed)
      continue;

    mIRMatchKeyPath[slot].Set(path.Get());
    mIRMatchKeyCounter[slot] = counter;
    mIRMatchKeySampleRate[slot] = sampleRate;
    mIRMatchKeyEnabled[slot] = matchEnabled;
    mIRMatchKeyStereo[slot] = stereoIR;
    mIRMatchKeyValid[slot] = true;

    if (!matchEnabled || path.GetLength() == 0)
    {
      if (!matchEnabled && path.GetLength() > 0 && mPendingIRApply[slot].load(std::memory_order_acquire))
      {
        if (!mHost->StageMatchedIR(slot, path.Get(), sampleRate, 1.0))
          mHost->ReportLoadFailure(false, slot, path.Get(),
                                   "The IR could not be staged after gain matching was disabled");
      }

      CancelIRMatch(slot);
      mHost->MarkLabelsDirty();
    }
    else
    {
      RequestIRMatch(slot, path.Get(), stereoIR, mPendingIRApply[slot].load(std::memory_order_acquire));
    }
  }
}

/** Queues a match, keeping the current gain until the measurement completes. */
void MatchController::RequestModelMatch(int band, const char* path, bool lite, bool applyOnComplete)
{
  if (band < 0 || band >= Dropbear::kNumBands || path == nullptr || path[0] == '\0')
    return;

  const int generation = mMatchGeneration[band].fetch_add(1) + 1;

  mMatchPending[band].store(true);
  mMatchFailed[band].store(false);
  // Do not reset the published gain here. The old model is still audible while
  // the new one is measured; a measured gain is applied with the DSP swap.

  MatchJob job;
  job.kind = MatchKind::Model;
  job.band = band;
  job.generation = generation;
  job.path = path;
  job.sampleRate = mHost->SampleRate();
  job.lite = lite;
  job.applyOnComplete = applyOnComplete;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    job.previousPath = mPreviousModelPath[band].Get();
    job.previousCounter = mPreviousModelCounter[band];
  }

  {
    std::lock_guard<std::mutex> lock(mMatchThreadMutex);
    mMatchThreadQueue.push_back(std::move(job));
  }

  mHost->MarkLabelsDirty();
  mMatchThreadCv.notify_one();
}

void MatchController::CancelModelMatch(int band)
{
  if (band < 0 || band >= Dropbear::kNumBands)
    return;

  // Bumping the generation makes any queued or running job discard its result.
  mMatchGeneration[band].fetch_add(1);
  mMatchPending[band].store(false);
  mMatchFailed[band].store(false);
  mPendingModelApply[band].store(false, std::memory_order_release);
  // Keep the current gain: the old model may still be playing, and match off
  // already forces unity in ProcessBlock().
}

/** Queues an IR gain-match measurement without resetting the active IR's gain. */
void MatchController::RequestIRMatch(int slot, const char* path, bool stereoIR, bool applyOnComplete)
{
  if (slot < 0 || slot >= Dropbear::kNumIRFiles || path == nullptr || path[0] == '\0')
    return;

  const int generation = mIRMatchGeneration[slot].fetch_add(1) + 1;

  mIRMatchPending[slot].store(true);
  mIRMatchFailed[slot].store(false);

  MatchJob job;
  job.kind = MatchKind::IR;
  job.irSlot = slot;
  job.generation = generation;
  job.path = path;
  job.sampleRate = mHost->SampleRate();
  job.stereoIR = stereoIR;
  job.applyOnComplete = applyOnComplete;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);
    job.previousPath = mPreviousIRPath[slot].Get();
    job.previousCounter = mPreviousIRCounter[slot];
  }

  {
    std::lock_guard<std::mutex> lock(mMatchThreadMutex);
    mMatchThreadQueue.push_back(std::move(job));
  }

  mHost->MarkLabelsDirty();
  mMatchThreadCv.notify_one();
}

void MatchController::CancelIRMatch(int slot)
{
  if (slot < 0 || slot >= Dropbear::kNumIRFiles)
    return;

  mIRMatchGeneration[slot].fetch_add(1);
  mIRMatchPending[slot].store(false);
  mIRMatchFailed[slot].store(false);
  mPendingIRApply[slot].store(false, std::memory_order_release);
  // Keep the current gain for the same reason as CancelModelMatch().
}

void MatchController::MatchThreadFn()
{
  for (;;)
  {
    MatchJob job;

    {
      std::unique_lock<std::mutex> lock(mMatchThreadMutex);
      mMatchThreadCv.wait(lock, [this] { return mMatchThreadStop.load() || !mMatchThreadQueue.empty(); });

      if (mMatchThreadStop.load())
        return;

      job = std::move(mMatchThreadQueue.front());
      mMatchThreadQueue.pop_front();
    }

    if (job.kind == MatchKind::AutoLevel)
    {
      // Skip jobs that a newer auto-level click has already superseded.
      if (job.generation == mAutoLevelGeneration[job.autoSlot].load())
        mHost->RunMatchJob(job);
    }
    else if (job.kind == MatchKind::IR)
    {
      // Skip jobs that a newer load has already superseded.
      if (job.generation == mIRMatchGeneration[job.irSlot].load())
        mHost->RunMatchJob(job);
    }
    else if (job.kind == MatchKind::Restore)
    {
      // Builds the replacement chains off the host's state-restore thread and
      // reloads the restored model/IR files on this worker.
      mHost->RunMatchJob(job);
    }
    else
    {
      // Skip jobs that a newer load has already superseded.
      if (job.generation == mMatchGeneration[job.band].load())
        mHost->RunMatchJob(job);
    }
  }
}
