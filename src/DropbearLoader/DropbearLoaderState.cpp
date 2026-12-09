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

  // Copy only the serializable description, not the runtime DSP instances:
  // EffectChain's copy assignment would rebuild effects (an allocation) on
  // whichever thread the host calls SerializeState() from.
  StateFormat::ChainSet chains;
  const auto copyDescription = [](EffectChain& dst, const EffectChain& src) {
    dst.enabled = src.enabled;
    dst.outputGainDb = src.outputGainDb;
    dst.nodes = src.nodes;
  };
  for (int path = 0; path < 3; path++)
  {
    copyDescription(chains.globalPre[path], mGlobalPre[path]);
    copyDescription(chains.globalPost[path], mGlobalPost[path]);
  }
  for (int b = 0; b < 3; b++)
    for (int path = 0; path < 3; path++)
    {
      copyDescription(chains.blockPre[b][path], mBlockPre[b][path]);
      copyDescription(chains.blockPost[b][path], mBlockPost[b][path]);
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

  // apply chains (each path owns independent DSP instances)
  const double sr = mSampleRate.load(std::memory_order_acquire);
  const auto applyDescription = [&](EffectChain& dst, const EffectChain& src) {
    dst.enabled = src.enabled;
    dst.outputGainDb = src.outputGainDb;
    dst.nodes = src.nodes;
    dst.SyncNodesToRuntime(sr);
  };
  for (int path = 0; path < 3; path++)
  {
    applyDescription(mGlobalPre[path], chains.globalPre[path]);
    applyDescription(mGlobalPost[path], chains.globalPost[path]);
  }
  for (int b = 0; b < 3; b++)
    for (int path = 0; path < 3; path++)
    {
      applyDescription(mBlockPre[b][path], chains.blockPre[b][path]);
      applyDescription(mBlockPost[b][path], chains.blockPost[b][path]);
    }

  mNeedsConvolutionIRRefresh.store(true, std::memory_order_release);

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
