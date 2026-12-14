// State (de)serialization: host chunks and named presets share the same
// DBLR payload written by StateFormat.

#include "DropbearLoader.h"

#include "LibraryIndex.h"
#include "StateFormat.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <mutex>
#include <string>
#include <unordered_set>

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
    std::lock_guard<std::mutex> lock(mFx.mFxDescriptionMutex);
    chains = mFx.mFxDescriptions;
  }

  // Content identity for every referenced file the library knows about. This is
  // appended as an optional section: older builds ignore it and use the paths.
  StateFormat::PathHashMap pathHashes;
  const auto librarySnapshot = LibrarySnapshot();
  std::unordered_set<std::string> hashedPaths;

  const auto addHash = [&pathHashes, &hashedPaths, &librarySnapshot](const std::string& path) {
    if (path.empty() || !hashedPaths.insert(path).second)
      return;

    const LibraryItem* item = librarySnapshot->FindByPath(LibraryLocation::PathFromUtf8(path));

    if (item == nullptr)
      return;

    StateFormat::ContentHash hash{};

    if (Sha256::FromHex(item->hash, hash))
      pathHashes.emplace_back(path, hash);
  };

  for (const auto& path : modelPaths)
    addHash(path);

  for (const auto& path : irPaths)
    addHash(path);

  const auto addChainHashes = [&addHash](const EffectChainDescription& chain) {
    for (const auto& node : chain.nodes)
    {
      if (const auto* rp = std::get_if<ConvolutionReverbParams>(&node.params))
        addHash(rp->irPath);
    }
  };

  for (int path = 0; path < kNumPaths; path++)
  {
    addChainHashes(chains.globalPre[path]);
    addChainHashes(chains.globalPost[path]);
  }

  for (int b = 0; b < kNumBands; b++)
  {
    for (int path = 0; path < kNumPaths; path++)
    {
      addChainHashes(chains.blockPre[b][path]);
      addChainHashes(chains.blockPost[b][path]);
    }
  }

  return StateFormat::WriteState(chunk, values.data(), modelPaths, irPaths, chains, pathHashes);
}

int DropbearLoader::UnserializeState(const IByteChunk& chunk, int startPos)
{
  IByteChunk mutableChunk;
  mutableChunk.PutBytes(chunk.GetData(), chunk.Size());
  std::array<double, StateFormat::kNumParams> values{};
  std::array<std::string, StateFormat::kNumModelPaths> modelPaths;
  std::array<std::string, StateFormat::kNumIRPaths> irPaths;
  StateFormat::ChainSet chains;
  StateFormat::PathHashMap pathHashes;
  const int endPos =
    StateFormat::ReadState(mutableChunk, startPos, values.data(), modelPaths, irPaths, chains, &pathHashes);

  if (endPos < 0)
    return -1;

  // Content-hash fallback: a preset from another machine keeps its absolute
  // paths, so resolve missing files against the local library before they are
  // published. An existing path always wins.
  std::map<std::string, StateFormat::ContentHash> hashByPath;

  for (const auto& entry : pathHashes)
    hashByPath.emplace(entry.first, entry.second);

  const auto resolvePath = [this, &hashByPath](std::string& path) {
    const auto it = hashByPath.find(path);

    if (it != hashByPath.end())
      path = ResolveLibraryPath(path, it->second);
  };

  for (auto& path : modelPaths)
    resolvePath(path);

  for (auto& path : irPaths)
    resolvePath(path);

  const auto resolveChain = [&resolvePath](EffectChainDescription& chain) {
    for (auto& node : chain.nodes)
    {
      if (auto* rp = std::get_if<ConvolutionReverbParams>(&node.params))
        resolvePath(rp->irPath);
    }
  };

  for (int path = 0; path < kNumPaths; path++)
  {
    resolveChain(chains.globalPre[path]);
    resolveChain(chains.globalPost[path]);
  }

  for (int b = 0; b < kNumBands; b++)
  {
    for (int path = 0; path < kNumPaths; path++)
    {
      resolveChain(chains.blockPre[b][path]);
      resolveChain(chains.blockPost[b][path]);
    }
  }

  const PresetDirtySuppression suppress(*this);

  for (int i = 0; i < StateFormat::kNumParams; i++)
    GetParam(i)->Set(values[static_cast<size_t>(i)]);

  // Hand the restored chain set to the audio thread instead of mutating live
  // chains from this (possibly non-audio) thread. The mirror update is plain
  // data; the expensive runtime build (effect construction + IR decode) runs on
  // the match worker.
  {
    std::lock_guard<std::mutex> lock(mFx.mFxDescriptionMutex);
    mFx.mFxDescriptions = chains;
    mFx.mFxDescriptionGeneration++;
  }
  mFx.mNeedsFxBoardRebind.store(true, std::memory_order_release);

  // Advertise the restored paths immediately (plain strings) so the preset
  // baseline and UI agree even though the DSP loads on the worker. The old
  // paths stay in mPrevious* for failure recovery.
  MatchJob restoreJob;
  restoreJob.kind = MatchKind::Restore;

  {
    std::lock_guard<std::mutex> lock(mPathMutex);

    for (int b = 0; b < kNumBands; b++)
    {
      mPreviousModelPath[b].Set(mModelPaths[b].Get());
      mPreviousModelCounter[b] = mModelLoadCounter[b];
      mModelPaths[b].Set(modelPaths[static_cast<size_t>(b)].c_str());
      ++mModelLoadCounter[b];
      restoreJob.restoreModelPaths[static_cast<size_t>(b)] = modelPaths[static_cast<size_t>(b)];
      restoreJob.restoreModelCounters[static_cast<size_t>(b)] = mModelLoadCounter[b];
    }

    for (int f = 0; f < kNumIRFiles; f++)
    {
      mPreviousIRPath[f].Set(mSharedIRPaths[f].Get());
      mPreviousIRCounter[f] = mIRLoadCounter[f];
      mSharedIRPaths[f].Set(irPaths[static_cast<size_t>(f)].c_str());
      ++mIRLoadCounter[f];
      restoreJob.restoreIRPaths[static_cast<size_t>(f)] = irPaths[static_cast<size_t>(f)];
      restoreJob.restoreIRCounters[static_cast<size_t>(f)] = mIRLoadCounter[f];
    }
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

  mNeedsLabelUpdate.store(true);

  // Queue the file loads only now that parameter changes have settled: the
  // worker reads them while staging models and IRs.
  if (!mShuttingDown.load(std::memory_order_acquire))
  {
    {
      std::lock_guard<std::mutex> lock(mMatchThreadMutex);
      // A restore supersedes any queued match for the old files.
      mMatchThreadQueue.clear();
      mMatchThreadQueue.push_back(std::move(restoreJob));
    }
    mMatchThreadCv.notify_one();
  }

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
