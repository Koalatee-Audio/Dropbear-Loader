#pragma once

// Knob value read/write/format helpers for one FX node.

#include "wdlstring.h"

#include "FxEffectCatalog.h"

double ReadKnob(const EffectNode& node, int index);
void WriteKnob(EffectNode& node, int index, double value);
void FormatKnob(WDL_String& out, double value, const FxKnobSpec& spec);

