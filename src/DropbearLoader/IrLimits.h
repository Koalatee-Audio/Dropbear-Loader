#pragma once

// Shared IR size limits. Lives outside the DSP effect headers so the WAV
// decode helper and the convolution effect agree on the cap without including
// each other.
namespace IrLimits
{
constexpr int kMaxTaps = 8192;
} // namespace IrLimits
