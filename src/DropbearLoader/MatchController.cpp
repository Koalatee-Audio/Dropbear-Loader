// Match scheduling: change detection, job requests, the worker loop and the
// model/IR gain renders. Auto-level and state-restore renders stay in the shell
// (they run through the whole audio graph), so the worker hands those jobs back
// through MatchHost.

#include "MatchController.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "DspRouting.h"
#include "IPlugUtilities.h"
#include "MatchConstants.h"
#include "NamProcessor.h"
#include "ParamIds.h"
#include "ReverbNormalizer.h"
#include "SweepGain.h"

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
        RunIRMatch(job);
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
        RunModelMatch(job);
    }
  }
}

void MatchController::RestoreFileTarget(bool isModel, int index, const std::string& path, int counter)
{
  std::lock_guard<std::mutex> lock(mPathMutex);

  if (isModel)
  {
    if (index < 0 || index >= Dropbear::kNumBands)
      return;

    mModelPaths[index].Set(path.c_str());
    mModelLoadCounter[index] = counter;
  }
  else
  {
    if (index < 0 || index >= Dropbear::kNumIRFiles)
      return;

    mSharedIRPaths[index].Set(path.c_str());
    mIRLoadCounter[index] = counter;
  }

  mHost->MarkLabelsDirty();
}

/**
 * Loads a private copy of the model and measures its gain with the training
 * sweep at the same level the audio path feeds the model. Runs entirely on the
 * matching thread, so the audio callback keeps using the loaded model.
 */
void MatchController::RunModelMatch(const MatchJob& job)
{
  const int band = job.band;

  if (band < 0 || band >= Dropbear::kNumBands || mHost->ShuttingDown())
    return;

  const auto fail = [this, &job, band](const std::string& reason = std::string()) {
    if (job.generation != mMatchGeneration[band].load())
      return;

    mMatchFailed[band].store(true);
    mMatchPending[band].store(false);
    mPendingModelApply[band].store(false, std::memory_order_release);
    mHost->MarkLabelsDirty();

    // The old model may still be audible. Put its path/counter back before
    // reporting so arrows and labels do not point at the failed file.
    RestoreFileTarget(true, band, job.previousPath, job.previousCounter);

    if (!reason.empty())
      mHost->ReportLoadFailure(true, band, job.path, reason);
  };

  NamChain chain;
  std::string error;

  if (!chain.StageModel(job.path.c_str(), job.sampleRate, kMatchBlockSize, error))
  {
    fail(error);
    return;
  }

  chain.ApplyStaging();
  chain.SetSlimmableSize(job.lite ? 0.0 : 1.0);
  // Reset() allocates the processing buffers used by ProcessModel(). The audio
  // thread does this in OnReset(), but this private chain needs it too.
  chain.Reset(job.sampleRate, kMatchBlockSize);

  double matchedGain = 0.0;
  const auto isCancelled = [this, band, &job]() {
    return mHost->ShuttingDown() || job.generation != mMatchGeneration[band].load();
  };

  const SweepGain::Status sweepStatus = SweepGain::Measure(
    job.sampleRate, kMatchBlockSize, kMatchMaxGainDb,
    [&chain](iplug::sample* buffer, int frames) { chain.ProcessModel(buffer, frames); }, isCancelled, matchedGain);

  if (sweepStatus == SweepGain::Status::Interrupted)
    return;

  if (sweepStatus == SweepGain::Status::Invalid)
  {
    fail("The NAM gain sweep could not be measured");
    return;
  }

  // Re-check: a newer load may have arrived while the sweep was running.
  if (job.generation != mMatchGeneration[band].load())
    return;

  if (job.applyOnComplete && mPendingModelApply[band].load(std::memory_order_acquire))
  {
    if (!mHost->StageMatchedModel(band, job.path.c_str(), job.sampleRate, matchedGain))
    {
      fail("The measured NAM model could not be staged");
      return;
    }

    mPendingModelApply[band].store(false, std::memory_order_release);
  }
  else
  {
    // No DSP swap: this is a re-measure of an already active model, so only
    // the gain changes. The smoother ramps it to avoid a zipper transition.
    mHost->ApplyModelMatchGain(band, matchedGain);
  }

  mMatchPending[band].store(false);
  mMatchFailed[band].store(false);
  mHost->MarkLabelsDirty();
}

/**
 * Loads a private copy of a cabinet IR and measures the gain that makes its
 * output level match its input, using the same training sweep. The final reverb
 * uses its own loudness-based measurement instead.
 */
void MatchController::RunIRMatch(const MatchJob& job)
{
  const int slot = job.irSlot;

  if (slot == Dropbear::kReverbIRSlot)
  {
    RunReverbMatch(job);
    return;
  }

  if (slot < 0 || slot >= Dropbear::kNumIRFiles || mHost->ShuttingDown())
    return;

  const auto fail = [this, &job, slot](const std::string& reason = std::string()) {
    if (job.generation != mIRMatchGeneration[slot].load())
      return;

    mIRMatchFailed[slot].store(true);
    mIRMatchPending[slot].store(false);
    mPendingIRApply[slot].store(false, std::memory_order_release);
    mHost->MarkLabelsDirty();

    RestoreFileTarget(false, slot, job.previousPath, job.previousCounter);

    if (!reason.empty())
      mHost->ReportLoadFailure(false, slot, job.path, reason);
  };

  NamChain chain;
  std::string error;

  if (!chain.StageIR(job.path.c_str(), job.sampleRate, kMatchBlockSize, error, job.stereoIR))
  {
    fail(error);
    return;
  }

  chain.ApplyStaging();
  // Reset() allocates the processing buffers used by ProcessIRToStereoSum().
  chain.Reset(job.sampleRate, kMatchBlockSize);

  double matchedGain = 0.0;
  const auto isCancelled = [this, slot, &job]() {
    return mHost->ShuttingDown() || job.generation != mIRMatchGeneration[slot].load();
  };

  // A stereo IR's two outputs are summed for the measurement, so the combined
  // stereo tail is normalised rather than one channel being over-emphasised.
  const SweepGain::Status status = SweepGain::Measure(
    job.sampleRate, kMatchBlockSize, kMatchMaxGainDb,
    [&chain](iplug::sample* buffer, int frames) { chain.ProcessIRToStereoSum(buffer, frames); }, isCancelled,
    matchedGain);

  if (status == SweepGain::Status::Interrupted)
    return;

  if (status == SweepGain::Status::Invalid)
  {
    fail("The IR gain sweep could not be measured");
    return;
  }

  // Re-check: a newer load may have arrived while the sweep was running.
  if (job.generation != mIRMatchGeneration[slot].load())
    return;

  if (job.applyOnComplete && mPendingIRApply[slot].load(std::memory_order_acquire))
  {
    if (!mHost->StageMatchedIR(slot, job.path.c_str(), job.sampleRate, matchedGain))
    {
      fail("The measured IR could not be staged");
      return;
    }

    mPendingIRApply[slot].store(false, std::memory_order_release);
  }
  else
  {
    // Re-measure of an already active cabinet IR: only the gain changes.
    mHost->ApplyIRMatchGain(slot, matchedGain);
  }

  mIRMatchPending[slot].store(false);
  mIRMatchFailed[slot].store(false);
  mHost->MarkLabelsDirty();
}

/**
 * Measures the final reverb IR with a calibrated loudness reference. This runs
 * on the matching thread even when REVERB MATCH is off, so the flag only gates
 * application of the stored gain.
 */
void MatchController::RunReverbMatch(const MatchJob& job)
{
  constexpr int slot = Dropbear::kReverbIRSlot;

  if (job.irSlot != slot || mHost->ShuttingDown())
    return;

  const auto fail = [this, &job](const std::string& reason = std::string()) {
    if (job.generation != mIRMatchGeneration[slot].load())
      return;

    mIRMatchFailed[slot].store(true);
    mIRMatchPending[slot].store(false);
    mPendingIRApply[slot].store(false, std::memory_order_release);
    mHost->MarkLabelsDirty();
    RestoreFileTarget(false, slot, job.previousPath, job.previousCounter);

    if (!reason.empty())
      mHost->ReportLoadFailure(false, slot, job.path, reason);
  };

  // One independent convolution state per input channel, matching the audio
  // path. A mono IR processes each output separately; a stereo IR forms the
  // same true-stereo 2x2 matrix and sums corresponding outputs.
  NamChain chains[2];
  std::string error;

  for (int pass = 0; pass < 2; pass++)
  {
    if (!chains[pass].StageIR(job.path.c_str(), job.sampleRate, kMatchBlockSize, error, true))
    {
      fail(error);
      return;
    }

    chains[pass].ApplyStaging();
    chains[pass].Reset(job.sampleRate, kMatchBlockSize);
  }

  const auto isCancelled = [this, &job]() {
    return mHost->ShuttingDown() || job.generation != mIRMatchGeneration[slot].load();
  };

  std::vector<iplug::sample> pass0L(static_cast<std::size_t>(kMatchBlockSize));
  std::vector<iplug::sample> pass0R(static_cast<std::size_t>(kMatchBlockSize));
  std::vector<iplug::sample> pass1L(static_cast<std::size_t>(kMatchBlockSize));
  std::vector<iplug::sample> pass1R(static_cast<std::size_t>(kMatchBlockSize));
  const bool stereoIR = job.stereoIR;

  const auto processBlock = [&](const iplug::sample* inputL, const iplug::sample* inputR, iplug::sample* outL,
                                iplug::sample* outR, int frames) {
    if (frames <= 0 || frames > kMatchBlockSize)
      return;

    if (stereoIR)
    {
      chains[0].ProcessIRToStereo(inputL, pass0L.data(), pass0R.data(), frames);
      chains[1].ProcessIRToStereo(inputR, pass1L.data(), pass1R.data(), frames);
      DspUtils::SumTrueStereoIR(outL, outR, pass0L.data(), pass0R.data(), pass1L.data(), pass1R.data(), frames);
      return;
    }

    std::copy(inputL, inputL + frames, outL);
    std::copy(inputR, inputR + frames, outR);
    chains[0].ProcessIR(outL, frames);
    chains[1].ProcessIR(outR, frames);
  };

  const ReverbNormalizer::Result result =
    ReverbNormalizer::MeasureMatchGainStereo(job.sampleRate, kMatchBlockSize, processBlock, isCancelled);

  if (job.generation != mIRMatchGeneration[slot].load())
    return;

  if (!result.valid)
  {
    fail("The reverb loudness measurement could not be completed");
    return;
  }

  const double gain = iplug::DBToAmp(result.gainDb);

  if (job.applyOnComplete && mPendingIRApply[slot].load(std::memory_order_acquire))
  {
    if (!mHost->StageMatchedIR(slot, job.path.c_str(), job.sampleRate, gain))
    {
      fail("The measured reverb IR could not be staged");
      return;
    }

    mPendingIRApply[slot].store(false, std::memory_order_release);
  }
  else
  {
    // Re-measure of an already active IR: only the gain changes.
    mHost->ApplyIRMatchGain(slot, gain);
  }

  mIRMatchPending[slot].store(false);
  mIRMatchFailed[slot].store(false);
  mHost->MarkLabelsDirty();
}
