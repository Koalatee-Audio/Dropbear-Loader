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

void DropbearLoader::ApplyFxChainEdit(FxChainScope scope, int band, const EffectChainDescription& edited,
                                      bool structural)
{
  // The controller builds the command (WAV decoding and effect construction
  // included); this thread never hands raw work to the audio callback.
  mFx.ApplyEdit(scope, band, edited, structural, mSampleRate.load(std::memory_order_acquire));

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
  const std::string directory = mFx.ConvolutionIRDirectory(scope, b, nodeIndex);
  initialDir.Set(directory.c_str());

  // The plugin owns the result. The board that asked for the dialog may be
  // destroyed by an editor rebuild while the modal dialog is open, so nothing
  // here captures it; the board is rebound from the mirror instead.
  const auto applyPath = [this, scope, b, nodeIndex](const char* path) {
    if (path == nullptr || mShuttingDown.load(std::memory_order_acquire))
      return;

    EffectChainDescription edited;

    if (!mFx.BuildConvolutionIREdit(scope, b, nodeIndex, path, edited))
      return;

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
