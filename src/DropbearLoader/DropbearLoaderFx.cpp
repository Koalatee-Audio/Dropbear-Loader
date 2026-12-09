// FX-chain storage glue: maps the shared pedal-board popup to the chain group it edits and stages edits for the audio thread.

#include "DropbearLoader.h"

#include "ConvolutionIRLoader.h"
#include "FxChainGainControl.h"
#include "FxPedalBoardControl.h"
#include "FxPedalModel.h"
#include "UiControls.h"

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

const EffectChain* DropbearLoader::FxChainFor(FxChainScope scope, int band) const
{
  const int b = std::clamp(band, 0, kNumBands - 1);
  switch (scope)
  {
    case FxChainScope::GlobalPre: return &mGlobalPre[0];
    case FxChainScope::GlobalPost: return &mGlobalPost[0];
    case FxChainScope::BlockPre: return &mBlockPre[b][0];
    case FxChainScope::BlockPost: return &mBlockPost[b][0];
  }
  return &mBlockPost[0][0];
}

FxBoardCallbacks DropbearLoader::MakeFxBoardCallbacks(FxChainScope scope, int band)
{
  FxBoardCallbacks cb;
  cb.commit = [this, scope, band](const EffectChain& edited, bool structural) {
    ApplyFxChainEdit(scope, band, edited, structural);
  };
  cb.chooseIR = [this, scope, band](int nodeIndex, std::function<void(const char*)> onChosen) {
    ChooseConvolutionIR(scope, band, nodeIndex, onChosen);
  };
  cb.openAddEffect = [this](bool front) {
    if (mFxAddPopup) mFxAddPopup->Open(front);
  };
  return cb;
}

void DropbearLoader::ApplyFxChainEdit(FxChainScope scope, int band, const EffectChain& edited, bool structural)
{
  // Build a plain-data description on the UI thread. WAV decoding happens here
  // (never on the audio thread), then the edit is staged for the next block.
  FxPendingEdit pending;
  pending.scope = scope;
  pending.band = std::clamp(band, 0, kNumBands - 1);
  pending.enabled = edited.enabled;
  pending.outputGainDb = edited.outputGainDb;
  pending.nodes = edited.nodes;
  pending.structural = structural;

  const double sr = mSampleRate.load(std::memory_order_acquire);
  const size_t count = edited.nodes.size();
  pending.irSamples.resize(count);
  pending.irFrames.assign(count, 0);
  pending.irChannels.assign(count, 0);
  // IRs only need decoding when the runtime effects are rebuilt (structural)
  // or an IR path changed. Both are discrete user actions, not per-knob ticks.
  if (structural)
  {
    for (size_t i = 0; i < count; i++)
    {
      if (const auto* rp = std::get_if<ConvolutionReverbParams>(&edited.nodes[i].params))
        DecodeConvolutionIR(rp->irPath, sr, pending.irSamples[i], pending.irFrames[i], pending.irChannels[i]);
    }
  }

  {
    std::lock_guard<std::mutex> lock(mFxEditMutex);
    mFxEdit = std::move(pending);
  }
  mNeedsFxEdit.store(true, std::memory_order_release);

  MarkPresetDirty();
  if (mFxBoard) mFxBoard->SetDirty(false);
}

void DropbearLoader::SetFxChainOutputGain(FxChainScope scope, int band, double db)
{
  // Prefer the board's UI-owned description when the popup shows this chain,
  // so we never read a vector the audio thread may be assigning. A result that
  // arrives after the popup was retargeted uses the live chain for that scope.
  const bool matchesPopup = mFxBoard && scope == mFxChainScope && band == mFxChainBand;
  const EffectChain* src = matchesPopup ? &mFxBoard->View() : FxChainFor(scope, band);
  EffectChain edited;
  edited.enabled = src->enabled;
  edited.nodes = src->nodes;
  edited.outputGainDb = std::clamp(std::round(db * 10.0) / 10.0, -24.0, 24.0);
  ApplyFxChainEdit(scope, band, edited, false);
  if (matchesPopup)
    mFxBoard->SetOutputGain(edited.outputGainDb);
  if (mFxChainGainControl)
    mFxChainGainControl->SetDb(edited.outputGainDb);
}

void DropbearLoader::ApplyPendingFxEdit(double sr)
{
  FxPendingEdit pending;
  {
    std::lock_guard<std::mutex> lock(mFxEditMutex);
    pending = std::move(mFxEdit);
  }
  const int b = std::clamp(pending.band, 0, kNumBands - 1);

  const auto applyTo = [&](EffectChain& chain) {
    chain.enabled = pending.enabled;
    chain.outputGainDb = std::clamp(pending.outputGainDb, -24.0, 24.0);
    chain.nodes = pending.nodes;
    if (pending.structural)
    {
      chain.SyncNodesToRuntime(sr);
      for (size_t i = 0; i < chain.nodes.size(); i++)
      {
        auto* fx = dynamic_cast<ConvolutionReverbEffect*>(chain.EffectAt(i));
        if (fx == nullptr)
          continue;
        if (i < pending.irFrames.size() && pending.irFrames[i] > 0)
          fx->SetIR(pending.irSamples[i].data(), pending.irFrames[i], pending.irChannels[i]);
        else
          fx->SetIR(nullptr, 0, 0);
      }
    }
    else
    {
      chain.SyncParamsToRuntime();
    }
  };

  switch (pending.scope)
  {
    case FxChainScope::GlobalPre:
      for (int p = 0; p < kNumPaths; p++) applyTo(mGlobalPre[p]);
      break;
    case FxChainScope::GlobalPost:
      for (int p = 0; p < kNumPaths; p++) applyTo(mGlobalPost[p]);
      break;
    case FxChainScope::BlockPre:
      for (int p = 0; p < kNumPaths; p++) applyTo(mBlockPre[b][p]);
      break;
    case FxChainScope::BlockPost:
      for (int p = 0; p < kNumPaths; p++) applyTo(mBlockPost[b][p]);
      break;
  }

  // The preset dirty check may have run between staging this edit and applying
  // it (the pending description is overlaid while it waits, but the window is
  // not atomically closed there). Reconcile once the live chains hold it.
  mNeedsPresetUiUpdate.store(true, std::memory_order_release);
}

void DropbearLoader::ChooseConvolutionIR(FxChainScope scope, int band, int nodeIndex,
                                         const std::function<void(const char*)>& onChosen)
{
  IGraphics* pGraphics = GetUI();
  if (pGraphics == nullptr)
    return;

  WDL_String fileName;
  WDL_String initialDir;
  if (const EffectChain* chain = FxChainFor(scope, band))
  {
    if (nodeIndex >= 0 && nodeIndex < static_cast<int>(chain->nodes.size()))
    {
      if (const auto* rp = std::get_if<ConvolutionReverbParams>(&chain->nodes[static_cast<size_t>(nodeIndex)].params))
      {
        if (!rp->irPath.empty())
        {
          initialDir.Set(rp->irPath.c_str());
          initialDir.remove_filepart();
        }
      }
    }
  }

  pGraphics->PromptForFile(fileName, initialDir, EFileAction::Open, "wav",
    [this, onChosen](const WDL_String& chosenFile, const WDL_String&) {
      if (!mShuttingDown.load(std::memory_order_acquire) && chosenFile.GetLength() > 0)
        onChosen(chosenFile.Get());
      else
        onChosen("");
    });
}

void DropbearLoader::RefreshConvolutionIRs()
{
  // Used after a state restore / audio reset, where the runtime effects were
  // rebuilt on this (UI) thread by UnserializeState()/ResetAudioState().
  const double sr = mSampleRate.load(std::memory_order_acquire);
  if (sr <= 0.0)
    return;

  const auto refreshChain = [&](EffectChain& chain) {
    for (size_t i = 0; i < chain.nodes.size(); i++)
    {
      const auto* rp = std::get_if<ConvolutionReverbParams>(&chain.nodes[i].params);
      auto* fx = dynamic_cast<ConvolutionReverbEffect*>(chain.EffectAt(i));
      if (rp == nullptr || fx == nullptr)
        continue;
      std::vector<float> samples;
      int frames = 0;
      int channels = 0;
      if (DecodeConvolutionIR(rp->irPath, sr, samples, frames, channels) && frames > 0)
        fx->SetIR(samples.data(), frames, channels);
      else
        fx->SetIR(nullptr, 0, 0);
    }
  };

  for (int p = 0; p < kNumPaths; p++)
  {
    refreshChain(mGlobalPre[p]);
    refreshChain(mGlobalPost[p]);
  }
  for (int b = 0; b < 3; b++)
    for (int p = 0; p < kNumPaths; p++)
    {
      refreshChain(mBlockPre[b][p]);
      refreshChain(mBlockPost[b][p]);
    }
}
