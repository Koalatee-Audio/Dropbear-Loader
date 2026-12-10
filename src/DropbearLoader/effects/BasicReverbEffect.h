#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "IEffect.h"
#include "DspUtils.h"

enum class BasicReverbMode : int
{
  Spring = 0,
  Hall = 1,
  Plate = 2,
  Room = 3,
  Chamber = 4,
};

inline const char* BasicReverbModeLabel(BasicReverbMode m)
{
  switch (m)
  {
    case BasicReverbMode::Spring: return "SPRING";
    case BasicReverbMode::Hall: return "HALL";
    case BasicReverbMode::Plate: return "PLATE";
    case BasicReverbMode::Room: return "ROOM";
    case BasicReverbMode::Chamber: return "CHAMBER";
  }
  return "HALL";
}

struct BasicReverbParams
{
  BasicReverbMode mode = BasicReverbMode::Hall;
  double reverb = 0.35; // 0..1, amount added (not dry/wet mix in the usual sense; we add wet)
};

class BasicReverbEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::Reverb;
  // EffectName is the pedal title; DisplayName is the brand-prefixed list entry.
  static constexpr const char* EffectName = "Reverb";
  static constexpr const char* DisplayName = "STD Reverb";

  explicit BasicReverbEffect(const BasicReverbParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::BasicReverb; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    InitDelays();
    UpdateModeParams();
    Flush();
  }

  void Flush() override
  {
    for (auto& c : mComb) std::fill(c.buf.begin(), c.buf.end(), 0.0);
    for (auto& a : mAllpass) std::fill(a.buf.begin(), a.buf.end(), 0.0);
    for (auto& c : mComb) c.idx = 0;
    for (auto& a : mAllpass) a.idx = 0;
  }

  void SetParams(const BasicReverbParams& p)
  {
    const bool modeChanged = p.mode != mParams.mode;
    mParams = p;
    // Recalc feedback/damping when mode changes
    UpdateModeParams();
    // Mode changes the comb/allpass lengths. Buffers are pre-sized in Reset(),
    // so this only reconfigures them - no allocation in the audio callback.
    if (modeChanged)
      ApplyModeDelays();
  }

  const BasicReverbParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    if (!buffers || numBuffers <= 0 || nFrames <= 0) return;
    const double amount = std::clamp(mParams.reverb, 0.0, 1.0);
    if (amount <= 0.0001) return;

    UpdateModeParams();

    for (int b = 0; b < numBuffers; b++)
    {
      iplug::sample* buf = buffers[b];
      if (!buf) continue;
      for (int i = 0; i < nFrames; i++)
      {
        const double input = static_cast<double>(buf[i]);
        double out = 0.0;
        // Comb filters
        for (int c = 0; c < kNumCombs; c++)
        {
          Comb& comb = mComb[static_cast<size_t>(c)];
          const double y = DspUtils::SanitizeState(comb.buf[static_cast<size_t>(comb.idx)]);
          comb.filterstore = DspUtils::SanitizeState(y * (1.0 - mDamping) + comb.filterstore * mDamping);
          comb.buf[static_cast<size_t>(comb.idx)] =
            DspUtils::SanitizeState(input + comb.filterstore * mFeedback[c]);
          comb.idx++;
          if (comb.idx >= comb.size) comb.idx = 0;
          out += y;
        }
        out /= static_cast<double>(kNumCombs);
        // Allpass filters
        for (int a = 0; a < kNumAllpasses; a++)
        {
          Allpass& ap = mAllpass[static_cast<size_t>(a)];
          const double bufout = DspUtils::SanitizeState(ap.buf[static_cast<size_t>(ap.idx)]);
          const double y = -out + bufout;
          ap.buf[static_cast<size_t>(ap.idx)] = DspUtils::SanitizeState(out + bufout * 0.5);
          ap.idx++;
          if (ap.idx >= ap.size) ap.idx = 0;
          out = y;
        }
        // Add reverb (not wet/dry mix replacing dry): output = dry + wet*amount
        buf[i] = static_cast<iplug::sample>(input + out * amount);
      }
    }
  }

private:
  struct Comb { std::vector<double> buf; int idx = 0; int size = 1; double filterstore = 0.0; };
  struct Allpass { std::vector<double> buf; int idx = 0; int size = 1; };

  static constexpr int kNumCombs = 4;
  static constexpr int kNumAllpasses = 2;

  void InitDelays()
  {
    const double sr = mSampleRate;
    // Capacity for the longest mode (Hall), so switching modes never resizes.
    const int maxComb = std::max(8, static_cast<int>(sr * 0.0741) + 4);
    const int maxAp = std::max(8, static_cast<int>(sr * 0.0051) + 4);

    for (auto& c : mComb)
      c.buf.assign(static_cast<size_t>(maxComb), 0.0);
    for (auto& a : mAllpass)
      a.buf.assign(static_cast<size_t>(maxAp), 0.0);

    ApplyModeDelays();
  }

  // Sets each comb/allpass logical length for the current mode and clears the
  // active region. Allocation-free once InitDelays() has sized the buffers.
  void ApplyModeDelays()
  {
    const double sr = mSampleRate;
    int combSizes[kNumCombs];
    int apSizes[kNumAllpasses];

    if (mParams.mode == BasicReverbMode::Spring)
    {
      combSizes[0] = static_cast<int>(sr * 0.0297);
      combSizes[1] = static_cast<int>(sr * 0.0371);
      combSizes[2] = static_cast<int>(sr * 0.0411);
      combSizes[3] = static_cast<int>(sr * 0.0437);
      apSizes[0] = static_cast<int>(sr * 0.0050);
      apSizes[1] = static_cast<int>(sr * 0.0017);
    }
    else if (mParams.mode == BasicReverbMode::Plate)
    {
      combSizes[0] = static_cast<int>(sr * 0.0253);
      combSizes[1] = static_cast<int>(sr * 0.0319);
      combSizes[2] = static_cast<int>(sr * 0.0337);
      combSizes[3] = static_cast<int>(sr * 0.0389);
      apSizes[0] = static_cast<int>(sr * 0.0047);
      apSizes[1] = static_cast<int>(sr * 0.0015);
    }
    else if (mParams.mode == BasicReverbMode::Room)
    {
      combSizes[0] = static_cast<int>(sr * 0.0173);
      combSizes[1] = static_cast<int>(sr * 0.0197);
      combSizes[2] = static_cast<int>(sr * 0.0231);
      combSizes[3] = static_cast<int>(sr * 0.0257);
      apSizes[0] = static_cast<int>(sr * 0.0031);
      apSizes[1] = static_cast<int>(sr * 0.0011);
    }
    else if (mParams.mode == BasicReverbMode::Chamber)
    {
      combSizes[0] = static_cast<int>(sr * 0.0331);
      combSizes[1] = static_cast<int>(sr * 0.0401);
      combSizes[2] = static_cast<int>(sr * 0.0457);
      combSizes[3] = static_cast<int>(sr * 0.0503);
      apSizes[0] = static_cast<int>(sr * 0.0043);
      apSizes[1] = static_cast<int>(sr * 0.0017);
    }
    else // Hall
    {
      combSizes[0] = static_cast<int>(sr * 0.0462);
      combSizes[1] = static_cast<int>(sr * 0.0580);
      combSizes[2] = static_cast<int>(sr * 0.0637);
      combSizes[3] = static_cast<int>(sr * 0.0741);
      apSizes[0] = static_cast<int>(sr * 0.0051);
      apSizes[1] = static_cast<int>(sr * 0.0019);
    }

    for (int c = 0; c < kNumCombs; c++)
    {
      Comb& comb = mComb[static_cast<size_t>(c)];
      if (comb.buf.empty())
        continue;
      comb.size = std::clamp(std::max(8, combSizes[c]), 8, static_cast<int>(comb.buf.size()));
      comb.idx = 0;
      comb.filterstore = 0.0;
      std::fill(comb.buf.begin(), comb.buf.begin() + comb.size, 0.0);
    }

    for (int a = 0; a < kNumAllpasses; a++)
    {
      Allpass& ap = mAllpass[static_cast<size_t>(a)];
      if (ap.buf.empty())
        continue;
      ap.size = std::clamp(std::max(8, apSizes[a]), 8, static_cast<int>(ap.buf.size()));
      ap.idx = 0;
      std::fill(ap.buf.begin(), ap.buf.begin() + ap.size, 0.0);
    }
  }

  void UpdateModeParams()
  {
    // Adjust feedback based on mode (keeps reverb time reasonable)
    if (mParams.mode == BasicReverbMode::Spring)
    {
      mFeedback = {0.72, 0.74, 0.75, 0.76};
      mDamping = 0.75;
    }
    else if (mParams.mode == BasicReverbMode::Plate)
    {
      mFeedback = {0.78, 0.80, 0.81, 0.82};
      mDamping = 0.55;
    }
    else if (mParams.mode == BasicReverbMode::Room)
    {
      mFeedback = {0.66, 0.68, 0.70, 0.71};
      mDamping = 0.80;
    }
    else if (mParams.mode == BasicReverbMode::Chamber)
    {
      mFeedback = {0.76, 0.78, 0.79, 0.80};
      mDamping = 0.55;
    }
    else
    {
      mFeedback = {0.82, 0.84, 0.85, 0.86};
      mDamping = 0.35;
    }
  }

  BasicReverbParams mParams;
  double mSampleRate = 48000.0;
  double mDamping = 0.5;
  std::array<double, kNumCombs> mFeedback = {0.8, 0.8, 0.8, 0.8};
  std::array<Comb, kNumCombs> mComb;
  std::array<Allpass, kNumAllpasses> mAllpass;
};
