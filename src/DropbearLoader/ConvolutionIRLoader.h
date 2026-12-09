#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>

#include "effects/ConvolutionReverbEffect.h"
#include "wav.h" // nam::detail::load_wav_ir

/**
 * Decode a mono/stereo WAV IR into interleaved float samples at the host rate.
 *
 * Shared by the plugin's IR staging code and the FX-chain helpers so both TUs
 * use the same resampling and tap-limit rules. Returns false (and clears the
 * outputs) for an empty path, invalid sample rate, unreadable file or an empty
 * WAV.
 */
inline bool DecodeConvolutionIR(const std::string& path, double hostSr,
                                std::vector<float>& interleaved, int& outFrames, int& outChannels)
{
  outFrames = 0;
  outChannels = 0;
  interleaved.clear();
  if (path.empty() || hostSr <= 0.0)
    return false;
  try
  {
    double fileSr = 0.0;
    int channels = 1;
    const std::vector<float> data = nam::detail::load_wav_ir(std::filesystem::u8path(path), fileSr, channels);
    channels = std::clamp(channels, 1, 2);
    const int frames = static_cast<int>(data.size() / static_cast<size_t>(channels));
    if (frames <= 0)
      return false;

    // load_wav_ir is channel-major; SetIR expects interleaved. Linearly
    // resample when the WAV rate differs from the host rate.
    const double ratio = (fileSr > 0.0) ? fileSr / hostSr : 1.0;
    const int framesOut = std::clamp(static_cast<int>(std::lround(frames / ratio)), 1,
                                     ConvolutionReverbEffect::kMaxIRTaps);
    interleaved.assign(static_cast<size_t>(framesOut) * static_cast<size_t>(channels), 0.f);
    for (int o = 0; o < framesOut; o++)
    {
      const double srcPos = static_cast<double>(o) * ratio;
      const int i0 = std::min(static_cast<int>(srcPos), frames - 1);
      const int i1 = std::min(i0 + 1, frames - 1);
      const double frac = srcPos - i0;
      for (int c = 0; c < channels; c++)
      {
        const float a = data[static_cast<size_t>(c) * frames + i0];
        const float bval = data[static_cast<size_t>(c) * frames + i1];
        interleaved[static_cast<size_t>(o) * channels + c] = static_cast<float>(a + (bval - a) * frac);
      }
    }
    outFrames = framesOut;
    outChannels = channels;
    return true;
  }
  catch (const std::exception&)
  {
    return false;
  }
}
