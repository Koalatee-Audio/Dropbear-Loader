#pragma once

#include <algorithm>
#include <cmath>

#include "BandCompressor.h"
#include "IEffect.h"

/** Serializable parameters for the FET Compressor pedal. */
struct FetCompressorParams
{
  double inputDb = 0.0;   // -24..+24 dB into the detector
  double attackMs = 5.0;  // 0.1..100
  double releaseMs = 120.0; // 10..2000
  double ratio = 0.0;    // choice index: 4 / 8 / 12 / 20 : 1
  double mix = 100.0;    // %
};

/** Maps the RATIO selector index onto a compression ratio. */
inline double FetRatioFor(double index)
{
  static constexpr double kRatios[4] = {4.0, 8.0, 12.0, 20.0};
  return kRatios[std::clamp(static_cast<int>(std::lround(index)), 0, 3)];
}

/** Fast peak-style FET compression: hard character driven by INPUT gain. */
class FetCompressorEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Dynamics;
  static constexpr const char* EffectName = "FET Compressor";
  static constexpr const char* DisplayName = "STD FET Compressor";

  explicit FetCompressorEffect(const FetCompressorParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::FetCompressor; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mComp.Reset(sampleRate);
    ApplyToDsp();
  }

  void Flush() override { mComp.Flush(); }

  void SetParams(const FetCompressorParams& p)
  {
    mParams = p;
    ApplyToDsp();
  }
  const FetCompressorParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    if (buffers == nullptr || nFrames <= 0)
      return;

    const double inputGain = std::pow(10.0, std::clamp(mParams.inputDb, -24.0, 24.0) / 20.0);
    for (int s = 0; s < numBuffers; s++)
    {
      iplug::sample* buf = buffers[s];
      if (buf == nullptr)
        continue;
      for (int i = 0; i < nFrames; i++)
        buf[i] = static_cast<iplug::sample>(static_cast<double>(buf[i]) * inputGain);
      mComp.Process(buf, nFrames);
    }
  }

private:
  void ApplyToDsp()
  {
    mComp.SetEnabled(true);
    // INPUT drives the fixed-threshold detector, so amount stays fixed here.
    mComp.SetParams(mParams.attackMs, mParams.releaseMs, FetRatioFor(mParams.ratio), 0.6,
                    mParams.mix / 100.0);
  }

  BandCompressor mComp;
  FetCompressorParams mParams;
};
