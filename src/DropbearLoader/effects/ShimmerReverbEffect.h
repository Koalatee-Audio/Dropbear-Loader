#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "DspUtils.h"
#include "IEffect.h"

/** Serializable parameters for the Shimmer Reverb pedal. */
struct ShimmerReverbParams
{
  double reverb = 35.0;  // %
  double shimmer = 25.0; // %
  double tone = 50.0;    // %
};

/**
 * Reverb whose comb feedback is fed by an octave-up stage, so the tail climbs
 * in pitch (classic shimmer). The octave is a rectified + filtered signal, the
 * same inexpensive approach as the Octaver; a tanh bounds the feedback.
 */
class ShimmerReverbEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Reverb;
  static constexpr const char* EffectName = "Shimmer";
  static constexpr const char* DisplayName = "STD Shimmer";

  explicit ShimmerReverbEffect(const ShimmerReverbParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::ShimmerReverb; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    InitDelays();
    Flush();
  }

  void Flush() override
  {
    for (auto& comb : mComb)
    {
      std::fill(comb.buf.begin(), comb.buf.end(), 0.0);
      comb.idx = 0;
      comb.filterstore = 0.0;
    }
    for (auto& allpass : mAllpass)
    {
      std::fill(allpass.buf.begin(), allpass.buf.end(), 0.0);
      allpass.idx = 0;
    }
    for (auto& f : mShimmerLp) f.Reset();
    for (auto& f : mShimmerHp) f.Reset();
    for (auto& f : mTone) f.Reset();
    mShimmerFeedback = {0.0, 0.0};
  }

  void SetParams(const ShimmerReverbParams& p) { mParams = p; }
  const ShimmerReverbParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    if (buffers == nullptr || numBuffers <= 0 || nFrames <= 0)
      return;

    const double amount = std::clamp(mParams.reverb / 100.0, 0.0, 1.0);
    if (amount <= 0.0001)
      return;

    const double shimmer = std::clamp(mParams.shimmer / 100.0, 0.0, 1.0);
    const double toneCoeff = DspUtils::LowPassCoeff(500.0 * std::pow(24.0, std::clamp(mParams.tone / 100.0, 0.0, 1.0)),
                                                    mSampleRate);
    const double upLpCoeff = DspUtils::LowPassCoeff(1200.0, mSampleRate);
    const double upHpCoeff = DspUtils::LowPassCoeff(40.0, mSampleRate);

    for (int b = 0; b < numBuffers; b++)
    {
      iplug::sample* buf = buffers[b];
      if (buf == nullptr)
        continue;

      const int slot = b % 2;
      DspUtils::OnePole& lp = mShimmerLp[static_cast<size_t>(slot)];
      DspUtils::OnePole& hp = mShimmerHp[static_cast<size_t>(slot)];
      DspUtils::OnePole& tone = mTone[static_cast<size_t>(slot)];
      double& shimmerFb = mShimmerFeedback[static_cast<size_t>(slot)];

      for (int i = 0; i < nFrames; i++)
      {
        const double input = static_cast<double>(buf[i]);
        double out = 0.0;

        for (int c = 0; c < kNumCombs; c++)
        {
          Comb& comb = mComb[static_cast<size_t>(c)];
          const double y = DspUtils::SanitizeState(comb.buf[static_cast<size_t>(comb.idx)]);
          comb.filterstore = DspUtils::SanitizeState(y * (1.0 - mDamping) + comb.filterstore * mDamping);
          comb.buf[static_cast<size_t>(comb.idx)] =
            DspUtils::SanitizeState(input + shimmerFb * shimmer + comb.filterstore * mFeedback[static_cast<size_t>(c)]);
          comb.idx++;
          if (comb.idx >= comb.size)
            comb.idx = 0;
          out += y;
        }
        out /= static_cast<double>(kNumCombs);

        for (int a = 0; a < kNumAllpasses; a++)
        {
          Allpass& ap = mAllpass[static_cast<size_t>(a)];
          const double bufout = DspUtils::SanitizeState(ap.buf[static_cast<size_t>(ap.idx)]);
          const double y = -out + bufout;
          ap.buf[static_cast<size_t>(ap.idx)] = DspUtils::SanitizeState(out + bufout * 0.5);
          ap.idx++;
          if (ap.idx >= ap.size)
            ap.idx = 0;
          out = y;
        }

        // Octave-up stage feeding the comb inputs on the next sample.
        const double up = hp.HighPass(lp.LowPass(std::fabs(out), upLpCoeff), upHpCoeff);
        shimmerFb = DspUtils::SanitizeState(std::tanh(up * 3.0) * 0.5);

        out = tone.LowPass(out, toneCoeff);
        buf[i] = static_cast<iplug::sample>(input + out * amount);
      }
    }
  }

private:
  struct Comb
  {
    std::vector<double> buf;
    int idx = 0;
    int size = 1;
    double filterstore = 0.0;
  };
  struct Allpass
  {
    std::vector<double> buf;
    int idx = 0;
    int size = 1;
  };

  static constexpr int kNumCombs = 4;
  static constexpr int kNumAllpasses = 2;

  void InitDelays()
  {
    const double sr = mSampleRate;
    const int combSizes[kNumCombs] = {
      static_cast<int>(sr * 0.0411), static_cast<int>(sr * 0.0497),
      static_cast<int>(sr * 0.0561), static_cast<int>(sr * 0.0643)};
    const int apSizes[kNumAllpasses] = {static_cast<int>(sr * 0.0050), static_cast<int>(sr * 0.0017)};

    for (int c = 0; c < kNumCombs; c++)
    {
      mComb[static_cast<size_t>(c)].size = std::max(8, combSizes[c]);
      mComb[static_cast<size_t>(c)].buf.assign(static_cast<size_t>(mComb[static_cast<size_t>(c)].size), 0.0);
      mComb[static_cast<size_t>(c)].idx = 0;
      mComb[static_cast<size_t>(c)].filterstore = 0.0;
    }
    for (int a = 0; a < kNumAllpasses; a++)
    {
      mAllpass[static_cast<size_t>(a)].size = std::max(8, apSizes[a]);
      mAllpass[static_cast<size_t>(a)].buf.assign(static_cast<size_t>(mAllpass[static_cast<size_t>(a)].size), 0.0);
      mAllpass[static_cast<size_t>(a)].idx = 0;
    }
  }

  ShimmerReverbParams mParams;
  double mSampleRate = 48000.0;
  double mDamping = 0.45;
  std::array<double, kNumCombs> mFeedback = {0.80, 0.82, 0.83, 0.84};
  std::array<Comb, kNumCombs> mComb;
  std::array<Allpass, kNumAllpasses> mAllpass;
  std::array<DspUtils::OnePole, 2> mShimmerLp;
  std::array<DspUtils::OnePole, 2> mShimmerHp;
  std::array<DspUtils::OnePole, 2> mTone;
  std::array<double, 2> mShimmerFeedback = {0.0, 0.0};
};
