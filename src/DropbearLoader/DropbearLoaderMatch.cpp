// Offline gain matching (runs on the match thread): the DSP renders and their
// application to the audio graph. Scheduling, job requests and the worker loop
// live in MatchController.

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

// --- MatchHost: shell services ----------------------------------------------

bool DropbearLoader::ShuttingDown() const
{
  return mShuttingDown.load(std::memory_order_acquire);
}

double DropbearLoader::SampleRate() const
{
  return CurrentSampleRate();
}

void DropbearLoader::ReportLoadFailure(bool isModel, int index, const std::string& path,
                                       const std::string& reason)
{
  HandleFileLoadFailure(isModel ? FileTargetKind::Model : FileTargetKind::IR, index, path, reason);
}

void DropbearLoader::RunMatchJob(const MatchJob& job)
{
  switch (job.kind)
  {
    case MatchKind::AutoLevel: RunAutoLevelMatch(job); break;
    case MatchKind::IR: RunIRMatch(job); break;
    case MatchKind::Restore: RunRestore(job); break;
    case MatchKind::Model: RunModelMatch(job); break;
  }
}

// --- Forwarders --------------------------------------------------------------

void DropbearLoader::UpdateMatching()
{
  mMatch.UpdateMatching();
}

void DropbearLoader::RequestModelMatch(int band, const char* path, bool lite, bool applyOnComplete)
{
  mMatch.RequestModelMatch(band, path, lite, applyOnComplete);
}

void DropbearLoader::CancelModelMatch(int band)
{
  mMatch.CancelModelMatch(band);
}

void DropbearLoader::RequestIRMatch(int slot, const char* path, bool stereoIR, bool applyOnComplete)
{
  mMatch.RequestIRMatch(slot, path, stereoIR, applyOnComplete);
}

void DropbearLoader::CancelIRMatch(int slot)
{
  mMatch.CancelIRMatch(slot);
}

// --- DSP handoff and matching renders ---------------------------------------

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
