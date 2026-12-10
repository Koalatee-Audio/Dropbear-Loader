#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "DspUtils.h"
#include "IEffect.h"

/** Serializable parameters for the Octaver pedal. */
struct OctaverParams
{
  double octDown = 50.0; // % level of the octave-down voice
  double octUp = 0.0;   // % level of the octave-up voice
  double mix = 35.0;    // % dry/wet
  double tone = 60.0;   // %
};

/**
 * Octaver with a deliberately simple pitch shifter: the octave-down voice is a
 * two-head granular delay (each head reads at half speed behind a raised-cosine
 * window, so the crossfade sums to unity), and the octave-up voice is a
 * rectified + filtered signal. This trades some fidelity for low CPU and no
 * latency; a phase vocoder would be the next step if quality matters.
 */
class OctaverEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Modulation;
  static constexpr const char* EffectName = "Octaver";
  static constexpr const char* DisplayName = "STD Octaver";

  explicit OctaverEffect(const OctaverParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::Octaver; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    mWindowSamples = std::max(64, static_cast<int>(0.030 * mSampleRate));
    mBaseSamples = std::max(2, static_cast<int>(0.005 * mSampleRate));
    const int capacity = mBaseSamples + mWindowSamples + 4;
    for (auto& ring : mRing)
      ring.assign(static_cast<size_t>(capacity), iplug::sample(0));
    ClearState();
  }

  void Flush() override { ClearState(); }

  void SetParams(const OctaverParams& p) { mParams = p; }
  const OctaverParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    if (buffers == nullptr || nFrames <= 0)
      return;

    const double downLevel = std::clamp(mParams.octDown / 100.0, 0.0, 1.0);
    const double upLevel = std::clamp(mParams.octUp / 100.0, 0.0, 1.0);
    const double mix = std::clamp(mParams.mix / 100.0, 0.0, 1.0);
    const double toneCoeff = DspUtils::LowPassCoeff(300.0 * std::pow(20.0, std::clamp(mParams.tone / 100.0, 0.0, 1.0)),
                                                    mSampleRate);
    const double upLpCoeff = DspUtils::LowPassCoeff(1600.0, mSampleRate);
    const double upHpCoeff = DspUtils::LowPassCoeff(30.0, mSampleRate);
    const double phaseStep = 0.5 / static_cast<double>(mWindowSamples);

    for (int b = 0; b < numBuffers; b++)
    {
      iplug::sample* buf = buffers[b];
      if (buf == nullptr)
        continue;

      const int slot = b % 2;
      auto& ring = mRing[static_cast<size_t>(slot)];
      int& write = mWrite[static_cast<size_t>(slot)];
      auto& phases = mPhase[static_cast<size_t>(slot)];
      DspUtils::OnePole& upLp = mUpLp[static_cast<size_t>(slot)];
      DspUtils::OnePole& upHp = mUpHp[static_cast<size_t>(slot)];
      DspUtils::OnePole& tone = mTone[static_cast<size_t>(slot)];
      const int capacity = static_cast<int>(ring.size());

      for (int i = 0; i < nFrames; i++)
      {
        const double input = static_cast<double>(buf[i]);
        ring[static_cast<size_t>(write)] = static_cast<iplug::sample>(input);

        double down = 0.0;
        for (int h = 0; h < 2; h++)
        {
          const double phase = phases[static_cast<size_t>(h)];
          const double delay = static_cast<double>(mBaseSamples) + phase * static_cast<double>(mWindowSamples);
          const double window = 0.5 - 0.5 * std::cos(2.0 * 3.141592653589793 * phase);
          down += ReadDelayed(ring, write, delay) * window;
          double next = phase + phaseStep;
          if (next >= 1.0)
            next -= 1.0;
          phases[static_cast<size_t>(h)] = next;
        }

        // Octave up: rectified fundamental, DC removed and low-passed.
        double up = upHp.HighPass(upLp.LowPass(std::fabs(input), upLpCoeff), upHpCoeff);
        up *= 0.8;

        double wet = downLevel * down + upLevel * up;
        wet = tone.LowPass(wet, toneCoeff);

        write = (write + 1) % capacity;
        buf[i] = static_cast<iplug::sample>(input * (1.0 - mix) + wet * mix);
      }
    }
  }

private:
  // Clears DSP state without resizing anything, so Flush() is safe in the
  // audio callback.
  void ClearState()
  {
    for (auto& ring : mRing)
      std::fill(ring.begin(), ring.end(), iplug::sample(0));
    mWrite = {0, 0};
    mPhase = {{{0.0, 0.5}, {0.0, 0.5}}};
    for (auto& lp : mUpLp) lp.Reset();
    for (auto& hp : mUpHp) hp.Reset();
    for (auto& tone : mTone) tone.Reset();
  }

  /** Fractional read \p delay samples behind the current write position. */
  static double ReadDelayed(const std::vector<iplug::sample>& ring, int write, double delay)
  {
    const int capacity = static_cast<int>(ring.size());
    const double pos = static_cast<double>(write) - delay;
    int whole = static_cast<int>(std::floor(pos));
    const double frac = pos - static_cast<double>(whole);
    while (whole < 0) whole += capacity;
    const int next = (whole + 1) % capacity;
    return static_cast<double>(ring[static_cast<size_t>(whole % capacity)]) * (1.0 - frac) +
           static_cast<double>(ring[static_cast<size_t>(next)]) * frac;
  }

  OctaverParams mParams;
  std::array<std::vector<iplug::sample>, 2> mRing;
  std::array<int, 2> mWrite = {0, 0};
  std::array<std::array<double, 2>, 2> mPhase = {{{0.0, 0.5}, {0.0, 0.5}}};
  std::array<DspUtils::OnePole, 2> mUpLp;
  std::array<DspUtils::OnePole, 2> mUpHp;
  std::array<DspUtils::OnePole, 2> mTone;
  int mWindowSamples = 1440;
  int mBaseSamples = 240;
  double mSampleRate = 48000.0;
};
