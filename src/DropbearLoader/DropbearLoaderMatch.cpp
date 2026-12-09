// Offline matching and per-section auto level (runs on the match thread).

#include "DropbearLoader.h"
#include "DropbearLoaderInternal.h"

#include "AutoLevel.h"
#include "FxPedalBoardControl.h"
#include "GainRange.h"
#include "MatchConstants.h"
#include "MeterMath.h"
#include "ReverbMix.h"
#include "ReverbNormalizer.h"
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
      std::lock_guard<std::mutex> lock(mPathMutex);
      path.Set(mModelPaths[b].Get());
      counter = mModelLoadCounter[b];
    }

    const bool lite = GetParam(kNamLite)->Value() > 0.5;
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
        if (!StageMatchedModel(b, path.Get(), sampleRate, 1.0))
          HandleFileLoadFailure(FileTargetKind::Model, b, path.Get(),
                                "The model could not be staged after gain matching was disabled");
      }

      CancelModelMatch(b);
      mNeedsLabelUpdate.store(true);
    }
    else
    {
      RequestModelMatch(b, path.Get(), lite, mPendingModelApply[b].load(std::memory_order_acquire));
    }
  }

  for (int slot = 0; slot < kNumIRFiles; slot++)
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
    const bool isReverb = slot == kReverbIRSlot;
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
        if (!StageMatchedIR(slot, path.Get(), sampleRate, 1.0))
          HandleFileLoadFailure(FileTargetKind::IR, slot, path.Get(),
                                "The IR could not be staged after gain matching was disabled");
      }

      CancelIRMatch(slot);
      mNeedsLabelUpdate.store(true);
    }
    else
    {
      RequestIRMatch(slot, path.Get(), stereoIR, mPendingIRApply[slot].load(std::memory_order_acquire));
    }
  }
}

/** Queues a match, keeping the current gain until the measurement completes. */
void DropbearLoader::RequestModelMatch(int band, const char* path, bool lite, bool applyOnComplete)
{
  if (band < 0 || band >= kNumBands || path == nullptr || path[0] == '\0')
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
  job.sampleRate = CurrentSampleRate();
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

  mNeedsLabelUpdate.store(true);
  mMatchThreadCv.notify_one();
}

void DropbearLoader::CancelModelMatch(int band)
{
  if (band < 0 || band >= kNumBands)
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
void DropbearLoader::RequestIRMatch(int slot, const char* path, bool stereoIR, bool applyOnComplete)
{
  if (slot < 0 || slot >= kNumIRFiles || path == nullptr || path[0] == '\0')
    return;

  const int generation = mIRMatchGeneration[slot].fetch_add(1) + 1;

  mIRMatchPending[slot].store(true);
  mIRMatchFailed[slot].store(false);

  MatchJob job;
  job.kind = MatchKind::IR;
  job.irSlot = slot;
  job.generation = generation;
  job.path = path;
  job.sampleRate = CurrentSampleRate();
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

  mNeedsLabelUpdate.store(true);
  mMatchThreadCv.notify_one();
}

void DropbearLoader::CancelIRMatch(int slot)
{
  if (slot < 0 || slot >= kNumIRFiles)
    return;

  mIRMatchGeneration[slot].fetch_add(1);
  mIRMatchPending[slot].store(false);
  mIRMatchFailed[slot].store(false);
  mPendingIRApply[slot].store(false, std::memory_order_release);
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
        RunAutoLevelMatch(job);
    }
    else if (job.kind == MatchKind::IR)
    {
      // Skip jobs that a newer load has already superseded.
      if (job.generation == mIRMatchGeneration[job.irSlot].load())
        RunIRMatch(job);
    }
    else
    {
      // Skip jobs that a newer load has already superseded.
      if (job.generation == mMatchGeneration[job.band].load())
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
    if (job.generation != mMatchGeneration[band].load())
      return;

    mMatchFailed[band].store(true);
    mMatchPending[band].store(false);
    mPendingModelApply[band].store(false, std::memory_order_release);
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
    return mShuttingDown.load() || job.generation != mMatchGeneration[band].load();
  };

  const DspUtils::SweepGainStatus sweepStatus = DspUtils::MeasureSweepGain(
    job.sampleRate, kMatchBlockSize, kMatchMaxGainDb,
    [&chain](iplug::sample* buffer, int frames) { chain.ProcessModel(buffer, frames); }, isCancelled, matchedGain);

  if (sweepStatus == DspUtils::SweepGainStatus::Interrupted)
    return;

  if (sweepStatus == DspUtils::SweepGainStatus::Invalid)
  {
    fail("The NAM gain sweep could not be measured");
    return;
  }

  // Re-check: a newer load may have arrived while the sweep was running.
  if (job.generation != mMatchGeneration[band].load())
    return;

  if (job.applyOnComplete && mPendingModelApply[band].load(std::memory_order_acquire))
  {
    if (!StageMatchedModel(band, job.path.c_str(), job.sampleRate, matchedGain))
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
    for (int side = 0; side < kNumPaths; side++)
      mBands[band][side].SetMatchGain(matchedGain);
  }

  mMatchPending[band].store(false);
  mMatchFailed[band].store(false);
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
    if (job.generation != mIRMatchGeneration[slot].load())
      return;

    mIRMatchFailed[slot].store(true);
    mIRMatchPending[slot].store(false);
    mPendingIRApply[slot].store(false, std::memory_order_release);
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
    return mShuttingDown.load() || job.generation != mIRMatchGeneration[slot].load();
  };

  // A stereo IR's two outputs are summed for the measurement, so the combined
  // stereo tail is normalised rather than one channel being over-emphasised.
  const DspUtils::SweepGainStatus status = DspUtils::MeasureSweepGain(
    job.sampleRate, kMatchBlockSize, kMatchMaxGainDb,
    [&chain](iplug::sample* buffer, int frames) { chain.ProcessIRToStereoSum(buffer, frames); }, isCancelled,
    matchedGain);

  if (status == DspUtils::SweepGainStatus::Interrupted)
    return;

  if (status == DspUtils::SweepGainStatus::Invalid)
  {
    fail("The IR gain sweep could not be measured");
    return;
  }

  // Re-check: a newer load may have arrived while the sweep was running.
  if (job.generation != mIRMatchGeneration[slot].load())
    return;

  if (job.applyOnComplete && mPendingIRApply[slot].load(std::memory_order_acquire))
  {
    if (!StageMatchedIR(slot, job.path.c_str(), job.sampleRate, matchedGain))
    {
      fail("The measured IR could not be staged");
      return;
    }

    mPendingIRApply[slot].store(false, std::memory_order_release);
  }
  else
  {
    // Re-measure of an already active cabinet IR: only the gain changes.
    for (int side = 0; side < kNumPaths; side++)
      mSharedIRChains[slot][side].SetMatchGain(matchedGain);
  }

  mIRMatchPending[slot].store(false);
  mIRMatchFailed[slot].store(false);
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
    if (job.generation != mIRMatchGeneration[slot].load())
      return;

    mIRMatchFailed[slot].store(true);
    mIRMatchPending[slot].store(false);
    mPendingIRApply[slot].store(false, std::memory_order_release);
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
    return mShuttingDown.load() || job.generation != mIRMatchGeneration[slot].load();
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

  if (job.generation != mIRMatchGeneration[slot].load())
    return;

  if (!result.valid)
  {
    fail("The reverb loudness measurement could not be completed");
    return;
  }

  const double gain = DBToAmp(result.gainDb);

  if (job.applyOnComplete && mPendingIRApply[slot].load(std::memory_order_acquire))
  {
    if (!StageMatchedIR(slot, job.path.c_str(), job.sampleRate, gain))
    {
      fail("The measured reverb IR could not be staged");
      return;
    }

    mPendingIRApply[slot].store(false, std::memory_order_release);
  }
  else
  {
    // Re-measure of an already active IR: only the gain changes.
    for (int side = 0; side < kNumPaths; side++)
      mReverbIRChains[side].SetMatchGain(gain);
  }

  mIRMatchPending[slot].store(false);
  mIRMatchFailed[slot].store(false);
  mNeedsLabelUpdate.store(true);
}

// ----------------------------------------------------------------------------
// Per-section auto level
// ----------------------------------------------------------------------------
// Each button re-renders its section offline on the matching thread: once with
// the current settings and once with the section's defaults (band: Drive 0 dB,
// flat NAM EQ, POST COMP off; IR: IR IN 0 dB, default blend, 0 dB slot trims;
// reverb: IR TRIM 0 dB, open filters; master: one render against the raw
// reference). The dial then lands on the absolute normalized value: unchanged
// settings snap it back to 0.0 dB, and anything that made the section louder
// lands it at a negative dB value.

namespace
{
// Band/IR/reverb corrections are capped like the matches they compose with;
// the master dial is capped by its own ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â±48 dB parameter range.
constexpr double kAutoLevelMaxCorrectionDb = 24.0;

// Results land on the 0.1 dB dial grid so the readouts match what dragging
// produces.
inline double SnapToDialGrid(double valueDb)
{
  return std::round(valueDb * 10.0) / 10.0;
}
} // namespace

DropbearLoader::AutoLevelSnapshot DropbearLoader::CaptureAutoLevelSnapshot()
{
  AutoLevelSnapshot snapshot;

  snapshot.sampleRate = CurrentSampleRate();
  snapshot.layout = GetRoutingLayout();
  snapshot.inputStereo = GetParam(kInputStereoMode)->Value() > 0.5;
  snapshot.outputStereo = GetParam(kOutputStereoMode)->Value() > 0.5;
  snapshot.splitMode = std::clamp(static_cast<int>(std::lround(GetParam(kSplitMode)->Value())), 0, 2);
  snapshot.crossoverAlign = std::clamp(static_cast<int>(std::lround(GetParam(kCrossoverAlign)->Value())), 0, 2);
  snapshot.lowSplitHz = GetParam(kLowSplit)->Value();
  snapshot.highSplitHz = GetParam(kHighSplit)->Value();
  snapshot.postFilter = GetParam(kPostFilter)->Value() > 0.5;
  snapshot.widenEnable = GetParam(kWidenEnable)->Value() > 0.5;
  snapshot.widenMs = GetParam(kWidenDelayMs)->Value();

  snapshot.namMatch = GetParam(kNamGainMatch)->Value() > 0.5;
  snapshot.irMatch = GetParam(kIRGainMatch)->Value() > 0.5;
  snapshot.reverbMatch = GetParam(kReverbMatchEnable)->Value() > 0.5;
  snapshot.reverbStereo = mReverbIRStereo.load(std::memory_order_acquire);

  for (int b = 0; b < kNumBands; b++)
  {
    snapshot.lite[b] = GetParam(kNamLite)->Value() > 0.5;
    snapshot.driveDb[b] = GetParam(kDriveParams[b])->Value();
    snapshot.levelDb[b] = GetParam(kLevelParams[b])->Value();

    for (int e = 0; e < 3; e++)
      snapshot.eqDb[b][e] = GetParam(kEqParams[b][e])->Value();

    snapshot.mute[b] = GetParam(kMuteParams[b])->Value() > 0.5;
    snapshot.solo[b] = GetParam(kSoloParams[b])->Value() > 0.5;
    snapshot.irBypass[b] = GetParam(kIRBypassParams[b])->Value() > 0.5;
    snapshot.namGain[b] = mNamMatchedGain[b].load(std::memory_order_acquire);
  }

  snapshot.irInDb = GetParam(kSharedIRIn)->Value();
  snapshot.irOutDb = GetParam(kSharedIROut)->Value();
  snapshot.monoMixPercent = GetParam(kSharedIRMix)->Value();
  snapshot.leftMixPercent = GetParam(kIRMixLeft)->Value();
  snapshot.rightMixPercent = GetParam(kIRMixRight)->Value();
  snapshot.centerMixPercent = GetParam(kIRMixCenter)->Value();
  snapshot.irSlotLevelDb[0] = GetParam(kIRALevel)->Value();
  snapshot.irSlotLevelDb[1] = GetParam(kIRBLevel)->Value();
  snapshot.irGain[0] = mIRMatchedGain[0].load(std::memory_order_acquire);
  snapshot.irGain[1] = mIRMatchedGain[1].load(std::memory_order_acquire);

  snapshot.reverbLevelDb = GetParam(kReverbLevelDb)->Value();
  snapshot.reverbTrimDb = GetParam(kReverbTrimDb)->Value();
  snapshot.reverbHighPassHz = GetParam(kReverbIRHighPassHz)->Value();
  snapshot.reverbLowPassHz = GetParam(kReverbIRLowPassHz)->Value();
  snapshot.reverbGain = mIRMatchedGain[kReverbIRSlot].load(std::memory_order_acquire);

  snapshot.fxChainScope = mFxChainScope;
  snapshot.fxChainBand = mFxChainBand;
  if (mFxBoard)
  {
    snapshot.fxChainEnabled = mFxBoard->View().enabled;
    snapshot.fxChainNodes = mFxBoard->View().nodes;
  }

  {
    std::lock_guard<std::mutex> lock(mPathMutex);

    for (int b = 0; b < kNumBands; b++)
      snapshot.modelPaths[b] = mModelPaths[b].Get() != nullptr ? mModelPaths[b].Get() : "";

    for (int slot = 0; slot < kNumIRSlots; slot++)
      snapshot.irPaths[slot] = mSharedIRPaths[slot].Get() != nullptr ? mSharedIRPaths[slot].Get() : "";

    snapshot.reverbPath = mSharedIRPaths[kReverbIRSlot].Get() != nullptr ? mSharedIRPaths[kReverbIRSlot].Get() : "";
  }

  return snapshot;
}

void DropbearLoader::RequestAutoLevel(int slot)
{
  if (slot < 0 || slot >= kNumAutoLevelSlots || mShuttingDown.load(std::memory_order_acquire))
    return;

  // A new click supersedes any running measurement for this slot.
  const int generation = mAutoLevelGeneration[slot].fetch_add(1) + 1;

  mAutoLevelResultReady[slot].store(false, std::memory_order_release);
  mAutoLevelPending[slot].store(true, std::memory_order_release);

  MatchJob job;
  job.kind = MatchKind::AutoLevel;
  job.generation = generation;
  job.autoSlot = slot;
  job.sampleRate = CurrentSampleRate();

  if (slot < kNumBands)
  {
    job.autoTarget = AutoLevelTarget::BandOut;
    job.autoBand = slot;
  }
  else if (slot == kAutoSlotIROut)
  {
    job.autoTarget = AutoLevelTarget::IROut;
  }
  else if (slot == kAutoSlotReverbOut)
  {
    job.autoTarget = AutoLevelTarget::ReverbOut;
  }
  else if (slot == kAutoSlotChainOut)
  {
    job.autoTarget = AutoLevelTarget::ChainOut;
    // Freeze the chain the popup is editing, so a reopened popup elsewhere
    // cannot redirect the result.
    mAutoLevelChainScope = mFxChainScope;
    mAutoLevelChainBand = mFxChainBand;
    job.autoBand = mFxChainBand;
  }
  else
  {
    job.autoTarget = AutoLevelTarget::MasterOut;
  }

  job.autoSnapshot = std::make_unique<AutoLevelSnapshot>(CaptureAutoLevelSnapshot());

  {
    std::lock_guard<std::mutex> lock(mMatchThreadMutex);
    mMatchThreadQueue.push_back(std::move(job));
  }

  // Light the button immediately; the label refresh after completion restores
  // it in the same pass that reports the new knob value.
  UpdateAutoLevelButtonStates();
  mMatchThreadCv.notify_one();
}

void DropbearLoader::RunAutoLevelMatch(const MatchJob& job)
{
  if (job.autoSnapshot == nullptr || mShuttingDown.load())
    return;

  const int slot = job.autoSlot;
  const auto isCancelled = [this, slot, &job]() {
    return mShuttingDown.load() || job.generation != mAutoLevelGeneration[slot].load();
  };

  double resultDb = 0.0;
  std::string error;
  bool ok = false;

  switch (job.autoTarget)
  {
    case AutoLevelTarget::BandOut:
      ok = MeasureAutoLevelBand(*job.autoSnapshot, job.autoBand, isCancelled, resultDb, error);
      break;
    case AutoLevelTarget::IROut:
      ok = MeasureAutoLevelIR(*job.autoSnapshot, isCancelled, resultDb, error);
      break;
    case AutoLevelTarget::ReverbOut:
      ok = MeasureAutoLevelReverb(*job.autoSnapshot, isCancelled, resultDb, error);
      break;
    case AutoLevelTarget::MasterOut:
      ok = MeasureAutoLevelMaster(*job.autoSnapshot, isCancelled, resultDb, error);
      break;
    case AutoLevelTarget::ChainOut:
      ok = MeasureAutoLevelChain(*job.autoSnapshot, isCancelled, resultDb, error);
      break;
  }

  // A newer click (or shutdown) owns the flags now; drop this result silently.
  if (isCancelled())
    return;

  if (ok)
  {
    mAutoLevelResultDb[slot].store(resultDb, std::memory_order_release);
    mAutoLevelResultReady[slot].store(true, std::memory_order_release);
  }
  else if (!error.empty())
  {
    ReportLoadError("Auto level", error);
  }

  mAutoLevelPending[slot].store(false, std::memory_order_release);
  mNeedsLabelUpdate.store(true, std::memory_order_release);
}

bool DropbearLoader::MeasureAutoLevelBand(const AutoLevelSnapshot& snapshot, int band,
                                          const std::function<bool()>& isCancelled, double& levelDbOut,
                                          std::string& error)
{
  if (band < 0 || band >= kNumBands)
    return false;

  const double sampleRate = snapshot.sampleRate > 0.0 ? snapshot.sampleRate : 48000.0;
  const bool hasModel = !snapshot.modelPaths[band].empty();

  // Private copy of this block's chain: the model with its measured match
  // gain, the tone EQ and the band limit. Drive is a scalar folded into each
  // pass. Effect-chain nodes are intentionally not modelled offline.
  NamChain chain;
  std::string stageError;

  if (hasModel)
  {
    if (!chain.StageModel(snapshot.modelPaths[band].c_str(), sampleRate, kMatchBlockSize, stageError))
    {
      error = "This block's NAM model could not be loaded for the measurement: " + stageError;
      return false;
    }

    chain.ApplyStaging();
    chain.SetSlimmableSize(snapshot.lite[band] ? 0.0 : 1.0);
    chain.Reset(sampleRate, kMatchBlockSize);
  }

  ToneEq eq;
  BandSplitter splitter;

  const bool postFilter = snapshot.postFilter && snapshot.layout.useCrossover;

  eq.Reset(sampleRate);

  if (postFilter)
  {
    splitter.Reset(sampleRate);
    splitter.SetAlignment(snapshot.crossoverAlign);
    splitter.SetCrossovers(snapshot.lowSplitHz, snapshot.highSplitHz, true);
    splitter.SetSplitMode(snapshot.splitMode);
  }

  const auto resetSection = [&](bool) {
    if (hasModel)
      chain.Reset(sampleRate, kMatchBlockSize);

    eq.Reset(sampleRate);

    if (postFilter)
      splitter.ResetPostFilters();
  };

  // One pass of the block: drive -> model -> match -> NAM EQ -> band limit.
  // OUT LEVEL itself is excluded; the measured difference moves that knob.
  const auto processSection = [&](iplug::sample* buffer, int frames, bool reference) {
    ScaleBlock(buffer, frames, static_cast<iplug::sample>(DspUtils::DbToAmp(reference ? 0.0 : snapshot.driveDb[band])));

    if (hasModel)
    {
      chain.ProcessModel(buffer, frames);
      ScaleBlock(buffer, frames, static_cast<iplug::sample>(snapshot.namMatch ? snapshot.namGain[band] : 1.0));

      eq.SetGains(reference ? 0.0 : snapshot.eqDb[band][0], reference ? 0.0 : snapshot.eqDb[band][1],
                  reference ? 0.0 : snapshot.eqDb[band][2]);
      eq.Process(buffer, frames);
    }

    if (postFilter)
      splitter.ProcessPostFilter(band, buffer, buffer, frames);
  };

  double relativeDb = 0.0;
  const AutoLevel::RenderStatus status =
    AutoLevel::MeasureSweepRelativeDb(sampleRate, kMatchBlockSize, kAutoLevelMaxCorrectionDb, resetSection,
                                      processSection, isCancelled, relativeDb);

  if (status == AutoLevel::RenderStatus::Interrupted)
    return false;

  if (status == AutoLevel::RenderStatus::Invalid)
  {
    error = "This block's level could not be measured";
    return false;
  }

  // Absolute semantics: the dial lands on the value that restores the
  // section's default volume (OUT LEVEL 0 dB with Drive 0 dB, flat EQ and the
  // comp off), so unchanged settings snap it back to 0.0 dB.
  levelDbOut = std::clamp(SnapToDialGrid(relativeDb), -24.0, 24.0);
  return true;
}

bool DropbearLoader::MeasureAutoLevelChain(const AutoLevelSnapshot& snapshot,
                                           const std::function<bool()>& isCancelled,
                                           double& gainDbOut, std::string& error)
{
  const double sampleRate = snapshot.sampleRate > 0.0 ? snapshot.sampleRate : 48000.0;

  // Private copy of the pedal chain from the UI-owned description. The output
  // gain under test is excluded, so the measured correction is absolute. IR
  // reverb nodes have no decoded WAV here and stay transparent offline.
  EffectChain chain;
  chain.enabled = snapshot.fxChainEnabled;
  chain.nodes = snapshot.fxChainNodes;
  chain.outputGainDb = 0.0;
  chain.Reset(sampleRate, kMatchBlockSize);
  chain.SetTempo(CurrentBpm()); // tempo delays need the live BPM for their time

  // The chain runs mono in the audio path, so the pink reference passes through
  // one chain on the left channel and the result is mirrored to both channels
  // for the loudness comparison.
  std::vector<iplug::sample> mono(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));

  // Reference pass = chain bypassed (dry); current pass = chain running.
  const auto resetChain = [&](bool reference) {
    chain.enabled = reference ? false : snapshot.fxChainEnabled;
    chain.Flush();
  };

  const auto processChain = [&](const iplug::sample* inputL, const iplug::sample* /*inputR*/,
                                iplug::sample* outL, iplug::sample* outR, int frames) {
    std::copy(inputL, inputL + frames, mono.begin());
    chain.Process(mono.data(), frames); // bypassed when the chain is disabled

    for (int i = 0; i < frames; i++)
      outL[i] = outR[i] = mono[static_cast<size_t>(i)];
  };

  // Same render as the room IR auto level: the calibrated pink reference plus
  // its full decay tail, so time-based effects (delays, reverbs) are counted
  // instead of being cut off after a short sweep tail.
  std::vector<iplug::sample> currentL;
  std::vector<iplug::sample> currentR;
  std::vector<iplug::sample> referenceL;
  std::vector<iplug::sample> referenceR;

  resetChain(false);

  const AutoLevel::RenderStatus currentStatus = AutoLevel::RenderPinkStereoInputs(
    sampleRate, kMatchBlockSize, ReverbNormalizer::kMaxTailSeconds, ReverbNormalizer::kDefaultReferenceDb, true,
    processChain, isCancelled, currentL, currentR);

  if (currentStatus != AutoLevel::RenderStatus::Ok)
    return false;

  resetChain(true);

  const AutoLevel::RenderStatus referenceStatus = AutoLevel::RenderPinkStereoInputs(
    sampleRate, kMatchBlockSize, ReverbNormalizer::kMaxTailSeconds, ReverbNormalizer::kDefaultReferenceDb, true,
    processChain, isCancelled, referenceL, referenceR);

  if (referenceStatus != AutoLevel::RenderStatus::Ok)
    return false;

  // Gated loudness, like the room IR auto level: a delay or reverb tail lowers
  // the integrated loudness instead of inflating the measured power.
  double deltaDb = 0.0;

  if (!AutoLevel::LufsDeltaDb(currentL, currentR, referenceL, referenceR, sampleRate, deltaDb))
  {
    error = "This FX chain's level could not be measured";
    return false;
  }

  // The dial lands on the value that restores the dry (bypassed-chain) level:
  // unchanged settings snap back to 0.0 dB, louder chains land negative.
  gainDbOut = std::clamp(SnapToDialGrid(std::clamp(deltaDb, -kAutoLevelMaxCorrectionDb,
                                                  kAutoLevelMaxCorrectionDb)),
                         -24.0, 24.0);
  return true;
}

bool DropbearLoader::MeasureAutoLevelIR(const AutoLevelSnapshot& snapshot, const std::function<bool()>& isCancelled,
                                        double& irOutDbOut, std::string& error)
{
  const double sampleRate = snapshot.sampleRate > 0.0 ? snapshot.sampleRate : 48000.0;
  const bool irLoaded[kNumIRSlots] = {!snapshot.irPaths[0].empty(), !snapshot.irPaths[1].empty()};

  if (!irLoaded[0] && !irLoaded[1])
  {
    error = "No cabinet IR is loaded, so the IR stage has no level to measure";
    return false;
  }

  // One private convolution chain per loaded slot. Every active path feeds it
  // the same signal in this render, so the convolution result is shared and
  // only the blend weights differ per path.
  NamChain chains[kNumIRSlots];
  std::string stageError;

  for (int slot = 0; slot < kNumIRSlots; slot++)
  {
    if (!irLoaded[slot])
      continue;

    if (!chains[slot].StageIR(snapshot.irPaths[slot].c_str(), sampleRate, kMatchBlockSize, stageError))
    {
      error = std::string(slot == 0 ? "IR A" : "IR B") +
              " could not be loaded for the measurement: " + stageError;
      return false;
    }

    chains[slot].ApplyStaging();
    chains[slot].Reset(sampleRate, kMatchBlockSize);
  }

  // Default blend: the factory mix values for the active routing (global
  // 50/50 in mono, A on the left / B on the right per path).
  const auto mixValues = [&](bool reference) {
    struct MixValues
    {
      double mono;
      double left;
      double right;
      double center;
    };

    return MixValues{reference ? 50.0 : snapshot.monoMixPercent, reference ? 0.0 : snapshot.leftMixPercent,
                     reference ? 100.0 : snapshot.rightMixPercent, reference ? 50.0 : snapshot.centerMixPercent};
  };

  const int activePaths = snapshot.layout.activePaths;

  std::vector<iplug::sample> stage(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));
  std::vector<iplug::sample> slotOut[kNumIRSlots] = {
    std::vector<iplug::sample>(static_cast<size_t>(kMatchBlockSize), iplug::sample(0)),
    std::vector<iplug::sample>(static_cast<size_t>(kMatchBlockSize), iplug::sample(0)),
  };

  // One pass of the stage, folded like ProcessBlock's output stage so a
  // per-path blend collapses into a single comparable power. IR OUT itself is
  // excluded; the measured difference moves that knob instead.
  const auto processStage = [&](const iplug::sample* input, int frames, iplug::sample* outL, iplug::sample* outR,
                                bool reference) {
    const double inGain = DspUtils::DbToAmp(reference ? 0.0 : snapshot.irInDb);
    const auto mixes = mixValues(reference);

    for (int i = 0; i < frames; i++)
      stage[static_cast<size_t>(i)] = static_cast<iplug::sample>(input[i] * inGain);

    for (int slot = 0; slot < kNumIRSlots; slot++)
    {
      if (!irLoaded[slot])
        continue;

      std::copy(stage.begin(), stage.begin() + frames, slotOut[slot].begin());
      chains[slot].ProcessIR(slotOut[slot].data(), frames);
    }

    for (int i = 0; i < frames; i++)
    {
      double pathOut[kNumPaths] = {0.0, 0.0, 0.0};

      for (int path = 0; path < activePaths; path++)
      {
        const auto weights = DspUtils::IRMixWeightsForPath(snapshot.layout, path, irLoaded[0], irLoaded[1], mixes.mono,
                                                           mixes.left, mixes.right, mixes.center);
        double value = 0.0;

        for (int slot = 0; slot < kNumIRSlots; slot++)
        {
          if (!irLoaded[slot])
            continue;

          const double slotGain = (snapshot.irMatch ? snapshot.irGain[slot] : 1.0) *
                                   DspUtils::DbToAmp(reference ? 0.0 : snapshot.irSlotLevelDb[slot]);
          value += weights[static_cast<size_t>(slot)] * slotGain *
                   static_cast<double>(slotOut[slot][static_cast<size_t>(i)]);
        }

        pathOut[path] = value;
      }

      // Fold exactly like ProcessBlock's output stage.
      if (activePaths == 1)
      {
        outL[i] = outR[i] = static_cast<iplug::sample>(pathOut[0]);
      }
      else if (snapshot.layout.ampMode && snapshot.layout.ampCount >= 3)
      {
        const double centerGain = DspUtils::CenterDownmixGain();
        outL[i] = static_cast<iplug::sample>(pathOut[0] + pathOut[1] * centerGain);
        outR[i] = static_cast<iplug::sample>(pathOut[2] + pathOut[1] * centerGain);
      }
      else if (snapshot.layout.ampMode && snapshot.layout.ampCount == 2)
      {
        outL[i] = static_cast<iplug::sample>(pathOut[0]);
        outR[i] = static_cast<iplug::sample>(pathOut[1]);
      }
      else if (snapshot.outputStereo)
      {
        outL[i] = static_cast<iplug::sample>(pathOut[0]);
        outR[i] = static_cast<iplug::sample>(pathOut[1]);
      }
      else
      {
        const double average = (pathOut[0] + pathOut[1]) * 0.5;
        outL[i] = outR[i] = static_cast<iplug::sample>(average);
      }
    }
  };

  const auto resetStage = [&](bool) {
    for (int slot = 0; slot < kNumIRSlots; slot++)
    {
      if (irLoaded[slot])
        chains[slot].Reset(sampleRate, kMatchBlockSize);
    }
  };

  double relativeDb = 0.0;
  const AutoLevel::RenderStatus status = AutoLevel::MeasureSweepStereoRelativeDb(
    sampleRate, kMatchBlockSize, kAutoLevelMaxCorrectionDb, resetStage, processStage, isCancelled, relativeDb);

  if (status == AutoLevel::RenderStatus::Interrupted)
    return false;

  if (status == AutoLevel::RenderStatus::Invalid)
  {
    error = "The shared IR stage's level could not be measured";
    return false;
  }

  // Absolute semantics: the dial lands on the value that restores the stage's
  // default volume (IR OUT 0 dB with IR IN 0 dB, the default blend and 0 dB
  // slot trims), so unchanged settings snap it back to 0.0 dB.
  irOutDbOut = std::clamp(SnapToDialGrid(relativeDb), -24.0, 24.0);
  return true;
}

bool DropbearLoader::MeasureAutoLevelReverb(const AutoLevelSnapshot& snapshot,
                                            const std::function<bool()>& isCancelled, double& reverbOutDbOut,
                                            std::string& error)
{
  const double sampleRate = snapshot.sampleRate > 0.0 ? snapshot.sampleRate : 48000.0;

  if (snapshot.reverbPath.empty())
  {
    error = "No reverb IR is loaded, so the wet send has no level to measure";
    return false;
  }

  // Private copy of the wet path: one convolution chain per stereo pass plus
  // the HP/LP pairs. The output match gain is identical in both passes, so it
  // cancels; the measured difference is the trim and filter colour alone.
  NamChain chains[2];
  std::string stageError;

  for (int pass = 0; pass < 2; pass++)
  {
    if (!chains[pass].StageIR(snapshot.reverbPath.c_str(), sampleRate, kMatchBlockSize, stageError, true))
    {
      error = "The reverb IR could not be loaded for the measurement: " + stageError;
      return false;
    }

    chains[pass].ApplyStaging();
    chains[pass].Reset(sampleRate, kMatchBlockSize);
  }

  ReverbStage monoFilters[2];
  ReverbStage stereoFilters[2][2];

  // Frequencies are constant within a pass; SetFrequencies() early-returns
  // when unchanged, so calling it per block matches the audio path without
  // ever touching the filter state mid-signal.
  const auto setFilterFrequencies = [&](bool reference) {
    const double highPassHz = reference ? ReverbStage::kDefaultHighPassHz : snapshot.reverbHighPassHz;
    const double lowPassHz = reference ? ReverbStage::kDefaultLowPassHz : snapshot.reverbLowPassHz;

    for (auto& filter : monoFilters)
      filter.SetFrequencies(highPassHz, lowPassHz);

    for (auto& row : stereoFilters)
    {
      for (auto& filter : row)
        filter.SetFrequencies(highPassHz, lowPassHz);
    }
  };

  std::vector<iplug::sample> wetPass0L(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));
  std::vector<iplug::sample> wetPass0R(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));
  std::vector<iplug::sample> wetPass1L(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));
  std::vector<iplug::sample> wetPass1R(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));

  // One block of the wet path for independent L/R inputs, writing the wet pair.
  // The true-stereo matrix mirrors ApplyReverbStage(): each pass has its own
  // convolution chain and every HP/LP filter runs exactly once before the four
  // outputs are summed.
  const auto processWet = [&](const iplug::sample* inputL, const iplug::sample* inputR, iplug::sample* outL,
                              iplug::sample* outR, int frames, bool reference) {
    setFilterFrequencies(reference);
    const double trimGain = (snapshot.reverbMatch ? snapshot.reverbGain : 1.0) *
                            DspUtils::DbToAmp(reference ? 0.0 : snapshot.reverbTrimDb);

    if (snapshot.reverbStereo)
    {
      chains[0].ProcessIRToStereo(inputL, wetPass0L.data(), wetPass0R.data(), frames);
      chains[1].ProcessIRToStereo(inputR, wetPass1L.data(), wetPass1R.data(), frames);

      ReverbMix::MixTrueStereoPasses(stereoFilters, wetPass0L.data(), wetPass0R.data(), wetPass1L.data(),
                                     wetPass1R.data(), outL, outR, frames);
    }
    else
    {
      // A mono IR runs one independent chain per output channel, exactly like
      // the audio path's per-channel reverb chains.
      std::copy(inputL, inputL + frames, outL);
      std::copy(inputR, inputR + frames, outR);
      chains[0].ProcessIR(outL, frames);
      chains[1].ProcessIR(outR, frames);
      monoFilters[0].Process(outL, frames);
      monoFilters[1].Process(outR, frames);
    }

    for (int i = 0; i < frames; i++)
    {
      outL[i] = static_cast<iplug::sample>(static_cast<double>(outL[i]) * trimGain);
      outR[i] = static_cast<iplug::sample>(static_cast<double>(outR[i]) * trimGain);
    }
  };

  const auto resetWet = [&](bool reference) {
    chains[0].Reset(sampleRate, kMatchBlockSize);
    chains[1].Reset(sampleRate, kMatchBlockSize);

    for (auto& filter : monoFilters)
      filter.Reset(sampleRate);

    for (auto& row : stereoFilters)
    {
      for (auto& filter : row)
        filter.Reset(sampleRate);
    }

    setFilterFrequencies(reference);
  };

  // Match the reverb matcher's render length so long decays are fully counted.
  std::vector<iplug::sample> currentL;
  std::vector<iplug::sample> currentR;
  std::vector<iplug::sample> referenceL;
  std::vector<iplug::sample> referenceR;

  resetWet(false);

  const AutoLevel::RenderStatus currentStatus = AutoLevel::RenderPinkStereoInputs(
    sampleRate, kMatchBlockSize, ReverbNormalizer::kMaxTailSeconds, ReverbNormalizer::kDefaultReferenceDb,
    true,
    [&](const iplug::sample* inputL, const iplug::sample* inputR, iplug::sample* outL, iplug::sample* outR,
        int frames) { processWet(inputL, inputR, outL, outR, frames, false); },
    isCancelled, currentL, currentR);

  if (currentStatus != AutoLevel::RenderStatus::Ok)
    return false;

  resetWet(true);

  const AutoLevel::RenderStatus referenceStatus = AutoLevel::RenderPinkStereoInputs(
    sampleRate, kMatchBlockSize, ReverbNormalizer::kMaxTailSeconds, ReverbNormalizer::kDefaultReferenceDb,
    true,
    [&](const iplug::sample* inputL, const iplug::sample* inputR, iplug::sample* outL, iplug::sample* outR,
        int frames) { processWet(inputL, inputR, outL, outR, frames, true); },
    isCancelled, referenceL, referenceR);

  if (referenceStatus != AutoLevel::RenderStatus::Ok)
    return false;

  double deltaDb = 0.0;

  if (!AutoLevel::LufsDeltaDb(currentL, currentR, referenceL, referenceR, sampleRate, deltaDb))
  {
    error = "The reverb wet level could not be measured with these filter settings";
    return false;
  }

  // Absolute semantics: the dial lands on the value that restores the wet
  // send's default volume (REVERB OUT 0 dB with IR TRIM 0 dB and fully open
  // filters), so unchanged settings snap it back to 0.0 dB.
  reverbOutDbOut = std::clamp(SnapToDialGrid(std::clamp(deltaDb, -kAutoLevelMaxCorrectionDb,
                                                      kAutoLevelMaxCorrectionDb)),
                              -60.0, 12.0);
  return true;
}

bool DropbearLoader::MeasureAutoLevelMaster(const AutoLevelSnapshot& snapshot,
                                            const std::function<bool()>& isCancelled, double& outputDbOut,
                                            std::string& error)
{
  const double sampleRate = snapshot.sampleRate > 0.0 ? snapshot.sampleRate : 48000.0;
  const DspUtils::RoutingLayout& layout = snapshot.layout;
  const int activeBlocks = layout.activeBlocks;
  const int activePaths = layout.activePaths;
  const bool ampMulti = layout.ampMode && layout.ampCount >= 2;
  const bool postFilter = snapshot.postFilter && layout.useCrossover;

  // Private copies of the whole chain. Every active path owns independent
  // model, EQ, splitter and IR state, just like ProcessBlock(); sharing state
  // would interleave the decorrelated L/R signals through one processor and
  // measure a chain that does not exist in the audio path. Effect-chain nodes
  // are intentionally not modelled offline.
  NamChain modelChains[kNumBands][kNumPaths];
  ToneEq eqs[kNumBands][kNumPaths];
  BandSplitter splitters[kNumPaths];
  NamChain irChains[kNumIRSlots][kNumPaths];
  DspUtils::DelayLine widenWet[kNumPaths];
  DspUtils::DelayLine widenDry[kNumPaths];
  NamChain reverbChains[2];
  ReverbStage reverbMonoFilters[2];
  ReverbStage reverbStereoFilters[2][2];

  bool hasModel[kNumBands] = {false, false, false};
  std::string stageError;

  for (int b = 0; b < activeBlocks; b++)
  {
    if (snapshot.modelPaths[b].empty())
      continue;

    for (int path = 0; path < activePaths; path++)
    {
      // Multi-amp mode processes block N only on path N; do not load the
      // unused off-diagonal model copies into this offline measurement.
      if (ampMulti && b != path)
        continue;

      if (!modelChains[b][path].StageModel(snapshot.modelPaths[b].c_str(), sampleRate, kMatchBlockSize, stageError))
      {
        error = "This block's NAM model could not be loaded for the measurement: " + stageError;
        return false;
      }

      modelChains[b][path].ApplyStaging();
      modelChains[b][path].SetSlimmableSize(snapshot.lite[b] ? 0.0 : 1.0);
      modelChains[b][path].Reset(sampleRate, kMatchBlockSize);
    }

    hasModel[b] = true;
  }

  const bool irLoaded[kNumIRSlots] = {!snapshot.irPaths[0].empty(), !snapshot.irPaths[1].empty()};
  const bool anyIR = irLoaded[0] || irLoaded[1];

  for (int slot = 0; slot < kNumIRSlots; slot++)
  {
    if (!irLoaded[slot])
      continue;

    for (int path = 0; path < activePaths; path++)
    {
      if (!irChains[slot][path].StageIR(snapshot.irPaths[slot].c_str(), sampleRate, kMatchBlockSize, stageError))
      {
        error = std::string(slot == 0 ? "IR A" : "IR B") +
                " could not be loaded for the measurement: " + stageError;
        return false;
      }

      irChains[slot][path].ApplyStaging();
      irChains[slot][path].Reset(sampleRate, kMatchBlockSize);
    }
  }

  const bool hasReverb = !snapshot.reverbPath.empty();

  if (hasReverb)
  {
    for (int pass = 0; pass < 2; pass++)
    {
      if (!reverbChains[pass].StageIR(snapshot.reverbPath.c_str(), sampleRate, kMatchBlockSize, stageError, true))
      {
        error = "The reverb IR could not be loaded for the measurement: " + stageError;
        return false;
      }

      reverbChains[pass].ApplyStaging();
      reverbChains[pass].Reset(sampleRate, kMatchBlockSize);
    }
  }

  // Mute/solo resolve once, like blockTarget in ProcessBlock.
  bool anySolo = false;

  for (int b = 0; b < activeBlocks; b++)
  {
    if (snapshot.solo[b])
      anySolo = true;
  }

  double blockTarget[kNumBands] = {0.0, 0.0, 0.0};

  for (int b = 0; b < activeBlocks; b++)
    blockTarget[b] = (!snapshot.mute[b] && (!anySolo || snapshot.solo[b])) ? 1.0 : 0.0;

  const auto resetChain = [&]() {
    for (int path = 0; path < activePaths; path++)
    {
      if (layout.useCrossover)
      {
        splitters[path].Reset(sampleRate);
        splitters[path].SetAlignment(snapshot.crossoverAlign);
        splitters[path].SetCrossovers(snapshot.lowSplitHz, snapshot.highSplitHz, true);
        splitters[path].SetSplitMode(snapshot.splitMode);
      }

      for (int b = 0; b < kNumBands; b++)
      {
        if (hasModel[b] && (!ampMulti || b == path))
          modelChains[b][path].Reset(sampleRate, kMatchBlockSize);

        eqs[b][path].Reset(sampleRate);
      }
    }

    for (int slot = 0; slot < kNumIRSlots; slot++)
    {
      if (!irLoaded[slot])
        continue;

      for (int path = 0; path < activePaths; path++)
        irChains[slot][path].Reset(sampleRate, kMatchBlockSize);
    }

    for (int path = 0; path < kNumPaths; path++)
    {
      widenWet[path].Reset(sampleRate);
      widenDry[path].Reset(sampleRate);
    }

    for (int pass = 0; pass < 2; pass++)
    {
      if (hasReverb)
        reverbChains[pass].Reset(sampleRate, kMatchBlockSize);
    }

    for (auto& filter : reverbMonoFilters)
    {
      filter.Reset(sampleRate);
      filter.SetFrequencies(snapshot.reverbHighPassHz, snapshot.reverbLowPassHz);
    }

    for (auto& row : reverbStereoFilters)
    {
      for (auto& filter : row)
      {
        filter.Reset(sampleRate);
        filter.SetFrequencies(snapshot.reverbHighPassHz, snapshot.reverbLowPassHz);
      }
    }
  };

  std::vector<iplug::sample> inputPaths[kNumPaths];
  std::vector<iplug::sample> bandBuffers[kNumBands][kNumPaths];
  std::vector<iplug::sample> mix[kNumPaths];
  std::vector<iplug::sample> dryPaths[kNumPaths];
  std::vector<iplug::sample> irScratch[kNumIRSlots][kNumPaths];
  std::vector<iplug::sample> reverbDry[2];
  std::vector<iplug::sample> reverbStereoWet[2][2];

  for (int path = 0; path < kNumPaths; path++)
  {
    inputPaths[path].assign(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));
    mix[path].assign(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));
    dryPaths[path].assign(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));

    for (int b = 0; b < kNumBands; b++)
      bandBuffers[b][path].assign(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));

    for (int slot = 0; slot < kNumIRSlots; slot++)
      irScratch[slot][path].assign(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));
  }

  for (int ch = 0; ch < 2; ch++)
    reverbDry[ch].assign(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));

  for (auto& row : reverbStereoWet)
  {
    for (auto& wet : row)
      wet.assign(static_cast<size_t>(kMatchBlockSize), iplug::sample(0));
  }

  const bool widenEnabled = !snapshot.inputStereo && snapshot.widenEnable;

  // The full chain for one stereo reference block, folded to the final L/R
  // pair. INPUT and OUTPUT gains are deliberately excluded: the render starts
  // with the post-INPUT signal and the OUTPUT dial cancels exactly the measured
  // post-INPUT chain gain.
  const auto processChain = [&](const iplug::sample* inputL, const iplug::sample* inputR, iplug::sample* outL,
                                iplug::sample* outR, int frames) {
    // Mirror ProcessBlock's host-input routing. Mono mode averages the two
    // inputs and duplicates the result; stereo mode preserves L/R, with a
    // centre average between the outer amps in three-amp mode.
    if (!snapshot.inputStereo)
    {
      for (int i = 0; i < frames; i++)
      {
        const iplug::sample mono = static_cast<iplug::sample>(
          (static_cast<double>(inputL[i]) + static_cast<double>(inputR[i])) * 0.5);

        for (int path = 0; path < activePaths; path++)
          inputPaths[path][static_cast<size_t>(i)] = mono;
      }
    }
    else if (layout.ampMode && layout.ampCount >= 3)
    {
      for (int i = 0; i < frames; i++)
      {
        inputPaths[0][static_cast<size_t>(i)] = inputL[i];
        inputPaths[1][static_cast<size_t>(i)] =
          static_cast<iplug::sample>((static_cast<double>(inputL[i]) + static_cast<double>(inputR[i])) * 0.5);
        inputPaths[2][static_cast<size_t>(i)] = inputR[i];
      }
    }
    else
    {
      std::copy(inputL, inputL + frames, inputPaths[0].begin());
      std::copy(inputR, inputR + frames, inputPaths[1].begin());
    }

    if (layout.useCrossover)
    {
      for (int path = 0; path < activePaths; path++)
      {
        splitters[path].Process(inputPaths[path].data(), bandBuffers[0][path].data(), bandBuffers[1][path].data(),
                                bandBuffers[2][path].data(), frames);
      }
    }
    else if (ampMulti)
    {
      for (int block = 0; block < activeBlocks; block++)
      {
        std::copy(inputPaths[block].begin(), inputPaths[block].begin() + frames, bandBuffers[block][block].begin());
      }
    }
    else
    {
      for (int path = 0; path < activePaths; path++)
      {
        for (int block = 0; block < activeBlocks; block++)
        {
          std::copy(inputPaths[path].begin(), inputPaths[path].begin() + frames, bandBuffers[block][path].begin());
        }
      }
    }

    const auto processBand = [&](int block, int path) {
      iplug::sample* buffer = bandBuffers[block][path].data();

      ScaleBlock(buffer, frames, static_cast<iplug::sample>(DspUtils::DbToAmp(snapshot.driveDb[block])));

      if (hasModel[block])
      {
        modelChains[block][path].ProcessModel(buffer, frames);
        ScaleBlock(buffer, frames, static_cast<iplug::sample>(snapshot.namMatch ? snapshot.namGain[block] : 1.0));

        eqs[block][path].SetGains(snapshot.eqDb[block][0], snapshot.eqDb[block][1], snapshot.eqDb[block][2]);
        eqs[block][path].Process(buffer, frames);
      }

      if (postFilter)
        splitters[path].ProcessPostFilter(block, buffer, buffer, frames);

      ScaleBlock(buffer, frames,
                 static_cast<iplug::sample>(DspUtils::DbToAmp(snapshot.levelDb[block]) * blockTarget[block]));
    };

    if (ampMulti)
    {
      for (int block = 0; block < activeBlocks; block++)
        processBand(block, block);
    }
    else
    {
      for (int path = 0; path < activePaths; path++)
      {
        for (int block = 0; block < activeBlocks; block++)
          processBand(block, path);
      }
    }

    for (int path = 0; path < activePaths; path++)
    {
      std::fill(mix[path].begin(), mix[path].begin() + frames, iplug::sample(0));
      std::fill(dryPaths[path].begin(), dryPaths[path].begin() + frames, iplug::sample(0));

      for (int block = 0; block < activeBlocks; block++)
      {
        if (ampMulti && block != path)
          continue;

        auto& destination = snapshot.irBypass[block] ? dryPaths[path] : mix[path];

        for (int i = 0; i < frames; i++)
          destination[static_cast<size_t>(i)] += bandBuffers[block][path][static_cast<size_t>(i)];
      }
    }

    // Widening tap, immediately before the shared IRs like the audio path.
    for (int path = 0; path < activePaths; path++)
    {
      const double delaySamples = DspUtils::WidenDelaySamplesForPath(layout, snapshot.inputStereo, widenEnabled, path,
                                                                     snapshot.widenMs, sampleRate);

      if (delaySamples > 0.0)
      {
        widenWet[path].Process(mix[path].data(), frames, delaySamples);
        widenDry[path].Process(dryPaths[path].data(), frames, delaySamples);
      }
      else
      {
        widenWet[path].Write(mix[path].data(), frames);
        widenDry[path].Write(dryPaths[path].data(), frames);
      }
    }

    const sample irInGain = static_cast<sample>(DspUtils::DbToAmp(snapshot.irInDb));
    const sample irOutGain = static_cast<sample>(DspUtils::DbToAmp(snapshot.irOutDb));
    const double irSlotGain[kNumIRSlots] = {
      (snapshot.irMatch ? snapshot.irGain[0] : 1.0) * DspUtils::DbToAmp(snapshot.irSlotLevelDb[0]),
      (snapshot.irMatch ? snapshot.irGain[1] : 1.0) * DspUtils::DbToAmp(snapshot.irSlotLevelDb[1]),
    };

    for (int path = 0; path < activePaths; path++)
    {
      if (!anyIR)
        continue;

      ScaleBlock(mix[path].data(), frames, irInGain);

      bool processed[kNumIRSlots] = {false, false};

      for (int slot = 0; slot < kNumIRSlots; slot++)
      {
        if (!irLoaded[slot])
          continue;

        std::copy(mix[path].begin(), mix[path].begin() + frames, irScratch[slot][path].begin());
        irChains[slot][path].ProcessIR(irScratch[slot][path].data(), frames);

        const auto weights = DspUtils::IRMixWeightsForPath(layout, path, irLoaded[0], irLoaded[1],
                                                           snapshot.monoMixPercent, snapshot.leftMixPercent,
                                                           snapshot.rightMixPercent, snapshot.centerMixPercent);
        const double gain = irSlotGain[slot] * weights[static_cast<size_t>(slot)];

        for (int i = 0; i < frames; i++)
          irScratch[slot][path][static_cast<size_t>(i)] *= static_cast<iplug::sample>(gain);

        processed[slot] = true;
      }

      for (int i = 0; i < frames; i++)
      {
        sample sum = static_cast<sample>(0.0);

        for (int slot = 0; slot < kNumIRSlots; slot++)
        {
          if (processed[slot])
            sum += irScratch[slot][path][static_cast<size_t>(i)];
        }

        mix[path][static_cast<size_t>(i)] = sum;
      }

      ScaleBlock(mix[path].data(), frames, irOutGain);
    }

    // Bypassed blocks rejoin after the IR trims.
    for (int path = 0; path < activePaths; path++)
    {
      for (int i = 0; i < frames; i++)
        mix[path][static_cast<size_t>(i)] += dryPaths[path][static_cast<size_t>(i)];
    }

    // Fold to the final pair exactly like ProcessBlock's output stage, with
    // OUTPUT gain left at unity.
    if (!layout.ampMode || layout.ampCount == 1)
    {
      if (activePaths == 1)
      {
        for (int i = 0; i < frames; i++)
          outL[i] = outR[i] = mix[0][static_cast<size_t>(i)];
      }
      else if (snapshot.outputStereo)
      {
        for (int i = 0; i < frames; i++)
        {
          outL[i] = mix[0][static_cast<size_t>(i)];
          outR[i] = mix[1][static_cast<size_t>(i)];
        }
      }
      else
      {
        for (int i = 0; i < frames; i++)
        {
          const sample average = (mix[0][static_cast<size_t>(i)] + mix[1][static_cast<size_t>(i)]) *
                                 static_cast<sample>(0.5);
          outL[i] = outR[i] = average;
        }
      }
    }
    else if (layout.ampCount == 2)
    {
      for (int i = 0; i < frames; i++)
      {
        outL[i] = mix[0][static_cast<size_t>(i)];
        outR[i] = mix[1][static_cast<size_t>(i)];
      }
    }
    else
    {
      const sample centerGain = static_cast<sample>(DspUtils::CenterDownmixGain());

      for (int i = 0; i < frames; i++)
      {
        outL[i] = static_cast<sample>(mix[0][static_cast<size_t>(i)] + mix[1][static_cast<size_t>(i)] * centerGain);
        outR[i] = static_cast<sample>(mix[2][static_cast<size_t>(i)] + mix[1][static_cast<size_t>(i)] * centerGain);
      }
    }

    // The reverb is the last DSP stage, fed by the folded pair.
    if (hasReverb)
    {
      const double wetGain = (snapshot.reverbMatch ? snapshot.reverbGain : 1.0) *
                             DspUtils::DbToAmp(snapshot.reverbTrimDb) * DspUtils::DbToAmp(snapshot.reverbLevelDb);

      if (snapshot.reverbStereo)
      {
        std::copy(outL, outL + frames, reverbDry[0].begin());
        std::copy(outR, outR + frames, reverbDry[1].begin());

        for (int pass = 0; pass < 2; pass++)
        {
          reverbChains[pass].ProcessIRToStereo(pass == 0 ? reverbDry[0].data() : reverbDry[1].data(),
                                               reverbStereoWet[pass][0].data(), reverbStereoWet[pass][1].data(),
                                               frames);
        }

        ReverbMix::MixTrueStereoPasses(reverbStereoFilters, reverbStereoWet[0][0].data(),
                                       reverbStereoWet[0][1].data(), reverbStereoWet[1][0].data(),
                                       reverbStereoWet[1][1].data(), outL, outR, frames);
      }
      else
      {
        for (int ch = 0; ch < 2; ch++)
        {
          iplug::sample* wet = ch == 0 ? outL : outR;
          std::copy(wet, wet + frames, reverbDry[ch].begin());
          reverbChains[ch].ProcessIR(wet, frames);
          reverbMonoFilters[ch].Process(wet, frames);
        }
      }

      for (int ch = 0; ch < 2; ch++)
      {
        iplug::sample* wet = ch == 0 ? outL : outR;

        for (int i = 0; i < frames; i++)
          wet[i] = static_cast<sample>(static_cast<double>(reverbDry[ch][static_cast<size_t>(i)]) +
                                       static_cast<double>(wet[i]) * wetGain);
      }
    }
  };

  resetChain();

  // Render the chain once, long enough for the reverb tail when one is
  // loaded. The reference is scaled so its peak reaches the IN meter's -12
  // dBFS target: that reproduces material peaking in the meter's ideal band
  // without sampling live input, so the models run at the level such material
  // actually drives them to.
  const double referenceRmsDb =
    AutoLevel::ReferenceRmsForPeakDb(sampleRate, MeterMath::kTargetDb, true, snapshot.inputStereo);

  std::vector<iplug::sample> chainL;
  std::vector<iplug::sample> chainR;

  const AutoLevel::RenderStatus status =
    AutoLevel::RenderPinkStereoInputs(sampleRate, kMatchBlockSize,
                                      hasReverb ? ReverbNormalizer::kMaxTailSeconds : AutoLevel::kSweepTailSeconds,
                                      referenceRmsDb, true, processChain, isCancelled, chainL, chainR);

  if (status != AutoLevel::RenderStatus::Ok)
    return false;

  // Broadband power matching rather than gated loudness: the OUTPUT dial is
  // the meter-facing trim, and the plugin's own matches (NAM sweep, CAB
  // sweep) are RMS-based too. Comparing total response power against the
  // post-INPUT IN-meter reference lands the OUT meters back on the IN level -
  // "-12 dBFS in, -12 dBFS out" - while gated loudness would chase the
  // K-weighted spectral shaping of cabs and EQ instead.
  const auto reference = AutoLevel::MakeStereoReference(sampleRate, referenceRmsDb, true);
  const auto meterReference = AutoLevel::MakeInputMeterReference(reference, snapshot.inputStereo);

  double correctionDb = 0.0;

  if (!AutoLevel::PowerCorrectionDb(chainL, chainR, meterReference.first, meterReference.second, correctionDb))
  {
    error = "The chain's output level could not be measured";
    return false;
  }

  // The chain render includes its own decay tail, so its total energy is the
  // complete response to the reference block, exactly like the sweep-based
  // matches include theirs.
  outputDbOut = std::clamp(SnapToDialGrid(correctionDb), GainRange::kMinDb, GainRange::kMaxDb);
  return true;
}

void DropbearLoader::FlushAutoLevelResults()
{
  for (int slot = 0; slot < kNumAutoLevelSlots; slot++)
  {
    if (!mAutoLevelResultReady[slot].exchange(false, std::memory_order_acq_rel))
      continue;

    const double valueDb = mAutoLevelResultDb[slot].load(std::memory_order_acquire);

    // The FX-chain slot has no parameter: its gain lives on the chain itself.
    if (slot == kAutoSlotChainOut)
    {
      SetFxChainOutputGain(mAutoLevelChainScope, mAutoLevelChainBand, valueDb);
      continue;
    }

    const int paramIdx = AutoLevelParamForSlot(slot);

    // SetParameterValue skips no-op writes; only real moves mark the preset.
    if (std::fabs(GetParam(paramIdx)->Value() - valueDb) >= 1e-9)
    {
      SetParameterValue(paramIdx, valueDb);
      // SetParameterValue only informs the host, so the bound knob and its
      // value readout would keep drawing the old value. Push the new value
      // into every control tied to the parameter.
      SendParameterValueFromDelegate(paramIdx, valueDb, false);
      MarkPresetDirty();
    }
  }
}

void DropbearLoader::UpdateAutoLevelButtonStates()
{
  IGraphics* pGraphics = GetUI();

  if (pGraphics == nullptr)
    return;

  const bool ampMode = GetParam(kAmpModeEnabled)->Value() > 0.5;
  const int ampCount = std::clamp(static_cast<int>(std::lround(GetParam(kAmpCount)->Value())), 0, 2);
  const int splitMode = std::clamp(static_cast<int>(std::lround(GetParam(kSplitMode)->Value())), 0, 2);

  const bool anyIR = mSharedIRChains[0][0].GetStatus().hasIR || mSharedIRChains[1][0].GetStatus().hasIR;
  const bool hasReverb = mReverbIRChains[0].GetStatus().hasIR;

  for (int slot = 0; slot < kNumAutoLevelSlots; slot++)
  {
    auto* pButton = mAutoLevelButtons[slot];

    if (pButton == nullptr)
      continue;

    bool available = true;

    if (slot < kNumBands)
    {
      // The render uses the block's published match gain, so wait for its
      // own measurement to settle first.
      available = IsBlockActive(slot, ampMode, ampCount, splitMode) && !mMatchPending[slot].load();
    }
    else if (slot == kAutoSlotIROut)
    {
      available = anyIR && !mIRMatchPending[0].load() && !mIRMatchPending[1].load();
    }
    else if (slot == kAutoSlotReverbOut)
    {
      available = hasReverb && !mIRMatchPending[kReverbIRSlot].load();
    }
    else if (slot == kAutoSlotChainOut)
    {
      available = mFxChainPopup != nullptr && mFxBoard != nullptr && !mFxChainPopup->IsHidden();
    }
    else
    {
      // The whole-chain render folds in every published gain, so it waits for
      // all pending model/IR measurements.
      for (int b = 0; b < kNumBands && available; b++)
        available = !mMatchPending[b].load();

      for (int s = 0; s < kNumIRFiles && available; s++)
        available = !mIRMatchPending[s].load();
    }

    const bool pending = mAutoLevelPending[slot].load();

    pButton->SetDisabled(!available || pending);
    pButton->SetColor(pending ? kPrimaryAccentColor : kButtonOffColor);
  }
}

int DropbearLoader::AutoLevelParamForSlot(int slot) const
{
  if (slot >= 0 && slot < kNumBands)
    return kLevelParams[slot];

  if (slot == kAutoSlotIROut)
    return kSharedIROut;

  if (slot == kAutoSlotReverbOut)
    return kReverbLevelDb;

  // kAutoSlotChainOut is handled directly in FlushAutoLevelResults(); the
  // remaining slot is the master OUTPUT.
  return kOutputGain;
}
