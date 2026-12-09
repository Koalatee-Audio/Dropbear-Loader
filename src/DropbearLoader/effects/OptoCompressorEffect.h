#pragma once

#include "BandCompressor.h"
#include "IEffect.h"

/** Serializable parameters for the Opto Compressor pedal. */
struct OptoCompressorParams
{
  double amount = 35.0;   // %
  double releaseMs = 300.0;
  double mix = 100.0;     // %
};

/**
 * Slow, optical-style compression: a fixed 3:1 ratio and a lazy attack give a
 * leveling character rather than transient control. Wraps BandCompressor.
 */
class OptoCompressorEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Dynamics;
  static constexpr const char* EffectName = "Opto Compressor";
  static constexpr const char* DisplayName = "STD Opto Compressor";

  explicit OptoCompressorEffect(const OptoCompressorParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::OptoCompressor; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mComp.Reset(sampleRate);
    ApplyToDsp();
  }

  void Flush() override { mComp.Flush(); }

  void SetParams(const OptoCompressorParams& p)
  {
    mParams = p;
    ApplyToDsp();
  }
  const OptoCompressorParams& Params() const { return mParams; }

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
    mComp.SetEnabled(true);
    // A slow fixed attack and a gentle fixed ratio are the optical character.
    mComp.SetParams(25.0, mParams.releaseMs, 3.0, mParams.amount / 100.0, mParams.mix / 100.0);
  }

  BandCompressor mComp;
  OptoCompressorParams mParams;
};
