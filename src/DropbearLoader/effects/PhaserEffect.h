#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "DspUtils.h"
#include "IEffect.h"

/** Serializable parameters for the Phaser pedal. */
struct PhaserParams
{
  double rate = 0.4;     // Hz
  double depth = 60.0;   // %
  double feedback = 40.0; // %
  double mix = 50.0;     // %
  double stages = 1.0;   // choice index: 4 / 6 / 8 / 12 allpass stages
};

/** Maps the STAGES selector index onto an allpass stage count. */
inline int PhaserStageCount(double index)
{
  static constexpr int kCounts[4] = {4, 6, 8, 12};
  return kCounts[std::clamp(static_cast<int>(std::lround(index)), 0, 3)];
}

/** Cascaded first-order allpass stages swept by an LFO, with feedback. */
class PhaserEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Modulation;
  static constexpr const char* EffectName = "Phaser";
  static constexpr const char* DisplayName = "STD Phaser";

  explicit PhaserEffect(const PhaserParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::Phaser; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    for (auto& states : mAp)
      for (auto& state : states)
        state = {};
    mFeedback = {0.0, 0.0};
    for (int i = 0; i < 2; i++)
      mLfo[static_cast<size_t>(i)].Reset(mSampleRate, mParams.rate, i == 0 ? 0.0 : 0.5);
  }

  void Flush() override
  {
    for (auto& states : mAp)
      for (auto& state : states)
        state = {};
    mFeedback = {0.0, 0.0};
  }

  void SetParams(const PhaserParams& p) { mParams = p; }
  const PhaserParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    if (buffers == nullptr || nFrames <= 0)
      return;

    const int stages = PhaserStageCount(mParams.stages);
    const double depth = std::clamp(mParams.depth / 100.0, 0.0, 1.0);
    const double feedback = std::clamp(mParams.feedback / 100.0, 0.0, 1.0) * 0.85;
    const double mix = std::clamp(mParams.mix / 100.0, 0.0, 1.0);

    for (int b = 0; b < numBuffers; b++)
    {
      iplug::sample* buf = buffers[b];
      if (buf == nullptr)
        continue;

      const int slot = b % 2;
      DspUtils::Lfo& lfo = mLfo[static_cast<size_t>(slot)];
      lfo.SetRate(mParams.rate);
      auto& states = mAp[static_cast<size_t>(slot)];
      double& feedbackSample = mFeedback[static_cast<size_t>(slot)];

      for (int i = 0; i < nFrames; i++)
      {
        const double dry = static_cast<double>(buf[i]);
        const double mod = lfo.Next(DspUtils::Lfo::Shape::Sine);
        // 300 Hz .. 3 kHz sweep, scaled by DEPTH around the middle.
        const double t = 0.5 + 0.5 * mod * depth;
        const double freq = 300.0 * std::pow(10.0, t);
        const double tanValue = std::tan(3.141592653589793 * std::clamp(freq, 20.0, mSampleRate * 0.45) / mSampleRate);
        const double a = (tanValue - 1.0) / (tanValue + 1.0);

        double x = dry + feedbackSample * feedback;
        for (int s = 0; s < stages; s++)
        {
          ApState& state = states[static_cast<size_t>(s)];
          const double y = a * x + state.x1 - a * state.y1;
          state.x1 = x;
          state.y1 = y;
          x = y;
        }
        feedbackSample = x;
        buf[i] = static_cast<iplug::sample>(dry * (1.0 - mix) + x * mix);
      }
    }
  }

private:
  struct ApState
  {
    double x1 = 0.0;
    double y1 = 0.0;
  };

  static constexpr int kMaxStages = 12;

  PhaserParams mParams;
  std::array<std::array<ApState, kMaxStages>, 2> mAp;
  std::array<double, 2> mFeedback = {0.0, 0.0};
  std::array<DspUtils::Lfo, 2> mLfo;
  double mSampleRate = 48000.0;
};
