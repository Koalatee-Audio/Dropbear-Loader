#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "DspUtils.h"
#include "IEffect.h"

/** Serializable parameters for the Envelope Filter pedal. */
struct EnvelopeFilterParams
{
  double sens = 50.0;      // %
  double q = 60.0;         // %
  double range = 50.0;     // %
  double direction = 0.0;  // choice index: UP / DOWN
};

/**
 * Envelope follower driving a resonant band-pass: classic funk wah. The filter
 * coefficients update every short chunk (the SVF is block-based), while the
 * envelope runs per sample.
 */
class EnvelopeFilterEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Modulation;
  static constexpr const char* EffectName = "Envelope Filter";
  static constexpr const char* DisplayName = "STD Envelope Filter";

  explicit EnvelopeFilterEffect(const EnvelopeFilterParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::EnvelopeFilter; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    for (auto& filter : mSvf)
      filter.SetSampleRate(mSampleRate);
    mEnv = {0.0, 0.0};
  }

  void Flush() override { mEnv = {0.0, 0.0}; }

  void SetParams(const EnvelopeFilterParams& p) { mParams = p; }
  const EnvelopeFilterParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    if (buffers == nullptr || nFrames <= 0)
      return;

    const double attack = DspUtils::ExpCoeffSeconds(0.002, mSampleRate);
    const double release = DspUtils::ExpCoeffSeconds(0.080, mSampleRate);
    const double q = 0.5 + std::clamp(mParams.q / 100.0, 0.0, 1.0) * 8.0;
    const double sensitivity = 0.5 + std::clamp(mParams.sens / 100.0, 0.0, 1.0) * 6.0;
    const double span = 0.4 + std::clamp(mParams.range / 100.0, 0.0, 1.0) * 0.6;
    const bool down = static_cast<int>(std::lround(mParams.direction)) >= 1;
    constexpr int kChunk = 32;

    for (int b = 0; b < numBuffers; b++)
    {
      iplug::sample* buf = buffers[b];
      if (buf == nullptr)
        continue;

      const int slot = b % 2;
      iplug::SVF<double>& filter = mSvf[static_cast<size_t>(slot)];
      double env = mEnv[static_cast<size_t>(slot)];

      for (int start = 0; start < nFrames; start += kChunk)
      {
        const int frames = std::min(kChunk, nFrames - start);

        for (int i = 0; i < frames; i++)
        {
          const double x = std::fabs(static_cast<double>(buf[start + i]));
          env += ((x > env) ? attack : release) * (x - env);
        }

        double t = std::clamp(env * sensitivity * span, 0.0, 1.0);
        if (down)
          t = 1.0 - t;
        const double freq = 150.0 * std::pow(2500.0 / 150.0, t);
        DspUtils::ConfigureSvf(filter, iplug::SVF<double>::kBandPass, freq, q, mSampleRate);

        iplug::sample* chunk = buf + start;
        filter.ProcessBlock(&chunk, &chunk, 1, frames);
      }

      mEnv[static_cast<size_t>(slot)] = env;
    }
  }

private:
  EnvelopeFilterParams mParams;
  std::array<iplug::SVF<double>, 2> mSvf;
  std::array<double, 2> mEnv = {0.0, 0.0};
  double mSampleRate = 48000.0;
};
