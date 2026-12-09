#pragma once

#include <algorithm>
#include <cmath>

#include "DspUtils.h"
#include "IEffect.h"

/** Serializable parameters for the Tremolo pedal. */
struct TremoloParams
{
  double rate = 4.0;   // Hz
  double depth = 50.0; // %
  double shape = 0.0;  // choice index: SINE / TRIANGLE / SQUARE
  double stereo = 0.0; // choice index: MONO / PAN
};

/** Amplitude modulation; PAN mode runs the two sides in opposite phase. */
class TremoloEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Modulation;
  static constexpr const char* EffectName = "Tremolo";
  static constexpr const char* DisplayName = "STD Tremolo";

  explicit TremoloEffect(const TremoloParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::Tremolo; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    mPhase = 0.0;
  }

  void Flush() override { mPhase = 0.0; }

  void SetParams(const TremoloParams& p) { mParams = p; }
  const TremoloParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    if (buffers == nullptr || nFrames <= 0)
      return;

    const DspUtils::Lfo::Shape shape =
      static_cast<int>(std::lround(mParams.shape)) == 1
        ? DspUtils::Lfo::Shape::Triangle
        : (static_cast<int>(std::lround(mParams.shape)) == 2 ? DspUtils::Lfo::Shape::Square
                                                            : DspUtils::Lfo::Shape::Sine);
    const bool pan = static_cast<int>(std::lround(mParams.stereo)) >= 1;
    const double depth = std::clamp(mParams.depth / 100.0, 0.0, 1.0);
    const double increment = std::clamp(mParams.rate, 0.01, 40.0) / mSampleRate;

    // Both buffers of one block see the same phase sequence; PAN offsets the
    // second side by half a cycle.
    const double blockStartPhase = mPhase;
    for (int b = 0; b < numBuffers; b++)
    {
      iplug::sample* buf = buffers[b];
      if (buf == nullptr)
        continue;

      double phase = blockStartPhase + (pan && b % 2 == 1 ? 0.5 : 0.0);
      for (int i = 0; i < nFrames; i++)
      {
        const double mod = DspUtils::Lfo::Value(shape, phase);
        // mod = +1 is unity, mod = -1 is the deepest dip.
        const double gain = 1.0 - depth * (0.5 - 0.5 * mod);
        buf[i] = static_cast<iplug::sample>(static_cast<double>(buf[i]) * gain);
        phase += increment;
      }
    }
    mPhase = blockStartPhase + nFrames * increment;
    mPhase -= std::floor(mPhase);
  }

private:
  TremoloParams mParams;
  double mPhase = 0.0;
  double mSampleRate = 48000.0;
};
