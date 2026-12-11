// FX-chain ownership glue: UI descriptions, the audio-thread command handoff
// and the pedal-board popup mapping.

#include "DropbearLoader.h"

#include "ConvolutionIRLoader.h"
#include "FxChainGainControl.h"
#include "FxPedalBoardControl.h"
#include "FxPedalModel.h"
#include "UiControls.h"

#include <algorithm>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace
{
struct DecodedIR
{
  std::vector<float> samples;
  int frames = 0;
  int channels = 0;
};

// Decodes an IR once per path/chain and caches it by path, so a structural edit
// or a full rebuild does not decode the same WAV three times per chain.
using IRCache = std::map<std::string, DecodedIR>;

void InstallIRs(EffectChain& chain, double sampleRate, IRCache& cache)
{
  for (size_t i = 0; i < chain.nodes.size(); i++)
  {
    const auto* rp = std::get_if<ConvolutionReverbParams>(&chain.nodes[i].params);
    if (rp == nullptr)
      continue;

    auto* fx = dynamic_cast<ConvolutionReverbEffect*>(chain.EffectAt(i));
    if (fx == nullptr)
      continue;

    auto [it, inserted] = cache.try_emplace(rp->irPath);
    if (inserted)
      DecodeConvolutionIR(rp->irPath, sampleRate, it->second.samples, it->second.frames, it->second.channels);

    const DecodedIR& ir = it->second;
    if (ir.frames > 0)
      fx->SetIR(ir.samples.data(), ir.frames, ir.channels);
    else
      fx->SetIR(nullptr, 0, 0);
  }
}
} // namespace

EffectChainDescription DropbearLoader::FxChainFor(FxChainScope scope, int band) const
{
  const int b = std::clamp(band, 0, kNumBands - 1);
  std::lock_guard<std::mutex> lock(mFxDescriptionMutex);

  switch (scope)
  {
    case FxChainScope::GlobalPre: return mFxDescriptions.globalPre[0];
    case FxChainScope::GlobalPost: return mFxDescriptions.globalPost[0];
    case FxChainScope::BlockPre: return mFxDescriptions.blockPre[b][0];
    case FxChainScope::BlockPost: return mFxDescriptions.blockPost[b][0];
  }
  return mFxDescriptions.blockPost[b][0];
}

EffectChainDescription& DropbearLoader::FxDescriptionLocked(FxChainScope scope, int band)
{
  const int b = std::clamp(band, 0, kNumBands - 1);

  switch (scope)
  {
    case FxChainScope::GlobalPre: return mFxDescriptions.globalPre[0];
    case FxChainScope::GlobalPost: return mFxDescriptions.globalPost[0];
    case FxChainScope::BlockPre: return mFxDescriptions.blockPre[b][0];
    case FxChainScope::BlockPost: return mFxDescriptions.blockPost[b][0];
  }
  return mFxDescriptions.blockPost[b][0];
}

EffectChain& DropbearLoader::FxRuntimeChain(FxChainScope scope, int band, int path)
{
  const int b = std::clamp(band, 0, kNumBands - 1);
  const int p = std::clamp(path, 0, kNumPaths - 1);

  switch (scope)
  {
    case FxChainScope::GlobalPre: return mGlobalPre[p];
    case FxChainScope::GlobalPost: return mGlobalPost[p];
    case FxChainScope::BlockPre: return mBlockPre[b][p];
    case FxChainScope::BlockPost: return mBlockPost[b][p];
  }
  return mBlockPost[b][p];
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
  const int b = std::clamp(band, 0, kNumBands - 1);

  {
    std::lock_guard<std::mutex> lock(mFxDescriptionMutex);

    switch (scope)
    {
      case FxChainScope::GlobalPre:
        for (int p = 0; p < kNumPaths; p++) mFxDescriptions.globalPre[p] = description;
        break;
      case FxChainScope::GlobalPost:
        for (int p = 0; p < kNumPaths; p++) mFxDescriptions.globalPost[p] = description;
        break;
      case FxChainScope::BlockPre:
        for (int p = 0; p < kNumPaths; p++) mFxDescriptions.blockPre[b][p] = description;
        break;
      case FxChainScope::BlockPost:
        for (int p = 0; p < kNumPaths; p++) mFxDescriptions.blockPost[b][p] = description;
        break;
    }

    mFxCommands.Push(std::move(command));
    mFxDescriptionGeneration++;
  }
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
    IRCache cache;

    for (int p = 0; p < kNumPaths; p++)
    {
      command->chains[p].SetDescription(edited);
      command->chains[p].Reset(sr);
      InstallIRs(command->chains[p], sr, cache);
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
  const int b = std::clamp(band, 0, kNumBands - 1);

  auto command = std::make_unique<FxCommand>();
  command->kind = FxCommand::Kind::EnabledEdit;
  command->scope = scope;
  command->band = b;

  bool enabled = false;
  {
    std::lock_guard<std::mutex> lock(mFxDescriptionMutex);
    EffectChainDescription& current = FxDescriptionLocked(scope, b);
    current.enabled = !current.enabled;
    enabled = current.enabled;
    command->enabled = enabled;
    mFxCommands.Push(std::move(command));
    mFxDescriptionGeneration++;
  }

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

// Audio thread: append to its private list, then hand over what the ring has
// room for. Anything left stays owned by the audio thread until next block.
void DropbearLoader::PushFxTrash(FxCommand* command)
{
  command->next = mFxTrashPending;
  mFxTrashPending = command;
  FlushFxTrash();
}

void DropbearLoader::FlushFxTrash()
{
  while (mFxTrashPending != nullptr)
  {
    FxCommand* node = mFxTrashPending;

    if (!mFxTrashRing.TryPush(std::move(node)))
      return;

    mFxTrashPending = node->next;
  }
}

void DropbearLoader::ApplyFxCommands()
{
  std::unique_ptr<FxCommand> command;

  while (mFxCommands.Pop(command))
  {
    ApplyFxCommand(*command);
    PushFxTrash(command.release());
  }

  // Retry anything the ring had no room for once it has drained a little.
  FlushFxTrash();
}

void DropbearLoader::ApplyFxCommand(FxCommand& command)
{
  switch (command.kind)
  {
    case FxCommand::Kind::EnabledEdit:
      for (int p = 0; p < kNumPaths; p++)
        FxRuntimeChain(command.scope, command.band, p).enabled = command.enabled;
      break;

    case FxCommand::Kind::ParamEdit:
      for (int p = 0; p < kNumPaths; p++)
      {
        EffectChain& chain = FxRuntimeChain(command.scope, command.band, p);
        chain.enabled = command.enabled;
        chain.outputGainDb = std::clamp(command.outputGainDb, -24.0, 24.0);
        std::swap(chain.nodes, command.nodes[p]);
        chain.SyncParamsToRuntime();
      }
      break;

    case FxCommand::Kind::StructuralEdit:
      for (int p = 0; p < kNumPaths; p++)
        std::swap(FxRuntimeChain(command.scope, command.band, p), command.chains[p]);
      break;

    case FxCommand::Kind::ReplaceAll:
      if (command.all)
      {
        FxRuntimeSet& set = *command.all;
        for (int p = 0; p < kNumPaths; p++)
        {
          std::swap(mGlobalPre[p], set.globalPre[p]);
          std::swap(mGlobalPost[p], set.globalPost[p]);
        }
        for (int b = 0; b < kNumBands; b++)
          for (int p = 0; p < kNumPaths; p++)
          {
            std::swap(mBlockPre[b][p], set.blockPre[b][p]);
            std::swap(mBlockPost[b][p], set.blockPost[b][p]);
          }
      }
      break;
  }
}

void DropbearLoader::DrainFxTrash()
{
  FxCommand* trash = nullptr;

  while (mFxTrashRing.TryPop(trash))
  {
    delete trash;
    trash = nullptr;
  }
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
    mNeedsFxBoardRebind.store(true, std::memory_order_release);
  };

  OpenLibraryPicker(
    false, true, true, "SELECT IR",
    [applyPath](const std::string& path) { applyPath(path.c_str()); },
    [this, pGraphics, initialDir, applyPath]() {
      WDL_String fileName;
      WDL_String dir;
      dir.Set(initialDir.Get());
      pGraphics->PromptForFile(fileName, dir, EFileAction::Open, "wav",
                               [this, applyPath](const WDL_String& chosenFile, const WDL_String&) {
                                 if (chosenFile.GetLength() > 0)
                                 {
                                   if (mLibraryPopup)
                                     mLibraryPopup->Hide(true);
                                   applyPath(chosenFile.Get());
                                 }
                               });
    });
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
  if (mSampleRate.load(std::memory_order_acquire) <= 0.0)
    return;

  // Retry until the built set matches the published descriptions: a host
  // restore may update them while the (slow) runtime build runs.
  for (;;)
  {
    FxChainSet descriptions;
    std::uint64_t generation = 0;

    {
      std::lock_guard<std::mutex> lock(mFxDescriptionMutex);
      descriptions = mFxDescriptions;
      generation = mFxDescriptionGeneration;
    }

    auto set = BuildFxRuntime(descriptions);

    auto command = std::make_unique<FxCommand>();
    command->kind = FxCommand::Kind::ReplaceAll;
    command->all = std::move(set);

    {
      std::lock_guard<std::mutex> lock(mFxDescriptionMutex);
      if (generation == mFxDescriptionGeneration)
      {
        mFxCommands.Push(std::move(command));
        return;
      }
    }
  }
}

std::unique_ptr<FxRuntimeSet> DropbearLoader::BuildFxRuntime(const FxChainSet& descriptions) const
{
  const double sr = mSampleRate.load(std::memory_order_acquire);
  auto set = std::make_unique<FxRuntimeSet>();
  IRCache cache;

  const auto build = [&](EffectChain& chain, const EffectChainDescription& description) {
    chain.SetDescription(description);
    chain.Reset(sr);
    InstallIRs(chain, sr, cache);
  };

  for (int p = 0; p < kNumPaths; p++)
  {
    build(set->globalPre[p], descriptions.globalPre[p]);
    build(set->globalPost[p], descriptions.globalPost[p]);
  }

  for (int b = 0; b < kNumBands; b++)
    for (int p = 0; p < kNumPaths; p++)
    {
      build(set->blockPre[b][p], descriptions.blockPre[b][p]);
      build(set->blockPost[b][p], descriptions.blockPost[b][p]);
    }

  return set;
}
