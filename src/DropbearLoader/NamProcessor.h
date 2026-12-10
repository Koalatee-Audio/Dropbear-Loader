#pragma once

#define _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "IPlugConstants.h"
#include "IPlug_include_in_plug_hdr.h"
#include "DspUtils.h"
#include "FxHandoff.h"

// AudioDSPTools' ResamplingContainer uses iPlug's DEFAULT_BLOCK_SIZE without
// declaring it. Make it visible in the dsp namespace before including it.
#ifndef DEFAULT_BLOCK_SIZE
namespace dsp
{
using iplug::DEFAULT_BLOCK_SIZE;
}
#endif

#include "dsp/ResamplingContainer/ResamplingContainer.h"

#include "dsp.h"
#include "get_dsp.h"
#include "slimmable.h"

/** Resampling wrapper around a NAM model or a WAV impulse response. */
class ResamplingNAM : public nam::DSP
{
public:
  ResamplingNAM(std::unique_ptr<nam::DSP> encapsulated, const double expectedSampleRate)
  : nam::DSP(encapsulated->NumInputChannels(), encapsulated->NumOutputChannels(), expectedSampleRate)
  , mEncapsulated(std::move(encapsulated))
  , mStereoOutput(mEncapsulated->NumOutputChannels() > 1)
  , mSupportsArbitrarySampleRate(mEncapsulated->SupportsArbitrarySampleRate())
  , mMonoResampler(GetNAMSampleRate(mEncapsulated))
  , mStereoResampler(GetNAMSampleRate(mEncapsulated))
  {
    // A stereo WAV IR is a mono-to-stereo DSP: one input feeds two filters. The
    // resampling container needs matching input/output counts, so feed its spare
    // input a duplicate and give the DSP only the real mono pointer.
    mMonoBlockProcessFunc = [this](NAM_SAMPLE** input, NAM_SAMPLE** output, int numFrames) {
      mEncapsulated->process(input, output, numFrames);
    };
    mStereoBlockProcessFunc = [this](NAM_SAMPLE** input, NAM_SAMPLE** output, int numFrames) {
      NAM_SAMPLE* monoInput[1] = {input[0]};
      mEncapsulated->process(monoInput, output, numFrames);
    };

    Reset(expectedSampleRate, 2048);
  }

  ~ResamplingNAM() override = default;

  void prewarm() override { mEncapsulated->prewarm(); }

  void process(NAM_SAMPLE** input, NAM_SAMPLE** output, const int numFrames) override
  {
    // Never throw from the audio callback: an oversized block is a caller bug
    // (the chain clamps to mMaxBlockSize), so drop it in release and trap in
    // debug instead.
    if (numFrames > mMaxExternalBlockSize)
    {
      assert(false && "Band processor block size exceeded");
      return;
    }

    if (!NeedToResample())
    {
      if (mStereoOutput)
      {
        NAM_SAMPLE* monoInput[1] = {input[0]};
        mEncapsulated->process(monoInput, output, numFrames);
      }
      else
      {
        mEncapsulated->process(input, output, numFrames);
      }
    }
    else if (mStereoOutput)
    {
      mStereoResampler.ProcessBlock(input, output, numFrames, mStereoBlockProcessFunc);
    }
    else
    {
      mMonoResampler.ProcessBlock(input, output, numFrames, mMonoBlockProcessFunc);
    }
  }

  int GetLatency() const
  {
    if (!NeedToResample())
      return 0;

    return mStereoOutput ? mStereoResampler.GetLatency() : mMonoResampler.GetLatency();
  }

  /** True if the wrapped model supports NAM's lite/full size control. */
  bool IsSlimmable() const { return dynamic_cast<nam::SlimmableModel*>(mEncapsulated.get()) != nullptr; }

  /** Selects the lite (0.0) or full (1.0) variant of a slimmable model. */
  void SetSlimmableSize(double size)
  {
    if (auto* pSlimmable = dynamic_cast<nam::SlimmableModel*>(mEncapsulated.get()))
      pSlimmable->SetSlimmableSize(size);
  }

  void Reset(const double sampleRate, const int maxBlockSize) override
  {
    mExpectedSampleRate = sampleRate;
    mMaxExternalBlockSize = maxBlockSize;

    const double modelSampleRate = mSupportsArbitrarySampleRate ? sampleRate : GetEncapsulatedSampleRate();
    int maxEncapsulatedBlockSize = maxBlockSize;

    if (NeedToResample())
    {
      if (mStereoOutput)
        mStereoResampler.Reset(sampleRate, maxBlockSize);
      else
        mMonoResampler.Reset(sampleRate, maxBlockSize);

      maxEncapsulatedBlockSize =
        static_cast<int>(std::ceil(static_cast<double>(maxBlockSize) * modelSampleRate / sampleRate));
    }

    mEncapsulated->Reset(modelSampleRate, maxEncapsulatedBlockSize);
  }

  double GetEncapsulatedSampleRate() const { return GetNAMSampleRate(mEncapsulated); }

  static double GetNAMSampleRate(const std::unique_ptr<nam::DSP>& model)
  {
    constexpr double assumedSampleRate = 48000.0;
    const double reported = model->GetExpectedSampleRate();
    return reported <= 0.0 ? assumedSampleRate : reported;
  }

private:
  bool NeedToResample() const
  {
    return !mSupportsArbitrarySampleRate && GetExpectedSampleRate() != GetEncapsulatedSampleRate();
  }

  std::unique_ptr<nam::DSP> mEncapsulated;
  bool mStereoOutput = false;
  const bool mSupportsArbitrarySampleRate;
  dsp::ResamplingContainer<NAM_SAMPLE, 1, 12> mMonoResampler;
  dsp::ResamplingContainer<NAM_SAMPLE, 2, 12> mStereoResampler;
  int mMaxExternalBlockSize = 2048;
  std::function<void(NAM_SAMPLE**, NAM_SAMPLE**, int)> mMonoBlockProcessFunc;
  std::function<void(NAM_SAMPLE**, NAM_SAMPLE**, int)> mStereoBlockProcessFunc;
};

/**
 * A NAM model followed by an impulse response.
 *
 * Loading and control changes are enqueued as ordered commands by the UI thread.
 * The audio thread drains that queue in ApplyStaging(), so a Clear() followed by
 * a Stage() always ends with the new DSP active. A small atomic status snapshot
 * is published after every mutation so the UI never reads audio-owned pointers.
 */
class NamChain
{
public:
  struct Status
  {
    bool hasModel = false;
    bool hasIR = false;
    int modelLatency = 0;
    int irLatency = 0;
    // 0 when empty, 1 for a mono IR, 2 for a mono-to-stereo WAV IR.
    int irChannels = 0;
  };

  // std::atomic<Status> is not lock-free for this layout on the supported
  // toolchains, so publication uses individual lock-free atomics plus a
  // seqlock instead. This is checked at compile time rather than relying on
  // runtime is_lock_free() in the audio callback.
  static_assert(std::atomic<bool>::is_always_lock_free, "Status flags must be lock-free");
  static_assert(std::atomic<int>::is_always_lock_free, "Status fields must be lock-free");
  static_assert(std::atomic<uint32_t>::is_always_lock_free, "Status sequence must be lock-free");

  NamChain() = default;
  NamChain(const NamChain&) = delete;
  NamChain& operator=(const NamChain&) = delete;

  /**
   * Loads a .nam model on the calling thread. Returns false and sets \p error on failure.
   * When \p hasMatchGain is true, the measured gain is applied by the audio thread
   * in the same block as this DSP swap; ConsumeAppliedGain() retrieves it.
   */
  bool StageModel(const char* path, double sampleRate, int maxBlockSize, std::string& error,
                  bool hasMatchGain = false, double matchGain = 1.0)
  {
    return StageDSP(path, sampleRate, maxBlockSize, error, true, false, nullptr, hasMatchGain, matchGain);
  }

  /** Loads a mono .wav impulse response on the calling (UI) thread. */
  bool StageIR(const char* path, double sampleRate, int maxBlockSize, std::string& error)
  {
    return StageIR(path, sampleRate, maxBlockSize, error, false, nullptr);
  }

  /**
   * Loads a .wav impulse response, optionally accepting a stereo IR.
   * \p outChannels, when supplied, receives 1 for mono or 2 for stereo. With
   * \p hasMatchGain, the gain is applied atomically with the DSP swap.
   */
  bool StageIR(const char* path, double sampleRate, int maxBlockSize, std::string& error, bool allowStereo,
               int* outChannels = nullptr, bool hasMatchGain = false, double matchGain = 1.0)
  {
    return StageDSP(path, sampleRate, maxBlockSize, error, false, allowStereo, outChannels, hasMatchGain, matchGain);
  }

  /** Applies a newly measured gain to an already active DSP without swapping it. */
  void SetMatchGain(double gain) { PushSimpleCommand(PendingCommand::Type::SetMatchGain, gain, false, false); }

  /**
   * Inspects a WAV IR without touching any active chain. Used to know whether
   * the final reverb needs a true-stereo match before the file is staged.
   */
  static bool ProbeIR(const char* path, bool allowStereo, int& channels, std::string& error)
  {
    if (path == nullptr || path[0] == '\0')
    {
      error = "No file selected";
      return false;
    }

    try
    {
      auto dsp = nam::get_dsp(std::filesystem::u8path(path), nam::DspLoadOptions{false});

      if (dsp == nullptr)
        throw std::runtime_error("IR could not be created");

      const int inputChannels = dsp->NumInputChannels();
      const int outputChannels = dsp->NumOutputChannels();
      const bool valid = inputChannels == 1 && outputChannels >= 1 &&
                         (outputChannels == 1 || (allowStereo && outputChannels == 2));

      if (!valid)
        throw std::runtime_error(allowStereo ? "Only mono and stereo IRs are supported" : "Only mono IRs are supported");

      channels = outputChannels;
      return true;
    }
    catch (const std::exception& e)
    {
      error = e.what();
      return false;
    }
  }

  /**
   * Stages \p path into every chain in \p chains, parsing the file once. Each
   * chain still receives an independent DSP instance; only the file decode is
   * shared. Used by the UI load paths so the same model is not read N times.
   */
  static bool StageIntoChains(NamChain* chains, int count, const char* path, double sampleRate, int maxBlockSize,
                              std::string& error, bool isModel, bool allowStereoIR = false,
                              int* outChannels = nullptr, bool hasMatchGain = false, double matchGain = 1.0)
  {
    if (chains == nullptr || count <= 0)
    {
      error = "No chains to stage into";
      return false;
    }

    if (path == nullptr || path[0] == '\0')
    {
      error = "No file selected";
      return false;
    }

    try
    {
      const auto filePath = std::filesystem::u8path(path);
      nam::dspData data;
      std::unique_ptr<nam::DSP> first = nam::get_dsp(filePath, data, nam::DspLoadOptions{false});

      if (first == nullptr)
        throw std::runtime_error("Model could not be created");

      const int inputChannels = first->NumInputChannels();
      const int outputChannels = first->NumOutputChannels();

      if (isModel)
      {
        if (inputChannels != 1 || outputChannels != 1)
          throw std::runtime_error("Only mono models are supported");
      }
      else
      {
        const bool validIR = inputChannels == 1 && outputChannels >= 1 &&
                             (outputChannels == 1 || (allowStereoIR && outputChannels == 2));

        if (!validIR)
          throw std::runtime_error(allowStereoIR ? "Only mono and stereo IRs are supported"
                                                : "Only mono IRs are supported");

        if (outChannels != nullptr)
          *outChannels = outputChannels;
      }

      const double slimSize = chains[0].mSlimSize.load(std::memory_order_relaxed);

      for (int i = 0; i < count; i++)
      {
        std::unique_ptr<nam::DSP> dsp;

        if (i == 0)
          dsp = std::move(first);
        else
        {
          // get_dsp(dspData&) moves the weights out, so each extra instance
          // gets its own copy of the already-parsed data.
          nam::dspData copy = data;
          dsp = nam::get_dsp(copy, nam::DspLoadOptions{false});
        }

        if (dsp == nullptr)
          throw std::runtime_error("Model could not be created");

        auto resampling = std::make_shared<ResamplingNAM>(std::move(dsp), sampleRate);
        resampling->Reset(sampleRate, maxBlockSize);

        if (isModel && slimSize < 1.0)
          resampling->SetSlimmableSize(slimSize);

        PendingCommand command;
        command.type = isModel ? PendingCommand::Type::SetModel : PendingCommand::Type::SetIR;
        command.dsp = std::move(resampling);
        command.hasMatchGain = hasMatchGain;
        command.matchGain = matchGain;
        command.resetSmoother = hasMatchGain;
        chains[i].PushCommand(std::move(command));
      }

      return true;
    }
    catch (const std::exception& e)
    {
      error = e.what();
      return false;
    }
  }

  /** Called at the start of the audio callback: applies queued mutations in order. */
  void ApplyStaging()
  {
    PendingCommand command;
    bool processed = false;

    while (mCommands.Pop(command))
    {
      processed = true;
      switch (command.type)
      {
        case PendingCommand::Type::SetModel:
        {
          std::shared_ptr<ResamplingNAM> previous = std::move(mActiveModel);
          mActiveModel = std::move(command.dsp);
          PublishSlimModel();
          RetireDSP(std::move(previous));
          if (command.hasMatchGain)
            PublishAppliedGain(command.matchGain, command.resetSmoother);
          break;
        }
        case PendingCommand::Type::ClearModel:
        {
          std::shared_ptr<ResamplingNAM> previous = std::move(mActiveModel);
          PublishSlimModel();
          RetireDSP(std::move(previous));
          break;
        }
        case PendingCommand::Type::SetIR:
        {
          std::shared_ptr<ResamplingNAM> previous = std::move(mActiveIR);
          mActiveIR = std::move(command.dsp);
          RetireDSP(std::move(previous));
          if (command.hasMatchGain)
            PublishAppliedGain(command.matchGain, command.resetSmoother);
          break;
        }
        case PendingCommand::Type::ClearIR:
        {
          std::shared_ptr<ResamplingNAM> previous = std::move(mActiveIR);
          RetireDSP(std::move(previous));
          break;
        }
        case PendingCommand::Type::SetMatchGain:
          PublishAppliedGain(command.value, command.resetSmoother);
          break;
      }
    }

    if (processed)
      PublishStatus();
  }

  /** UI thread: destroys DSP the audio thread retired. Call periodically. */
  void DrainRetired()
  {
    std::shared_ptr<ResamplingNAM> retired;

    while (mRetired.TryPop(retired))
      retired.reset();

    // Keep only the newest model snapshot so replaced models are not retained.
    while (mActiveSnapshots.TryPop(retired))
      mSlimModelSnapshot = std::move(retired);
  }

  /**
   * Called on the audio thread after ApplyStaging(). Returns true when this chain
   * received a measured gain, with \p resetSmoother set when the gain belongs to
   * a fresh DSP swap and must be applied without ramping from the old model's gain.
   */
  bool ConsumeAppliedGain(double& gain, bool& resetSmoother)
  {
    if (!mHasAppliedGain)
      return false;

    gain = mAppliedGain;
    resetSmoother = mAppliedGainResetsSmoother;
    mHasAppliedGain = false;
    mAppliedGainResetsSmoother = false;
    return true;
  }

  /** Removes the impulse response. The actual release happens when staging is applied. */
  void ClearIR() { PushSimpleCommand(PendingCommand::Type::ClearIR); }

  /** Removes the loaded model. The actual release happens when staging is applied. */
  void ClearModel() { PushSimpleCommand(PendingCommand::Type::ClearModel); }

  /** Selects lite (0.0) or full (1.0) for models that support it. Call from the UI thread. */
  void SetSlimmableSize(double size)
  {
    mSlimSize.store(size, std::memory_order_relaxed);

    // The model rebuild is expensive, so it runs here on the caller, never in
    // the audio callback. The shared snapshot keeps the model alive even if the
    // audio thread has already retired it.
    DrainRetired();

    if (mSlimModelSnapshot)
      mSlimModelSnapshot->SetSlimmableSize(size);
  }

  void Reset(double sampleRate, int maxBlockSize)
  {
    // Apply pending mutations first so the buffers and active DSP agree.
    ApplyStaging();

    if (mActiveModel)
      mActiveModel->Reset(sampleRate, maxBlockSize);
    if (mActiveIR)
      mActiveIR->Reset(sampleRate, maxBlockSize);

    mMaxBlockSize = maxBlockSize;
    mModelOut.assign(maxBlockSize, 0.0);
    mIrOut.assign(maxBlockSize, 0.0);
    mStereoIRSumL.assign(maxBlockSize, 0.0);
    mStereoIRSumR.assign(maxBlockSize, 0.0);

    PublishStatus();
  }

  /** Runs only the loaded model, in place. No-op when no model is loaded. */
  void ProcessModel(iplug::sample* buffer, int nFrames)
  {
    if (!mActiveModel || nFrames <= 0)
      return;

    nFrames = std::min(nFrames, mMaxBlockSize);

    // Reset() must have been called to size the work buffers; writing through
    // an empty vector would corrupt memory.
    if (static_cast<size_t>(nFrames) > mModelOut.size())
      return;

    NAM_SAMPLE* inPtrs[1] = {buffer};
    NAM_SAMPLE* outPtrs[1] = {mModelOut.data()};

    mActiveModel->process(inPtrs, outPtrs, nFrames);
    SanitizeBuffer(mModelOut.data(), nFrames);
    std::copy(mModelOut.begin(), mModelOut.begin() + nFrames, buffer);
  }

  /** Runs only the loaded impulse response, in place. No-op when no IR is loaded. */
  void ProcessIR(iplug::sample* buffer, int nFrames)
  {
    // A stereo WAV IR has two outputs and must be processed with
    // ProcessIRToStereo()/ProcessIRToStereoSum(); writing both through one
    // pointer would overrun the caller's buffer.
    if (!mActiveIR || mActiveIR->NumOutputChannels() != 1 || nFrames <= 0)
      return;

    nFrames = std::min(nFrames, mMaxBlockSize);

    if (static_cast<size_t>(nFrames) > mIrOut.size())
      return;

    NAM_SAMPLE* inPtrs[1] = {buffer};
    NAM_SAMPLE* outPtrs[1] = {mIrOut.data()};

    mActiveIR->process(inPtrs, outPtrs, nFrames);
    SanitizeBuffer(mIrOut.data(), nFrames);
    std::copy(mIrOut.begin(), mIrOut.begin() + nFrames, buffer);
  }

  /**
   * Runs a stereo IR with one mono input and writes its two outputs separately.
   * Used for the final reverb's true-stereo 2x2 matrix; ignored for mono IRs.
   */
  void ProcessIRToStereo(const iplug::sample* input, iplug::sample* outL, iplug::sample* outR, int nFrames)
  {
    if (!mActiveIR || input == nullptr || outL == nullptr || outR == nullptr || nFrames <= 0)
      return;

    if (mActiveIR->NumOutputChannels() != 2)
      return;

    nFrames = std::min(nFrames, mMaxBlockSize);

    // Reset() must have sized the stereo work buffers; they are also the
    // buffers ProcessIRToStereoSum() hands to this helper.
    if (static_cast<size_t>(nFrames) > mStereoIRSumL.size() || static_cast<size_t>(nFrames) > mStereoIRSumR.size())
      return;

    NAM_SAMPLE* inPtrs[2] = {const_cast<iplug::sample*>(input), const_cast<iplug::sample*>(input)};
    NAM_SAMPLE* outPtrs[2] = {outL, outR};

    mActiveIR->process(inPtrs, outPtrs, nFrames);
    SanitizeBuffer(outL, nFrames);
    SanitizeBuffer(outR, nFrames);
  }

  /**
   * Runs a stereo IR with one mono input and sums its two outputs in place.
   * Used by gain matching so the measurement covers the full stereo tail.
   */
  void ProcessIRToStereoSum(iplug::sample* buffer, int nFrames)
  {
    if (buffer == nullptr || nFrames <= 0)
      return;

    if (!mActiveIR || mActiveIR->NumOutputChannels() != 2)
    {
      ProcessIR(buffer, nFrames);
      return;
    }

    nFrames = std::min(nFrames, mMaxBlockSize);

    if (static_cast<size_t>(nFrames) > mStereoIRSumL.size() || static_cast<size_t>(nFrames) > mStereoIRSumR.size())
      return;

    ProcessIRToStereo(buffer, mStereoIRSumL.data(), mStereoIRSumR.data(), nFrames);

    for (int i = 0; i < nFrames; i++)
      buffer[i] = static_cast<iplug::sample>(
        DspUtils::SanitizeState(static_cast<double>(mStereoIRSumL[static_cast<size_t>(i)]) +
                                static_cast<double>(mStereoIRSumR[static_cast<size_t>(i)])));
  }

  Status GetStatus() const
  {
    Status status;
    uint32_t before = 0;
    uint32_t after = 0;

    do
    {
      before = mStatusSeq.load(std::memory_order_acquire);

      status.hasModel = mStatusHasModel.load(std::memory_order_relaxed);
      status.hasIR = mStatusHasIR.load(std::memory_order_relaxed);
      status.modelLatency = mStatusModelLatency.load(std::memory_order_relaxed);
      status.irLatency = mStatusIrLatency.load(std::memory_order_relaxed);
      status.irChannels = mStatusIrChannels.load(std::memory_order_relaxed);

      std::atomic_thread_fence(std::memory_order_acq_rel);
      after = mStatusSeq.load(std::memory_order_relaxed);
    } while ((before & 1u) != 0 || before != after);

    return status;
  }

private:
  // A non-finite sample from a model or IR would poison every downstream
  // recursive state; replace it with silence at the source.
  static void SanitizeBuffer(iplug::sample* buffer, int nFrames)
  {
    if (buffer == nullptr)
      return;

    for (int i = 0; i < nFrames; i++)
      if (!std::isfinite(static_cast<double>(buffer[i])))
        buffer[i] = static_cast<iplug::sample>(0.0);
  }

  struct PendingCommand
  {    enum class Type
    {
      SetModel,
      ClearModel,
      SetIR,
      ClearIR,
      SetMatchGain
    };

    Type type = Type::SetModel;
    std::shared_ptr<ResamplingNAM> dsp;
    double value = 0.0;
    bool hasMatchGain = false;
    bool resetSmoother = false;
    double matchGain = 1.0;
  };

  void PushCommand(PendingCommand command) { mCommands.Push(std::move(command)); }

  // Audio thread: hands a replaced DSP to the UI-side ring. The ring is far
  // larger than any burst; if it were ever full, releasing here is the only
  // bounded fallback.
  void RetireDSP(std::shared_ptr<ResamplingNAM> dsp)
  {
    if (!dsp)
      return;

    if (mRetired.HasSpace())
      mRetired.TryPush(std::move(dsp));
  }

  // Audio thread: publishes the active model for UI-side slimming. A shared
  // copy keeps it alive even after a later swap retires it.
  void PublishSlimModel()
  {
    if (!mActiveSnapshots.HasSpace())
      return;

    mActiveSnapshots.TryPush(std::shared_ptr<ResamplingNAM>(mActiveModel));
  }

  void PushSimpleCommand(PendingCommand::Type type, double value = 0.0, bool hasMatchGain = false,
                         bool resetSmoother = false)
  {
    PendingCommand command;
    command.type = type;
    command.value = value;
    command.hasMatchGain = hasMatchGain;
    command.resetSmoother = resetSmoother;
    PushCommand(std::move(command));
  }

  void PublishAppliedGain(double gain, bool resetSmoother)
  {
    // The last gainful command in a block wins. Multiple paths stage the same
    // value, so this also works when only some chains are active.
    mAppliedGain = gain;
    mAppliedGainResetsSmoother = resetSmoother;
    mHasAppliedGain = true;
  }

  void PublishStatus()
  {
    Status status;
    status.hasModel = mActiveModel != nullptr;
    status.hasIR = mActiveIR != nullptr;
    status.modelLatency = status.hasModel ? mActiveModel->GetLatency() : 0;
    status.irLatency = status.hasIR ? mActiveIR->GetLatency() : 0;
    status.irChannels = status.hasIR ? mActiveIR->NumOutputChannels() : 0;

    // Odd sequence means a write is in progress; the UI retries instead of
    // reading a half-published snapshot.
    const uint32_t seq = mStatusSeq.load(std::memory_order_relaxed);
    mStatusSeq.store(seq + 1, std::memory_order_release);
    std::atomic_thread_fence(std::memory_order_acq_rel);

    mStatusHasModel.store(status.hasModel, std::memory_order_relaxed);
    mStatusHasIR.store(status.hasIR, std::memory_order_relaxed);
    mStatusModelLatency.store(status.modelLatency, std::memory_order_relaxed);
    mStatusIrLatency.store(status.irLatency, std::memory_order_relaxed);
    mStatusIrChannels.store(status.irChannels, std::memory_order_relaxed);

    std::atomic_thread_fence(std::memory_order_release);
    mStatusSeq.store(seq + 2, std::memory_order_release);
  }

  bool StageDSP(const char* path, double sampleRate, int maxBlockSize, std::string& error, bool isModel,
                bool allowStereoIR = false, int* outChannels = nullptr, bool hasMatchGain = false,
                double matchGain = 1.0)
  {
    if (path == nullptr || path[0] == '\0')
    {
      error = "No file selected";
      return false;
    }

    try
    {
      const auto filePath = std::filesystem::u8path(path);
      auto dsp = nam::get_dsp(filePath, nam::DspLoadOptions{false});

      if (dsp == nullptr)
        throw std::runtime_error("Model could not be created");

      const int inputChannels = dsp->NumInputChannels();
      const int outputChannels = dsp->NumOutputChannels();

      if (isModel)
      {
        if (inputChannels != 1 || outputChannels != 1)
          throw std::runtime_error("Only mono models are supported");
      }
      else
      {
        const bool validIR = inputChannels == 1 && outputChannels >= 1 &&
                             (outputChannels == 1 || (allowStereoIR && outputChannels == 2));

        if (!validIR)
          throw std::runtime_error(allowStereoIR ? "Only mono and stereo IRs are supported"
                                                : "Only mono IRs are supported");
      }

      if (outChannels != nullptr)
        *outChannels = outputChannels;

      auto resampling = std::make_shared<ResamplingNAM>(std::move(dsp), sampleRate);
      resampling->Reset(sampleRate, maxBlockSize);

      const double slimSize = mSlimSize.load(std::memory_order_relaxed);

      if (isModel && slimSize < 1.0)
        resampling->SetSlimmableSize(slimSize);

      PendingCommand command;
      command.type = isModel ? PendingCommand::Type::SetModel : PendingCommand::Type::SetIR;
      command.dsp = std::move(resampling);
      command.hasMatchGain = hasMatchGain;
      command.matchGain = matchGain;
      command.resetSmoother = hasMatchGain;
      PushCommand(std::move(command));

      return true;
    }
    catch (const std::exception& e)
    {
      error = e.what();
      return false;
    }
  }

  // Producers (UI / host restore) are serialized inside StagedQueue; the audio
  // thread only moves values out. Retired DSP waits for DrainRetired().
  StagedQueue<PendingCommand, 64> mCommands;
  SpscRing<std::shared_ptr<ResamplingNAM>, 64> mRetired;
  // Active model snapshots for UI-side slimming; the UI keeps the latest one.
  SpscRing<std::shared_ptr<ResamplingNAM>, 8> mActiveSnapshots;
  std::shared_ptr<ResamplingNAM> mSlimModelSnapshot; // UI thread only

  // The audio thread owns these pointers. UI threads only enqueue commands.
  std::shared_ptr<ResamplingNAM> mActiveModel;
  std::shared_ptr<ResamplingNAM> mActiveIR;

  std::atomic<double> mSlimSize{1.0};

  // Audio-thread-owned status snapshot, published under the seqlock above.
  std::atomic<uint32_t> mStatusSeq{0};
  std::atomic<bool> mStatusHasModel{false};
  std::atomic<bool> mStatusHasIR{false};
  std::atomic<int> mStatusModelLatency{0};
  std::atomic<int> mStatusIrLatency{0};
  std::atomic<int> mStatusIrChannels{0};

  // Published by ApplyStaging() and consumed by the audio callback so a DSP
  // swap and its measured gain become audible in the same block.
  bool mHasAppliedGain = false;
  bool mAppliedGainResetsSmoother = false;
  double mAppliedGain = 1.0;

  int mMaxBlockSize = 512;
  std::vector<iplug::sample> mModelOut;
  std::vector<iplug::sample> mIrOut;
  std::vector<iplug::sample> mStereoIRSumL;
  std::vector<iplug::sample> mStereoIRSumR;
};
