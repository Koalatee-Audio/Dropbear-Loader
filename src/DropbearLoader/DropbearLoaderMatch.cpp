// MatchHost: shell services for the match controller (staging measured files
// into the audio graph, applying matched gains and failure recovery).
// Scheduling and the measured renders live in MatchController.

#include "DropbearLoader.h"

#include <string>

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
  // Model/IR jobs are rendered by MatchController; only the graph-wide renders
  // are handed back to the shell.
  switch (job.kind)
  {
    case MatchKind::AutoLevel: RunAutoLevelMatch(job); break;
    case MatchKind::Restore: RunRestore(job); break;
    case MatchKind::IR:
    case MatchKind::Model: break;
  }
}

// --- DSP handoff ------------------------------------------------------------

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

void DropbearLoader::ApplyModelMatchGain(int band, double gain)
{
  if (band < 0 || band >= kNumBands)
    return;

  for (int side = 0; side < kNumPaths; side++)
    mBands[band][side].SetMatchGain(gain);
}

void DropbearLoader::ApplyIRMatchGain(int slot, double gain)
{
  if (slot < 0 || slot >= kNumIRFiles)
    return;

  if (slot == kReverbIRSlot)
  {
    for (int side = 0; side < kNumPaths; side++)
      mReverbIRChains[side].SetMatchGain(gain);

    return;
  }

  for (int side = 0; side < kNumPaths; side++)
    mSharedIRChains[slot][side].SetMatchGain(gain);
}
