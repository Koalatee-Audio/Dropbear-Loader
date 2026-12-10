// State (de)serialization: host chunks and named presets share the same
// DBLR payload written by StateFormat.

#include "DropbearLoader.h"

#include "StateFormat.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <string>

bool DropbearLoader::SerializeState(IByteChunk& chunk) const
{
  return WriteState(chunk);
}

bool DropbearLoader::SerializePresetState(IByteChunk& chunk, const std::string& /* folder */,
                                       const std::string& /* name */) const
{
  // Preset identity comes from the file path, not from the state chunk.
  return WriteState(chunk);
}

bool DropbearLoader::WriteState(IByteChunk& chunk) const
{
  std::array<double, StateFormat::kNumParams> values{};
  for (int i = 0; i < StateFormat::kNumParams; i++)
    values[static_cast<size_t>(i)] = GetParam(i)->Value();

  std::array<std::string, StateFormat::kNumModelPaths> modelPaths;
  std::array<std::string, StateFormat::kNumIRPaths> irPaths;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);

    for (int b = 0; b < kNumBands; b++)
      modelPaths[static_cast<size_t>(b)] = mModelPaths[b].Get() != nullptr ? mModelPaths[b].Get() : "";

    for (int slot = 0; slot < kNumIRFiles; slot++)
      irPaths[static_cast<size_t>(slot)] = mSharedIRPaths[slot].Get() != nullptr ? mSharedIRPaths[slot].Get() : "";
  }

  // Serialize the UI-owned descriptions, never the audio-owned runtime chains:
  // the audio thread may be swapping those at any moment.
  StateFormat::ChainSet chains;
  {
    std::lock_guard<std::mutex> lock(mFxDescriptionMutex);
    chains = mFxDescriptions;
  }

  return StateFormat::WriteState(chunk, values.data(), modelPaths, irPaths, chains);
}

int DropbearLoader::UnserializeState(const IByteChunk& chunk, int startPos)
{
  IByteChunk mutableChunk;
  mutableChunk.PutBytes(chunk.GetData(), chunk.Size());
  std::array<double, StateFormat::kNumParams> values{};
  std::array<std::string, StateFormat::kNumModelPaths> modelPaths;
  std::array<std::string, StateFormat::kNumIRPaths> irPaths;
  StateFormat::ChainSet chains;
  const int endPos = StateFormat::ReadState(mutableChunk, startPos, values.data(), modelPaths, irPaths, chains);

  if (endPos < 0)
    return -1;

  const PresetDirtySuppression suppress(*this);

  for (int i = 0; i < StateFormat::kNumParams; i++)
    GetParam(i)->Set(values[static_cast<size_t>(i)]);

  // Hand the restored chain set to the audio thread instead of mutating live
  // chains from this (possibly non-audio) thread. The mirror update is plain
  // data; the expensive runtime build (effect construction + IR decode) runs on
  // the match worker.
  {
    std::lock_guard<std::mutex> lock(mFxDescriptionMutex);
    mFxDescriptions = chains;
    mFxDescriptionGeneration++;
  }
  mNeedsFxBoardRebind.store(true, std::memory_order_release);

  if (!mShuttingDown.load(std::memory_order_acquire))
  {
    {
      std::lock_guard<std::mutex> lock(mMatchThreadMutex);
      MatchJob job;
      job.kind = MatchKind::Restore;
      mMatchThreadQueue.push_back(std::move(job));
    }
    mMatchThreadCv.notify_one();
  }

  const bool ampMode = GetParam(kAmpModeEnabled)->Value() > 0.5;
  const int ampCount = std::clamp(static_cast<int>(std::lround(GetParam(kAmpCount)->Value())), 0, 2);
  const bool inputStereo = GetParam(kInputStereoMode)->Value() > 0.5;
  bool outputStereo = GetParam(kOutputStereoMode)->Value() > 0.5;

  mOutputLockedByAmpMode = DspUtils::EnforceAmpModeRoutingInvariant(ampMode, ampCount, outputStereo);
  if (mOutputLockedByAmpMode)
    SetParameterValue(kOutputStereoMode, 1.0);
  mOutputLockedByInputStereo = DspUtils::EnforceStereoRoutingInvariant(inputStereo, outputStereo);
  if (mOutputLockedByInputStereo)
    SetParameterValue(kOutputStereoMode, 1.0);
  ApplyAmpMixDefaultsIfNeeded();

  OnParamReset(kPresetRecall);
  mNeedsRoutingReset.store(true, std::memory_order_release);

  for (int b = 0; b < kNumBands; b++)
  {
    ClearModel(b);
    const std::string& pathm = modelPaths[static_cast<size_t>(b)];
    if (!pathm.empty())
      StageFile(b, pathm.c_str());
  }

  for (int slot = 0; slot < kNumIRFiles; slot++)
  {
    const std::string& pathir = irPaths[static_cast<size_t>(slot)];
    if (slot < kNumIRSlots)
    {
      ClearSharedIR(slot);
      if (!pathir.empty())
        StageSharedIR(slot, pathir.c_str());
    }
    else
    {
      ClearReverbIR();
      if (!pathir.empty())
        StageReverbIR(pathir.c_str());
    }
  }

  mNeedsLabelUpdate.store(true);

  {
    std::lock_guard<std::mutex> lock(mPresetStateMutex);
    mPresetFolder.clear();
    mPresetName.clear();
    mPresetBrowserFolder.clear();
  }

  SetPresetBaseline();
  mNeedsPresetUiUpdate.store(true, std::memory_order_release);

  return endPos;
}
