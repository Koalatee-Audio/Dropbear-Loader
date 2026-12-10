#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "DspUtils.h"
#include "IEffect.h"

/** Serializable parameters for the Graphic EQ pedal. */
struct GraphicEqParams
{
  std::array<double, 5> bands = {50.0, 50.0, 50.0, 50.0, 50.0}; // % (50 = flat)
  double level = 50.0;                                          // % (50 = unity)
};

/** Five fixed peaking bands plus an output trim. */
class GraphicEqEffect final : public IEffect
{
public:
  static constexpr EffectCategory Category = EffectCategory::EQ;
  static constexpr const char* EffectName = "Graphic EQ";
  static constexpr const char* DisplayName = "STD Graphic EQ";

  explicit GraphicEqEffect(const GraphicEqParams& p) : mParams(p) {}

  EffectType Type() const override { return EffectType::GraphicEq; }

  void Reset(double sampleRate, int /*maxBlockSize*/) override
  {
    mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    for (auto& perBuffer : mFilters)
      for (auto& filter : perBuffer)
        filter.SetSampleRate(mSampleRate);
  }

  void Flush() override
  {
    for (auto& perBuffer : mFilters)
      for (auto& filter : perBuffer)
        filter.Reset();
  }

  void SetParams(const GraphicEqParams& p) { mParams = p; }
  const GraphicEqParams& Params() const { return mParams; }

  void Process(iplug::sample** buffers, int numBuffers, int nFrames) override
  {
    if (buffers == nullptr || nFrames <= 0)
      return;

    static constexpr double kFrequencies[5] = {100.0, 300.0, 1000.0, 3000.0, 8000.0};
    const double level = std::pow(10.0, (std::clamp(mParams.level, 0.0, 100.0) - 50.0) * 0.4 / 20.0);

    for (int b = 0; b < numBuffers; b++)
    {
      iplug::sample* buf = buffers[b];
      if (buf == nullptr)
        continue;

      const int slot = b % 2;
      iplug::sample* ptr = buf;
      for (int band = 0; band < 5; band++)
      {
        const double gainDb = (std::clamp(mParams.bands[static_cast<size_t>(band)], 0.0, 100.0) - 50.0) * 0.24;
        iplug::SVF<double>& filter = mFilters[static_cast<size_t>(slot)][static_cast<size_t>(band)];
        DspUtils::ConfigureSvf(filter, iplug::SVF<double>::kBell, kFrequencies[band], 1.0, mSampleRate, gainDb);
        filter.ProcessBlock(&ptr, &ptr, 1, nFrames);
      }

      for (int i = 0; i < nFrames; i++)
        buf[i] = static_cast<iplug::sample>(static_cast<double>(buf[i]) * level);
    }
  }

private:
  GraphicEqParams mParams;
  std::array<std::array<iplug::SVF<double>, 5>, 2> mFilters;
  double mSampleRate = 48000.0;
};
