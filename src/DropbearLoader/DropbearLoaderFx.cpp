// FX-chain ownership glue: UI descriptions, the audio-thread command handoff
// and the pedal-board popup mapping.

#include "DropbearLoader.h"

#include "FxChainGainControl.h"
#include "FxPedalBoardControl.h"
#include "FxPedalModel.h"
#include "UiControls.h"

#include <algorithm>
#include <functional>
#include <string>
#include <utility>
#include <vector>



EffectChainDescription DropbearLoader::FxChainFor(FxChainScope scope, int band) const
{
  return mFx.Description(scope, band);
}

EffectChainDescription& DropbearLoader::FxDescriptionLocked(FxChainScope scope, int band)
{
  return mFx.DescriptionLocked(scope, band);
}

EffectChain& DropbearLoader::FxRuntimeChain(FxChainScope scope, int band, int path)
{
  return mFx.RuntimeChain(scope, band, path);
}

FxBoardCallbacks DropbearLoader::MakeFxBoardCallbacks(FxChainScope scope, int band)
{
  FxBoardCallbacks cb;
  cb.commit = [this, scope, band](const EffectChainDescription& edited, bool structural) {
    ApplyFxChainEdit(scope, band, edited, structural);
  };
  cb.chooseIR = [this, scope, band](int nodeIndex) {
    ChooseConvolutionIR(scope, band, nodeIndex);
  };
  cb.openAddEffect = [this](bool front) {
    if (mFxAddPopup) mFxAddPopup->Open(front);
  };
  return cb;
}

void DropbearLoader::CommitFxCommand(FxChainScope scope, int band, const EffectChainDescription& description,
                                     std::unique_ptr<FxCommand> command)
{
  mFx.Commit(scope, band, description, std::move(command));
}

void DropbearLoader::ApplyFxChainEdit(FxChainScope scope, int band, const EffectChainDescription& edited,
                                      bool structural)
{
  // Build everything the audio thread needs on this thread: WAV decoding and
  // effect construction never happen in the callback.
  const int b = std::clamp(band, 0, kNumBands - 1);
  const double sr = mSampleRate.load(std::memory_order_acquire);

  auto command = std::make_unique<FxCommand>();
  command->scope = scope;
  command->band = b;
  command->enabled = edited.enabled;
  command->outputGainDb = std::clamp(edited.outputGainDb, -24.0, 24.0);

  if (structural)
  {
    command->kind = FxCommand::Kind::StructuralEdit;
    FxChainDetail::IRCache cache;

    for (int p = 0; p < kNumPaths; p++)
    {
      command->chains[p].SetDescription(edited);
      command->chains[p].Reset(sr);
      FxChainDetail::InstallIRs(command->chains[p], sr, cache);
    }
  }
  else
  {
    command->kind = FxCommand::Kind::ParamEdit;

    // One description per path: applying swaps each path's nodes into the
    // command, so a single shared vector would only reach the first path.
    for (int p = 0; p < kNumPaths; p++)
      command->nodes[p] = edited.nodes;
  }

  CommitFxCommand(scope, b, edited, std::move(command));

  MarkPresetDirty();
  if (mFxBoard) mFxBoard->SetDirty(false);
}

bool DropbearLoader::ToggleFxChainEnabled(FxChainScope scope, int band)
{
  const bool enabled = mFx.ToggleEnabled(scope, band);
  MarkPresetDirty();
  return enabled;
}

void DropbearLoader::SetFxChainOutputGain(FxChainScope scope, int band, double db)
{
  // Prefer the board's UI-owned description when the popup shows this chain.
  const bool matchesPopup = mFxBoard && scope == mFxChainScope && band == mFxChainBand;
  EffectChainDescription edited = matchesPopup ? mFxBoard->View() : FxChainFor(scope, band);
  edited.outputGainDb = std::clamp(std::round(db * 10.0) / 10.0, -24.0, 24.0);
  ApplyFxChainEdit(scope, band, edited, false);
  if (matchesPopup)
    mFxBoard->SetOutputGain(edited.outputGainDb);
  if (mFxChainGainControl)
    mFxChainGainControl->SetDb(edited.outputGainDb);
}

void DropbearLoader::PushFxTrash(FxCommand* command)
{
  mFx.PushTrash(command);
}

void DropbearLoader::FlushFxTrash()
{
  mFx.FlushTrash();
}

void DropbearLoader::ApplyFxCommands()
{
  mFx.ApplyCommands();
}

void DropbearLoader::DrainFxTrash()
{
  mFx.DrainTrash();
}

void DropbearLoader::ChooseConvolutionIR(FxChainScope scope, int band, int nodeIndex)
{
  IGraphics* pGraphics = GetUI();
  if (pGraphics == nullptr)
    return;

  const int b = std::clamp(band, 0, kNumBands - 1);
  WDL_String initialDir;
  const EffectChainDescription chain = FxChainFor(scope, b);
  if (nodeIndex >= 0 && nodeIndex < static_cast<int>(chain.nodes.size()))
  {
    if (const auto* rp = std::get_if<ConvolutionReverbParams>(&chain.nodes[static_cast<size_t>(nodeIndex)].params))
    {
      if (!rp->irPath.empty())
      {
        initialDir.Set(rp->irPath.c_str());
        initialDir.remove_filepart();
      }
    }
  }

  // The plugin owns the result. The board that asked for the dialog may be
  // destroyed by an editor rebuild while the modal dialog is open, so nothing
  // here captures it; the board is rebound from the mirror instead.
  const auto applyPath = [this, scope, b, nodeIndex](const char* path) {
    if (path == nullptr || mShuttingDown.load(std::memory_order_acquire))
      return;

    EffectChainDescription edited = FxChainFor(scope, b);
    if (nodeIndex < 0 || nodeIndex >= static_cast<int>(edited.nodes.size()))
      return;

    auto* rp = std::get_if<ConvolutionReverbParams>(&edited.nodes[static_cast<size_t>(nodeIndex)].params);
    if (rp == nullptr)
      return;

    rp->irPath = path;
    ApplyFxChainEdit(scope, b, edited, true);
    mFx.mNeedsFxBoardRebind.store(true, std::memory_order_release);
  };

  OpenLibraryOrBrowse(false, true, true, "SELECT IR", initialDir, applyPath);
}

void DropbearLoader::RefreshConvolutionIRs()
{
  // The runtime was reset on the audio thread (routing change) and lost its
  // decoded IRs. Rebuild the whole runtime from the UI descriptions, with IRs,
  // and hand it over; the audio thread swaps it in. Never touch the live
  // effects from here.
  RebuildFxRuntimeFromDescriptions();
}

void DropbearLoader::RebuildFxRuntimeFromDescriptions()
{
  mFx.RebuildFromDescriptions(mSampleRate.load(std::memory_order_acquire));
}

std::unique_ptr<FxRuntimeSet> DropbearLoader::BuildFxRuntime(const FxChainSet& descriptions) const
{
  return mFx.BuildRuntime(descriptions, mSampleRate.load(std::memory_order_acquire));
}
