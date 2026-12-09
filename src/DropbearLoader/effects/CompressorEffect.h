#pragma once

#include "IEffect.h"

#include "BandCompressor.h"

/** Serializable, POD parameters for a compressor effect node. */
struct CompressorParams
{
  double amount = BandCompressor::kDefaultAmountPercent;   // 0..100
  double attackMs = BandCompressor::kDefaultAttackMs;      // ms
  double releaseMs = BandCompressor::kDefaultReleaseMs;    // ms
  double ratio = BandCompressor::kDefaultRatio;            // :1
  double mix = BandCompressor::kDefaultMixPercent;         // 0..100 %
};

/**
 * Feed-forward dynamics compressor, wrapping the existing BandCompressor DSP.
 *
 * The parameters and the DSP live together here so a Compressor effect node is
 * self-contained. Detection is "linked": one detector is shared across all the
 * signals handed to a single Process() call, which suits a mono/ganged band
 * chain. Separate chains (e.g. each parallel path) own independent instances.
 *
 * SetParams() deliberately does NOT reset the detector - parameter tweaks are
 * smoothed inside BandCompressor and must survive from block to block. Only
 * Reset() (host/sample-rate change or structural rebuild) clears its state.
 */
class CompressorEffect final : public IEffect
{
public:
  /** Metadata for the pedal-board add menu. */
  static constexpr EffectCategory Category = EffectCategory::Dynamics;
  static constexpr const char* EffectName = "Compressor";
  static constexpr const char* DisplayName = "STD Compressor";

  explicit CompressorEffect(const CompressorParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::Compressor; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mComp.Reset(sampleRate);
    ApplyToDsp();
  }

  void Flush() override { mComp.Flush(); }

  // Non-destructive parameter update (safe to call on every audio block).
  void SetParams(const CompressorParams& p)
  {
    mParams = p;
    ApplyToDsp();
  }

  const CompressorParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    if (buffers == nullptr || nFrames <= 0)
      return;
    for (int s = 0; s < numBuffers; s++)
      if (buffers[s] != nullptr)
        mComp.Process(buffers[s], nFrames);
  }

private:
  void ApplyToDsp()
  {
    // The chain gates a node via EffectNode::enabled, so the DSP runs whenever
    // the instance exists.
    mComp.SetEnabled(true);
    mComp.SetParams(mParams.attackMs, mParams.releaseMs, mParams.ratio,
                    mParams.amount / 100.0, mParams.mix / 100.0);
  }

  BandCompressor mComp;
  CompressorParams mParams;
};
