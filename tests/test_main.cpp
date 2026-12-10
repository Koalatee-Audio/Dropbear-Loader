#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "AutoLevel.h"
#include "BandCompressor.h"
#include "BandSplitter.h"
#include "DspUtils.h"
#include "FxHandoff.h"
#include "GainRange.h"
#include "IPlugParameter.h"
#include "MeterMath.h"
#include "config.h"
#include "ModelSweep.h"
#include "NoiseGate.h"
#include "PresetManager.h"
#include "PresetList.h"
#include "ReverbMix.h"
#include "ReverbNormalizer.h"
#include "ReverbStage.h"
#include "StateFormat.h"
#include "ToneEq.h"
#include "UiListingCache.h"

static_assert(std::string_view(PLUG_CHANNEL_IO) == "1-1 2-2",
              "The host I/O must stay stereo at most");
static_assert(APP_NUM_CHANNELS == 2, "The standalone app must stay stereo at most");

namespace
{
int gFailures = 0;

void ReportFailure(const char* file, int line, const std::string& expression)
{
  std::cerr << file << ":" << line << ": " << expression << '\n';
  ++gFailures;
}

#define CHECK(expr)                                                                                    \
  do                                                                                                   \
  {                                                                                                    \
    if (!(expr))                                                                                       \
      ReportFailure(__FILE__, __LINE__, #expr);                                                        \
  } while (false)

#define CHECK_CLOSE(actual, expected, tolerance)                                                       \
  do                                                                                                   \
  {                                                                                                    \
    const double actualValue = static_cast<double>(actual);                                            \
    const double expectedValue = static_cast<double>(expected);                                        \
    const double toleranceValue = static_cast<double>(tolerance);                                      \
    if (std::abs(actualValue - expectedValue) > toleranceValue)                                        \
    {                                                                                                  \
      ReportFailure(__FILE__, __LINE__,                                                                \
                    std::string(#actual) + " (" + std::to_string(actualValue) + ") != " + #expected + \
                      " (" + std::to_string(expectedValue) + ") +/- " + std::to_string(toleranceValue)); \
    }                                                                                                  \
  } while (false)

double Rms(const std::vector<iplug::sample>& values, int from, int to)
{
  double sum = 0.0;
  for (int i = from; i < to; i++)
  {
    const double value = static_cast<double>(values[static_cast<size_t>(i)]);
    sum += value * value;
  }

  return std::sqrt(sum / static_cast<double>(to - from));
}

std::string RepeatedCodePoints(char32_t codePoint, int count)
{
  std::string result;
  for (int i = 0; i < count; i++)
    PresetManager::AppendUtf8(result, codePoint);

  return result;
}

/** Owns a unique temporary root and always restores the global test-root override. */
class ScopedPresetTestRoot
{
public:
  ScopedPresetTestRoot()
  {
    const auto base = std::filesystem::temp_directory_path();
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();

    for (int attempt = 0; attempt < 100; attempt++)
    {
      mPath = base / ("dropbear_loader_preset_tests_" + std::to_string(stamp) + "_" + std::to_string(attempt));
      std::error_code error;
      if (std::filesystem::create_directory(mPath, error) && !error)
      {
        mOwned = true;
        break;
      }
    }

    PresetManager::SetRootPathForTesting(mPath);
  }

  ~ScopedPresetTestRoot()
  {
    PresetManager::ClearRootPathForTesting();

    if (mOwned)
    {
      std::error_code error;
      std::filesystem::remove_all(mPath, error);
    }
  }

  const std::filesystem::path& Path() const { return mPath; }

private:
  std::filesystem::path mPath;
  bool mOwned = false;
};

void TestNoiseGateDetectSmooth()
{
  NoiseGate gate;
  gate.Reset(48000.0);
  gate.SetEnabled(true);
  gate.SetThresholdDb(-60.0);

  std::vector<iplug::sample> block(256, static_cast<iplug::sample>(1.0));
  gate.Process(block.data(), static_cast<int>(block.size()));
  CHECK_CLOSE(gate.GetEnvelope(), 1.0, 1e-6);

  block[0] = 0.0;
  gate.Process(block.data(), 1);

  const double detectCoeff = DspUtils::ExpCoeff(NoiseGate::kDefaultDetectSmoothMs, 48000.0);
  const double expected = 1.0 - detectCoeff;
  CHECK_CLOSE(gate.GetEnvelope(), expected, 1e-6);
}

void TestNoiseGateDetectSmoothControl()
{
  NoiseGate gate;
  gate.Reset(48000.0);
  gate.SetEnabled(true);
  gate.SetThresholdDb(-60.0);
  gate.SetTiming(NoiseGate::kDefaultAttackMs, NoiseGate::kDefaultCloseFadeMs, 24.0, 0.0, 0.0);

  std::vector<iplug::sample> block(256, static_cast<iplug::sample>(1.0));
  gate.Process(block.data(), static_cast<int>(block.size()));
  CHECK_CLOSE(gate.GetEnvelope(), 1.0, 1e-6);

  block[0] = 0.0;
  gate.Process(block.data(), 1);
  const double slowCoeff = DspUtils::ExpCoeff(24.0, 48000.0);
  CHECK_CLOSE(gate.GetEnvelope(), 1.0 - slowCoeff, 1e-6);

  std::fill(block.begin(), block.end(), static_cast<iplug::sample>(1.0));
  gate.Process(block.data(), static_cast<int>(block.size()));
  gate.SetTiming(NoiseGate::kDefaultAttackMs, NoiseGate::kDefaultCloseFadeMs, 6.0, 0.0, 0.0);

  block[0] = 0.0;
  gate.Process(block.data(), 1);
  const double fastCoeff = DspUtils::ExpCoeff(6.0, 48000.0);
  CHECK_CLOSE(gate.GetEnvelope(), 1.0 - fastCoeff, 1e-6);
}

void TestNoiseGateCloseFadeControl()
{
  std::vector<iplug::sample> loud(4096, static_cast<iplug::sample>(1.0));
  iplug::sample silent = 0.0;

  const auto measureCloseMs = [&](double closeFadeMs) {
    NoiseGate gate;
    gate.Reset(48000.0);
    gate.SetEnabled(true);
    gate.SetThresholdDb(-60.0);
    gate.SetTiming(NoiseGate::kDefaultAttackMs, closeFadeMs, 0.01, 0.0, 0.0);
    gate.Process(loud.data(), static_cast<int>(loud.size()));

    int frames = 0;

    while (gate.GetGain() > 1e-6 && frames < 48000)
    {
      gate.Process(&silent, 1);
      frames++;
    }

    return 1000.0 * static_cast<double>(frames) / 48000.0;
  };

  const double slowMs = measureCloseMs(40.0);
  const double fastMs = measureCloseMs(10.0);

  // Closing is a finite fade, so CLOSE FADE is the actual time to silence
  // rather than the time constant of a long exponential tail.
  CHECK_CLOSE(slowMs, 40.0, 3.0);
  CHECK_CLOSE(fastMs, 10.0, 3.0);
  CHECK(slowMs > fastMs * 2.5);
}

void TestNoiseGatePalmMuteCloseTiming()
{
  NoiseGate gate;
  gate.Reset(48000.0);
  gate.SetEnabled(true);
  gate.SetThresholdDb(-60.0);

  std::vector<iplug::sample> note(4800, static_cast<iplug::sample>(1.0));
  gate.Process(note.data(), static_cast<int>(note.size()));
  CHECK(gate.GetGain() > 0.99);

  iplug::sample silent = 0.0;
  int frames = 0;

  while (gate.GetGain() > 1e-4 && frames < 9600)
  {
    gate.Process(&silent, 1);
    frames++;
  }

  const double closeMs = 1000.0 * static_cast<double>(frames) / 48000.0;
  CHECK(closeMs >= 50.0);
  CHECK(closeMs <= 100.0);
}

void TestNoiseGateSidechain()
{
  NoiseGate gate;
  gate.Reset(48000.0);
  gate.SetEnabled(true);
  gate.SetThresholdDb(-60.0);

  std::vector<iplug::sample> sidechain(4800, static_cast<iplug::sample>(1.0));
  std::vector<iplug::sample> input(4800, static_cast<iplug::sample>(0.5));
  std::vector<iplug::sample> output(4800, static_cast<iplug::sample>(0.0));

  gate.Process(sidechain.data(), input.data(), output.data(), static_cast<int>(output.size()));
  CHECK(output.back() > 0.49);
  CHECK(output.back() < 0.51);

  // A silent sidechain must close the gate even while the gated input stays hot.
  std::fill(sidechain.begin(), sidechain.end(), static_cast<iplug::sample>(0.0));
  gate.Process(sidechain.data(), input.data(), output.data(), static_cast<int>(output.size()));
  CHECK(output.back() < 1e-3);

  std::fill(input.begin(), input.end(), static_cast<iplug::sample>(1.0));
  gate.Process(sidechain.data(), input.data(), output.data(), static_cast<int>(output.size()));
  CHECK(output.back() < 1e-3);
}

void TestNoiseGateLinkedSidechain()
{
  constexpr int kFrames = 128;
  std::array<iplug::sample, kFrames> quiet{};
  std::array<iplug::sample, kFrames> loud;
  loud.fill(static_cast<iplug::sample>(1.0));
  std::array<iplug::sample, kFrames> combined{};

  const iplug::sample* paths[3] = {quiet.data(), loud.data(), quiet.data()};
  NoiseGateUtil::CombineSidechain(paths, 3, combined.data(), kFrames);

  for (int i = 0; i < kFrames; i++)
    CHECK_CLOSE(combined[static_cast<size_t>(i)], 1.0, 1e-9);

  NoiseGateUtil::CombineSidechain(paths, 1, combined.data(), kFrames);
  for (int i = 0; i < kFrames; i++)
    CHECK_CLOSE(combined[static_cast<size_t>(i)], 0.0, 1e-9);
}

void TestNoiseGateDisabledBypass()
{
  NoiseGate gate;
  gate.Reset(48000.0);
  gate.SetEnabled(false);

  std::vector<iplug::sample> input(128);
  for (size_t i = 0; i < input.size(); i++)
    input[i] = static_cast<iplug::sample>(0.25 * std::sin(0.07 * static_cast<double>(i)));

  auto output = input;
  gate.Process(output.data(), static_cast<int>(output.size()));

  for (size_t i = 0; i < input.size(); i++)
    CHECK_CLOSE(output[i], input[i], 1e-9);
}

void TestGainRangeMapping()
{
  CHECK_CLOSE(GainRange::DbForNormalized(0.0), -48.0, 1e-9);
  CHECK_CLOSE(GainRange::DbForNormalized(0.5), 0.0, 1e-9);
  CHECK_CLOSE(GainRange::DbForNormalized(1.0), 48.0, 1e-9);

  CHECK_CLOSE(GainRange::NormalizedForDb(-48.0), 0.0, 1e-9);
  CHECK_CLOSE(GainRange::NormalizedForDb(0.0), 0.5, 1e-9);
  CHECK_CLOSE(GainRange::NormalizedForDb(48.0), 1.0, 1e-9);

  // Old presets may contain INPUT values above the new ceiling. State loading
  // goes through IParam::Set(), so exercise the real clamp as well as the range.
  CHECK_CLOSE(GainRange::ClampDb(60.0), 48.0, 1e-9);
  CHECK_CLOSE(GainRange::ClampDb(-60.0), -48.0, 1e-9);

  iplug::IParam inputParam;
  inputParam.InitDouble("Input", 0.0, GainRange::kMinDb, GainRange::kMaxDb, GainRange::kStepDb, "dB");
  inputParam.Set(60.0);
  CHECK_CLOSE(inputParam.Value(), GainRange::kMaxDb, 1e-9);
  inputParam.Set(-60.0);
  CHECK_CLOSE(inputParam.Value(), GainRange::kMinDb, 1e-9);
}

void TestMeterMathClipLatch()
{
  const double zeroDbPosition = 48.0 / 54.0;
  CHECK_CLOSE(MeterMath::PositionForDb(-48.0), 0.0, 1e-9);
  CHECK_CLOSE(MeterMath::PositionForDb(0.0), zeroDbPosition, 1e-9);
  CHECK_CLOSE(MeterMath::PositionForDb(6.0), 1.0, 1e-9);
  CHECK_CLOSE(MeterMath::DbForPosition(zeroDbPosition), 0.0, 1e-9);
  CHECK_CLOSE(MeterMath::kTargetDb, -12.0, 1e-9);
  CHECK_CLOSE(MeterMath::kIdealLowDb, -16.0, 1e-9);
  CHECK_CLOSE(MeterMath::kIdealHighDb, -8.0, 1e-9);

  MeterMath::ClipLatch latch;
  latch.Update(-1.0, 0.0);
  CHECK(!latch.IsActive(0.0));

  latch.Update(0.0, 100.0);
  CHECK(latch.IsActive(100.0));
  CHECK(latch.IsActive(1599.0));
  CHECK(!latch.IsActive(1600.0));

  latch.Update(0.0, 2000.0);
  CHECK(latch.IsActive(3000.0));
  latch.Clear();
  CHECK(!latch.IsActive(3000.0));
}

void TestCompressorBypass()
{
  BandCompressor comp;
  comp.Reset(48000.0);
  comp.SetEnabled(false);
  comp.SetParams(3.0, 600.0, 4.0, 1.0, 1.0);

  std::vector<iplug::sample> input(256, static_cast<iplug::sample>(0.5));
  auto output = input;
  comp.Process(output.data(), static_cast<int>(output.size()));

  for (size_t i = 0; i < input.size(); i++)
    CHECK_CLOSE(output[i], input[i], 1e-9);
}

void TestCompressorUnityRatioIsTransparent()
{
  BandCompressor comp;
  comp.Reset(48000.0);
  comp.SetEnabled(true);
  comp.SetParams(3.0, 600.0, 1.0, 1.0, 1.0);

  std::vector<iplug::sample> input(256, static_cast<iplug::sample>(0.5));
  auto output = input;
  comp.Process(output.data(), static_cast<int>(output.size()));

  for (size_t i = 0; i < input.size(); i++)
    CHECK_CLOSE(output[i], input[i], 1e-6);
}

void TestCompressorReducesLoudSignal()
{
  BandCompressor comp;
  comp.Reset(48000.0);
  comp.SetEnabled(true);
  comp.SetParams(3.0, 600.0, 8.0, 1.0, 1.0);

  constexpr int kFrames = 4800;
  std::vector<iplug::sample> input(kFrames);
  for (int i = 0; i < kFrames; i++)
    input[i] = static_cast<iplug::sample>(0.5 * std::sin(0.05 * static_cast<double>(i)));

  auto output = input;
  comp.Process(output.data(), kFrames);

  const double inputRms = Rms(input, kFrames / 2, kFrames);
  const double outputRms = Rms(output, kFrames / 2, kFrames);
  CHECK(outputRms < inputRms * 0.8);
}

// ---------------------------------------------------------------------------
// Effect-chain framework (effects/ modules, IEffect, multi-effect chains)
// ---------------------------------------------------------------------------

void TestEffectFactoryAndNodes()
{
  const CompressorParams cp;
  const ConvolutionReverbParams rp;

  CHECK(EffectTypeOf(EffectParams{cp}) == EffectType::Compressor);
  CHECK(EffectTypeOf(EffectParams{rp}) == EffectType::ConvolutionReverb);

  auto a = CreateEffect(EffectParams{cp});
  auto b = CreateEffect(EffectParams{rp});
  CHECK(a != nullptr && a->Type() == EffectType::Compressor);
  CHECK(b != nullptr && b->Type() == EffectType::ConvolutionReverb);
  CHECK(dynamic_cast<CompressorEffect*>(a.get()) != nullptr);
  CHECK(dynamic_cast<ConvolutionReverbEffect*>(b.get()) != nullptr);

  const EffectNode node = MakeEffectNode(rp, false);
  CHECK(!node.enabled);
  CHECK(std::holds_alternative<ConvolutionReverbParams>(node.params));
}

void TestEffectChainCopyIsIndependent()
{
  EffectChain a;
  a.enabled = true;
  CompressorParams cp;
  cp.amount = 77.0;
  a.nodes.push_back(MakeEffectNode(cp, true));
  a.SyncNodesToRuntime(48000.0, 64);

  EffectChain b = a;
  CHECK(b.enabled);
  CHECK(b.nodes.size() == 1);
  CHECK_CLOSE(std::get<CompressorParams>(b.nodes[0].params).amount, 77.0, 1e-12);
  CHECK(b.EffectAt(0) != nullptr);
  CHECK(a.EffectAt(0) != nullptr);
  CHECK(b.EffectAt(0) != a.EffectAt(0)); // independent runtime instances

  EffectChain c;
  c = a;
  CHECK(c.nodes.size() == 1);
  CHECK(c.EffectAt(0) != nullptr);

  c.nodes.clear();
  CHECK(a.nodes.size() == 1); // descriptions are not shared
}

void TestCompressorEffectDsp()
{
  // A compressor with zero amount is transparent across multiple signals.
  CompressorParams off;
  off.amount = 0.0;
  CompressorEffect fx(off);
  fx.Reset(48000.0, 64);

  std::vector<iplug::sample> a(64, static_cast<iplug::sample>(0.5));
  std::vector<iplug::sample> b(64, static_cast<iplug::sample>(-0.25));
  iplug::sample* bufs[2] = {a.data(), b.data()};
  fx.Process(bufs, 2, 64);
  for (int i = 0; i < 64; i++)
  {
    CHECK_CLOSE(a[i], 0.5, 1e-9);
    CHECK_CLOSE(b[i], -0.25, 1e-9);
  }

  // An enabled compressor reduces a loud sustained signal; SetParams() is a
  // non-destructive update and keeps the effect processing afterwards.
  CompressorParams on;
  on.amount = 100.0;
  on.attackMs = 3.0;
  on.releaseMs = 600.0;
  on.ratio = 8.0;
  on.mix = 100.0;
  CompressorEffect fx2(on);
  fx2.Reset(48000.0, 512);

  constexpr int kFrames = 4800;
  std::vector<iplug::sample> loud(kFrames);
  for (int i = 0; i < kFrames; i++)
    loud[i] = static_cast<iplug::sample>(0.5 * std::sin(0.05 * static_cast<double>(i)));
  const double inputRms = Rms(loud, kFrames / 2, kFrames);
  iplug::sample* one[1] = {loud.data()};
  fx2.Process(one, 1, kFrames);
  CHECK(Rms(loud, kFrames / 2, kFrames) < inputRms * 0.8);

  fx2.SetParams(on);
  std::vector<iplug::sample> tail(512, static_cast<iplug::sample>(0.5));
  const double tailInputRms = Rms(tail, 256, 512);
  iplug::sample* tailBuf[1] = {tail.data()};
  fx2.Process(tailBuf, 1, 512);
  CHECK(Rms(tail, 256, 512) < tailInputRms * 0.9);
}

void TestConvolutionReverbEffectDsp()
{
  ConvolutionReverbParams p;
  p.mix = 1.0;
  p.preDelayMs = 0.0;
  ConvolutionReverbEffect fx(p);
  fx.Reset(48000.0, 32);

  // With no IR loaded the effect is completely transparent (no level change).
  std::vector<iplug::sample> dry(32, static_cast<iplug::sample>(0.3));
  iplug::sample* dryBuf[1] = {dry.data()};
  fx.Process(dryBuf, 1, 32);
  for (int i = 0; i < 32; i++)
    CHECK_CLOSE(dry[i], 0.3, 1e-9);

  // A 4-tap IR with a single tap at index 3 is a pure 3-sample delay. With
  // mix = 1 the output must equal the input shifted by 3 samples, on two
  // independent signals at once. This proves real convolution is happening.
  const float ir[4] = {0.f, 0.f, 0.f, 1.f};
  fx.SetIR(ir, 4, 1);

  constexpr int kN = 16;
  std::vector<iplug::sample> left(kN, 0.0), right(kN, 0.0);
  left[0] = 1.0;
  left[5] = -0.5;
  right[0] = 0.25;
  iplug::sample* bufs[2] = {left.data(), right.data()};
  fx.Process(bufs, 2, kN);

  for (int i = 0; i < kN; i++)
  {
    const int src = i - 3;
    const double expectedL = (src == 0) ? 1.0 : (src == 5 ? -0.5 : 0.0);
    const double expectedR = (src == 0) ? 0.25 : 0.0;
    CHECK_CLOSE(left[i], expectedL, 1e-9);
    CHECK_CLOSE(right[i], expectedR, 1e-9);
  }

  // Pre-delay is a read offset, not an IR rebuild: with the same 4-tap IR at a
  // 1 kHz rate, 10 ms shifts the wet impulse by 10 samples on top of the tap's
  // own 3-sample delay.
  fx.Reset(1000.0, 32);
  fx.SetIR(ir, 4, 1);
  ConvolutionReverbParams delayed = p;
  delayed.preDelayMs = 10.0;
  fx.SetParams(delayed);
  std::vector<iplug::sample> preDelayed(32, 0.0);
  preDelayed[0] = 1.0;
  iplug::sample* preDelayedBuf[1] = {preDelayed.data()};
  fx.Process(preDelayedBuf, 1, 32);
  for (int i = 0; i < 32; i++)
    CHECK_CLOSE(preDelayed[i], i == 13 ? 1.0 : 0.0, 1e-9);

  // Clearing the IR makes it transparent again.
  fx.SetIR(nullptr, 0, 0);
  std::vector<iplug::sample> again(16, static_cast<iplug::sample>(0.7));
  iplug::sample* againBuf[1] = {again.data()};
  fx.Process(againBuf, 1, 16);
  for (int i = 0; i < 16; i++)
    CHECK_CLOSE(again[i], 0.7, 1e-9);
}

void TestDrivePack()
{
  // Every drive pedal builds through the factory with its own type.
  const std::array<EffectParams, 6> params = {
    EffectParams{OverdriveParams{}}, EffectParams{DistortionParams{}}, EffectParams{FuzzParams{}},
    EffectParams{BassOverdriveParams{}}, EffectParams{SaturationParams{}}, EffectParams{BassSaturationParams{}}};
  const std::array<EffectType, 6> types = {
    EffectType::Overdrive, EffectType::Distortion, EffectType::Fuzz,
    EffectType::BassOverdrive, EffectType::Saturation, EffectType::BassSaturation};

  for (size_t i = 0; i < params.size(); i++)
  {
    CHECK(EffectTypeOf(params[i]) == types[i]);
    auto fx = CreateEffect(params[i]);
    CHECK(fx != nullptr && fx->Type() == types[i]);
    if (!fx)
      continue;
    fx->Reset(48000.0, 64);

    // Silence in, silence out, and never NaN.
    std::vector<iplug::sample> silence(64, 0.0);
    iplug::sample* one[1] = {silence.data()};
    fx->Process(one, 1, 64);
    for (const auto s : silence)
      CHECK(std::isfinite(s) && s == 0.0);
  }

  // A zero blend/mix is exactly transparent (level at unity).
  {
    OverdriveParams p;
    p.blend = 0.0;
    p.level = 50.0;
    OverdriveEffect fx(p);
    fx.Reset(48000.0, 64);

    std::vector<iplug::sample> buf(64);
    for (int i = 0; i < 64; i++)
      buf[static_cast<size_t>(i)] = static_cast<iplug::sample>(0.25 * std::sin(0.1 * static_cast<double>(i)));
    const std::vector<iplug::sample> input = buf;
    iplug::sample* one[1] = {buf.data()};
    fx.Process(one, 1, 64);
    for (int i = 0; i < 64; i++)
      CHECK_CLOSE(buf[static_cast<size_t>(i)], input[static_cast<size_t>(i)], 1e-6);
  }

  // Drive actually clips: a hot sine stays bounded, finite and non-silent.
  {
    FuzzParams p;
    p.fuzz = 100.0;
    p.level = 50.0;
    FuzzEffect fx(p);
    fx.Reset(48000.0, 512);

    std::vector<iplug::sample> buf(512);
    for (int i = 0; i < 512; i++)
      buf[static_cast<size_t>(i)] = static_cast<iplug::sample>(2.0 * std::sin(0.05 * static_cast<double>(i)));
    iplug::sample* one[1] = {buf.data()};
    fx.Process(one, 1, 512);
    bool nonSilent = false;
    for (const auto s : buf)
    {
      CHECK(std::isfinite(s));
      CHECK(std::abs(s) < 4.0);
      nonSilent = nonSilent || std::abs(s) > 1e-6;
    }
    CHECK(nonSilent);
  }
}

void TestDrivePackStateRoundTrip()
{
  std::array<double, StateFormat::kNumParams> params{};
  const std::array<std::string, StateFormat::kNumModelPaths> models = {"m0", "", ""};
  const std::array<std::string, StateFormat::kNumIRPaths> irs = {"", "", ""};

  StateFormat::ChainSet chains;
  SaturationParams sat;
  sat.drive = 61.0;
  sat.tone = 22.0;
  sat.mix = 80.0;
  sat.level = 44.0;
  sat.model = SaturationModel::Diode;
  FuzzParams fuzz;
  fuzz.fuzz = 12.0;
  fuzz.tone = 88.0;
  fuzz.level = 33.0;
  fuzz.gate = 77.0;
  chains.globalPost[1].nodes.push_back(MakeEffectNode(sat, true));
  chains.globalPost[1].nodes.push_back(MakeEffectNode(fuzz, false));

  iplug::IByteChunk chunk;
  CHECK(StateFormat::WriteState(chunk, params.data(), models, irs, chains));

  std::array<double, StateFormat::kNumParams> readParams{};
  std::array<std::string, StateFormat::kNumModelPaths> readModels;
  std::array<std::string, StateFormat::kNumIRPaths> readIRs;
  StateFormat::ChainSet read;
  CHECK(StateFormat::ReadState(chunk, 0, readParams.data(), readModels, readIRs, read) == chunk.Size());

  CHECK(read.globalPost[1].nodes.size() == 2);
  if (read.globalPost[1].nodes.size() == 2)
  {
    const auto& readSat = std::get<SaturationParams>(read.globalPost[1].nodes[0].params);
    CHECK_CLOSE(readSat.drive, 61.0, 1e-12);
    CHECK_CLOSE(readSat.tone, 22.0, 1e-12);
    CHECK_CLOSE(readSat.mix, 80.0, 1e-12);
    CHECK_CLOSE(readSat.level, 44.0, 1e-12);
    CHECK(readSat.model == SaturationModel::Diode);

    const auto& readFuzz = std::get<FuzzParams>(read.globalPost[1].nodes[1].params);
    CHECK_CLOSE(readFuzz.fuzz, 12.0, 1e-12);
    CHECK_CLOSE(readFuzz.tone, 88.0, 1e-12);
    CHECK_CLOSE(readFuzz.level, 33.0, 1e-12);
    CHECK_CLOSE(readFuzz.gate, 77.0, 1e-12);
    CHECK(!read.globalPost[1].nodes[1].enabled);
  }
}

void TestModulationPack()
{
  const std::array<EffectParams, 4> params = {
    EffectParams{ChorusParams{}}, EffectParams{PhaserParams{}}, EffectParams{TremoloParams{}},
    EffectParams{EnvelopeFilterParams{}}};
  const std::array<EffectType, 4> types = {
    EffectType::Chorus, EffectType::Phaser, EffectType::Tremolo, EffectType::EnvelopeFilter};

  for (size_t i = 0; i < params.size(); i++)
  {
    CHECK(EffectTypeOf(params[i]) == types[i]);
    auto fx = CreateEffect(params[i]);
    CHECK(fx != nullptr && fx->Type() == types[i]);
    if (!fx)
      continue;
    fx->Reset(48000.0, 64);

    std::vector<iplug::sample> silence(64, 0.0);
    iplug::sample* one[1] = {silence.data()};
    fx->Process(one, 1, 64);
    for (const auto s : silence)
      CHECK(std::isfinite(s) && s == 0.0);
  }

  // Tremolo at zero depth is exactly transparent.
  {
    TremoloParams p;
    p.depth = 0.0;
    TremoloEffect fx(p);
    fx.Reset(48000.0, 64);

    std::vector<iplug::sample> buf(64);
    for (int i = 0; i < 64; i++)
      buf[static_cast<size_t>(i)] = static_cast<iplug::sample>(0.3 * std::sin(0.2 * static_cast<double>(i)));
    const std::vector<iplug::sample> input = buf;
    iplug::sample* one[1] = {buf.data()};
    fx.Process(one, 1, 64);
    for (int i = 0; i < 64; i++)
      CHECK_CLOSE(buf[static_cast<size_t>(i)], input[static_cast<size_t>(i)], 1e-6);
  }

  // A fully modulated signal stays finite and bounded.
  {
    PhaserParams p;
    p.depth = 100.0;
    p.feedback = 100.0;
    p.mix = 100.0;
    PhaserEffect fx(p);
    fx.Reset(48000.0, 512);

    std::vector<iplug::sample> buf(512);
    for (int i = 0; i < 512; i++)
      buf[static_cast<size_t>(i)] = static_cast<iplug::sample>(0.8 * std::sin(0.03 * static_cast<double>(i)));
    iplug::sample* one[1] = {buf.data()};
    fx.Process(one, 1, 512);
    for (const auto s : buf)
    {
      CHECK(std::isfinite(s));
      CHECK(std::abs(s) < 8.0);
    }
  }
}

void TestModulationPackStateRoundTrip()
{
  std::array<double, StateFormat::kNumParams> params{};
  const std::array<std::string, StateFormat::kNumModelPaths> models = {"", "", ""};
  const std::array<std::string, StateFormat::kNumIRPaths> irs = {"", "", ""};

  StateFormat::ChainSet chains;
  TremoloParams trem;
  trem.rate = 3.5;
  trem.depth = 70.0;
  trem.shape = 2.0;  // SQUARE
  trem.stereo = 1.0; // PAN
  PhaserParams phaser;
  phaser.rate = 1.5;
  phaser.depth = 88.0;
  phaser.feedback = 12.0;
  phaser.mix = 33.0;
  phaser.stages = 3.0; // 12 stages
  chains.blockPost[2][1].nodes.push_back(MakeEffectNode(trem, true));
  chains.blockPost[2][1].nodes.push_back(MakeEffectNode(phaser, true));

  iplug::IByteChunk chunk;
  CHECK(StateFormat::WriteState(chunk, params.data(), models, irs, chains));

  std::array<double, StateFormat::kNumParams> readParams{};
  std::array<std::string, StateFormat::kNumModelPaths> readModels;
  std::array<std::string, StateFormat::kNumIRPaths> readIRs;
  StateFormat::ChainSet read;
  CHECK(StateFormat::ReadState(chunk, 0, readParams.data(), readModels, readIRs, read) == chunk.Size());

  CHECK(read.blockPost[2][1].nodes.size() == 2);
  if (read.blockPost[2][1].nodes.size() == 2)
  {
    const auto& readTrem = std::get<TremoloParams>(read.blockPost[2][1].nodes[0].params);
    CHECK_CLOSE(readTrem.rate, 3.5, 1e-12);
    CHECK_CLOSE(readTrem.depth, 70.0, 1e-12);
    CHECK_CLOSE(readTrem.shape, 2.0, 1e-12);
    CHECK_CLOSE(readTrem.stereo, 1.0, 1e-12);

    const auto& readPhaser = std::get<PhaserParams>(read.blockPost[2][1].nodes[1].params);
    CHECK_CLOSE(readPhaser.rate, 1.5, 1e-12);
    CHECK_CLOSE(readPhaser.depth, 88.0, 1e-12);
    CHECK_CLOSE(readPhaser.feedback, 12.0, 1e-12);
    CHECK_CLOSE(readPhaser.mix, 33.0, 1e-12);
    CHECK_CLOSE(readPhaser.stages, 3.0, 1e-12);
  }
}

void TestDelayVariants()
{
  const std::array<EffectParams, 3> params = {
    EffectParams{AnalogDelayParams{}}, EffectParams{TapeDelayParams{}}, EffectParams{SlapbackParams{}}};
  const std::array<EffectType, 3> types = {
    EffectType::AnalogDelay, EffectType::TapeDelay, EffectType::Slapback};

  for (size_t i = 0; i < params.size(); i++)
  {
    CHECK(EffectTypeOf(params[i]) == types[i]);
    auto fx = CreateEffect(params[i]);
    CHECK(fx != nullptr && fx->Type() == types[i]);
    if (!fx)
      continue;
    fx->Reset(48000.0, 64);

    std::vector<iplug::sample> silence(64, 0.0);
    iplug::sample* one[1] = {silence.data()};
    fx->Process(one, 1, 64);
    for (const auto s : silence)
      CHECK(std::isfinite(s) && s == 0.0);
  }

  // A fully wet slapback delays an impulse by exactly TIME (60 ms = 2880
  // samples at 48 kHz) and leaves the rest of the buffer empty.
  {
    SlapbackParams p;
    p.timeMs = 60.0;
    p.mix = 100.0;
    p.tone = 100.0;
    SlapbackEffect fx(p);
    fx.Reset(48000.0, 3000);

    std::vector<iplug::sample> buf(3000, 0.0);
    buf[0] = 1.0;
    iplug::sample* one[1] = {buf.data()};
    fx.Process(one, 1, 3000);

    CHECK_CLOSE(buf[2880], 1.0, 1e-6);
    double stray = 0.0;
    for (int i = 0; i < 3000; i++)
      if (i != 2880)
        stray += std::abs(static_cast<double>(buf[static_cast<size_t>(i)]));
    CHECK(stray < 1e-6);
  }
}

/** Every registered effect type must survive a state write/read as itself. */
template <typename ParamsType>
void CheckStateRoundTrip(const ParamsType& p)
{
  std::array<double, StateFormat::kNumParams> params{};
  const std::array<std::string, StateFormat::kNumModelPaths> models = {"", "", ""};
  const std::array<std::string, StateFormat::kNumIRPaths> irs = {"", "", ""};

  StateFormat::ChainSet chains;
  chains.globalPre[2].nodes.push_back(MakeEffectNode(p, true));

  iplug::IByteChunk chunk;
  CHECK(StateFormat::WriteState(chunk, params.data(), models, irs, chains));

  std::array<double, StateFormat::kNumParams> readParams{};
  std::array<std::string, StateFormat::kNumModelPaths> readModels;
  std::array<std::string, StateFormat::kNumIRPaths> readIRs;
  StateFormat::ChainSet read;
  CHECK(StateFormat::ReadState(chunk, 0, readParams.data(), readModels, readIRs, read) == chunk.Size());

  CHECK(read.globalPre[2].nodes.size() == 1);
  if (read.globalPre[2].nodes.size() == 1)
    CHECK(std::holds_alternative<ParamsType>(read.globalPre[2].nodes[0].params));
}

void TestNewEffectStateTypes()
{
  CheckStateRoundTrip(OverdriveParams{});
  CheckStateRoundTrip(DistortionParams{});
  CheckStateRoundTrip(FuzzParams{});
  CheckStateRoundTrip(BassOverdriveParams{});
  CheckStateRoundTrip(SaturationParams{});
  CheckStateRoundTrip(BassSaturationParams{});
  CheckStateRoundTrip(ChorusParams{});
  CheckStateRoundTrip(PhaserParams{});
  CheckStateRoundTrip(TremoloParams{});
  CheckStateRoundTrip(EnvelopeFilterParams{});
  CheckStateRoundTrip(AnalogDelayParams{});
  CheckStateRoundTrip(TapeDelayParams{});
  CheckStateRoundTrip(SlapbackParams{});
  CheckStateRoundTrip(OctaverParams{});
  CheckStateRoundTrip(BassChorusParams{});
  CheckStateRoundTrip(BassPreampParams{});
  CheckStateRoundTrip(OptoCompressorParams{});
  CheckStateRoundTrip(FetCompressorParams{});
  CheckStateRoundTrip(ShimmerReverbParams{});
  CheckStateRoundTrip(GraphicEqParams{});
}

void TestEffectChainSyncParamsKeepsDspState()
{
  ConvolutionReverbParams rp;
  rp.mix = 1.0;
  rp.preDelayMs = 0.0;

  EffectChain chain;
  chain.enabled = true;
  chain.nodes.push_back(MakeEffectNode(rp, true));
  chain.SyncNodesToRuntime(48000.0, 1);

  auto* fx = dynamic_cast<ConvolutionReverbEffect*>(chain.EffectAt(0));
  CHECK(fx != nullptr);
  const float ir[4] = {0.f, 0.f, 0.f, 1.f}; // pure 3-sample delay
  fx->SetIR(ir, 4, 1);

  // Feed one sample at a time with a per-block param sync in between. If the
  // sync rebuilt/flushed the runtime effect, the delayed impulse tail would be
  // lost. SyncParamsToRuntime() must keep DSP state so output[3] == 1.
  iplug::sample impulse = 1.0;
  chain.Process(&impulse, 1);
  CHECK_CLOSE(impulse, 0.0, 1e-9);

  for (int step = 0; step < 3; step++)
  {
    chain.SyncParamsToRuntime();
    iplug::sample sampleValue = 0.0;
    chain.Process(&sampleValue, 1);
    if (step == 2)
      CHECK_CLOSE(sampleValue, 1.0, 1e-9);
    else
      CHECK_CLOSE(sampleValue, 0.0, 1e-9);
  }
}

void TestEffectChainEnabledGate()
{
  ConvolutionReverbParams rp;
  rp.mix = 0.0; // fully dry => transparent even when enabled
  EffectChain chain;
  chain.enabled = false; // chain off => no processing at all
  chain.nodes.push_back(MakeEffectNode(rp, true));
  chain.SyncNodesToRuntime(48000.0, 16);
  auto* fx = dynamic_cast<ConvolutionReverbEffect*>(chain.EffectAt(0));
  CHECK(fx != nullptr);
  const float delta[1] = {1.f};
  fx->SetIR(delta, 1, 1);

  std::vector<iplug::sample> buf(16, static_cast<iplug::sample>(0.4));
  chain.Process(buf.data(), 16);
  for (int i = 0; i < 16; i++)
    CHECK_CLOSE(buf[i], 0.4, 1e-9);

  // A disabled node is skipped even when the chain is enabled.
  chain.enabled = true;
  chain.nodes[0].enabled = false;
  chain.Process(buf.data(), 16);
  for (int i = 0; i < 16; i++)
    CHECK_CLOSE(buf[i], 0.4, 1e-9);
}

void TestEffectChainOutputGain()
{
  EffectChain chain;
  chain.enabled = true;
  chain.outputGainDb = 6.0; // ~2x linear
  chain.Reset(48000.0, 512);

  constexpr int kFrames = 48000;
  std::vector<iplug::sample> buf(kFrames, static_cast<iplug::sample>(0.25));
  chain.Process(buf.data(), kFrames);
  // The gain ramps over ~10 ms, so the end of a 1 s buffer is settled.
  CHECK_CLOSE(buf[kFrames - 1], 0.5, 0.005);

  chain.outputGainDb = 0.0;
  std::fill(buf.begin(), buf.end(), static_cast<iplug::sample>(0.25));
  chain.Process(buf.data(), kFrames);
  CHECK_CLOSE(buf[kFrames - 1], 0.25, 0.005);
}

void TestMultiEffectChainStateRoundTrip()
{
  std::array<double, StateFormat::kNumParams> params{};
  for (int i = 0; i < StateFormat::kNumParams; i++)
    params[static_cast<size_t>(i)] = 0.5 * static_cast<double>(i);
  const std::array<std::string, StateFormat::kNumModelPaths> models = {"m0", "m1", "m2"};
  const std::array<std::string, StateFormat::kNumIRPaths> irs = {"i0", "i1", "i2"};

  CompressorParams c1;
  c1.amount = 42.0;
  c1.attackMs = 7.0;
  c1.releaseMs = 333.0;
  c1.ratio = 6.0;
  c1.mix = 80.0;
  ConvolutionReverbParams r1;
  r1.mix = 0.6;
  r1.preDelayMs = 17.0;
  r1.irPath = "C:/irs/room.wav";
  ConvolutionReverbParams r2;
  r2.mix = 0.1;
  r2.preDelayMs = 0.0;

  StateFormat::ChainSet chains;
  chains.blockPost[1][2].enabled = true;
  chains.blockPost[1][2].nodes.push_back(MakeEffectNode(r1, true));
  chains.blockPost[1][2].nodes.push_back(MakeEffectNode(c1, true));
  chains.blockPost[1][2].nodes.push_back(MakeEffectNode(r2, false));
  chains.globalPre[0].enabled = true;
  chains.globalPre[0].nodes.push_back(MakeEffectNode(c1, true));

  iplug::IByteChunk chunk;
  chains.blockPost[1][2].outputGainDb = -3.5;
  CHECK(StateFormat::WriteState(chunk, params.data(), models, irs, chains));

  std::array<double, StateFormat::kNumParams> readParams{};
  std::array<std::string, StateFormat::kNumModelPaths> readModels;
  std::array<std::string, StateFormat::kNumIRPaths> readIRs;
  StateFormat::ChainSet read;
  CHECK(StateFormat::ReadState(chunk, 0, readParams.data(), readModels, readIRs, read) == chunk.Size());
  CHECK_CLOSE(readParams[7], params[7], 1e-12);
  CHECK(readModels[0] == models[0]);
  CHECK(readIRs[2] == irs[2]);

  const auto& nodes = read.blockPost[1][2].nodes;
  CHECK(read.blockPost[1][2].enabled);
  CHECK_CLOSE(read.blockPost[1][2].outputGainDb, -3.5, 1e-12);
  CHECK(nodes.size() == 3);
  CHECK(std::holds_alternative<ConvolutionReverbParams>(nodes[0].params));
  CHECK_CLOSE(std::get<ConvolutionReverbParams>(nodes[0].params).preDelayMs, 17.0, 1e-12);
  CHECK(std::get<ConvolutionReverbParams>(nodes[0].params).irPath == "C:/irs/room.wav");
  CHECK(std::holds_alternative<CompressorParams>(nodes[1].params));
  CHECK_CLOSE(std::get<CompressorParams>(nodes[1].params).amount, 42.0, 1e-12);
  CHECK(!nodes[2].enabled);
  CHECK(std::holds_alternative<ConvolutionReverbParams>(nodes[2].params));
  CHECK(read.globalPre[0].nodes.size() == 1);
  CHECK(std::holds_alternative<CompressorParams>(read.globalPre[0].nodes[0].params));
}

void TestStateRejectsLegacyVersions()
{
  // There is no migration: any chunk whose version is not the current one must
  // be rejected. v1/v2 predate the per-chain output gain; v4 never existed.
  std::array<double, StateFormat::kNumParams> params{};
  const std::array<std::string, StateFormat::kNumModelPaths> models = {"a", "b", "c"};
  const std::array<std::string, StateFormat::kNumIRPaths> irs = {"d", "e", "f"};
  StateFormat::ChainSet chains;

  iplug::IByteChunk chunk;
  CHECK(StateFormat::WriteState(chunk, params.data(), models, irs, chains));

  for (int legacyVersion : {1, 2, 4})
  {
    std::memcpy(chunk.GetData() + sizeof(int), &legacyVersion, sizeof(int));
    std::array<double, StateFormat::kNumParams> readParams{};
    std::array<std::string, StateFormat::kNumModelPaths> readModels;
    std::array<std::string, StateFormat::kNumIRPaths> readIRs;
    StateFormat::ChainSet read;
    CHECK(StateFormat::ReadState(chunk, 0, readParams.data(), readModels, readIRs, read) < 0);
  }
}

void TestToneEqZeroDbIsTransparent()
{
  ToneEq eq;
  eq.Reset(48000.0);
  eq.SetGains(0.0, 0.0, 0.0, true);

  constexpr int kFrames = 1024;
  std::vector<iplug::sample> input(kFrames);
  for (int i = 0; i < kFrames; i++)
    input[i] = static_cast<iplug::sample>(0.4 * std::sin(0.03 * static_cast<double>(i)));

  auto output = input;
  eq.Process(output.data(), kFrames);

  for (int i = 64; i < kFrames; i++)
    CHECK_CLOSE(output[static_cast<size_t>(i)], input[static_cast<size_t>(i)], 1e-4);
}

void TestSplitterSummation()
{
  BandSplitter splitter;
  splitter.Reset(48000.0);
  splitter.SetSplitMode(2);
  splitter.SetCrossovers(250.0, 2500.0, true);

  constexpr int kTotalFrames = 8192;
  constexpr int kBlockFrames = BandSplitter::kMaxBlockSize;

  constexpr double kFrequency = 1000.0;
  constexpr double kPi = 3.14159265358979323846;

  std::vector<iplug::sample> input(kTotalFrames);
  for (int i = 0; i < kTotalFrames; i++)
  {
    const double t = static_cast<double>(i);
    input[static_cast<size_t>(i)] = static_cast<iplug::sample>(
      0.3 * std::sin(2.0 * kPi * kFrequency * t / 48000.0));
  }

  std::vector<iplug::sample> sum(kTotalFrames);
  std::vector<iplug::sample> low(kBlockFrames);
  std::vector<iplug::sample> mid(kBlockFrames);
  std::vector<iplug::sample> high(kBlockFrames);

  for (int offset = 0; offset < kTotalFrames; offset += kBlockFrames)
  {
    const int frames = std::min(kBlockFrames, kTotalFrames - offset);
    splitter.Process(input.data() + offset, low.data(), mid.data(), high.data(), frames);

    for (int i = 0; i < frames; i++)
    {
      sum[static_cast<size_t>(offset + i)] =
        static_cast<iplug::sample>(static_cast<double>(low[static_cast<size_t>(i)]) +
                                   static_cast<double>(mid[static_cast<size_t>(i)]) +
                                   static_cast<double>(high[static_cast<size_t>(i)]));
    }
  }

  // The Linkwitz-Riley sum is phase-shifted but magnitude-flat, so compare RMS.
  constexpr int kSettleFrames = 512;
  CHECK_CLOSE(Rms(sum, kSettleFrames, kTotalFrames), Rms(input, kSettleFrames, kTotalFrames), 0.01);
}

std::vector<iplug::sample> SplitterSum(BandSplitter& splitter, const std::vector<iplug::sample>& input,
                                       int splitMode, bool postFilter)
{
  std::vector<iplug::sample> sum(input.size(), 0.0);
  std::vector<iplug::sample> bands[BandSplitter::kNumBands];

  for (auto& band : bands)
    band.assign(BandSplitter::kMaxBlockSize, 0.0);

  for (size_t offset = 0; offset < input.size(); offset += BandSplitter::kMaxBlockSize)
  {
    const int frames = static_cast<int>(
      std::min(static_cast<size_t>(BandSplitter::kMaxBlockSize), input.size() - offset));

    splitter.Process(input.data() + offset, bands[0].data(), bands[1].data(), bands[2].data(), frames);

    if (postFilter)
    {
      for (int b = 0; b <= splitMode; b++)
        splitter.ProcessPostFilter(b, bands[b].data(), bands[b].data(), frames);
    }

    for (int i = 0; i < frames; i++)
    {
      double value = 0.0;

      for (int b = 0; b <= splitMode; b++)
        value += static_cast<double>(bands[b][static_cast<size_t>(i)]);

      sum[offset + static_cast<size_t>(i)] = static_cast<iplug::sample>(value);
    }
  }

  return sum;
}

void TestSplitterAlignmentPostFilter()
{
  constexpr int kTotalFrames = 16384;
  constexpr int kSettleFrames = 4096;
  constexpr double kPi = 3.14159265358979323846;

  struct AlignmentCase
  {
    int alignment;
    double splitGainDb;
  };

  const AlignmentCase cases[] = {
    {static_cast<int>(BandSplitter::EAlignment::BW2), 3.0},
    {static_cast<int>(BandSplitter::EAlignment::LR2), 0.0},
    {static_cast<int>(BandSplitter::EAlignment::LR4), 0.0},
  };

  for (int splitMode = 1; splitMode <= 2; splitMode++)
  {
    for (const auto& testCase : cases)
    {
      const double frequencies[] = {250.0, splitMode == 2 ? 2500.0 : 250.0};

      for (double frequency : frequencies)
      {
        std::vector<iplug::sample> input(kTotalFrames);

        for (int i = 0; i < kTotalFrames; i++)
          input[static_cast<size_t>(i)] = static_cast<iplug::sample>(
            0.3 * std::sin(2.0 * kPi * frequency * static_cast<double>(i) / 48000.0));

        BandSplitter plain;
        BandSplitter filtered;

        for (BandSplitter* pSplitter : {&plain, &filtered})
        {
          pSplitter->Reset(48000.0);
          pSplitter->SetAlignment(testCase.alignment);
          pSplitter->SetSplitMode(splitMode);
          pSplitter->SetCrossovers(250.0, 2500.0, true);
        }

        const auto splitSum = SplitterSum(plain, input, splitMode, false);
        const auto postSum = SplitterSum(filtered, input, splitMode, true);

        const double inputRms = Rms(input, kSettleFrames, kTotalFrames);
        const double splitRms = Rms(splitSum, kSettleFrames, kTotalFrames);
        const double postRms = Rms(postSum, kSettleFrames, kTotalFrames);
        const double splitGainDb = 20.0 * std::log10(splitRms / inputRms);

        // The alignment's natural crossover lift must survive Band Limit.
        CHECK_CLOSE(splitGainDb, testCase.splitGainDb, 0.5);
        CHECK_CLOSE(postRms / splitRms, 1.0, 0.04);
      }
    }
  }
}

void TestSplitterCrossoverClamp()
{
  struct CrossoverCase
  {
    double sampleRate;
    double low;
    double high;
  };

  const CrossoverCase cases[] = {
    {48000.0, 30000.0, 40000.0}, // Original out-of-range case.
    {48000.0, 19000.0, 19010.0}, // Both near the 20 kHz cap.
    {48000.0, 1000.0, 100.0},    // Inverted pair must still separate.
    {44100.0, 25000.0, 30000.0},
    {22050.0, 19000.0, 20000.0}, // Nyquist-derived cap is well below 20 kHz.
    {22050.0, 9000.0, 20000.0},
  };

  for (const auto& testCase : cases)
  {
    BandSplitter splitter;
    splitter.Reset(testCase.sampleRate);
    splitter.SetCrossovers(testCase.low, testCase.high, true);

    const double low = splitter.GetLowFrequency();
    const double high = splitter.GetHighFrequency();
    const double maxCrossover = std::min(BandSplitter::kMaxCrossoverHz, testCase.sampleRate * 0.45);

    // Keep the existing upper bound as well as the Nyquist-derived limit.
    CHECK(low <= 20000.5);
    CHECK(high <= 20000.5);
    CHECK(low <= maxCrossover + 1e-6);
    CHECK(high <= maxCrossover + 1e-6);
    CHECK(low >= 20.0 - 1e-6);
    CHECK(high >= 20.0 - 1e-6);
    CHECK(high >= low * 1.25 - 1e-6);
  }
}

void TestModelSweepLevelAndRange()
{
  ModelSweep sweep(48000.0, 256);
  CHECK_CLOSE(sweep.GetEndFrequency(), 20000.0, 1e-6);

  std::vector<double> block(256);
  std::vector<double> samples;
  samples.reserve(static_cast<size_t>(sweep.GetFrameCount()));

  while (true)
  {
    const int frames = sweep.Next(block.data(), static_cast<int>(block.size()));
    if (frames <= 0)
      break;

    samples.insert(samples.end(), block.begin(), block.begin() + frames);
  }

  CHECK(static_cast<int>(samples.size()) == sweep.GetFrameCount());

  double sumSquares = 0.0;
  constexpr int kFadeFrames = 480;
  for (int i = kFadeFrames; i < sweep.GetFrameCount() - kFadeFrames; i++)
  {
    const double value = samples[static_cast<size_t>(i)];
    sumSquares += value * value;
  }

  const int count = sweep.GetFrameCount() - 2 * kFadeFrames;
  const double rms = std::sqrt(sumSquares / static_cast<double>(count));
  const double expectedRms = std::pow(10.0, MeterMath::kTargetDb / 20.0);
  CHECK_CLOSE(rms, expectedRms, 0.005);
}

void TestIRMixWeights()
{
  // With both slots loaded, each side's mix is an A/B crossfade.
  auto both = DspUtils::IRMixWeights(true, true, 25.0);
  CHECK_CLOSE(both[0], 0.75, 1e-12);
  CHECK_CLOSE(both[1], 0.25, 1e-12);

  // A single loaded slot always runs at full level, independent of the mix.
  auto onlyA = DspUtils::IRMixWeights(true, false, 100.0);
  CHECK_CLOSE(onlyA[0], 1.0, 1e-12);
  CHECK_CLOSE(onlyA[1], 0.0, 1e-12);

  auto onlyB = DspUtils::IRMixWeights(false, true, 0.0);
  CHECK_CLOSE(onlyB[0], 0.0, 1e-12);
  CHECK_CLOSE(onlyB[1], 1.0, 1e-12);

  auto none = DspUtils::IRMixWeights(false, false, 50.0);
  CHECK_CLOSE(none[0], 0.0, 1e-12);
  CHECK_CLOSE(none[1], 0.0, 1e-12);
}

void TestStereoRoutingInvariant()
{
  bool outputStereo = false;
  CHECK(DspUtils::EnforceStereoRoutingInvariant(true, outputStereo));
  CHECK(outputStereo);

  outputStereo = true;
  CHECK(!DspUtils::EnforceStereoRoutingInvariant(true, outputStereo));
  CHECK(outputStereo);

  outputStereo = false;
  CHECK(!DspUtils::EnforceStereoRoutingInvariant(false, outputStereo));
  CHECK(!outputStereo);
}

void TestAmpRoutingLayout()
{
  CHECK(DspUtils::AmpModeForcesStereo(1));
  CHECK(DspUtils::AmpModeForcesStereo(2));
  CHECK(!DspUtils::AmpModeForcesStereo(0));

  bool outputStereo = false;
  CHECK(DspUtils::EnforceAmpModeRoutingInvariant(true, 1, outputStereo));
  CHECK(outputStereo);
  CHECK(!DspUtils::EnforceAmpModeRoutingInvariant(true, 1, outputStereo));
  CHECK(outputStereo);

  outputStereo = false;
  CHECK(!DspUtils::EnforceAmpModeRoutingInvariant(false, 1, outputStereo));
  CHECK(!outputStereo);
  CHECK(!DspUtils::EnforceAmpModeRoutingInvariant(true, 0, outputStereo));
  CHECK(!outputStereo);

  const auto legacySplit = DspUtils::ResolveRoutingLayout(false, 2, 2, false);
  CHECK(!legacySplit.ampMode);
  CHECK(legacySplit.ampCount == 1);
  CHECK(legacySplit.activeBlocks == 3);
  CHECK(legacySplit.activePaths == 1);
  CHECK(legacySplit.useCrossover);

  const auto legacyMono = DspUtils::ResolveRoutingLayout(false, 0, 0, false);
  CHECK(legacyMono.activeBlocks == 1);
  CHECK(legacyMono.activePaths == 1);
  CHECK(!legacyMono.useCrossover);

  const auto legacyStereo = DspUtils::ResolveRoutingLayout(false, 0, 0, true);
  CHECK(legacyStereo.activeBlocks == 1);
  CHECK(legacyStereo.activePaths == 2);
  CHECK(!legacyStereo.useCrossover);

  const auto ampOne = DspUtils::ResolveRoutingLayout(true, 0, 2, false);
  CHECK(ampOne.ampMode);
  CHECK(ampOne.ampCount == 1);
  CHECK(ampOne.activeBlocks == 1);
  CHECK(ampOne.activePaths == 1);
  CHECK(!ampOne.useCrossover);

  const auto ampTwo = DspUtils::ResolveRoutingLayout(true, 1, 2, false);
  CHECK(ampTwo.ampCount == 2);
  CHECK(ampTwo.activeBlocks == 2);
  CHECK(ampTwo.activePaths == 2);
  CHECK(!ampTwo.useCrossover);

  const auto ampThree = DspUtils::ResolveRoutingLayout(true, 2, 2, false);
  CHECK(ampThree.ampCount == 3);
  CHECK(ampThree.activeBlocks == 3);
  CHECK(ampThree.activePaths == 3);
  CHECK(!ampThree.useCrossover);
}

void TestAmpIRMixDefaults()
{
  // Two amps: A feeds the left output, B feeds the right output.
  CHECK_CLOSE(DspUtils::DefaultAmpIRMixPercent(0, 2), 0.0, 1e-12);
  CHECK_CLOSE(DspUtils::DefaultAmpIRMixPercent(1, 2), 100.0, 1e-12);

  // Three amps: the centre output gets an even A/B blend.
  CHECK_CLOSE(DspUtils::DefaultAmpIRMixPercent(0, 3), 0.0, 1e-12);
  CHECK_CLOSE(DspUtils::DefaultAmpIRMixPercent(1, 3), 50.0, 1e-12);
  CHECK_CLOSE(DspUtils::DefaultAmpIRMixPercent(2, 3), 100.0, 1e-12);

  // A single amp keeps the legacy global MIX semantics.
  CHECK_CLOSE(DspUtils::DefaultAmpIRMixPercent(0, 1), 50.0, 1e-12);

  const auto twoDefaults = DspUtils::DefaultAmpIRMix(2);
  CHECK_CLOSE(twoDefaults.left, 0.0, 1e-12);
  CHECK_CLOSE(twoDefaults.right, 100.0, 1e-12);
  CHECK_CLOSE(twoDefaults.center, 50.0, 1e-12);

  const auto threeDefaults = DspUtils::DefaultAmpIRMix(3);
  CHECK_CLOSE(threeDefaults.left, 0.0, 1e-12);
  CHECK_CLOSE(threeDefaults.center, 50.0, 1e-12);
  CHECK_CLOSE(threeDefaults.right, 100.0, 1e-12);

  const auto center = DspUtils::IRMixWeights(true, true, DspUtils::DefaultAmpIRMixPercent(1, 3));
  CHECK_CLOSE(center[0], 0.5, 1e-12);
  CHECK_CLOSE(center[1], 0.5, 1e-12);

  // Per-path resolution: one amp uses the global MIX knob.
  const auto oneAmp = DspUtils::ResolveRoutingLayout(true, 0, 0, false);
  const auto one = DspUtils::IRMixWeightsForPath(oneAmp, 0, true, true, 25.0, 0.0, 100.0, 50.0);
  CHECK_CLOSE(one[0], 0.75, 1e-12);
  CHECK_CLOSE(one[1], 0.25, 1e-12);

  // Two amps map to the L/R mix knobs.
  const auto twoAmps = DspUtils::ResolveRoutingLayout(true, 1, 0, false);
  const auto amp1 = DspUtils::IRMixWeightsForPath(twoAmps, 0, true, true, 25.0, 0.0, 100.0, 50.0);
  const auto amp2 = DspUtils::IRMixWeightsForPath(twoAmps, 1, true, true, 25.0, 0.0, 100.0, 50.0);
  CHECK_CLOSE(amp1[0], 1.0, 1e-12);
  CHECK_CLOSE(amp1[1], 0.0, 1e-12);
  CHECK_CLOSE(amp2[0], 0.0, 1e-12);
  CHECK_CLOSE(amp2[1], 1.0, 1e-12);

  // Three amps add the centre mix between L and R.
  const auto threeAmps = DspUtils::ResolveRoutingLayout(true, 2, 0, false);
  const auto left = DspUtils::IRMixWeightsForPath(threeAmps, 0, true, true, 25.0, 0.0, 100.0, 50.0);
  const auto mid = DspUtils::IRMixWeightsForPath(threeAmps, 1, true, true, 25.0, 0.0, 100.0, 50.0);
  const auto right = DspUtils::IRMixWeightsForPath(threeAmps, 2, true, true, 25.0, 0.0, 100.0, 50.0);
  CHECK_CLOSE(left[0], 1.0, 1e-12);
  CHECK_CLOSE(left[1], 0.0, 1e-12);
  CHECK_CLOSE(mid[0], 0.5, 1e-12);
  CHECK_CLOSE(mid[1], 0.5, 1e-12);
  CHECK_CLOSE(right[0], 0.0, 1e-12);
  CHECK_CLOSE(right[1], 1.0, 1e-12);

  // Folding the centre amp at -6 dB matches one physical centre amp at the
  // listening point, instead of summing like both outer amps together.
  CHECK_CLOSE(DspUtils::CenterDownmixGain(), 0.5, 1e-12);
}

void TestWideningRangeAndDelayDistribution()
{
  CHECK_CLOSE(DspUtils::kWidenDefaultMs, 5.0, 1e-12);
  CHECK_CLOSE(DspUtils::ClampWidenMs(1.0), DspUtils::kWidenMinMs, 1e-12);
  CHECK_CLOSE(DspUtils::ClampWidenMs(20.0), DspUtils::kWidenMaxMs, 1e-12);
  CHECK_CLOSE(DspUtils::ClampWidenMs(7.25), 7.25, 1e-12);
  CHECK_CLOSE(DspUtils::ClampWidenMs(std::numeric_limits<double>::quiet_NaN()), DspUtils::kWidenDefaultMs, 1e-12);

  const auto splitStereo = DspUtils::ResolveRoutingLayout(false, 0, 2, true);
  CHECK_CLOSE(DspUtils::WidenDelayWeightForPath(splitStereo, false, true, 0), 0.0, 1e-12);
  CHECK_CLOSE(DspUtils::WidenDelayWeightForPath(splitStereo, false, true, 1), 1.0, 1e-12);

  const auto splitMono = DspUtils::ResolveRoutingLayout(false, 0, 2, false);
  CHECK_CLOSE(DspUtils::WidenDelayWeightForPath(splitMono, false, true, 0), 0.0, 1e-12);
  CHECK_CLOSE(DspUtils::WidenDelayWeightForPath(splitMono, false, true, 1), 0.0, 1e-12);

  const auto ampTwo = DspUtils::ResolveRoutingLayout(true, 1, 0, false);
  CHECK_CLOSE(DspUtils::WidenDelayWeightForPath(ampTwo, false, true, 0), 0.0, 1e-12);
  CHECK_CLOSE(DspUtils::WidenDelayWeightForPath(ampTwo, false, true, 1), 1.0, 1e-12);

  const auto ampThree = DspUtils::ResolveRoutingLayout(true, 2, 0, false);
  CHECK_CLOSE(DspUtils::WidenDelayWeightForPath(ampThree, false, true, 0), 0.5, 1e-12);
  CHECK_CLOSE(DspUtils::WidenDelayWeightForPath(ampThree, false, true, 1), 0.0, 1e-12);
  CHECK_CLOSE(DspUtils::WidenDelayWeightForPath(ampThree, false, true, 2), 1.0, 1e-12);

  // Stereo input and the disabled toggle both bypass widening entirely.
  CHECK_CLOSE(DspUtils::WidenDelayWeightForPath(ampThree, true, true, 0), 0.0, 1e-12);
  CHECK_CLOSE(DspUtils::WidenDelayWeightForPath(ampThree, true, true, 2), 0.0, 1e-12);
  CHECK_CLOSE(DspUtils::WidenDelayWeightForPath(ampThree, false, false, 2), 0.0, 1e-12);

  // 10 ms at 48 kHz, with the 3-amp half-tap on the left path.
  CHECK_CLOSE(DspUtils::WidenDelaySamplesForPath(splitStereo, false, true, 1, 10.0, 48000.0), 480.0, 1e-9);
  CHECK_CLOSE(DspUtils::WidenDelaySamplesForPath(ampThree, false, true, 0, 10.0, 48000.0), 240.0, 1e-9);
}

void TestWideningDelayLine()
{
  DspUtils::DelayLine delay;
  delay.Reset(48000.0);

  std::vector<iplug::sample> buffer(512, iplug::sample(0));
  buffer[0] = iplug::sample(1);

  // A 5 ms tap places the impulse exactly 240 samples later.
  delay.Process(buffer.data(), static_cast<int>(buffer.size()), 240.0);
  CHECK_CLOSE(buffer[0], 0.0, 1e-9);
  CHECK_CLOSE(buffer[239], 0.0, 1e-9);
  CHECK_CLOSE(buffer[240], 1.0, 1e-9);
  CHECK_CLOSE(buffer[241], 0.0, 1e-9);

  // Fractional samples split the impulse between the two nearest taps.
  std::fill(buffer.begin(), buffer.end(), iplug::sample(0));
  buffer[0] = iplug::sample(1);
  delay.Process(buffer.data(), static_cast<int>(buffer.size()), 240.5);
  CHECK_CLOSE(buffer[240], 0.5, 1e-9);
  CHECK_CLOSE(buffer[241], 0.5, 1e-9);

  // Writing while bypassed keeps the history current for a later enable.
  std::fill(buffer.begin(), buffer.end(), iplug::sample(0));
  delay.Write(buffer.data(), static_cast<int>(buffer.size()));
  buffer[0] = iplug::sample(1);
  delay.Process(buffer.data(), static_cast<int>(buffer.size()), 240.0);
  CHECK_CLOSE(buffer[240], 1.0, 1e-9);
}

void TestReverbLevelAddsWet()
{
  constexpr int frames = 2;
  const std::array<iplug::sample, frames> dry = {iplug::sample(1), iplug::sample(2)};
  const std::array<iplug::sample, frames> wet = {iplug::sample(0.5), iplug::sample(-0.25)};
  std::array<iplug::sample, frames> output = {};

  DspUtils::AddWetToDry(output.data(), dry.data(), wet.data(), iplug::sample(0), frames);
  CHECK_CLOSE(output[0], 1.0, 1e-9);
  CHECK_CLOSE(output[1], 2.0, 1e-9);

  DspUtils::AddWetToDry(output.data(), dry.data(), wet.data(), iplug::sample(0.5), frames);
  CHECK_CLOSE(output[0], 1.25, 1e-9);
  CHECK_CLOSE(output[1], 1.875, 1e-9);

  DspUtils::AddWetToDry(output.data(), dry.data(), wet.data(), iplug::sample(1), frames);
  CHECK_CLOSE(output[0], 1.5, 1e-9);
  CHECK_CLOSE(output[1], 1.75, 1e-9);
}

void TestTrueStereoReverbSum()
{
  constexpr int frames = 4;
  const std::array<iplug::sample, frames> leftToLeft = {iplug::sample(1), iplug::sample(2), iplug::sample(3),
                                                        iplug::sample(4)};
  const std::array<iplug::sample, frames> leftToRight = {iplug::sample(0.5), iplug::sample(0.25),
                                                         iplug::sample(0.125), iplug::sample(0.0625)};
  const std::array<iplug::sample, frames> rightToLeft = {iplug::sample(0.25), iplug::sample(0.5),
                                                         iplug::sample(0.75), iplug::sample(1.0)};
  const std::array<iplug::sample, frames> rightToRight = {iplug::sample(4), iplug::sample(3), iplug::sample(2),
                                                          iplug::sample(1)};

  std::array<iplug::sample, frames> left = {};
  std::array<iplug::sample, frames> right = {};

  DspUtils::SumTrueStereoIR(left.data(), right.data(), leftToLeft.data(), leftToRight.data(), rightToLeft.data(),
                            rightToRight.data(), frames);

  CHECK_CLOSE(left[0], 1.25, 1e-9);
  CHECK_CLOSE(left[1], 2.5, 1e-9);
  CHECK_CLOSE(left[2], 3.75, 1e-9);
  CHECK_CLOSE(left[3], 5.0, 1e-9);
  CHECK_CLOSE(right[0], 4.5, 1e-9);
  CHECK_CLOSE(right[1], 3.25, 1e-9);
  CHECK_CLOSE(right[2], 2.125, 1e-9);
  CHECK_CLOSE(right[3], 1.0625, 1e-9);
}

void TestReverbStageFilters()
{
  constexpr double sampleRate = 48000.0;
  constexpr int frames = 2048;
  std::vector<iplug::sample> buffer(frames, 0.0);

  // The default corners bypass the filters completely.
  ReverbStage transparent;
  transparent.Reset(sampleRate);
  buffer[0] = iplug::sample(1);
  transparent.Process(buffer.data(), frames);
  CHECK_CLOSE(buffer[0], 1.0, 1e-12);
  CHECK_CLOSE(buffer[1], 0.0, 1e-12);

  // A narrow window well inside the audio band clearly attenuates an impulse.
  std::fill(buffer.begin(), buffer.end(), iplug::sample(0));
  buffer[0] = iplug::sample(1);

  ReverbStage filtered;
  filtered.SetFrequencies(2000.0, 500.0);
  filtered.Reset(sampleRate);
  filtered.Process(buffer.data(), frames);

  double energy = 0.0;

  for (iplug::sample value : buffer)
    energy += static_cast<double>(value) * static_cast<double>(value);

  CHECK(energy > 0.0);
  CHECK(energy < 0.5);
}

void TestTrueStereoReverbFilterMix()
{
  constexpr double sampleRate = 48000.0;
  constexpr int frames = 2048;

  std::vector<iplug::sample> actual[2][2];
  std::vector<iplug::sample> expected[2][2];
  ReverbStage actualFilters[2][2];
  ReverbStage expectedFilters[2][2];

  for (int pass = 0; pass < 2; pass++)
  {
    for (int out = 0; out < 2; out++)
    {
      actual[pass][out].resize(frames);

      for (int i = 0; i < frames; i++)
      {
        const double frequency = 180.0 + 170.0 * (pass * 2 + out);
        const double phase = 2.0 * 3.14159265358979323846 * frequency * i / sampleRate;
        actual[pass][out][static_cast<size_t>(i)] =
          static_cast<iplug::sample>(0.2 * std::sin(phase) + ((i % 251) == 0 ? 0.5 : 0.0));
      }

      expected[pass][out] = actual[pass][out];
      actualFilters[pass][out].SetFrequencies(500.0, 5000.0);
      expectedFilters[pass][out].SetFrequencies(500.0, 5000.0);
      actualFilters[pass][out].Reset(sampleRate);
      expectedFilters[pass][out].Reset(sampleRate);

      // Independent reference: each of the four matrix outputs is filtered
      // exactly once. Applying a second bank here would make this check fail.
      expectedFilters[pass][out].Process(expected[pass][out].data(), frames);
    }
  }

  std::vector<iplug::sample> actualL(frames, iplug::sample(0));
  std::vector<iplug::sample> actualR(frames, iplug::sample(0));
  std::vector<iplug::sample> expectedL(frames, iplug::sample(0));
  std::vector<iplug::sample> expectedR(frames, iplug::sample(0));
  DspUtils::SumTrueStereoIR(expectedL.data(), expectedR.data(), expected[0][0].data(), expected[0][1].data(),
                            expected[1][0].data(), expected[1][1].data(), frames);

  ReverbMix::MixTrueStereoPasses(actualFilters, actual[0][0].data(), actual[0][1].data(), actual[1][0].data(),
                                 actual[1][1].data(), actualL.data(), actualR.data(), frames);

  for (int i = 0; i < frames; i++)
  {
    CHECK_CLOSE(actualL[static_cast<size_t>(i)], expectedL[static_cast<size_t>(i)], 1e-12);
    CHECK_CLOSE(actualR[static_cast<size_t>(i)], expectedR[static_cast<size_t>(i)], 1e-12);
  }
}

void TestReverbNormalizerGainAndPeak()
{
  constexpr double sampleRate = 8000.0;
  constexpr int blockSize = 512;
  const auto neverCancelled = []() { return false; };

  const auto makeScale = [](double scale) {
    return [scale](iplug::sample* input, iplug::sample* outL, iplug::sample* outR, int frames) {
      for (int i = 0; i < frames; i++)
      {
        const iplug::sample value = static_cast<iplug::sample>(static_cast<double>(input[i]) * scale);
        outL[i] = value;
        outR[i] = value;
      }
    };
  };

  const auto unity = ReverbNormalizer::MeasureMatchGain(sampleRate, blockSize, makeScale(1.0), neverCancelled);
  CHECK(unity.valid);
  CHECK_CLOSE(unity.gainDb, ReverbNormalizer::kDefaultLevelOffsetDb, 1.0);

  const auto quiet = ReverbNormalizer::MeasureMatchGain(sampleRate, blockSize, makeScale(0.5), neverCancelled);
  CHECK(quiet.valid);
  CHECK_CLOSE(quiet.gainDb, ReverbNormalizer::kDefaultLevelOffsetDb + 6.0206, 1.0);

  const auto loud = ReverbNormalizer::MeasureMatchGain(sampleRate, blockSize, makeScale(2.0), neverCancelled);
  CHECK(loud.valid);
  CHECK_CLOSE(loud.gainDb, ReverbNormalizer::kDefaultLevelOffsetDb - 6.0206, 1.0);

  // Out-of-phase stereo must be combined as power, not as L + R sample sum.
  const auto antiPhase = [](iplug::sample* input, iplug::sample* outL, iplug::sample* outR, int frames) {
    for (int i = 0; i < frames; i++)
    {
      outL[i] = input[i];
      outR[i] = static_cast<iplug::sample>(-static_cast<double>(input[i]));
    }
  };

  const auto stereo = ReverbNormalizer::MeasureMatchGain(sampleRate, blockSize, antiPhase, neverCancelled);
  CHECK(stereo.valid);
  CHECK_CLOSE(stereo.gainDb, ReverbNormalizer::kDefaultLevelOffsetDb, 1.0);

  // Same peak, less energy: the correction follows loudness, not peak.
  double burstCounter = 0.0;
  const auto bursts = [&burstCounter](iplug::sample* input, iplug::sample* outL, iplug::sample* outR, int frames) {
    for (int i = 0; i < frames; i++)
    {
      const bool on = std::fmod(burstCounter, 8000.0) < 4000.0;
      const double scale = on ? 1.0 : 0.25;
      outL[i] = static_cast<iplug::sample>(static_cast<double>(input[i]) * scale);
      outR[i] = outL[i];
      burstCounter += 1.0;
    }
  };

  const auto burstResult = ReverbNormalizer::MeasureMatchGain(sampleRate, blockSize, bursts, neverCancelled);
  CHECK(burstResult.valid);
  CHECK(burstResult.gainDb > unity.gainDb + 1.0);

  // A darker spectrum measures quieter through K-weighting and needs boost.
  double lowpassState = 0.0;
  const auto dark = [&lowpassState](iplug::sample* input, iplug::sample* outL, iplug::sample* outR, int frames) {
    for (int i = 0; i < frames; i++)
    {
      lowpassState += 0.25 * (static_cast<double>(input[i]) - lowpassState);
      outL[i] = static_cast<iplug::sample>(lowpassState);
      outR[i] = outL[i];
    }
  };

  const auto darkResult = ReverbNormalizer::MeasureMatchGain(sampleRate, blockSize, dark, neverCancelled);
  CHECK(darkResult.valid);
  CHECK(darkResult.gainDb > unity.gainDb + 0.5);

  const auto veryQuiet = ReverbNormalizer::MeasureMatchGain(sampleRate, blockSize, makeScale(0.01), neverCancelled);
  CHECK(veryQuiet.valid);
  CHECK(veryQuiet.gainClamped);
  CHECK_CLOSE(veryQuiet.gainDb, ReverbNormalizer::kDefaultMaxGainDb, 1e-9);

  // One full-scale impulse is outside the ceiling even though its energy is tiny.
  bool impulseWritten = false;
  int sampleCounter = 0;
  const auto impulse = [&impulseWritten, &sampleCounter](iplug::sample* input, iplug::sample* outL,
                                                         iplug::sample* outR, int frames) {
    for (int i = 0; i < frames; i++)
    {
      const iplug::sample quietValue = static_cast<iplug::sample>(static_cast<double>(input[i]) * 0.001);
      outL[i] = quietValue;
      outR[i] = quietValue;

      if (!impulseWritten && ++sampleCounter == 100)
      {
        outL[i] = iplug::sample(1);
        outR[i] = iplug::sample(1);
        impulseWritten = true;
      }
    }
  };

  const auto limited = ReverbNormalizer::MeasureMatchGain(sampleRate, blockSize, impulse, neverCancelled);
  CHECK(limited.valid);
  CHECK(limited.gainDb < 0.0);
  CHECK(limited.peakDb <= ReverbNormalizer::kDefaultPeakCeilingDb + 1e-6);
}

void TestReverbNormalizerStereoMeasurement()
{
  constexpr double sampleRate = 8000.0;
  constexpr int blockSize = 512;
  const auto neverCancelled = []() { return false; };
  const double targetRms = DspUtils::DbToAmp(ReverbNormalizer::kDefaultReferenceDb);

  const auto reference = ReverbNormalizer::MakeStereoReference(sampleRate, targetRms, true);
  CHECK(reference.first.size() == reference.second.size());
  CHECK(reference.first != reference.second);
  CHECK_CLOSE(Rms(reference.first, 0, static_cast<int>(reference.first.size())), targetRms, 1e-6);
  CHECK_CLOSE(Rms(reference.second, 0, static_cast<int>(reference.second.size())), targetRms, 1e-6);

  double cross = 0.0;
  double leftPower = 0.0;
  double rightPower = 0.0;

  for (size_t i = 0; i < reference.first.size(); i++)
  {
    const double left = static_cast<double>(reference.first[i]);
    const double right = static_cast<double>(reference.second[i]);
    cross += left * right;
    leftPower += left * left;
    rightPower += right * right;
  }

  CHECK_CLOSE(cross / std::sqrt(leftPower * rightPower), 0.0, 0.1);

  int renderedFrames = 0;
  const auto unityProcess = [&renderedFrames](const iplug::sample* inputL, const iplug::sample* inputR,
                                              iplug::sample* outL, iplug::sample* outR, int frames) {
    std::copy(inputL, inputL + frames, outL);
    std::copy(inputR, inputR + frames, outR);
    renderedFrames += frames;
  };

  const auto unity = ReverbNormalizer::MeasureMatchGainStereo(sampleRate, blockSize, unityProcess, neverCancelled);
  CHECK(unity.valid);
  CHECK_CLOSE(unity.gainDb, ReverbNormalizer::kDefaultLevelOffsetDb, 1.0);
  CHECK(renderedFrames == static_cast<int>(std::lround(
                            (ReverbNormalizer::kReferenceSeconds + ReverbNormalizer::kMaxTailSeconds) * sampleRate)));

  // Dropping one side removes roughly half the stereo power. Decorrelated
  // channels have different per-window energies, so loudness gating allows a
  // small deviation around the ideal 3 dB shift.
  const auto leftOnly = [](const iplug::sample* inputL, const iplug::sample* /*inputR*/, iplug::sample* outL,
                           iplug::sample* outR, int frames) {
    std::copy(inputL, inputL + frames, outL);
    std::fill(outR, outR + frames, iplug::sample(0));
  };

  const auto oneSide = ReverbNormalizer::MeasureMatchGainStereo(sampleRate, blockSize, leftOnly, neverCancelled);
  CHECK(oneSide.valid);
  CHECK_CLOSE(oneSide.measuredLufs, unity.measuredLufs - 3.0103, 0.5);

  // The side signal proves that the two callback inputs are independent. With
  // the legacy duplicated reference the same processor is silent and ungated.
  const auto sideOnly = [](const iplug::sample* inputL, const iplug::sample* inputR, iplug::sample* outL,
                           iplug::sample* outR, int frames) {
    for (int i = 0; i < frames; i++)
    {
      outL[i] = inputL[i] - inputR[i];
      outR[i] = iplug::sample(0);
    }
  };

  CHECK(ReverbNormalizer::MeasureMatchGainStereo(sampleRate, blockSize, sideOnly, neverCancelled).valid);
  CHECK(!ReverbNormalizer::MeasureMatchGainStereo(sampleRate, blockSize, sideOnly, neverCancelled, false).valid);
}

void TestReverbNormalizerTailAndSilence()
{
  constexpr double sampleRate = 8000.0;
  constexpr int blockSize = 512;
  const auto neverCancelled = []() { return false; };

  const auto runDelay = [&](double delaySeconds) {
    const int delay = static_cast<int>(std::lround(sampleRate * delaySeconds));
    std::vector<iplug::sample> line(static_cast<size_t>(delay + blockSize), iplug::sample(0));
    int write = 0;

    const auto delayed = [&line, &write, delay](iplug::sample* input, iplug::sample* outL, iplug::sample* outR,
                                                int frames) {
      for (int i = 0; i < frames; i++)
      {
        line[static_cast<size_t>(write)] = input[i];
        const int read = (write - delay + static_cast<int>(line.size())) % static_cast<int>(line.size());
        outL[i] = line[static_cast<size_t>(read)];
        outR[i] = outL[i];
        write = (write + 1) % static_cast<int>(line.size());
      }
    };

    return ReverbNormalizer::MeasureMatchGain(sampleRate, blockSize, delayed, neverCancelled);
  };

  const auto shortTail = runDelay(0.05);
  CHECK(shortTail.valid);
  CHECK_CLOSE(shortTail.gainDb, ReverbNormalizer::kDefaultLevelOffsetDb, 1.0);

  // A 6 s delayed copy must still be inside the measurement window.
  const auto longTail = runDelay(6.0);
  CHECK(longTail.valid);
  CHECK_CLOSE(longTail.gainDb, ReverbNormalizer::kDefaultLevelOffsetDb, 1.0);

  const auto silent = [](iplug::sample* /*input*/, iplug::sample* outL, iplug::sample* outR, int frames) {
    std::fill(outL, outL + frames, iplug::sample(0));
    std::fill(outR, outR + frames, iplug::sample(0));
  };

  CHECK(!ReverbNormalizer::MeasureMatchGain(sampleRate, blockSize, silent, neverCancelled).valid);

  const auto cancelled = []() { return true; };
  CHECK(!ReverbNormalizer::MeasureMatchGain(sampleRate, blockSize, silent, cancelled).valid);
}

void TestReverbSendDbGain()
{
  CHECK_CLOSE(DspUtils::DbToAmp(-60.0), 0.001, 1e-9);
  CHECK_CLOSE(DspUtils::DbToAmp(0.0), 1.0, 1e-12);
  CHECK_CLOSE(DspUtils::DbToAmp(12.0), 3.9810717055, 1e-9);
}

void TestAutoLevelSweepRelativeDb()
{
  // A processor that doubles gain in the current pass measures -6 dB against
  // its own reference pass, regardless of the test signal's spectrum.
  double relativeDb = 0.0;
  const AutoLevel::RenderStatus status = AutoLevel::MeasureSweepRelativeDb(
    48000.0, 256, 30.0, [](bool) {},
    [](iplug::sample* buffer, int frames, bool reference) {
      const iplug::sample gain = reference ? iplug::sample(1.0) : iplug::sample(2.0);

      for (int i = 0; i < frames; i++)
        buffer[i] *= gain;
    },
    []() { return false; }, relativeDb);

  CHECK(status == AutoLevel::RenderStatus::Ok);
  CHECK_CLOSE(relativeDb, -6.0206, 0.01);

  // Differences beyond the caller's cap clamp instead of overflowing a dial.
  const AutoLevel::RenderStatus clamped = AutoLevel::MeasureSweepRelativeDb(
    48000.0, 256, 6.0, [](bool) {},
    [](iplug::sample* buffer, int frames, bool reference) {
      const iplug::sample gain = reference ? iplug::sample(1.0) : iplug::sample(100.0);

      for (int i = 0; i < frames; i++)
        buffer[i] *= gain;
    },
    []() { return false; }, relativeDb);

  CHECK(clamped == AutoLevel::RenderStatus::Ok);
  CHECK_CLOSE(relativeDb, -6.0, 1e-9);

  // A cancelled render reports interruption and leaves no result behind.
  const AutoLevel::RenderStatus interrupted = AutoLevel::MeasureSweepRelativeDb(
    48000.0, 256, 30.0, [](bool) {}, [](iplug::sample*, int, bool) {}, []() { return true; }, relativeDb);

  CHECK(interrupted == AutoLevel::RenderStatus::Interrupted);

  // A silent section has no level to measure.
  const AutoLevel::RenderStatus invalid = AutoLevel::MeasureSweepRelativeDb(
    48000.0, 256, 30.0, [](bool) {},
    [](iplug::sample* buffer, int frames, bool) {
      for (int i = 0; i < frames; i++)
        buffer[i] = iplug::sample(0.0);
    },
    []() { return false; }, relativeDb);

  CHECK(invalid == AutoLevel::RenderStatus::Invalid);
}

void TestAutoLevelSweepStereoRelativeDb()
{
  // The stereo fold sums the L/R powers, so doubling both channels is the
  // same -6 dB as the mono case.
  double relativeDb = 0.0;
  const AutoLevel::RenderStatus status = AutoLevel::MeasureSweepStereoRelativeDb(
    48000.0, 256, 30.0, [](bool) {},
    [](const iplug::sample* input, int frames, iplug::sample* outL, iplug::sample* outR, bool reference) {
      const iplug::sample gain = reference ? iplug::sample(1.0) : iplug::sample(2.0);

      for (int i = 0; i < frames; i++)
      {
        outL[i] = input[i] * gain;
        outR[i] = input[i] * gain;
      }
    },
    []() { return false; }, relativeDb);

  CHECK(status == AutoLevel::RenderStatus::Ok);
  CHECK_CLOSE(relativeDb, -6.0206, 0.01);

  // Asymmetric gains average in the power sum: (2x, 1x) against (1x, 1x)
  // gives a folded ratio of 2/5, 10*log10(2/5) dB.
  const AutoLevel::RenderStatus asymmetric = AutoLevel::MeasureSweepStereoRelativeDb(
    48000.0, 256, 30.0, [](bool) {},
    [](const iplug::sample* input, int frames, iplug::sample* outL, iplug::sample* outR, bool reference) {
      for (int i = 0; i < frames; i++)
      {
        outL[i] = input[i] * (reference ? iplug::sample(1.0) : iplug::sample(2.0));
        outR[i] = input[i];
      }
    },
    []() { return false; }, relativeDb);

  CHECK(asymmetric == AutoLevel::RenderStatus::Ok);
  CHECK_CLOSE(relativeDb, -3.9794, 0.01);
}

void TestAutoLevelPinkRenderAndLufs()
{
  const double sampleRate = 48000.0;

  // The stereo reference is the mono pink reference duplicated at the match
  // level.
  const auto reference = AutoLevel::MakeStereoReference(sampleRate);
  CHECK(reference.first.size() == reference.second.size());
  CHECK(reference.first.size() == static_cast<size_t>(std::lround(3.0 * sampleRate)));
  CHECK_CLOSE(Rms(reference.first, 0, static_cast<int>(reference.first.size())),
              DspUtils::DbToAmp(ReverbNormalizer::kDefaultReferenceDb), 1e-3);

  // The reference can be scaled to an arbitrary RMS, so a non-linear chain
  // can be measured at its actual operating level.
  const auto quiet = AutoLevel::MakeStereoReference(sampleRate, -24.0);
  CHECK_CLOSE(Rms(quiet.first, 0, static_cast<int>(quiet.first.size())), DspUtils::DbToAmp(-24.0), 1e-3);

  // The peak-targeted mapping puts the reference's peak exactly on the
  // meter's -12 dBFS target, at whatever RMS that implies.
  const double rmsForTargetPeak = AutoLevel::ReferenceRmsForPeakDb(sampleRate, MeterMath::kTargetDb);
  const auto peaked = AutoLevel::MakeStereoReference(sampleRate, rmsForTargetPeak);
  double peakedPeak = 0.0;
  for (iplug::sample value : peaked.first)
    peakedPeak = std::max(peakedPeak, std::abs(static_cast<double>(value)));
  CHECK_CLOSE(20.0 * std::log10(peakedPeak), MeterMath::kTargetDb, 0.01);
  CHECK(rmsForTargetPeak < MeterMath::kTargetDb);

  // A half-gain section renders 3 s of pink plus the silence tail and lands
  // 6 dB below a unity render of the same length in gated loudness.
  std::vector<iplug::sample> currentL;
  std::vector<iplug::sample> currentR;

  const auto scaleCopy = [](const iplug::sample* input, iplug::sample* outL, iplug::sample* outR, int frames,
                            double gain) {
    for (int i = 0; i < frames; i++)
    {
      outL[i] = static_cast<iplug::sample>(gain * input[i]);
      outR[i] = static_cast<iplug::sample>(gain * input[i]);
    }
  };

  const AutoLevel::RenderStatus status = AutoLevel::RenderPinkStereo(
    sampleRate, 256, 0.25, ReverbNormalizer::kDefaultReferenceDb,
    [&](const iplug::sample* input, iplug::sample* outL, iplug::sample* outR, int frames) {
      scaleCopy(input, outL, outR, frames, 0.5);
    },
    []() { return false; }, currentL, currentR);

  CHECK(status == AutoLevel::RenderStatus::Ok);
  CHECK(currentL.size() == reference.first.size() + static_cast<size_t>(std::lround(0.25 * sampleRate)));
  CHECK(currentR.size() == currentL.size());

  std::vector<iplug::sample> unityL;
  std::vector<iplug::sample> unityR;

  CHECK(AutoLevel::RenderPinkStereo(
          sampleRate, 256, 0.25, ReverbNormalizer::kDefaultReferenceDb,
          [&](const iplug::sample* input, iplug::sample* outL, iplug::sample* outR, int frames) {
            scaleCopy(input, outL, outR, frames, 1.0);
          },
          []() { return false; }, unityL, unityR) == AutoLevel::RenderStatus::Ok);

  double deltaDb = 0.0;
  CHECK(AutoLevel::LufsDeltaDb(currentL, currentR, unityL, unityR, sampleRate, deltaDb));
  CHECK_CLOSE(deltaDb, 6.0206, 0.01);

  // Silence is ungated and reports failure rather than a bogus delta.
  const std::vector<iplug::sample> silent(reference.first.size(), iplug::sample(0));
  CHECK(!AutoLevel::LufsDeltaDb(silent, silent, unityL, unityR, sampleRate, deltaDb));

  // A cancelled render reports interruption and publishes no samples.
  std::vector<iplug::sample> cancelledL;
  std::vector<iplug::sample> cancelledR;
  const AutoLevel::RenderStatus interrupted =
    AutoLevel::RenderPinkStereo(sampleRate, 256, 0.25, ReverbNormalizer::kDefaultReferenceDb,
                                [](const iplug::sample*, iplug::sample*, iplug::sample*, int) {},
                                []() { return true; }, cancelledL, cancelledR);
  CHECK(interrupted == AutoLevel::RenderStatus::Interrupted);
  CHECK(cancelledL.empty());
  CHECK(cancelledR.empty());
}

void TestAutoLevelDecorrelatedReference()
{
  constexpr double sampleRate = 8000.0;
  const auto duplicated = AutoLevel::MakeStereoReference(sampleRate);
  const auto decorrelated = AutoLevel::MakeStereoReference(sampleRate, ReverbNormalizer::kDefaultReferenceDb, true);

  CHECK(duplicated.first == duplicated.second);
  CHECK(decorrelated.first != decorrelated.second);
  CHECK(decorrelated.first.size() == decorrelated.second.size());
  CHECK_CLOSE(Rms(decorrelated.first, 0, static_cast<int>(decorrelated.first.size())),
              DspUtils::DbToAmp(ReverbNormalizer::kDefaultReferenceDb), 1e-6);
  CHECK_CLOSE(Rms(decorrelated.second, 0, static_cast<int>(decorrelated.second.size())),
              DspUtils::DbToAmp(ReverbNormalizer::kDefaultReferenceDb), 1e-6);

  // The peak-targeted RMS must account for both independent channels.
  const double rmsForTargetPeak = AutoLevel::ReferenceRmsForPeakDb(sampleRate, MeterMath::kTargetDb, true);
  const auto peaked = AutoLevel::MakeStereoReference(sampleRate, rmsForTargetPeak, true);
  double peak = 0.0;

  for (iplug::sample value : peaked.first)
    peak = std::max(peak, std::abs(static_cast<double>(value)));

  for (iplug::sample value : peaked.second)
    peak = std::max(peak, std::abs(static_cast<double>(value)));

  CHECK_CLOSE(20.0 * std::log10(peak), MeterMath::kTargetDb, 0.01);

  // Mono input averages the decorrelated source before it reaches the IN
  // meter. Calibrate that averaged signal, not the louder raw channels.
  const double monoRmsForTargetPeak = AutoLevel::ReferenceRmsForPeakDb(sampleRate, MeterMath::kTargetDb, true, false);
  const auto monoPeaked =
    AutoLevel::MakeInputMeterReference(AutoLevel::MakeStereoReference(sampleRate, monoRmsForTargetPeak, true), false);
  peak = 0.0;

  for (iplug::sample value : monoPeaked.first)
    peak = std::max(peak, std::abs(static_cast<double>(value)));

  CHECK_CLOSE(20.0 * std::log10(peak), MeterMath::kTargetDb, 0.01);
}

void TestAutoLevelStereoRenderAndPower()
{
  constexpr double sampleRate = 8000.0;
  constexpr int blockSize = 256;
  const auto neverCancelled = []() { return false; };
  const auto reference = AutoLevel::MakeStereoReference(sampleRate, ReverbNormalizer::kDefaultReferenceDb, true);

  const auto passThrough = [](const iplug::sample* inputL, const iplug::sample* inputR, iplug::sample* outL,
                              iplug::sample* outR, int frames) {
    std::copy(inputL, inputL + frames, outL);
    std::copy(inputR, inputR + frames, outR);
  };

  std::vector<iplug::sample> currentL;
  std::vector<iplug::sample> currentR;
  CHECK(AutoLevel::RenderPinkStereoInputs(sampleRate, blockSize, AutoLevel::kSweepTailSeconds,
                                          ReverbNormalizer::kDefaultReferenceDb, true, passThrough, neverCancelled,
                                          currentL, currentR) == AutoLevel::RenderStatus::Ok);

  double inputError = 0.0;
  double tailPeak = 0.0;

  for (size_t i = 0; i < currentL.size(); i++)
  {
    if (i < reference.first.size())
    {
      inputError = std::max(inputError, std::abs(static_cast<double>(currentL[i] - reference.first[i])));
      inputError = std::max(inputError, std::abs(static_cast<double>(currentR[i] - reference.second[i])));
    }
    else
    {
      tailPeak = std::max(tailPeak, std::abs(static_cast<double>(currentL[i])));
      tailPeak = std::max(tailPeak, std::abs(static_cast<double>(currentR[i])));
    }
  }

  CHECK_CLOSE(inputError, 0.0, 1e-12);
  CHECK_CLOSE(tailPeak, 0.0, 1e-12);

  // A unity chain remains at 0 dB whether its silent tail is the ordinary
  // 0.25 s render tail or the full 8 s reverb window.
  double correctionDb = 999.0;
  CHECK(AutoLevel::PowerCorrectionDb(currentL, currentR, reference.first, reference.second, correctionDb));
  CHECK_CLOSE(correctionDb, 0.0, 1e-9);

  // A transparent mono-input chain averages and duplicates the same source as
  // the IN meter. Using the raw decorrelated channels as its target would
  // incorrectly produce a +3 dB correction.
  std::vector<iplug::sample> monoChainL(reference.first.size());
  std::vector<iplug::sample> monoChainR(reference.first.size());

  for (size_t i = 0; i < reference.first.size(); i++)
  {
    const iplug::sample mono = static_cast<iplug::sample>(
      (static_cast<double>(reference.first[i]) + static_cast<double>(reference.second[i])) * 0.5);
    monoChainL[i] = mono;
    monoChainR[i] = mono;
  }

  const auto monoMeter = AutoLevel::MakeInputMeterReference(reference, false);
  CHECK(AutoLevel::PowerCorrectionDb(monoChainL, monoChainR, monoMeter.first, monoMeter.second, correctionDb));
  CHECK_CLOSE(correctionDb, 0.0, 1e-9);
  const auto stereoMeter = AutoLevel::MakeInputMeterReference(reference, true);
  CHECK(stereoMeter.first == reference.first);
  CHECK(stereoMeter.second == reference.second);

  std::vector<iplug::sample> reverbL;
  std::vector<iplug::sample> reverbR;
  CHECK(AutoLevel::RenderPinkStereoInputs(sampleRate, blockSize, ReverbNormalizer::kMaxTailSeconds,
                                          ReverbNormalizer::kDefaultReferenceDb, true, passThrough, neverCancelled,
                                          reverbL, reverbR) == AutoLevel::RenderStatus::Ok);
  CHECK(reverbL.size() == reference.first.size() +
                            static_cast<size_t>(std::lround(ReverbNormalizer::kMaxTailSeconds * sampleRate)));
  CHECK(AutoLevel::PowerCorrectionDb(reverbL, reverbR, reference.first, reference.second, correctionDb));
  CHECK_CLOSE(correctionDb, 0.0, 1e-9);

  // Energy at the very end of the 8 s tail is part of the master response.
  reverbL.back() = iplug::sample(0.25);
  reverbR.back() = iplug::sample(-0.25);
  const double expectedTailDb = 10.0 * std::log10(AutoLevel::StereoPower(reference.first, reference.second) /
                                                AutoLevel::StereoPower(reverbL, reverbR));
  CHECK(AutoLevel::PowerCorrectionDb(reverbL, reverbR, reference.first, reference.second, correctionDb));
  CHECK_CLOSE(correctionDb, expectedTailDb, 1e-9);
  CHECK(correctionDb < 0.0);

  for (size_t i = 0; i < currentL.size(); i++)
  {
    currentL[i] = static_cast<iplug::sample>(currentL[i] * 0.5);
    currentR[i] = static_cast<iplug::sample>(currentR[i] * 0.5);
  }

  CHECK(AutoLevel::PowerCorrectionDb(currentL, currentR, reference.first, reference.second, correctionDb));
  CHECK_CLOSE(correctionDb, 6.0206, 0.001);

  const std::vector<iplug::sample> silent(reference.first.size(), iplug::sample(0));
  CHECK(!AutoLevel::PowerCorrectionDb(silent, silent, reference.first, reference.second, correctionDb));
}

void TestStateRoundTrip()
{
  // use StateFormat::kNumParams
  CHECK(StateFormat::kStateMagic == 0x44424C52);
  CHECK(StateFormat::kStateVersion == 3);

  std::array<double, StateFormat::kNumParams> written{};
  for (int i = 0; i < StateFormat::kNumParams; i++)
    written[static_cast<size_t>(i)] = 0.25 * static_cast<double>(i) - 3.0;

  const std::array<std::string, StateFormat::kNumModelPaths> modelPaths = {
    "C:\\models\\low.nam", "C:\\models\\mid.nam", "C:\\models\\high.nam"};
  const std::array<std::string, StateFormat::kNumIRPaths> irPaths = {"C:\\irs\\a.wav", "C:\\irs\\b.wav",
                                                                    "C:\\irs\\reverb.wav"};

  iplug::IByteChunk chunk;
  StateFormat::ChainSet chains;
  CHECK(StateFormat::WriteState(chunk, written.data(), modelPaths, irPaths, chains));

  // State stores no preset folder/name: the file path is the only identity.
  int expectedSize = 2 * static_cast<int>(sizeof(int)) + static_cast<int>(written.size()) * static_cast<int>(sizeof(double));

  for (const auto& path : modelPaths)
    expectedSize += static_cast<int>(sizeof(int)) + static_cast<int>(path.size());

  for (const auto& path : irPaths)
    expectedSize += static_cast<int>(sizeof(int)) + static_cast<int>(path.size());

  // Each of the 24 chains writes enabled (int), output gain (double) and the
  // node count (int): 16 bytes when empty.
  expectedSize += 24 * (2 * static_cast<int>(sizeof(int)) + static_cast<int>(sizeof(double)));

  CHECK(chunk.Size() >= expectedSize);

  std::vector<double> read(static_cast<size_t>(written.size()), -999.0);
  std::array<std::string, StateFormat::kNumModelPaths> readModels;
  std::array<std::string, StateFormat::kNumIRPaths> readIRs;
  StateFormat::ChainSet readChains;
  const int endPos = StateFormat::ReadState(chunk, 0, read.data(), readModels, readIRs, readChains);
  CHECK(endPos == chunk.Size());

  for (size_t i = 0; i < written.size(); i++)
    CHECK_CLOSE(read[i], written[i], 1e-12);

  for (size_t i = 0; i < modelPaths.size(); i++)
    CHECK(readModels[i] == modelPaths[i]);

  for (size_t i = 0; i < irPaths.size(); i++)
    CHECK(readIRs[i] == irPaths[i]);
}

void TestStateRejectsOldDevChunk()
{
  // Older development chunks also used version 1, but with a 79-param layout
  // and no effect-chain bytes. There is no migration: such a chunk must be
  // rejected rather than silently misread.
  iplug::IByteChunk chunk;
  int magic = StateFormat::kStateMagic;
  int version = 1;
  chunk.Put(&magic);
  chunk.Put(&version);
  for (int i = 0; i < 79; i++)
  {
    double v = static_cast<double>(i);
    chunk.Put(&v);
  }
  for (const char* p : {"a.nam", "b.nam", "c.nam"}) CHECK(StateFormat::WriteString(chunk, p));
  for (const char* p : {"a.wav", "b.wav", "reverb.wav"}) CHECK(StateFormat::WriteString(chunk, p));

  std::array<double, StateFormat::kNumParams> read{};
  std::array<std::string, StateFormat::kNumModelPaths> readModels;
  std::array<std::string, StateFormat::kNumIRPaths> readIRs;
  StateFormat::ChainSet readChains;
  CHECK(StateFormat::ReadState(chunk, 0, read.data(), readModels, readIRs, readChains) < 0);
}

void TestPresetNameSanitizing()
{
  CHECK(PresetManager::SanitizeName("  Warm   Clean  ") == "Warm Clean");
  CHECK(PresetManager::SanitizeName("folder\\name") == "foldername");
  CHECK(PresetManager::SanitizeName("A/B:C*D?") == "ABCD");
  CHECK(PresetManager::SanitizeName("..") == "");
  CHECK(PresetManager::SanitizeName("CON") == "");
  CHECK(PresetManager::SanitizeName("LPT2") == "");
  CHECK(PresetManager::SanitizeName("My Amp") == "My Amp");
  CHECK(PresetManager::SanitizeName("Warm Clean.") == "Warm Clean");
  CHECK(PresetManager::SanitizeName("Bank.A") == "Bank.A");

  // Length is counted in code points, not UTF-8 bytes.
  const std::string maxName = RepeatedCodePoints(U'\u00E9', static_cast<int>(PresetManager::kMaxNameLength));
  const std::string tooLong = RepeatedCodePoints(U'\u00E9', static_cast<int>(PresetManager::kMaxNameLength) + 1);

  CHECK(maxName.size() == 2 * PresetManager::kMaxNameLength);
  CHECK(PresetManager::IsValidUtf8(maxName));
  CHECK(PresetManager::IsValidName(maxName));
  CHECK(!PresetManager::IsValidName(tooLong));

  // Malformed UTF-8 is never a valid name.
  const std::string truncatedUtf8 = std::string("Amp") + static_cast<char>(0xC3);
  const std::string badContinuation =
    std::string("Amp") + static_cast<char>(0xC3) + static_cast<char>(0x28);
  const std::string surrogate =
    std::string("Amp") + static_cast<char>(0xED) + static_cast<char>(0xA0) + static_cast<char>(0x80);

  CHECK(!PresetManager::IsValidName(truncatedUtf8));
  CHECK(!PresetManager::IsValidName(badContinuation));
  CHECK(!PresetManager::IsValidName(surrogate));

  // Device names, separators and Windows-hostile endings are rejected.
  for (const char* name : {"CON", "con", "LPT2", "COM9", "NUL.txt", "CLOCK$"})
    CHECK(!PresetManager::IsValidName(name));

  for (const char* name : {"folder/name", "folder\\name", "a:b", "a*?", "a|b", "a<b>c", "a\"b"})
    CHECK(!PresetManager::IsValidName(name));

  for (const char* name : {".Hidden", "Bank.", "Bank ", "  Bank", "Bank\t"})
    CHECK(!PresetManager::IsValidName(name));

  CHECK(PresetManager::IsValidName("Bank.A"));
  CHECK(PresetManager::IsValidName("My Amp"));

  CHECK(PresetManager::IsValidFolder(""));
  CHECK(PresetManager::IsValidFolder("Cabinet"));
  CHECK(!PresetManager::IsValidFolder("Bad/Folder"));
  CHECK(!PresetManager::IsValidFolder("CON"));

  // Sanitizing drops whole code points: a 256th two-byte code point becomes
  // exactly 255 complete code points, never a split UTF-8 sequence.
  const std::string truncatedName = PresetManager::SanitizeName(tooLong);
  CHECK(truncatedName == maxName);
  CHECK(PresetManager::IsValidUtf8(truncatedName));
  CHECK(PresetManager::IsValidName(truncatedName));

  std::string withEmoji = maxName;
  PresetManager::AppendUtf8(withEmoji, U'\U0001F600');
  const std::string truncatedEmoji = PresetManager::SanitizeName(withEmoji);
  CHECK(truncatedEmoji == maxName);
  CHECK(PresetManager::IsValidUtf8(truncatedEmoji));
  CHECK(PresetManager::IsValidName(truncatedEmoji));

  CHECK(PresetManager::SanitizeName(truncatedUtf8) == "Amp");
  CHECK(PresetManager::SanitizeName(badContinuation) == "Amp(");
}

void TestPresetListScrollMapping()
{
  const PresetItem root("", "Warm");
  const PresetItem nested("Bank.A", "Warm");
  CHECK(root.Label() == "Warm");
  CHECK(nested.Label() == "Bank.A / Warm");
  CHECK(PresetList::Key(nested) == std::string("Bank.A\nWarm"));
  CHECK(PresetList::Key(root) != PresetList::Key(nested));

  // The browser shows 9 rows of 22 px; the save-copy folder picker shows 6 of 20.
  CHECK(PresetList::MaxFirst(9, 12) == 3);
  CHECK(PresetList::MaxFirst(9, 9) == 0);
  CHECK(PresetList::MaxFirst(6, 0) == 0);
  CHECK(PresetList::ClampFirst(5, 9, 12) == 3);
  CHECK(PresetList::ClampFirst(1, 9, 9) == 0);
  CHECK(PresetList::ClampFirst(-1, 9, 12) == 0);
  CHECK(PresetList::FirstForItem(10, 9, 12) == 3);
  CHECK(PresetList::FirstForItem(2, 9, 12) == 0);
  CHECK(PresetList::ItemIndex(3, 1) == 4);

  CHECK(PresetList::RowForY(22.f * 1.5f, 0.f, 22.f, 3, 9, 12) == 1);
  CHECK(PresetList::RowForY(20.f * 2.5f, 0.f, 20.f, 2, 6, 9) == 2);
  CHECK(PresetList::RowsForWheel(1.f) == -3);
  CHECK(PresetList::RowsForWheel(-1.f) == 3);
  CHECK(PresetList::RowsForWheel(0.f) == 0);

  // Fractional wheel deltas accumulate until a full notch is reached.
  float accumulator = 0.f;
  CHECK(PresetList::RowsForWheel(0.25f, accumulator) == 0);
  CHECK_CLOSE(accumulator, 0.25f, 1e-6);
  CHECK(PresetList::RowsForWheel(0.25f, accumulator) == 0);
  CHECK_CLOSE(accumulator, 0.5f, 1e-6);
  CHECK(PresetList::RowsForWheel(0.25f, accumulator) == 0);
  CHECK_CLOSE(accumulator, 0.75f, 1e-6);
  CHECK(PresetList::RowsForWheel(0.25f, accumulator) == -3);
  CHECK_CLOSE(accumulator, 0.f, 1e-6);

  accumulator = 0.f;
  CHECK(PresetList::RowsForWheel(-0.5f, accumulator) == 0);
  CHECK_CLOSE(accumulator, -0.5f, 1e-6);
  CHECK(PresetList::RowsForWheel(-0.5f, accumulator) == 3);
  CHECK_CLOSE(accumulator, 0.f, 1e-6);

  // Two notches is the per-event limit; any residual is discarded.
  accumulator = 0.f;
  CHECK(PresetList::RowsForWheel(2.5f, accumulator) == -6);
  CHECK_CLOSE(accumulator, 0.f, 1e-6);
  accumulator = 0.f;
  CHECK(PresetList::RowsForWheel(-2.5f, accumulator) == 6);
  CHECK_CLOSE(accumulator, 0.f, 1e-6);

  accumulator = 0.f;
  CHECK(PresetList::RowsForWheel(1.f, accumulator, 4) == -4);
  CHECK(PresetList::RowsForWheel(0.f, accumulator, 4) == 0);

  // Scrollbar thumb geometry used by click-and-drag.
  CHECK(PresetList::ThumbHeight(100.f, 9, 9) == 100.f);
  CHECK(PresetList::ThumbHeight(100.f, 9, 18) == 50.f);
  CHECK(PresetList::ThumbHeight(100.f, 9, 1000) == 18.f);
  CHECK(PresetList::ThumbTop(0.f, 100.f, 0, 9, 18) == 0.f);
  CHECK(PresetList::ThumbTop(0.f, 100.f, 9, 9, 18) == 50.f);
  CHECK(PresetList::FirstForThumbTop(50.f, 0.f, 100.f, 9, 18) == 9);
  CHECK(PresetList::FirstForThumbTop(-100.f, 0.f, 100.f, 9, 18) == 0);
  CHECK(PresetList::FirstForThumbTop(1000.f, 0.f, 100.f, 9, 18) == 9);

  // Rows outside the window, or past a shortened list, must be ignored instead
  // of indexing past the vector (the reported crash after copying/deleting).
  CHECK(PresetList::RowForY(22.f * 9.5f, 0.f, 22.f, 3, 9, 12) == -1);
  CHECK(PresetList::RowForY(20.f * 6.5f, 0.f, 20.f, 3, 6, 9) == -1);
  CHECK(PresetList::RowForY(22.f * 0.5f, 0.f, 22.f, 0, 9, 0) == -1);
  CHECK(PresetList::RowForY(-1.f, 0.f, 22.f, 0, 9, 9) == -1);

  // Exhaustively verify that every accepted click maps inside the current list,
  // including empty/shrunken lists and scrolled windows.
  for (int count = 0; count <= 25; count++)
  {
    for (int first = 0; first < 4; first++)
    {
      const int clamped = PresetList::ClampFirst(first, 9, static_cast<size_t>(count));

      for (float y = 0.f; y < 9.f * 22.f; y += 1.f)
      {
        const int row = PresetList::RowForY(y, 0.f, 22.f, clamped, 9, static_cast<size_t>(count));

        if (row >= 0)
          CHECK(PresetList::ItemIndex(clamped, row) < count);
      }
    }
  }
}

void TestStateRejectsWrongMagicAndVersion()
{
  CHECK(StateFormat::kStateVersion == 3);

  std::array<double, StateFormat::kNumParams> values{};
  values.fill(123.0);
  std::array<std::string, StateFormat::kNumModelPaths> modelPaths;
  std::array<std::string, StateFormat::kNumIRPaths> irPaths;
  StateFormat::ChainSet chains, chains2;
  const int goodVersion = StateFormat::kStateVersion;

  iplug::IByteChunk wrongMagic;
  const int badMagic = StateFormat::kStateMagic + 1;
  wrongMagic.Put(&badMagic);
  wrongMagic.Put(&goodVersion);

  CHECK(StateFormat::ReadState(wrongMagic, 0, values.data(), modelPaths, irPaths, chains) < 0);

  iplug::IByteChunk legacyMagic;
  const int aplgMagic = 0x41504C47;
  legacyMagic.Put(&aplgMagic);
  legacyMagic.Put(&goodVersion);
  CHECK(StateFormat::ReadState(legacyMagic, 0, values.data(), modelPaths, irPaths, chains2) < 0);

  iplug::IByteChunk wrongVersion;
  const int badVersion = StateFormat::kStateVersion + 1;
  wrongVersion.Put(&StateFormat::kStateMagic);
  wrongVersion.Put(&badVersion);
  CHECK(StateFormat::ReadState(wrongVersion, 0, values.data(), modelPaths, irPaths, chains) < 0);

  iplug::IByteChunk tooOldVersion;
  const int unsupportedVersion = StateFormat::kStateVersion - 1;
  tooOldVersion.Put(&StateFormat::kStateMagic);
  tooOldVersion.Put(&unsupportedVersion);
  CHECK(StateFormat::ReadState(tooOldVersion, 0, values.data(), modelPaths, irPaths, chains) < 0);
}

void TestStateRejectsTruncatedChunk()
{
  // use StateFormat::kNumParams
  std::array<double, StateFormat::kNumParams> written{};
  for (int i = 0; i < StateFormat::kNumParams; i++) written[static_cast<size_t>(i)] = 1.0 + static_cast<double>(i);

  const std::array<std::string, StateFormat::kNumModelPaths> modelPaths = {"a", "b", "c"};
  const std::array<std::string, StateFormat::kNumIRPaths> irPaths = {"d", "e", "f"};
  StateFormat::ChainSet chains;

  iplug::IByteChunk valid;
  CHECK(StateFormat::WriteState(valid, written.data(), modelPaths, irPaths, chains));
  CHECK(valid.Size() > 1);

  iplug::IByteChunk truncated;
  truncated.PutBytes(valid.GetData(), valid.Size() - 1);

  std::array<double, StateFormat::kNumParams> read{};
  read.fill(-1.0);
  std::array<std::string, StateFormat::kNumModelPaths> readModels = {"keep-a", "keep-b", "keep-c"};
  std::array<std::string, StateFormat::kNumIRPaths> readIRs = {"keep-d", "keep-e", "keep-f"};
  StateFormat::ChainSet readChains;
  CHECK(StateFormat::ReadState(truncated, 0, read.data(), readModels, readIRs, readChains) < 0);
}

void TestStateRejectsHostilePayloads()
{
  // A tiny chunk claiming INT_MAX nodes must be rejected before reserving.
  iplug::IByteChunk hostileCount;
  CHECK(StateFormat::WriteHeader(hostileCount));
  for (int i = 0; i < StateFormat::kNumParams; i++)
    CHECK(StateFormat::WriteDouble(hostileCount, 0.0));
  for (int i = 0; i < StateFormat::kNumModelPaths; i++)
    CHECK(StateFormat::WriteString(hostileCount, std::string()));
  for (int i = 0; i < StateFormat::kNumIRPaths; i++)
    CHECK(StateFormat::WriteString(hostileCount, std::string()));
  CHECK(StateFormat::WriteBool(hostileCount, true));
  CHECK(StateFormat::WriteDouble(hostileCount, 0.0));
  CHECK(StateFormat::WriteInt(hostileCount, std::numeric_limits<int>::max()));

  std::array<double, StateFormat::kNumParams> read{};
  std::array<std::string, StateFormat::kNumModelPaths> readModels;
  std::array<std::string, StateFormat::kNumIRPaths> readIRs;
  StateFormat::ChainSet readChains;
  CHECK(StateFormat::ReadState(hostileCount, 0, read.data(), readModels, readIRs, readChains) < 0);

  // NaN/Inf doubles anywhere in the payload are rejected.
  std::array<double, StateFormat::kNumParams> params{};
  const std::array<std::string, StateFormat::kNumModelPaths> modelPaths = {"a", "b", "c"};
  const std::array<std::string, StateFormat::kNumIRPaths> irPaths = {"d", "e", "f"};
  StateFormat::ChainSet chains;
  iplug::IByteChunk valid;
  CHECK(StateFormat::WriteState(valid, params.data(), modelPaths, irPaths, chains));

  const int firstParamOffset = static_cast<int>(sizeof(int) * 2);
  for (const double bad : {std::numeric_limits<double>::quiet_NaN(),
                           std::numeric_limits<double>::infinity(),
                           -std::numeric_limits<double>::infinity()})
  {
    iplug::IByteChunk corrupt;
    corrupt.PutBytes(valid.GetData(), valid.Size());
    std::memcpy(corrupt.GetData() + firstParamOffset, &bad, sizeof(bad));
    CHECK(StateFormat::ReadState(corrupt, 0, read.data(), readModels, readIRs, readChains) < 0);
  }
}

void TestEffectChainDescriptionHandoff()
{
  EffectChainDescription description;
  description.enabled = true;
  description.outputGainDb = -3.0;
  description.nodes.push_back(MakeEffectNode(CompressorParams{}));

  EffectChain runtime;
  runtime.SetDescription(description);
  runtime.Reset(48000.0, 128);

  CHECK(runtime.enabled == description.enabled);
  CHECK(runtime.nodes.size() == 1);
  CHECK(runtime.EffectAt(0) != nullptr);

  const EffectChainDescription roundTrip = runtime.Description();
  CHECK(roundTrip.enabled == description.enabled);
  CHECK(roundTrip.outputGainDb == description.outputGainDb);
  CHECK(roundTrip.nodes.size() == 1);

  // Parameter sync is non-structural: the runtime instance must survive.
  IEffect* effect = runtime.EffectAt(0);
  runtime.SyncParamsToRuntime();
  CHECK(runtime.EffectAt(0) == effect);
}

void TestFxHandoffQueue()
{
  // Commands: producers serialize, the consumer drains lock-free, overflow
  // keeps production order once the ring has room again.
  StagedQueue<std::unique_ptr<int>, 2> commands;
  commands.Push(std::make_unique<int>(1));
  commands.Push(std::make_unique<int>(2));
  commands.Push(std::make_unique<int>(3)); // ring full -> overflow

  std::unique_ptr<int> out;
  CHECK(commands.Pop(out) && *out == 1);
  out.reset();
  CHECK(commands.Pop(out) && *out == 2);
  out.reset();
  CHECK(!commands.Pop(out));

  commands.FlushOverflow();
  CHECK(commands.Pop(out) && *out == 3);
  out.reset();
  CHECK(!commands.Pop(out));

  // Trash ring: fixed capacity, never blocks.
  SpscRing<int, 2> ring;
  CHECK(ring.TryPush(4));
  CHECK(ring.TryPush(5));
  CHECK(!ring.TryPush(6));

  int value = 0;
  CHECK(ring.TryPop(value) && value == 4);
  CHECK(ring.TryPop(value) && value == 5);
  CHECK(!ring.TryPop(value));
}

void TestDspSafetyAndHygiene()
{
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();

  // Recursive states recover from non-finite input instead of latching.
  DspUtils::OnePole pole;
  pole.Reset();
  CHECK(std::isfinite(pole.LowPass(nan, 0.1)));
  CHECK(std::isfinite(pole.LowPass(inf, 0.1)));
  CHECK(std::isfinite(pole.LowPass(1.0, 0.1)));

  NoiseGate gate;
  gate.Reset(48000.0);
  gate.SetEnabled(true);
  gate.SetThresholdDb(-30.0);
  std::vector<iplug::sample> gateIn(64, 0.0);
  std::vector<iplug::sample> gateOut(64, 0.0);
  gateIn[0] = static_cast<iplug::sample>(nan);
  gate.Process(gateIn.data(), gateOut.data(), 64);
  CHECK(std::isfinite(gate.GetEnvelope()));
  CHECK(std::isfinite(gate.GetRmsEnvelope()));
  CHECK(std::isfinite(gate.GetGain()));

  // A reverb mode change reconfigures the comb lengths; without that the
  // first echo would stay at the Hall position.
  const auto firstEcho = [](BasicReverbEffect& verb, std::vector<iplug::sample>& buffer) {
    std::fill(buffer.begin(), buffer.end(), 0.0);
    buffer[0] = 1.0;
    iplug::sample* ptrs[1] = {buffer.data()};
    verb.Process(ptrs, 1, static_cast<int>(buffer.size()));
    for (int i = 1; i < static_cast<int>(buffer.size()); i++)
      if (std::abs(buffer[static_cast<size_t>(i)]) > 1e-12)
        return i;
    return -1;
  };

  BasicReverbParams reverbParams;
  reverbParams.mode = BasicReverbMode::Hall;
  reverbParams.reverb = 1.0;
  BasicReverbEffect reverb(reverbParams);
  reverb.Reset(48000.0, 512);
  std::vector<iplug::sample> reverbBuffer(9600, 0.0);
  const int hallEcho = firstEcho(reverb, reverbBuffer);
  reverbParams.mode = BasicReverbMode::Spring;
  reverb.SetParams(reverbParams);
  reverb.Flush();
  const int springEcho = firstEcho(reverb, reverbBuffer);
  CHECK(hallEcho > 0);
  CHECK(springEcho > 0);
  CHECK(springEcho < hallEcho);

  // Flush() clears the EQ filter state (it used to be a no-op).
  const auto flushClears = [](IEffect& effect) {
    effect.Reset(48000.0, 64);
    std::vector<iplug::sample> buffer(64, 0.5);
    iplug::sample* ptrs[1] = {buffer.data()};
    effect.Process(ptrs, 1, 64);
    effect.Flush();
    std::fill(buffer.begin(), buffer.end(), 0.0);
    effect.Process(ptrs, 1, 64);
    for (const auto value : buffer)
      if (std::abs(value) > 1e-9)
        return false;
    return true;
  };

  GraphicEqParams eqParams;
  eqParams.bands = {100.0, 100.0, 100.0, 100.0, 100.0};
  GraphicEqEffect eq(eqParams);
  CHECK(flushClears(eq));

  BassPreampParams preampParams;
  preampParams.bass = 100.0;
  preampParams.mid = 100.0;
  preampParams.treble = 100.0;
  BassPreampEffect preamp(preampParams);
  CHECK(flushClears(preamp));

  // Delay lines keep their preallocated rings across Reset/Flush, so Process
  // never has to grow them.
  SimpleDelayLine delay;
  delay.Reset(48000.0);
  std::vector<iplug::sample> delayBuffer(64, 0.0);
  delayBuffer[0] = 1.0;
  iplug::sample* delayPtrs[1] = {delayBuffer.data()};
  delay.Process(delayPtrs, 1, 64, 0.1, 0.0, 1.0);
  bool heardEcho = false;
  for (const auto value : delayBuffer)
    heardEcho = heardEcho || std::abs(value) > 1e-6;
  CHECK(heardEcho);
}

void TestStateRejectsUnknownEnumId()
{
  // A syntactically valid chunk with an out-of-range enum id must be rejected,
  // not clamped into a different effect.
  iplug::IByteChunk chunk;
  CHECK(StateFormat::WriteHeader(chunk));
  for (int i = 0; i < StateFormat::kNumParams; i++)
    CHECK(StateFormat::WriteDouble(chunk, 0.0));
  for (int i = 0; i < StateFormat::kNumModelPaths; i++)
    CHECK(StateFormat::WriteString(chunk, std::string()));
  for (int i = 0; i < StateFormat::kNumIRPaths; i++)
    CHECK(StateFormat::WriteString(chunk, std::string()));

  CHECK(StateFormat::WriteBool(chunk, true));
  CHECK(StateFormat::WriteDouble(chunk, 0.0));
  CHECK(StateFormat::WriteInt(chunk, 1)); // one node
  CHECK(StateFormat::WriteInt(chunk, static_cast<int>(EffectType::BasicReverb)));
  CHECK(StateFormat::WriteBool(chunk, true));
  CHECK(StateFormat::WriteInt(chunk, 99)); // invalid mode id
  CHECK(StateFormat::WriteDouble(chunk, 0.5));

  std::array<double, StateFormat::kNumParams> read{};
  std::array<std::string, StateFormat::kNumModelPaths> readModels;
  std::array<std::string, StateFormat::kNumIRPaths> readIRs;
  StateFormat::ChainSet readChains;
  CHECK(StateFormat::ReadState(chunk, 0, read.data(), readModels, readIRs, readChains) < 0);
}

void TestListingCache()
{
  ListingCache<int> cache;
  int loads = 0;
  const auto load = [&loads](const std::string& key) {
    ++loads;
    return std::vector<int>{ static_cast<int>(key.size()) };
  };

  CHECK(cache.Get("abc", load) == std::vector<int>{3});
  CHECK(cache.Get("abc", load) == std::vector<int>{3});
  CHECK(loads == 1); // second hit comes from the cache

  CHECK(cache.Get("de", load) == std::vector<int>{2});
  CHECK(loads == 2);

  cache.Invalidate();
  CHECK(cache.Get("abc", load) == std::vector<int>{3});
  CHECK(loads == 3);
}

void TestPresetStorageOnTempRoot()
{
  ScopedPresetTestRoot tempRoot;
  CHECK(PresetManager::EnsureRoot());

  std::error_code dirError;
  CHECK(std::filesystem::is_directory(PresetManager::PresetDirectory(""), dirError) && !dirError);

  // use StateFormat::kNumParams
  std::array<double, StateFormat::kNumParams> params{};
  for (int i = 0; i < StateFormat::kNumParams; i++) params[static_cast<size_t>(i)] = 0.1 * static_cast<double>(i);

  const std::array<std::string, StateFormat::kNumModelPaths> modelPaths = {"model-a", "model-b", "model-c"};
  const std::array<std::string, StateFormat::kNumIRPaths> irPaths = {"ir-a", "ir-b", "ir-c"};
  StateFormat::ChainSet chains;

  iplug::IByteChunk chunk;
  CHECK(StateFormat::WriteState(chunk, params.data(), modelPaths, irPaths, chains));

  CHECK(!PresetManager::Exists("", "Root Preset"));
  CHECK(PresetManager::Write("", "Root Preset", chunk));
  CHECK(PresetManager::Exists("", "Root Preset"));

  iplug::IByteChunk loaded;
  CHECK(PresetManager::Read("", "Root Preset", loaded));
  CHECK(loaded.Size() == chunk.Size());

  std::array<double, StateFormat::kNumParams> read{};
  read.fill(-1.0);
  std::array<std::string, StateFormat::kNumModelPaths> readModels;
  std::array<std::string, StateFormat::kNumIRPaths> readIRs;
  StateFormat::ChainSet readChains;
  CHECK(StateFormat::ReadState(loaded, 0, read.data(), readModels, readIRs, readChains) == loaded.Size());
  CHECK_CLOSE(read[0], params[0], 1e-12);
  CHECK(readModels[0] == modelPaths[0]);
  CHECK(readIRs[2] == irPaths[2]);

  const auto rootPresets = PresetManager::ListPresets("");
  CHECK(rootPresets.size() == 1);
  CHECK(!rootPresets.empty() && rootPresets[0] == "Root Preset");

  // Invalid names/folders never reach the filesystem.
  CHECK(!PresetManager::Write("", "CON", chunk));
  CHECK(!PresetManager::Write("", "Root Preset.", chunk));
  CHECK(!PresetManager::Write("", "../Escape", chunk));
  CHECK(!PresetManager::Write("Bad/Folder", "Valid", chunk));
  CHECK(!PresetManager::Read("", "Bad/Name", loaded));

  // PresetManager::Read loads raw bytes; the state reader rejects a truncated
  // file written manually underneath it without changing the current state.
  const auto truncatedPath = PresetManager::PresetFilePath("", "Truncated");
  CHECK(!truncatedPath.empty());
  {
    std::ofstream file(truncatedPath, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(chunk.GetData()), chunk.Size() - 1);
    CHECK(file.good());
  }
  CHECK(PresetManager::Exists("", "Truncated"));

  iplug::IByteChunk raw;
  CHECK(PresetManager::Read("", "Truncated", raw));
  CHECK(raw.Size() == chunk.Size() - 1);
  for (int i = 0; i < StateFormat::kNumParams; i++) read[static_cast<size_t>(i)] = -1.0;
  CHECK(StateFormat::ReadState(raw, 0, read.data(), readModels, readIRs, readChains) < 0);

  // Files larger than the preset cap are refused before allocating.
  const auto oversizedPath = PresetManager::PresetFilePath("", "Oversized");
  CHECK(!oversizedPath.empty());
  {
    std::ofstream file(oversizedPath, std::ios::binary | std::ios::trunc);
    const std::vector<char> zeros(1024 * 1024, 0);
    for (int i = 0; i <= PresetManager::kMaxPresetBytes / static_cast<int>(zeros.size()); i++)
      file.write(zeros.data(), static_cast<std::streamsize>(zeros.size()));
    CHECK(file.good());
  }
  iplug::IByteChunk oversized;
  CHECK(!PresetManager::Read("", "Oversized", oversized));

  // Rename refuses to overwrite another preset, but a case-only rename of the
  // same file is allowed.
  CHECK(PresetManager::Write("", "Other", chunk));
  CHECK(!PresetManager::Rename("", "Root Preset", "Other"));
  CHECK(PresetManager::Exists("", "Root Preset"));
  CHECK(PresetManager::Rename("", "Other", "other"));
  {
    const auto names = PresetManager::ListPresets("");
    CHECK(std::find(names.begin(), names.end(), "other") != names.end());
  }

  // Windows path limits: the component cap counts UTF-16 units and the whole
  // path must leave room for the atomic-save temp suffix.
  CHECK(PresetManager::IsValidName(std::string(255, 'a')));
  CHECK(!PresetManager::IsValidName(std::string(256, 'a')));
  CHECK(PresetManager::PresetFilePath("", std::string(255, 'a')).empty());

  // Renames are filesystem-only: no identity bytes are rewritten.
  CHECK(PresetManager::Rename("", "Root Preset", "Renamed Root"));
  CHECK(!PresetManager::Exists("", "Root Preset"));
  CHECK(PresetManager::Exists("", "Renamed Root"));
  iplug::IByteChunk renamed;
  CHECK(PresetManager::Read("", "Renamed Root", renamed));
  CHECK(renamed.Size() == chunk.Size());
  CHECK(!PresetManager::Rename("", "Renamed Root", "CON"));

  CHECK(PresetManager::Write("Old Cabinet", "Kept", chunk));
  CHECK(PresetManager::RenameFolder("Old Cabinet", "New Cabinet"));
  CHECK(!PresetManager::FolderExists("Old Cabinet"));
  CHECK(PresetManager::FolderExists("New Cabinet"));
  CHECK(PresetManager::Exists("New Cabinet", "Kept"));
  CHECK(!PresetManager::RenameFolder("New Cabinet", "Bad/Folder"));

  // Folder writes, reads and deletes round-trip through the same temporary root.
  CHECK(PresetManager::Write("Cabinet", "Folder Preset", chunk));
  CHECK(PresetManager::FolderExists("Cabinet"));
  CHECK(PresetManager::Exists("Cabinet", "Folder Preset"));

  const auto folders = PresetManager::ListFolders();
  CHECK(std::find(folders.begin(), folders.end(), "Cabinet") != folders.end());

  const auto folderPresets = PresetManager::ListPresets("Cabinet");
  CHECK(folderPresets.size() == 1);
  CHECK(!folderPresets.empty() && folderPresets[0] == "Folder Preset");

  iplug::IByteChunk folderChunk;
  CHECK(PresetManager::Read("Cabinet", "Folder Preset", folderChunk));
  CHECK(folderChunk.Size() == chunk.Size());
  CHECK(PresetManager::Delete("Cabinet", "Folder Preset"));
  CHECK(!PresetManager::Exists("Cabinet", "Folder Preset"));
  CHECK(PresetManager::ListPresets("Cabinet").empty());

  CHECK(PresetManager::Write("Cabinet", "First", chunk));
  CHECK(PresetManager::Write("Cabinet", "Second", chunk));

  const auto folderDir = PresetManager::PresetDirectory("Cabinet");
  CHECK(std::filesystem::is_directory(folderDir, dirError) && !dirError);
  CHECK(PresetManager::DeleteFolder("Cabinet"));
  CHECK(!PresetManager::FolderExists("Cabinet"));
  CHECK(PresetManager::ListPresets("Cabinet").empty());
  CHECK(!std::filesystem::exists(folderDir, dirError) && !dirError);
  CHECK(PresetManager::Exists("", "Renamed Root"));
}
} // namespace

int main()
{
  TestNoiseGateDetectSmooth();
  TestNoiseGateDetectSmoothControl();
  TestNoiseGateCloseFadeControl();
  TestNoiseGatePalmMuteCloseTiming();
  TestNoiseGateSidechain();
  TestNoiseGateLinkedSidechain();
  TestNoiseGateDisabledBypass();
  TestGainRangeMapping();
  TestMeterMathClipLatch();
  TestCompressorBypass();
  TestCompressorUnityRatioIsTransparent();
  TestCompressorReducesLoudSignal();
  TestEffectFactoryAndNodes();
  TestEffectChainCopyIsIndependent();
  TestCompressorEffectDsp();
  TestConvolutionReverbEffectDsp();
  TestDrivePack();
  TestDrivePackStateRoundTrip();
  TestModulationPack();
  TestModulationPackStateRoundTrip();
  TestDelayVariants();
  TestNewEffectStateTypes();
  TestEffectChainSyncParamsKeepsDspState();
  TestEffectChainEnabledGate();
  TestEffectChainOutputGain();
  TestToneEqZeroDbIsTransparent();
  TestSplitterSummation();
  TestSplitterAlignmentPostFilter();
  TestSplitterCrossoverClamp();
  TestModelSweepLevelAndRange();
  TestIRMixWeights();
  TestStereoRoutingInvariant();
  TestAmpRoutingLayout();
  TestAmpIRMixDefaults();
  TestWideningRangeAndDelayDistribution();
  TestWideningDelayLine();
  TestReverbLevelAddsWet();
  TestTrueStereoReverbSum();
  TestReverbStageFilters();
  TestTrueStereoReverbFilterMix();
  TestReverbNormalizerGainAndPeak();
  TestReverbNormalizerStereoMeasurement();
  TestReverbNormalizerTailAndSilence();
  TestReverbSendDbGain();
  TestAutoLevelSweepRelativeDb();
  TestAutoLevelSweepStereoRelativeDb();
  TestAutoLevelPinkRenderAndLufs();
  TestAutoLevelDecorrelatedReference();
  TestAutoLevelStereoRenderAndPower();
  TestStateRoundTrip();
  TestStateRejectsOldDevChunk();
  TestMultiEffectChainStateRoundTrip();
  TestStateRejectsLegacyVersions();
  TestPresetNameSanitizing();
  TestEffectChainDescriptionHandoff();
  TestFxHandoffQueue();
  TestListingCache();
  TestDspSafetyAndHygiene();
  TestPresetStorageOnTempRoot();
  TestPresetListScrollMapping();
  TestStateRejectsWrongMagicAndVersion();
  TestStateRejectsTruncatedChunk();
  TestStateRejectsHostilePayloads();
  TestStateRejectsUnknownEnumId();

  if (gFailures > 0)
  {
    std::cerr << gFailures << " check(s) failed\n";
    return EXIT_FAILURE;
  }

  std::cout << "All checks passed\n";
  return EXIT_SUCCESS;
}
