#pragma once

#include <algorithm>
#include <array>
#include <cstring>

#include "IPlugConstants.h"

/**
 * Stable effect identifiers written into plugin/preset state. Append only and
 * never renumber: old chunks carry these numeric values (1 used to be the
 * legacy "PostComp" id, which is now simply "Compressor").
 */
enum class EffectType : int
{
  Compressor = 1,
  ConvolutionReverb = 2,
  DigitalDelay = 3,
  TempoDigitalDelay = 4,
  BasicReverb = 5,
  Overdrive = 6,
  Distortion = 7,
  Fuzz = 8,
  BassOverdrive = 9,
  Saturation = 10,
  BassSaturation = 11,
  Chorus = 12,
  Phaser = 13,
  Tremolo = 14,
  EnvelopeFilter = 15,
  AnalogDelay = 16,
  TapeDelay = 17,
  Slapback = 18,
  Octaver = 19,
  BassChorus = 20,
  BassPreamp = 21,
  OptoCompressor = 22,
  FetCompressor = 23,
  ShimmerReverb = 24,
  GraphicEq = 25,
  ParametricEq = 26,
};

/**
 * Menu grouping for effects. The pedal-board add menu lists every category in
 * alphabetical order; categories with no registered effects are shown disabled
 * so new effect types can slot in without changing the menu layout.
 */
enum class EffectCategory : int
{
  Delay,
  Drive,
  Dynamics,
  EQ,
  Modulation,
  Reverb,
};

inline const char* EffectCategoryName(EffectCategory category)
{
  switch (category)
  {
    case EffectCategory::Delay: return "DELAY";
    case EffectCategory::Drive: return "DRIVE";
    case EffectCategory::Dynamics: return "DYNAMICS";
    case EffectCategory::EQ: return "EQ";
    case EffectCategory::Modulation: return "MODULATION";
    case EffectCategory::Reverb: return "REVERB";
  }
  return "";
}

/** All categories, sorted once by display name. */
inline const std::array<EffectCategory, 6>& AllEffectCategories()
{
  static const std::array<EffectCategory, 6> categories = [] {
    std::array<EffectCategory, 6> sorted = {
      EffectCategory::Delay, EffectCategory::Drive, EffectCategory::Dynamics,
      EffectCategory::EQ, EffectCategory::Modulation, EffectCategory::Reverb,
    };
    std::sort(sorted.begin(), sorted.end(),
              [](EffectCategory a, EffectCategory b)
              { return std::strcmp(EffectCategoryName(a), EffectCategoryName(b)) < 0; });
    return sorted;
  }();
  return categories;
}

/**
 * Common interface implemented by every effect under effects/.
 *
 * Process() receives an array of one or more audio signals (buffers), so a
 * chain can route a single mono band, a stereo pair, or several parallel paths
 * through any effect without the effect knowing the surrounding routing. Each
 * concrete effect owns its own DSP state; the EffectChain owns the ordered list
 * of instances and decides which signals to hand to them.
 */
class IEffect
{
public:
  virtual ~IEffect() = default;

  virtual EffectType Type() const = 0;

  // (Re)initialise for a new sample rate / maximum block size. Called only when
  // the chain is built or the host sample rate changes; clears DSP state.
  virtual void Reset(double sampleRate, int maxBlockSize) = 0;

  // Clear tails / detector state without tearing down the instance.
  virtual void Flush() = 0;

  // Optional tempo update (beats per minute). Default no-op for effects that
  // do not care about tempo. Called from the audio thread context.
  virtual void SetTempo(double /*bpm*/) {}

  // Process one or more audio signals in place.
  virtual void Process(iplug::sample** buffers, int numBuffers, int nFrames) = 0;
};
