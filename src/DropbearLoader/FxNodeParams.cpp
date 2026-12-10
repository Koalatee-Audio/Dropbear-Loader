// Knob value read/write/format for the FX pedal board.

#include "FxNodeParams.h"

#include <algorithm>
#include <cmath>
#include <cstring>

double ReadKnob(const EffectNode& node, int index)
{
  if (const auto* cp = std::get_if<CompressorParams>(&node.params))
  {
    switch (index)
    {
      case 0: return cp->amount;
      case 1: return cp->attackMs;
      case 2: return cp->releaseMs;
      case 3: return cp->ratio;
      case 4: return cp->mix;
    }
  }
  else if (const auto* rp = std::get_if<ConvolutionReverbParams>(&node.params))
  {
    switch (index)
    {
      case 0: return rp->mix * 100.0;
      case 1: return rp->preDelayMs;
    }
  }
  else if (const auto* dp = std::get_if<DigitalDelayParams>(&node.params))
  {
    switch (index)
    {
      case 0: return dp->level * 100.0;
      case 1: return dp->feedback * 100.0;
      case 2: return dp->timeMs;
    }
  }
  else if (const auto* tp = std::get_if<TempoDigitalDelayParams>(&node.params))
  {
    switch (index)
    {
      case 0: return tp->level * 100.0;
      case 1: return tp->feedback * 100.0;
      case 2: return static_cast<double>(static_cast<int>(tp->subdivision));
    }
  }
  else if (const auto* brp = std::get_if<BasicReverbParams>(&node.params))
  {
    switch (index)
    {
      case 0: return static_cast<double>(static_cast<int>(brp->mode));
      case 1: return brp->reverb * 100.0;
    }
  }
  else if (const auto* odp = std::get_if<OverdriveParams>(&node.params))
  {
    switch (index)
    {
      case 0: return odp->drive;
      case 1: return odp->tone;
      case 2: return odp->level;
      case 3: return odp->blend;
    }
  }
  else if (const auto* dsp = std::get_if<DistortionParams>(&node.params))
  {
    switch (index)
    {
      case 0: return dsp->dist;
      case 1: return dsp->filter;
      case 2: return dsp->level;
    }
  }
  else if (const auto* fzp = std::get_if<FuzzParams>(&node.params))
  {
    switch (index)
    {
      case 0: return fzp->fuzz;
      case 1: return fzp->tone;
      case 2: return fzp->level;
      case 3: return fzp->gate;
    }
  }
  else if (const auto* bop = std::get_if<BassOverdriveParams>(&node.params))
  {
    switch (index)
    {
      case 0: return bop->drive;
      case 1: return bop->tone;
      case 2: return bop->blend;
      case 3: return bop->level;
    }
  }
  else if (const auto* satp = std::get_if<SaturationParams>(&node.params))
  {
    switch (index)
    {
      case 0: return satp->drive;
      case 1: return satp->tone;
      case 2: return satp->mix;
      case 3: return satp->level;
      case 4: return static_cast<double>(static_cast<int>(satp->model));
    }
  }
  else if (const auto* bsp = std::get_if<BassSaturationParams>(&node.params))
  {
    switch (index)
    {
      case 0: return bsp->drive;
      case 1: return bsp->tone;
      case 2: return bsp->blend;
      case 3: return bsp->level;
    }
  }
  else if (const auto* chp = std::get_if<ChorusParams>(&node.params))
  {
    switch (index)
    {
      case 0: return chp->rate;
      case 1: return chp->depth;
      case 2: return chp->mix;
      case 3: return chp->tone;
    }
  }
  else if (const auto* php = std::get_if<PhaserParams>(&node.params))
  {
    switch (index)
    {
      case 0: return php->rate;
      case 1: return php->depth;
      case 2: return php->feedback;
      case 3: return php->mix;
      case 4: return php->stages;
    }
  }
  else if (const auto* trp = std::get_if<TremoloParams>(&node.params))
  {
    switch (index)
    {
      case 0: return trp->rate;
      case 1: return trp->depth;
      case 2: return trp->shape;
      case 3: return trp->stereo;
    }
  }
  else if (const auto* efp = std::get_if<EnvelopeFilterParams>(&node.params))
  {
    switch (index)
    {
      case 0: return efp->sens;
      case 1: return efp->q;
      case 2: return efp->range;
      case 3: return efp->direction;
    }
  }
  else if (const auto* adp = std::get_if<AnalogDelayParams>(&node.params))
  {
    switch (index)
    {
      case 0: return adp->timeMs;
      case 1: return adp->feedback;
      case 2: return adp->mix;
      case 3: return adp->tone;
    }
  }
  else if (const auto* tdp = std::get_if<TapeDelayParams>(&node.params))
  {
    switch (index)
    {
      case 0: return tdp->timeMs;
      case 1: return tdp->feedback;
      case 2: return tdp->mix;
      case 3: return tdp->wow;
    }
  }
  else if (const auto* slp = std::get_if<SlapbackParams>(&node.params))
  {
    switch (index)
    {
      case 0: return slp->timeMs;
      case 1: return slp->mix;
      case 2: return slp->tone;
    }
  }
  else if (const auto* ocp = std::get_if<OctaverParams>(&node.params))
  {
    switch (index)
    {
      case 0: return ocp->octDown;
      case 1: return ocp->octUp;
      case 2: return ocp->mix;
      case 3: return ocp->tone;
    }
  }
  else if (const auto* bcp = std::get_if<BassChorusParams>(&node.params))
  {
    switch (index)
    {
      case 0: return bcp->rate;
      case 1: return bcp->depth;
      case 2: return bcp->mix;
      case 3: return bcp->cross;
    }
  }
  else if (const auto* bpp = std::get_if<BassPreampParams>(&node.params))
  {
    switch (index)
    {
      case 0: return bpp->gain;
      case 1: return bpp->bass;
      case 2: return bpp->mid;
      case 3: return bpp->treble;
      case 4: return bpp->level;
    }
  }
  else if (const auto* ocp = std::get_if<OptoCompressorParams>(&node.params))
  {
    switch (index)
    {
      case 0: return ocp->amount;
      case 1: return ocp->releaseMs;
      case 2: return ocp->mix;
    }
  }
  else if (const auto* fcp = std::get_if<FetCompressorParams>(&node.params))
  {
    switch (index)
    {
      case 0: return fcp->inputDb;
      case 1: return fcp->attackMs;
      case 2: return fcp->releaseMs;
      case 3: return fcp->ratio;
      case 4: return fcp->mix;
    }
  }
  else if (const auto* shp = std::get_if<ShimmerReverbParams>(&node.params))
  {
    switch (index)
    {
      case 0: return shp->reverb;
      case 1: return shp->shimmer;
      case 2: return shp->tone;
    }
  }
  else if (const auto* gqp = std::get_if<GraphicEqParams>(&node.params))
  {
    if (index >= 0 && index < 5)
      return gqp->bands[static_cast<size_t>(index)];
    if (index == 5)
      return gqp->level;
  }
  return 0.0;
}

void WriteKnob(EffectNode& node, int index, double value)
{
  const auto& specs = KnobSpecs(node);
  if (index < 0 || index >= static_cast<int>(specs.size()))
    return;
  value = std::clamp(value, specs[static_cast<size_t>(index)].minValue, specs[static_cast<size_t>(index)].maxValue);
  if (auto* cp = std::get_if<CompressorParams>(&node.params))
  {
    switch (index)
    {
      case 0: cp->amount = value; break;
      case 1: cp->attackMs = value; break;
      case 2: cp->releaseMs = value; break;
      case 3: cp->ratio = value; break;
      case 4: cp->mix = value; break;
    }
  }
  else if (auto* rp = std::get_if<ConvolutionReverbParams>(&node.params))
  {
    switch (index)
    {
      case 0: rp->mix = value / 100.0; break;
      case 1: rp->preDelayMs = value; break;
    }
  }
  else if (auto* dp = std::get_if<DigitalDelayParams>(&node.params))
  {
    switch (index)
    {
      case 0: dp->level = value / 100.0; break;
      case 1: dp->feedback = value / 100.0; break;
      case 2: dp->timeMs = value; break;
    }
  }
  else if (auto* tp = std::get_if<TempoDigitalDelayParams>(&node.params))
  {
    switch (index)
    {
      case 0: tp->level = value / 100.0; break;
      case 1: tp->feedback = value / 100.0; break;
      case 2: tp->subdivision = static_cast<DelaySubdivision>(std::clamp(static_cast<int>(std::lround(value)), 0, 4)); break;
    }
  }
  else if (auto* brp = std::get_if<BasicReverbParams>(&node.params))
  {
    switch (index)
    {
      case 0: brp->mode = static_cast<BasicReverbMode>(std::clamp(static_cast<int>(std::lround(value)), 0, 4)); break;
      case 1: brp->reverb = value / 100.0; break;
    }
  }
  else if (auto* odp = std::get_if<OverdriveParams>(&node.params))
  {
    switch (index)
    {
      case 0: odp->drive = value; break;
      case 1: odp->tone = value; break;
      case 2: odp->level = value; break;
      case 3: odp->blend = value; break;
    }
  }
  else if (auto* dsp = std::get_if<DistortionParams>(&node.params))
  {
    switch (index)
    {
      case 0: dsp->dist = value; break;
      case 1: dsp->filter = value; break;
      case 2: dsp->level = value; break;
    }
  }
  else if (auto* fzp = std::get_if<FuzzParams>(&node.params))
  {
    switch (index)
    {
      case 0: fzp->fuzz = value; break;
      case 1: fzp->tone = value; break;
      case 2: fzp->level = value; break;
      case 3: fzp->gate = value; break;
    }
  }
  else if (auto* bop = std::get_if<BassOverdriveParams>(&node.params))
  {
    switch (index)
    {
      case 0: bop->drive = value; break;
      case 1: bop->tone = value; break;
      case 2: bop->blend = value; break;
      case 3: bop->level = value; break;
    }
  }
  else if (auto* satp = std::get_if<SaturationParams>(&node.params))
  {
    switch (index)
    {
      case 0: satp->drive = value; break;
      case 1: satp->tone = value; break;
      case 2: satp->mix = value; break;
      case 3: satp->level = value; break;
      case 4: satp->model = static_cast<SaturationModel>(std::clamp(static_cast<int>(std::lround(value)), 0, 3)); break;
    }
  }
  else if (auto* bsp = std::get_if<BassSaturationParams>(&node.params))
  {
    switch (index)
    {
      case 0: bsp->drive = value; break;
      case 1: bsp->tone = value; break;
      case 2: bsp->blend = value; break;
      case 3: bsp->level = value; break;
    }
  }
  else if (auto* chp = std::get_if<ChorusParams>(&node.params))
  {
    switch (index)
    {
      case 0: chp->rate = value; break;
      case 1: chp->depth = value; break;
      case 2: chp->mix = value; break;
      case 3: chp->tone = value; break;
    }
  }
  else if (auto* php = std::get_if<PhaserParams>(&node.params))
  {
    switch (index)
    {
      case 0: php->rate = value; break;
      case 1: php->depth = value; break;
      case 2: php->feedback = value; break;
      case 3: php->mix = value; break;
      case 4: php->stages = value; break;
    }
  }
  else if (auto* trp = std::get_if<TremoloParams>(&node.params))
  {
    switch (index)
    {
      case 0: trp->rate = value; break;
      case 1: trp->depth = value; break;
      case 2: trp->shape = value; break;
      case 3: trp->stereo = value; break;
    }
  }
  else if (auto* efp = std::get_if<EnvelopeFilterParams>(&node.params))
  {
    switch (index)
    {
      case 0: efp->sens = value; break;
      case 1: efp->q = value; break;
      case 2: efp->range = value; break;
      case 3: efp->direction = value; break;
    }
  }
  else if (auto* adp = std::get_if<AnalogDelayParams>(&node.params))
  {
    switch (index)
    {
      case 0: adp->timeMs = value; break;
      case 1: adp->feedback = value; break;
      case 2: adp->mix = value; break;
      case 3: adp->tone = value; break;
    }
  }
  else if (auto* tdp = std::get_if<TapeDelayParams>(&node.params))
  {
    switch (index)
    {
      case 0: tdp->timeMs = value; break;
      case 1: tdp->feedback = value; break;
      case 2: tdp->mix = value; break;
      case 3: tdp->wow = value; break;
    }
  }
  else if (auto* slp = std::get_if<SlapbackParams>(&node.params))
  {
    switch (index)
    {
      case 0: slp->timeMs = value; break;
      case 1: slp->mix = value; break;
      case 2: slp->tone = value; break;
    }
  }
  else if (auto* ocp = std::get_if<OctaverParams>(&node.params))
  {
    switch (index)
    {
      case 0: ocp->octDown = value; break;
      case 1: ocp->octUp = value; break;
      case 2: ocp->mix = value; break;
      case 3: ocp->tone = value; break;
    }
  }
  else if (auto* bcp = std::get_if<BassChorusParams>(&node.params))
  {
    switch (index)
    {
      case 0: bcp->rate = value; break;
      case 1: bcp->depth = value; break;
      case 2: bcp->mix = value; break;
      case 3: bcp->cross = value; break;
    }
  }
  else if (auto* bpp = std::get_if<BassPreampParams>(&node.params))
  {
    switch (index)
    {
      case 0: bpp->gain = value; break;
      case 1: bpp->bass = value; break;
      case 2: bpp->mid = value; break;
      case 3: bpp->treble = value; break;
      case 4: bpp->level = value; break;
    }
  }
  else if (auto* ocp = std::get_if<OptoCompressorParams>(&node.params))
  {
    switch (index)
    {
      case 0: ocp->amount = value; break;
      case 1: ocp->releaseMs = value; break;
      case 2: ocp->mix = value; break;
    }
  }
  else if (auto* fcp = std::get_if<FetCompressorParams>(&node.params))
  {
    switch (index)
    {
      case 0: fcp->inputDb = value; break;
      case 1: fcp->attackMs = value; break;
      case 2: fcp->releaseMs = value; break;
      case 3: fcp->ratio = value; break;
      case 4: fcp->mix = value; break;
    }
  }
  else if (auto* shp = std::get_if<ShimmerReverbParams>(&node.params))
  {
    switch (index)
    {
      case 0: shp->reverb = value; break;
      case 1: shp->shimmer = value; break;
      case 2: shp->tone = value; break;
    }
  }
  else if (auto* gqp = std::get_if<GraphicEqParams>(&node.params))
  {
    if (index >= 0 && index < 5)
      gqp->bands[static_cast<size_t>(index)] = value;
    else if (index == 5)
      gqp->level = value;
  }
}

void FormatKnob(WDL_String& out, double value, const FxKnobSpec& spec)
{
  if (std::strcmp(spec.unit, "choice") == 0 && spec.choices != nullptr && spec.numChoices > 0)
  {
    const int index = std::clamp(static_cast<int>(std::lround(value)), 0, spec.numChoices - 1);
    out.Set(spec.choices[index]);
    return;
  }
  if (std::strcmp(spec.unit, "sub") == 0)
  {
    const int si = std::clamp(static_cast<int>(std::lround(value)), 0, 4);
    out.Set(DelaySubdivisionLabel(static_cast<DelaySubdivision>(si)));
    return;
  }
  if (std::strcmp(spec.unit, "revmode") == 0)
  {
    const int mi = std::clamp(static_cast<int>(std::lround(value)), 0, 4);
    out.Set(BasicReverbModeLabel(static_cast<BasicReverbMode>(mi)));
    return;
  }
  if (std::strcmp(spec.unit, ":1") == 0)
    out.SetFormatted(32, "%.1f:1", value);
  else if (std::strcmp(spec.unit, "dB") == 0)
    out.SetFormatted(32, "%+.1f dB", value);
  else if (std::strcmp(spec.unit, "Hz") == 0)
    out.SetFormatted(32, "%.2f Hz", value);
  else if (std::strcmp(spec.unit, "ms") == 0 && value >= 100.0)
    out.SetFormatted(32, "%.0f ms", value);
  else if (std::strcmp(spec.unit, "ms") == 0)
    out.SetFormatted(32, "%.1f ms", value);
  else if (std::strcmp(spec.unit, "%") == 0)
    out.SetFormatted(32, "%.0f%%", value);
  else
    out.SetFormatted(32, "%.1f", value);
}
