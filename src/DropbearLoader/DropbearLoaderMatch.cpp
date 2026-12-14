// Offline gain matching (runs on the match thread).

#include "DropbearLoader.h"
#include "DropbearLoaderInternal.h"

#include "FxPedalBoardControl.h"
#include "GainRange.h"
#include "MatchConstants.h"
#include "MeterMath.h"
#include "ReverbMix.h"
#include "ReverbNormalizer.h"
#include "SweepGain.h"
#include "UiControls.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

void DropbearLoader::UpdateMatching()
{
  if (mShuttingDown.load())
    return;

  const double sampleRate = CurrentSampleRate();
  const bool namGainMatch = GetParam(kNamGainMatch)->Value() > 0.5;
  const bool irGainMatch = GetParam(kIRGainMatch)->Value() > 0.5;

  for (int b = 0; b < kNumBands; b++)
  {
    WDL_String path;
    int counter = 0;

    {
      std::lock_guard<std::mutex> lock(mMatch.mPathMutex);
      path.Set(mMatch.mModelPaths[b].Get());
      counter = mMatch.mModelLoadCounter[b];
    }

    const bool lite = GetParam(kNamLite)->Value() > 0.5;
    const bool changed = !mMatch.mMatchKeyValid[b] || mMatch.mMatchKeyCounter[b] != counter ||
                         mMatch.mMatchKeySampleRate[b] != sampleRate || mMatch.mMatchKeyLite[b] != lite ||
                         mMatch.mNamMatchKeyEnabled[b] != namGainMatch ||
                         std::strcmp(mMatch.mMatchKeyPath[b].Get(), path.Get()) != 0;

    if (!changed)
      continue;

    mMatch.mMatchKeyPath[b].Set(path.Get());
    mMatch.mMatchKeyCounter[b] = counter;
    mMatch.mMatchKeySampleRate[b] = sampleRate;
    mMatch.mMatchKeyLite[b] = lite;
    mMatch.mNamMatchKeyEnabled[b] = namGainMatch;
    mMatch.mMatchKeyValid[b] = true;

    if (!namGainMatch || path.GetLength() == 0)
    {
      // A load that was deferred for matching still has to land when the match
      // switch is turned off; stage it at unity before cancelling the job.
      if (!namGainMatch && path.GetLength() > 0 && mMatch.mPendingModelApply[b].load(std::memory_order_acquire))
      {
        if (!StageMatchedModel(b, path.Get(), sampleRate, 1.0))
          HandleFileLoadFailure(FileTargetKind::Model, b, path.Get(),
                                "The model could not be staged after gain matching was disabled");
      }

      CancelModelMatch(b);
      mNeedsLabelUpdate.store(true);
    }
    else
    {
      RequestModelMatch(b, path.Get(), lite, mMatch.mPendingModelApply[b].load(std::memory_order_acquire));
    }
  }

  for (int slot = 0; slot < kNumIRFiles; slot++)
  {
    WDL_String path;
    int counter = 0;

    {
      std::lock_guard<std::mutex> lock(mMatch.mPathMutex);
      path.Set(mMatch.mSharedIRPaths[slot].Get());
      counter = mMatch.mIRLoadCounter[slot];
    }

    // Only the final reverb slot accepts a stereo IR. Include its channel count
    // in the key so swapping mono/stereo files retriggers gain matching. The
    // reverb is always measured; its own match flag only gates application.
    const bool isReverb = slot == kReverbIRSlot;
    const bool stereoIR = isReverb && mMatch.mReverbIRStereo.load(std::memory_order_acquire);
    const bool matchEnabled = isReverb || irGainMatch;
    const bool changed = !mMatch.mIRMatchKeyValid[slot] || mMatch.mIRMatchKeyCounter[slot] != counter ||
                         mMatch.mIRMatchKeySampleRate[slot] != sampleRate || mMatch.mIRMatchKeyEnabled[slot] != matchEnabled ||
                         mMatch.mIRMatchKeyStereo[slot] != stereoIR ||
                         std::strcmp(mMatch.mIRMatchKeyPath[slot].Get(), path.Get()) != 0;

    if (!changed)
      continue;

    mMatch.mIRMatchKeyPath[slot].Set(path.Get());
    mMatch.mIRMatchKeyCounter[slot] = counter;
    mMatch.mIRMatchKeySampleRate[slot] = sampleRate;
    mMatch.mIRMatchKeyEnabled[slot] = matchEnabled;
    mMatch.mIRMatchKeyStereo[slot] = stereoIR;
    mMatch.mIRMatchKeyValid[slot] = true;

    if (!matchEnabled || path.GetLength() == 0)
    {
      if (!matchEnabled && path.GetLength() > 0 && mMatch.mPendingIRApply[slot].load(std::memory_order_acquire))
      {
        if (!StageMatchedIR(slot, path.Get(), sampleRate, 1.0))
          HandleFileLoadFailure(FileTargetKind::IR, slot, path.Get(),
                                "The IR could not be staged after gain matching was disabled");
      }

      CancelIRMatch(slot);
      mNeedsLabelUpdate.store(true);
    }
    else
    {
      RequestIRMatch(slot, path.Get(), stereoIR, mMatch.mPendingIRApply[slot].load(std::memory_order_acquire));
    }
  }
}

/** Queues a match, keeping the current gain until the measurement completes. */
void DropbearLoader::RequestModelMatch(int band, const char* path, bool lite, bool applyOnComplete)
{
  if (band < 0 || band >= kNumBands || path == nullptr || path[0] == '\0')
    return;

  const int generation = mMatch.mMatchGeneration[band].fetch_add(1) + 1;

  mMatch.mMatchPending[band].store(true);
  mMatch.mMatchFailed[band].store(false);
  // Do not reset the published gain here. The old model is still audible while
  // the new one is measured; a measured gain is applied with the DSP swap.

  MatchJob job;
  job.kind = MatchKind::Model;
  job.band = band;
  job.generation = generation;
  job.path = path;
  job.sampleRate = CurrentSampleRate();
  job.lite = lite;
  job.applyOnComplete = applyOnComplete;

  {
    std::lock_guard<std::mutex> lock(mMatch.mPathMutex);
    job.previousPath = mMatch.mPreviousModelPath[band].Get();
    job.previousCounter = mMatch.mPreviousModelCounter[band];
  }

  {
    std::lock_guard<std::mutex> lock(mMatch.mMatchThreadMutex);
    mMatch.mMatchThreadQueue.push_back(std::move(job));
  }

  mNeedsLabelUpdate.store(true);
  mMatch.mMatchThreadCv.notify_one();
}

void DropbearLoader::CancelModelMatch(int band)
{
  if (band < 0 || band >= kNumBands)
    return;

  // Bumping the generation makes any queued or running job discard its result.
  mMatch.mMatchGeneration[band].fetch_add(1);
  mMatch.mMatchPending[band].store(false);
  mMatch.mMatchFailed[band].store(false);
  mMatch.mPendingModelApply[band].store(false, std::memory_order_release);
  // Keep the current gain: the old model may still be playing, and match off
  // already forces unity in ProcessBlock().
}

/** Queues an IR gain-match measurement without resetting the active IR's gain. */
void DropbearLoader::RequestIRMatch(int slot, const char* path, bool stereoIR, bool applyOnComplete)
{
  if (slot < 0 || slot >= kNumIRFiles || path == nullptr || path[0] == '\0')
    return;

  const int generation = mMatch.mIRMatchGeneration[slot].fetch_add(1) + 1;

  mMatch.mIRMatchPending[slot].store(true);
  mMatch.mIRMatchFailed[slot].store(false);

  MatchJob job;
  job.kind = MatchKind::IR;
  job.irSlot = slot;
  job.generation = generation;
  job.path = path;
  job.sampleRate = CurrentSampleRate();
  job.stereoIR = stereoIR;
  job.applyOnComplete = applyOnComplete;

  {
    std::lock_guard<std::mutex> lock(mMatch.mPathMutex);
    job.previousPath = mMatch.mPreviousIRPath[slot].Get();
    job.previousCounter = mMatch.mPreviousIRCounter[slot];
  }

  {
    std::lock_guard<std::mutex> lock(mMatch.mMatchThreadMutex);
    mMatch.mMatchThreadQueue.push_back(std::move(job));
  }

  mNeedsLabelUpdate.store(true);
  mMatch.mMatchThreadCv.notify_one();
}

void DropbearLoader::CancelIRMatch(int slot)
{
  if (slot < 0 || slot >= kNumIRFiles)
    return;

  mMatch.mIRMatchGeneration[slot].fetch_add(1);
  mMatch.mIRMatchPending[slot].store(false);
  mMatch.mIRMatchFailed[slot].store(false);
  mMatch.mPendingIRApply[slot].store(false, std::memory_order_release);
  // Keep the current gain for the same reason as CancelModelMatch().
}

/**
 * Stages a file that has already been measured. The gain is attached to the
 * DSP command, so the active model and its correction change in one audio block.
 */
bool DropbearLoader::StageMatchedModel(int band, const char* path, double sampleRate, double gain)
{
  if (band < 0 || band >= kNumBands || path == nullptr)
    return false;

  std::string error;

  // A failure partway through would leave paths unequal, so clear them all.
  const auto clearPaths = [this, band]() {
    for (int side = 0; side < kNumPaths; side++)
      mBands[band][side].ClearModel();
  };

  for (int side = 0; side < kNumPaths; side++)
  {
    if (!mBands[band][side].StageModel(path, sampleRate, BandSplitter::kMaxBlockSize, error, true, gain))
    {
      clearPaths();
      return false;
    }
  }

  mNeedsSlimUpdate.store(true);
  mNeedsLabelUpdate.store(true);
  return true;
}

/**
 * Same atomic handoff for a shared cabinet slot or the final reverb IR.
 */
bool DropbearLoader::StageMatchedIR(int slot, const char* path, double sampleRate, double gain)
{
  if (slot < 0 || slot >= kNumIRFiles || path == nullptr)
    return false;

  const bool isReverb = slot == kReverbIRSlot;
  std::string error;

  // A failed staging partway through would leave paths unequal, so enqueue a
  // clear for every path before reporting the failure.
  const auto clearPaths = [this, slot, isReverb]() {
    for (int side = 0; side < kNumPaths; side++)
    {
      if (isReverb)
        mReverbIRChains[side].ClearIR();
      else
        mSharedIRChains[slot][side].ClearIR();
    }
  };

  for (int side = 0; side < kNumPaths; side++)
  {
    bool staged = false;

    if (isReverb)
      staged = mReverbIRChains[side].StageIR(path, sampleRate, BandSplitter::kMaxBlockSize, error, true, nullptr, true,
                                             gain);
    else
      staged = mSharedIRChains[slot][side].StageIR(path, sampleRate, BandSplitter::kMaxBlockSize, error, false,
                                                   nullptr, true, gain);

    if (!staged)
    {
      clearPaths();
      return false;
    }
  }

  mNeedsLabelUpdate.store(true);
  return true;
}

void DropbearLoader::MatchThreadFn()
{
  for (;;)
  {
    MatchJob job;

    {
      std::unique_lock<std::mutex> lock(mMatch.mMatchThreadMutex);
      mMatch.mMatchThreadCv.wait(lock, [this] { return mMatch.mMatchThreadStop.load() || !mMatch.mMatchThreadQueue.empty(); });

      if (mMatch.mMatchThreadStop.load())
        return;

      job = std::move(mMatch.mMatchThreadQueue.front());
      mMatch.mMatchThreadQueue.pop_front();
    }

    if (job.kind == MatchKind::AutoLevel)
    {
      // Skip jobs that a newer auto-level click has already superseded.
      if (job.generation == mMatch.mAutoLevelGeneration[job.autoSlot].load())
        RunAutoLevelMatch(job);
    }
    else if (job.kind == MatchKind::IR)
    {
      // Skip jobs that a newer load has already superseded.
      if (job.generation == mMatch.mIRMatchGeneration[job.irSlot].load())
        RunIRMatch(job);
    }
    else if (job.kind == MatchKind::Restore)
    {
      // Builds the replacement chains off the host's state-restore thread and
      // reloads the restored model/IR files on this worker.
      RunRestore(job);
    }
    else
    {
      // Skip jobs that a newer load has already superseded.
      if (job.generation == mMatch.mMatchGeneration[job.band].load())
        RunModelMatch(job);
    }
  }
}

/**
 * Loads a private copy of the model and measures its gain with the training
 * sweep at the same level the audio path feeds the model. Runs entirely on the
 * matching thread, so the audio callback keeps using the loaded model.
 */
void DropbearLoader::RunModelMatch(const MatchJob& job)
{
  const int band = job.band;

  if (band < 0 || band >= kNumBands || mShuttingDown.load())
    return;

  const auto fail = [this, &job, band](const std::string& reason = std::string()) {
    if (job.generation != mMatch.mMatchGeneration[band].load())
      return;

    mMatch.mMatchFailed[band].store(true);
    mMatch.mMatchPending[band].store(false);
    mMatch.mPendingModelApply[band].store(false, std::memory_order_release);
    mNeedsLabelUpdate.store(true);

    // The old model may still be audible. Put its path/counter back before
    // reporting so arrows and labels do not point at the failed file.
    RestoreFileTarget(FileTargetKind::Model, band, job.previousPath, job.previousCounter);

    if (!reason.empty())
      HandleFileLoadFailure(FileTargetKind::Model, band, job.path, reason);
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
    return mShuttingDown.load() || job.generation != mMatch.mMatchGeneration[band].load();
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
  if (job.generation != mMatch.mMatchGeneration[band].load())
    return;

  if (job.applyOnComplete && mMatch.mPendingModelApply[band].load(std::memory_order_acquire))
  {
    if (!StageMatchedModel(band, job.path.c_str(), job.sampleRate, matchedGain))
    {
      fail("The measured NAM model could not be staged");
      return;
    }

    mMatch.mPendingModelApply[band].store(false, std::memory_order_release);
  }
  else
  {
    // No DSP swap: this is a re-measure of an already active model, so only
    // the gain changes. The smoother ramps it to avoid a zipper transition.
    for (int side = 0; side < kNumPaths; side++)
      mBands[band][side].SetMatchGain(matchedGain);
  }

  mMatch.mMatchPending[band].store(false);
  mMatch.mMatchFailed[band].store(false);
  mNeedsLabelUpdate.store(true);
}

/**
 * Loads a private copy of a cabinet IR and measures the gain that makes its
 * output level match its input, using the same training sweep. The final reverb
 * uses its own loudness-based measurement instead.
 */
void DropbearLoader::RunIRMatch(const MatchJob& job)
{
  const int slot = job.irSlot;

  if (slot == kReverbIRSlot)
  {
    RunReverbMatch(job);
    return;
  }

  if (slot < 0 || slot >= kNumIRFiles || mShuttingDown.load())
    return;

  const auto fail = [this, &job, slot](const std::string& reason = std::string()) {
    if (job.generation != mMatch.mIRMatchGeneration[slot].load())
      return;

    mMatch.mIRMatchFailed[slot].store(true);
    mMatch.mIRMatchPending[slot].store(false);
    mMatch.mPendingIRApply[slot].store(false, std::memory_order_release);
    mNeedsLabelUpdate.store(true);

    RestoreFileTarget(FileTargetKind::IR, slot, job.previousPath, job.previousCounter);

    if (!reason.empty())
      HandleFileLoadFailure(FileTargetKind::IR, slot, job.path, reason);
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
    return mShuttingDown.load() || job.generation != mMatch.mIRMatchGeneration[slot].load();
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
  if (job.generation != mMatch.mIRMatchGeneration[slot].load())
    return;

  if (job.applyOnComplete && mMatch.mPendingIRApply[slot].load(std::memory_order_acquire))
  {
    if (!StageMatchedIR(slot, job.path.c_str(), job.sampleRate, matchedGain))
    {
      fail("The measured IR could not be staged");
      return;
    }

    mMatch.mPendingIRApply[slot].store(false, std::memory_order_release);
  }
  else
  {
    // Re-measure of an already active cabinet IR: only the gain changes.
    for (int side = 0; side < kNumPaths; side++)
      mSharedIRChains[slot][side].SetMatchGain(matchedGain);
  }

  mMatch.mIRMatchPending[slot].store(false);
  mMatch.mIRMatchFailed[slot].store(false);
  mNeedsLabelUpdate.store(true);
}

/**
 * Measures the final reverb IR with a calibrated loudness reference. This runs
 * on the matching thread even when REVERB MATCH is off, so the flag only gates
 * application of the stored gain.
 */
void DropbearLoader::RunReverbMatch(const MatchJob& job)
{
  constexpr int slot = kReverbIRSlot;

  if (job.irSlot != slot || mShuttingDown.load())
    return;

  const auto fail = [this, &job](const std::string& reason = std::string()) {
    if (job.generation != mMatch.mIRMatchGeneration[slot].load())
      return;

    mMatch.mIRMatchFailed[slot].store(true);
    mMatch.mIRMatchPending[slot].store(false);
    mMatch.mPendingIRApply[slot].store(false, std::memory_order_release);
    mNeedsLabelUpdate.store(true);
    RestoreFileTarget(FileTargetKind::IR, slot, job.previousPath, job.previousCounter);

    if (!reason.empty())
      HandleFileLoadFailure(FileTargetKind::IR, slot, job.path, reason);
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
    return mShuttingDown.load() || job.generation != mMatch.mIRMatchGeneration[slot].load();
  };

  std::vector<sample> pass0L(static_cast<size_t>(kMatchBlockSize));
  std::vector<sample> pass0R(static_cast<size_t>(kMatchBlockSize));
  std::vector<sample> pass1L(static_cast<size_t>(kMatchBlockSize));
  std::vector<sample> pass1R(static_cast<size_t>(kMatchBlockSize));
  const bool stereoIR = job.stereoIR;

  const auto processBlock = [&](const sample* inputL, const sample* inputR, sample* outL, sample* outR, int frames) {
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

  if (job.generation != mMatch.mIRMatchGeneration[slot].load())
    return;

  if (!result.valid)
  {
    fail("The reverb loudness measurement could not be completed");
    return;
  }

  const double gain = DBToAmp(result.gainDb);

  if (job.applyOnComplete && mMatch.mPendingIRApply[slot].load(std::memory_order_acquire))
  {
    if (!StageMatchedIR(slot, job.path.c_str(), job.sampleRate, gain))
    {
      fail("The measured reverb IR could not be staged");
      return;
    }

    mMatch.mPendingIRApply[slot].store(false, std::memory_order_release);
  }
  else
  {
    // Re-measure of an already active IR: only the gain changes.
    for (int side = 0; side < kNumPaths; side++)
      mReverbIRChains[side].SetMatchGain(gain);
  }

  mMatch.mIRMatchPending[slot].store(false);
  mMatch.mIRMatchFailed[slot].store(false);
  mNeedsLabelUpdate.store(true);
}

