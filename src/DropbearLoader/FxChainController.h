#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "ConvolutionIRLoader.h"
#include "DropbearConstants.h"
#include "EffectChain.h"
#include "FxHandoff.h"

namespace FxChainDetail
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

inline void InstallIRs(EffectChain& chain, double sampleRate, IRCache& cache)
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
} // namespace FxChainDetail

// Identifies which chain group the FX pedal editor is showing.
enum class FxChainScope
{
  GlobalPre,
  GlobalPost,
  BlockPre,
  BlockPost
};

/**
 * FX-owned state: the UI description mirror, the handoff structures that carry
 * edits to the audio thread and retired DSP back, and the audio-thread runtime
 * graph. Held by the plugin shell as a named member so the shell only
 * orchestrates.
 */
struct FxChainController
{
  // FX thread handoff. The UI (and host state restore) build plain
  // descriptions or fully prepared runtime chains and push them here; the
  // audio thread consumes them at block start and never allocates, locks or
  // destroys DSP. Retired objects go to the trash stack, drained on the UI
  // thread in OnIdle().
  struct FxCommand
  {
    enum class Kind
    {
      EnabledEdit,    // flip a chain on/off, no rebuild
      ParamEdit,      // knob/footswitch tweak, parameter refresh only
      StructuralEdit, // add/remove/reorder/IR: replacement runtime chains
      ReplaceAll,     // preset/host restore: whole runtime set
    };

    Kind kind = Kind::EnabledEdit;
    FxChainScope scope = FxChainScope::BlockPost;
    int band = 0;
    bool enabled = false;
    double outputGainDb = 0.0;
    // ParamEdit: one description per path (the swap hands the old nodes back).
    std::vector<EffectNode> nodes[Dropbear::kNumPaths];
    // StructuralEdit: prepared runtime chains, already reset and IR-loaded.
    EffectChain chains[Dropbear::kNumPaths];
    // ReplaceAll: prepared runtime set for all 24 chains.
    std::unique_ptr<FxRuntimeSet> all;

    FxCommand* next = nullptr; // intrusive stack link
  };

  StagedQueue<std::unique_ptr<FxCommand>, 256> mFxCommands;
  // Retired DSP crosses back to the UI through a SPSC ring; the audio thread
  // keeps anything that does not fit on its private pending list.
  SpscRing<FxCommand*, 256> mFxTrashRing;
  FxCommand* mFxTrashPending = nullptr; // audio thread only

  // UI-owned chain descriptions. The audio thread never reads these; it owns
  // the runtime graph in mRuntime instead.
  mutable std::mutex mFxDescriptionMutex;
  FxChainSet mFxDescriptions;
  // Bumped on every description change under mFxDescriptionMutex, so a slow
  // runtime rebuild can detect that it raced a newer edit.
  std::uint64_t mFxDescriptionGeneration = 0;
  // Set from the audio thread / state load; serviced on the UI thread in
  // OnIdle() because decoding WAV IRs is not realtime-safe.
  std::atomic<bool> mNeedsConvolutionIRRefresh{false};
  // A preset/host restore replaced the chain descriptions; the pedal board (if
  // open) must be rebound on the UI thread instead of committing its old copy.
  std::atomic<bool> mNeedsFxBoardRebind{false};

  // Audio-thread-owned runtime graph, rebuilt from the descriptions.
  FxRuntimeSet mRuntime;

  // --- description mirror (UI thread) -------------------------------------

  EffectChainDescription Description(FxChainScope scope, int band) const
  {
    const int b = std::clamp(band, 0, Dropbear::kNumBands - 1);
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

  // Requires mFxDescriptionMutex to be held by the caller.
  EffectChainDescription& DescriptionLocked(FxChainScope scope, int band)
  {
    const int b = std::clamp(band, 0, Dropbear::kNumBands - 1);

    switch (scope)
    {
      case FxChainScope::GlobalPre: return mFxDescriptions.globalPre[0];
      case FxChainScope::GlobalPost: return mFxDescriptions.globalPost[0];
      case FxChainScope::BlockPre: return mFxDescriptions.blockPre[b][0];
      case FxChainScope::BlockPost: return mFxDescriptions.blockPost[b][0];
    }
    return mFxDescriptions.blockPost[b][0];
  }

  // Producer side: stores the new UI description and hands the matching
  // command to the audio thread under one lock, so description and command
  // order always agree.
  void Commit(FxChainScope scope, int band, const EffectChainDescription& description,
              std::unique_ptr<FxCommand> command)
  {
    const int b = std::clamp(band, 0, Dropbear::kNumBands - 1);

    {
      std::lock_guard<std::mutex> lock(mFxDescriptionMutex);

      switch (scope)
      {
        case FxChainScope::GlobalPre:
          for (int p = 0; p < Dropbear::kNumPaths; p++) mFxDescriptions.globalPre[p] = description;
          break;
        case FxChainScope::GlobalPost:
          for (int p = 0; p < Dropbear::kNumPaths; p++) mFxDescriptions.globalPost[p] = description;
          break;
        case FxChainScope::BlockPre:
          for (int p = 0; p < Dropbear::kNumPaths; p++) mFxDescriptions.blockPre[b][p] = description;
          break;
        case FxChainScope::BlockPost:
          for (int p = 0; p < Dropbear::kNumPaths; p++) mFxDescriptions.blockPost[b][p] = description;
          break;
      }

      mFxCommands.Push(std::move(command));
      mFxDescriptionGeneration++;
    }
  }

  /** Flips a chain's enable flag; returns the new value. */
  bool ToggleEnabled(FxChainScope scope, int band)
  {
    const int b = std::clamp(band, 0, Dropbear::kNumBands - 1);

    auto command = std::make_unique<FxCommand>();
    command->kind = FxCommand::Kind::EnabledEdit;
    command->scope = scope;
    command->band = b;

    bool enabled = false;
    {
      std::lock_guard<std::mutex> lock(mFxDescriptionMutex);
      EffectChainDescription& current = DescriptionLocked(scope, b);
      current.enabled = !current.enabled;
      enabled = current.enabled;
      command->enabled = enabled;
      mFxCommands.Push(std::move(command));
      mFxDescriptionGeneration++;
    }

    return enabled;
  }

  // --- edit preparation (UI thread) ---------------------------------------

  /**
   * Builds the command an edited description needs - prepared runtime chains
   * for a structural edit, per-path node copies otherwise - and commits it with
   * the description under one lock. WAV decoding and effect construction stay
   * on this thread, never in the audio callback.
   */
  void ApplyEdit(FxChainScope scope, int band, const EffectChainDescription& edited, bool structural,
                 double sampleRate)
  {
    const int b = std::clamp(band, 0, Dropbear::kNumBands - 1);

    auto command = std::make_unique<FxCommand>();
    command->scope = scope;
    command->band = b;
    command->enabled = edited.enabled;
    command->outputGainDb = std::clamp(edited.outputGainDb, -24.0, 24.0);

    if (structural)
    {
      command->kind = FxCommand::Kind::StructuralEdit;
      FxChainDetail::IRCache cache;

      for (int p = 0; p < Dropbear::kNumPaths; p++)
      {
        command->chains[p].SetDescription(edited);
        command->chains[p].Reset(sampleRate);
        FxChainDetail::InstallIRs(command->chains[p], sampleRate, cache);
      }
    }
    else
    {
      command->kind = FxCommand::Kind::ParamEdit;

      // One description per path: applying swaps each path's nodes into the
      // command, so a single shared vector would only reach the first path.
      for (int p = 0; p < Dropbear::kNumPaths; p++)
        command->nodes[p] = edited.nodes;
    }

    Commit(scope, b, edited, std::move(command));
  }

  /** Folder of the IR loaded in a convolution node, for the file dialog. */
  std::string ConvolutionIRDirectory(FxChainScope scope, int band, int nodeIndex) const
  {
    const EffectChainDescription chain = Description(scope, band);

    if (nodeIndex < 0 || nodeIndex >= static_cast<int>(chain.nodes.size()))
      return {};

    const auto* rp = std::get_if<ConvolutionReverbParams>(&chain.nodes[static_cast<size_t>(nodeIndex)].params);

    if (rp == nullptr || rp->irPath.empty())
      return {};

    return std::filesystem::path(rp->irPath).parent_path().string();
  }

  /**
   * Builds the edited description for a convolution node pointed at a new IR.
   * Returns false when the node no longer exists or is not a convolution.
   */
  bool BuildConvolutionIREdit(FxChainScope scope, int band, int nodeIndex, const char* path,
                              EffectChainDescription& edited) const
  {
    if (path == nullptr)
      return false;

    edited = Description(scope, band);

    if (nodeIndex < 0 || nodeIndex >= static_cast<int>(edited.nodes.size()))
      return false;

    auto* rp = std::get_if<ConvolutionReverbParams>(&edited.nodes[static_cast<size_t>(nodeIndex)].params);

    if (rp == nullptr)
      return false;

    rp->irPath = path;
    return true;
  }

  // --- runtime graph (audio thread) ---------------------------------------

  EffectChain& RuntimeChain(FxChainScope scope, int band, int path)
  {
    const int b = std::clamp(band, 0, Dropbear::kNumBands - 1);
    const int p = std::clamp(path, 0, Dropbear::kNumPaths - 1);

    switch (scope)
    {
      case FxChainScope::GlobalPre: return mRuntime.globalPre[p];
      case FxChainScope::GlobalPost: return mRuntime.globalPost[p];
      case FxChainScope::BlockPre: return mRuntime.blockPre[b][p];
      case FxChainScope::BlockPost: return mRuntime.blockPost[b][p];
    }
    return mRuntime.blockPost[b][p];
  }

  // Audio thread: append to its private list, then hand over what the ring has
  // room for. Anything left stays owned by the audio thread until next block.
  void PushTrash(FxCommand* command)
  {
    command->next = mFxTrashPending;
    mFxTrashPending = command;
    FlushTrash();
  }

  void FlushTrash()
  {
    while (mFxTrashPending != nullptr)
    {
      FxCommand* node = mFxTrashPending;

      if (!mFxTrashRing.TryPush(std::move(node)))
        return;

      mFxTrashPending = node->next;
    }
  }

  void ApplyCommands()
  {
    std::unique_ptr<FxCommand> command;

    while (mFxCommands.Pop(command))
    {
      ApplyCommand(*command);
      PushTrash(command.release());
    }

    // Retry anything the ring had no room for once it has drained a little.
    FlushTrash();
  }

  // UI thread: destroys DSP the audio thread retired.
  void DrainTrash()
  {
    FxCommand* trash = nullptr;

    while (mFxTrashRing.TryPop(trash))
    {
      delete trash;
      trash = nullptr;
    }
  }

  // --- runtime rebuild (UI thread) ----------------------------------------

  std::unique_ptr<FxRuntimeSet> BuildRuntime(const FxChainSet& descriptions, double sampleRate) const
  {
    auto set = std::make_unique<FxRuntimeSet>();
    FxChainDetail::IRCache cache;

    const auto build = [&](EffectChain& chain, const EffectChainDescription& description) {
      chain.SetDescription(description);
      chain.Reset(sampleRate);
      FxChainDetail::InstallIRs(chain, sampleRate, cache);
    };

    for (int p = 0; p < Dropbear::kNumPaths; p++)
    {
      build(set->globalPre[p], descriptions.globalPre[p]);
      build(set->globalPost[p], descriptions.globalPost[p]);
    }

    for (int b = 0; b < Dropbear::kNumBands; b++)
      for (int p = 0; p < Dropbear::kNumPaths; p++)
      {
        build(set->blockPre[b][p], descriptions.blockPre[b][p]);
        build(set->blockPost[b][p], descriptions.blockPost[b][p]);
      }

    return set;
  }

  // Retry until the built set matches the published descriptions: a host
  // restore may update them while the (slow) runtime build runs.
  void RebuildFromDescriptions(double sampleRate)
  {
    if (sampleRate <= 0.0)
      return;

    for (;;)
    {
      FxChainSet descriptions;
      std::uint64_t generation = 0;

      {
        std::lock_guard<std::mutex> lock(mFxDescriptionMutex);
        descriptions = mFxDescriptions;
        generation = mFxDescriptionGeneration;
      }

      auto set = BuildRuntime(descriptions, sampleRate);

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

private:
  void ApplyCommand(FxCommand& command)
  {
    switch (command.kind)
    {
      case FxCommand::Kind::EnabledEdit:
        for (int p = 0; p < Dropbear::kNumPaths; p++)
          RuntimeChain(command.scope, command.band, p).enabled = command.enabled;
        break;

      case FxCommand::Kind::ParamEdit:
        for (int p = 0; p < Dropbear::kNumPaths; p++)
        {
          EffectChain& chain = RuntimeChain(command.scope, command.band, p);
          chain.enabled = command.enabled;
          chain.outputGainDb = std::clamp(command.outputGainDb, -24.0, 24.0);
          std::swap(chain.nodes, command.nodes[p]);
          chain.SyncParamsToRuntime();
        }
        break;

      case FxCommand::Kind::StructuralEdit:
        for (int p = 0; p < Dropbear::kNumPaths; p++)
          std::swap(RuntimeChain(command.scope, command.band, p), command.chains[p]);
        break;

      case FxCommand::Kind::ReplaceAll:
        if (command.all)
        {
          FxRuntimeSet& set = *command.all;
          for (int p = 0; p < Dropbear::kNumPaths; p++)
          {
            std::swap(mRuntime.globalPre[p], set.globalPre[p]);
            std::swap(mRuntime.globalPost[p], set.globalPost[p]);
          }
          for (int b = 0; b < Dropbear::kNumBands; b++)
            for (int p = 0; p < Dropbear::kNumPaths; p++)
            {
              std::swap(mRuntime.blockPre[b][p], set.blockPre[b][p]);
              std::swap(mRuntime.blockPost[b][p], set.blockPost[b][p]);
            }
        }
        break;
    }
  }
};

using FxCommand = FxChainController::FxCommand;
