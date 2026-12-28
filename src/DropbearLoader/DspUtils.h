#pragma once

// Umbrella for the DSP utility units, kept for one migration cycle. New code
// should include the unit header it needs:
//   DspSmoothing.h  smoothing and one-pole time constants
//   DspFilters.h    one-pole and SVF filter helpers
//   DspDelay.h      fractional delay lines
//   DspLfo.h        low-frequency oscillator
//   DspRouting.h    routing layout, IR mix and widen-delay helpers

#include "DspDelay.h"
#include "DspFilters.h"
#include "DspLfo.h"
#include "DspRouting.h"
#include "DspSmoothing.h"
