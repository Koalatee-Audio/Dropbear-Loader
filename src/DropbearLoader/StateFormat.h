#pragma once

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "IPlugStructs.h"
#include "EffectChain.h"

/**
 * State format v3 - the clean pre-release baseline.
 *
 * There is deliberately NO migration. This is the only user and the project is
 * pre-release, so older development chunks (v1-v4 of the previous format),
 * `APLG` state and stored preset folder/name strings are simply rejected.
 * Presets must be re-saved from this build (a backup of the old ones is kept
 * under .agent/temp/effect-integration/).
 *
 * Layout: magic (int), version (int), kNumParams doubles, three model paths,
 * three IR paths, then all effect chains (Global Pre/Post per path and Block
 * Pre/Post per band/path). Each chain stores enabled, its output gain (dB),
 * the node count and then each node's type/params.
 */
namespace StateFormat
{
constexpr int kStateMagic = 0x44424C52; // 'DBLR'
constexpr int kStateVersion = 3;

// Must equal DropbearLoader::kNumParams (checked with a static_assert there).
constexpr int kNumParams = 62;

constexpr int kNumModelPaths = 3;
constexpr int kNumIRPaths = 3;

// Trailing layout tag: magic, parameter count, chain count. Readers only
// verify it when the magic is present, so existing v3 chunks (and host chunks
// with trailing data) keep loading while a mismatched build is rejected.
constexpr int kLayoutTagMagic = 0x4C41594F; // 'LAYO'
constexpr int kEffectChainCount = 24;

// Optional content-identity section appended after the layout tag: magic,
// version, payload byte length, then (string path, 32-byte SHA-256) entries.
// Old builds stop at the layout tag and ignore it, so v3 stays readable in both
// directions. A malformed section is ignored: the stored paths still work.
constexpr int kHashSectionMagic = 0x48534148; // 'HASH' by the same convention
constexpr int kHashSectionVersion = 1;
constexpr int kContentHashSize = 32;

using ContentHash = std::array<std::uint8_t, kContentHashSize>;
using PathHash = std::pair<std::string, ContentHash>;
using PathHashMap = std::vector<PathHash>;

inline bool WriteHeader(iplug::IByteChunk& chunk)
{
  const int magic = kStateMagic;
  const int version = kStateVersion;
  return chunk.Put(&magic) > 0 && chunk.Put(&version) > 0;
}

inline bool ReadHeader(iplug::IByteChunk& chunk, int& pos, int& version)
{
  int magic = 0;
  const int magicPos = chunk.Get(&magic, pos);
  if (magicPos < 0 || magic != kStateMagic)
    return false;
  const int versionPos = chunk.Get(&version, magicPos);
  if (versionPos < 0)
    return false;
  pos = versionPos;
  return true;
}

inline bool WriteDouble(iplug::IByteChunk& chunk, double value)
{
  return chunk.Put(&value) > 0;
}

inline bool ReadDouble(iplug::IByteChunk& chunk, int& pos, double& value)
{
  const int nextPos = chunk.Get(&value, pos);
  if (nextPos < 0)
    return false;
  // A hostile or corrupt chunk must not push NaN/Inf into the DSP: NaN latches
  // smoothers and derives out-of-range delay indices.
  if (!std::isfinite(value))
    return false;
  pos = nextPos;
  return true;
}

inline bool WriteString(iplug::IByteChunk& chunk, const std::string& value)
{
  if (value.size() > static_cast<size_t>(INT_MAX))
    return false;
  const int length = static_cast<int>(value.size());
  if (chunk.Put(&length) <= 0)
    return false;
  if (length > 0 && chunk.PutBytes(value.data(), length) <= 0)
    return false;
  return true;
}

inline bool ReadString(iplug::IByteChunk& chunk, int& pos, std::string& value)
{
  int length = 0;
  const int stringPos = chunk.Get(&length, pos);
  if (stringPos < 0 || length < 0 || length > chunk.Size() - stringPos)
    return false;
  std::string result;
  if (length > 0)
    result.assign(reinterpret_cast<const char*>(chunk.GetData() + stringPos), static_cast<size_t>(length));
  value = std::move(result);
  pos = stringPos + length;
  return true;
}

inline bool WriteInt(iplug::IByteChunk& chunk, int value)
{
  return chunk.Put(&value) > 0;
}

inline bool ReadInt(iplug::IByteChunk& chunk, int& pos, int& value)
{
  const int nextPos = chunk.Get(&value, pos);
  if (nextPos < 0)
    return false;
  pos = nextPos;
  return true;
}

/** Enum ids are validated, never clamped into a different effect. */
inline bool IsEnumId(int value, int count) { return value >= 0 && value < count; }

inline bool WriteBool(iplug::IByteChunk& chunk, bool value)
{
  int v = value ? 1 : 0;
  return chunk.Put(&v) > 0;
}

inline bool ReadBool(iplug::IByteChunk& chunk, int& pos, bool& value)
{
  int v = 0;
  const int nextPos = chunk.Get(&v, pos);
  if (nextPos < 0)
    return false;
  pos = nextPos;
  value = (v != 0);
  return true;
}

template <typename Chain>
inline bool WriteEffectChain(iplug::IByteChunk& chunk, const Chain& chain)
{
  if (!WriteBool(chunk, chain.enabled)) return false;
  if (!WriteDouble(chunk, chain.outputGainDb)) return false;
  const int count = static_cast<int>(chain.nodes.size());
  if (!WriteInt(chunk, count)) return false;
  for (const auto& node : chain.nodes)
  {
    if (!WriteInt(chunk, static_cast<int>(EffectTypeOf(node.params)))) return false;
    if (!WriteBool(chunk, node.enabled)) return false;
    if (const auto* cp = std::get_if<CompressorParams>(&node.params))
    {
      if (!WriteDouble(chunk, cp->amount)) return false;
      if (!WriteDouble(chunk, cp->attackMs)) return false;
      if (!WriteDouble(chunk, cp->releaseMs)) return false;
      if (!WriteDouble(chunk, cp->ratio)) return false;
      if (!WriteDouble(chunk, cp->mix)) return false;
    }
    else if (const auto* rp = std::get_if<ConvolutionReverbParams>(&node.params))
    {
      if (!WriteDouble(chunk, rp->mix)) return false;
      if (!WriteDouble(chunk, rp->preDelayMs)) return false;
      if (!WriteString(chunk, rp->irPath)) return false;
    }
    else if (const auto* dp = std::get_if<DigitalDelayParams>(&node.params))
    {
      if (!WriteDouble(chunk, dp->timeMs)) return false;
      if (!WriteDouble(chunk, dp->feedback)) return false;
      if (!WriteDouble(chunk, dp->level)) return false;
    }
    else if (const auto* tp = std::get_if<TempoDigitalDelayParams>(&node.params))
    {
      if (!WriteInt(chunk, static_cast<int>(tp->subdivision))) return false;
      if (!WriteDouble(chunk, tp->feedback)) return false;
      if (!WriteDouble(chunk, tp->level)) return false;
    }
    else if (const auto* brp = std::get_if<BasicReverbParams>(&node.params))
    {
      if (!WriteInt(chunk, static_cast<int>(brp->mode))) return false;
      if (!WriteDouble(chunk, brp->reverb)) return false;
    }
    else if (const auto* odp = std::get_if<OverdriveParams>(&node.params))
    {
      if (!WriteDouble(chunk, odp->drive)) return false;
      if (!WriteDouble(chunk, odp->tone)) return false;
      if (!WriteDouble(chunk, odp->level)) return false;
      if (!WriteDouble(chunk, odp->blend)) return false;
    }
    else if (const auto* dsp = std::get_if<DistortionParams>(&node.params))
    {
      if (!WriteDouble(chunk, dsp->dist)) return false;
      if (!WriteDouble(chunk, dsp->filter)) return false;
      if (!WriteDouble(chunk, dsp->level)) return false;
    }
    else if (const auto* fzp = std::get_if<FuzzParams>(&node.params))
    {
      if (!WriteDouble(chunk, fzp->fuzz)) return false;
      if (!WriteDouble(chunk, fzp->tone)) return false;
      if (!WriteDouble(chunk, fzp->level)) return false;
      if (!WriteDouble(chunk, fzp->gate)) return false;
    }
    else if (const auto* bop = std::get_if<BassOverdriveParams>(&node.params))
    {
      if (!WriteDouble(chunk, bop->drive)) return false;
      if (!WriteDouble(chunk, bop->tone)) return false;
      if (!WriteDouble(chunk, bop->blend)) return false;
      if (!WriteDouble(chunk, bop->level)) return false;
    }
    else if (const auto* satp = std::get_if<SaturationParams>(&node.params))
    {
      if (!WriteDouble(chunk, satp->drive)) return false;
      if (!WriteDouble(chunk, satp->tone)) return false;
      if (!WriteDouble(chunk, satp->mix)) return false;
      if (!WriteDouble(chunk, satp->level)) return false;
      if (!WriteInt(chunk, static_cast<int>(satp->model))) return false;
    }
    else if (const auto* bsp = std::get_if<BassSaturationParams>(&node.params))
    {
      if (!WriteDouble(chunk, bsp->drive)) return false;
      if (!WriteDouble(chunk, bsp->tone)) return false;
      if (!WriteDouble(chunk, bsp->blend)) return false;
      if (!WriteDouble(chunk, bsp->level)) return false;
    }
    else if (const auto* chp = std::get_if<ChorusParams>(&node.params))
    {
      if (!WriteDouble(chunk, chp->rate)) return false;
      if (!WriteDouble(chunk, chp->depth)) return false;
      if (!WriteDouble(chunk, chp->mix)) return false;
      if (!WriteDouble(chunk, chp->tone)) return false;
    }
    else if (const auto* php = std::get_if<PhaserParams>(&node.params))
    {
      if (!WriteDouble(chunk, php->rate)) return false;
      if (!WriteDouble(chunk, php->depth)) return false;
      if (!WriteDouble(chunk, php->feedback)) return false;
      if (!WriteDouble(chunk, php->mix)) return false;
      if (!WriteInt(chunk, static_cast<int>(std::lround(php->stages)))) return false;
    }
    else if (const auto* trp = std::get_if<TremoloParams>(&node.params))
    {
      if (!WriteDouble(chunk, trp->rate)) return false;
      if (!WriteDouble(chunk, trp->depth)) return false;
      if (!WriteInt(chunk, static_cast<int>(std::lround(trp->shape)))) return false;
      if (!WriteInt(chunk, static_cast<int>(std::lround(trp->stereo)))) return false;
    }
    else if (const auto* efp = std::get_if<EnvelopeFilterParams>(&node.params))
    {
      if (!WriteDouble(chunk, efp->sens)) return false;
      if (!WriteDouble(chunk, efp->q)) return false;
      if (!WriteDouble(chunk, efp->range)) return false;
      if (!WriteInt(chunk, static_cast<int>(std::lround(efp->direction)))) return false;
    }
    else if (const auto* adp = std::get_if<AnalogDelayParams>(&node.params))
    {
      if (!WriteDouble(chunk, adp->timeMs)) return false;
      if (!WriteDouble(chunk, adp->feedback)) return false;
      if (!WriteDouble(chunk, adp->mix)) return false;
      if (!WriteDouble(chunk, adp->tone)) return false;
    }
    else if (const auto* tdp = std::get_if<TapeDelayParams>(&node.params))
    {
      if (!WriteDouble(chunk, tdp->timeMs)) return false;
      if (!WriteDouble(chunk, tdp->feedback)) return false;
      if (!WriteDouble(chunk, tdp->mix)) return false;
      if (!WriteDouble(chunk, tdp->wow)) return false;
    }
    else if (const auto* slp = std::get_if<SlapbackParams>(&node.params))
    {
      if (!WriteDouble(chunk, slp->timeMs)) return false;
      if (!WriteDouble(chunk, slp->mix)) return false;
      if (!WriteDouble(chunk, slp->tone)) return false;
    }
    else if (const auto* ocp = std::get_if<OctaverParams>(&node.params))
    {
      if (!WriteDouble(chunk, ocp->octDown)) return false;
      if (!WriteDouble(chunk, ocp->octUp)) return false;
      if (!WriteDouble(chunk, ocp->mix)) return false;
      if (!WriteDouble(chunk, ocp->tone)) return false;
    }
    else if (const auto* bcp = std::get_if<BassChorusParams>(&node.params))
    {
      if (!WriteDouble(chunk, bcp->rate)) return false;
      if (!WriteDouble(chunk, bcp->depth)) return false;
      if (!WriteDouble(chunk, bcp->mix)) return false;
      if (!WriteDouble(chunk, bcp->cross)) return false;
    }
    else if (const auto* bpp = std::get_if<BassPreampParams>(&node.params))
    {
      if (!WriteDouble(chunk, bpp->gain)) return false;
      if (!WriteDouble(chunk, bpp->bass)) return false;
      if (!WriteDouble(chunk, bpp->mid)) return false;
      if (!WriteDouble(chunk, bpp->treble)) return false;
      if (!WriteDouble(chunk, bpp->level)) return false;
    }
    else if (const auto* ocp = std::get_if<OptoCompressorParams>(&node.params))
    {
      if (!WriteDouble(chunk, ocp->amount)) return false;
      if (!WriteDouble(chunk, ocp->releaseMs)) return false;
      if (!WriteDouble(chunk, ocp->mix)) return false;
    }
    else if (const auto* fcp = std::get_if<FetCompressorParams>(&node.params))
    {
      if (!WriteDouble(chunk, fcp->inputDb)) return false;
      if (!WriteDouble(chunk, fcp->attackMs)) return false;
      if (!WriteDouble(chunk, fcp->releaseMs)) return false;
      if (!WriteInt(chunk, static_cast<int>(std::lround(fcp->ratio)))) return false;
      if (!WriteDouble(chunk, fcp->mix)) return false;
    }
    else if (const auto* shp = std::get_if<ShimmerReverbParams>(&node.params))
    {
      if (!WriteDouble(chunk, shp->reverb)) return false;
      if (!WriteDouble(chunk, shp->shimmer)) return false;
      if (!WriteDouble(chunk, shp->tone)) return false;
    }
    else if (const auto* gqp = std::get_if<GraphicEqParams>(&node.params))
    {
      for (const double band : gqp->bands)
        if (!WriteDouble(chunk, band)) return false;
      if (!WriteDouble(chunk, gqp->level)) return false;
    }
    else
    {
      return false;
    }
  }
  return true;
}

template <typename Chain>
inline bool ReadEffectChain(iplug::IByteChunk& chunk, int& pos, Chain& chain)
{
  if (!ReadBool(chunk, pos, chain.enabled)) return false;
  double outputGainDb = 0.0;
  if (!ReadDouble(chunk, pos, outputGainDb)) return false;
  chain.outputGainDb = std::clamp(outputGainDb, -24.0, 24.0);
  int count = 0;
  if (!ReadInt(chunk, pos, count) || count < 0) return false;
  // Validate the count against the bytes actually left before reserving: a
  // tiny hostile file can otherwise claim INT_MAX nodes and throw bad_alloc.
  // Every node stores at least a type, an enabled flag and one parameter.
  constexpr int kMinNodeBytes = static_cast<int>(sizeof(int) * 2 + sizeof(double));
  if (count > (chunk.Size() - pos) / kMinNodeBytes) return false;
  chain.nodes.clear();
  chain.nodes.reserve(static_cast<size_t>(count));
  for (int i = 0; i < count; i++)
  {
    int t = 0;
    if (!ReadInt(chunk, pos, t)) return false;
    bool en = true;
    if (!ReadBool(chunk, pos, en)) return false;
    if (t == static_cast<int>(EffectType::Compressor))
    {
      CompressorParams cp;
      if (!ReadDouble(chunk, pos, cp.amount)) return false;
      if (!ReadDouble(chunk, pos, cp.attackMs)) return false;
      if (!ReadDouble(chunk, pos, cp.releaseMs)) return false;
      if (!ReadDouble(chunk, pos, cp.ratio)) return false;
      if (!ReadDouble(chunk, pos, cp.mix)) return false;
      chain.nodes.push_back(MakeEffectNode(cp, en));
    }
    else if (t == static_cast<int>(EffectType::ConvolutionReverb))
    {
      ConvolutionReverbParams rp;
      if (!ReadDouble(chunk, pos, rp.mix)) return false;
      if (!ReadDouble(chunk, pos, rp.preDelayMs)) return false;
      if (!ReadString(chunk, pos, rp.irPath)) return false;
      chain.nodes.push_back(MakeEffectNode(rp, en));
    }
    else if (t == static_cast<int>(EffectType::DigitalDelay))
    {
      DigitalDelayParams dp;
      if (!ReadDouble(chunk, pos, dp.timeMs)) return false;
      if (!ReadDouble(chunk, pos, dp.feedback)) return false;
      if (!ReadDouble(chunk, pos, dp.level)) return false;
      chain.nodes.push_back(MakeEffectNode(dp, en));
    }
    else if (t == static_cast<int>(EffectType::TempoDigitalDelay))
    {
      TempoDigitalDelayParams tp;
      int sub = 0;
      if (!ReadInt(chunk, pos, sub) || !IsEnumId(sub, 5)) return false;
      tp.subdivision = static_cast<DelaySubdivision>(sub);
      if (!ReadDouble(chunk, pos, tp.feedback)) return false;
      if (!ReadDouble(chunk, pos, tp.level)) return false;
      chain.nodes.push_back(MakeEffectNode(tp, en));
    }
    else if (t == static_cast<int>(EffectType::BasicReverb))
    {
      BasicReverbParams brp;
      int mode = 0;
      if (!ReadInt(chunk, pos, mode) || !IsEnumId(mode, 5)) return false;
      brp.mode = static_cast<BasicReverbMode>(mode);
      if (!ReadDouble(chunk, pos, brp.reverb)) return false;
      brp.reverb = std::clamp(brp.reverb, 0.0, 1.0);
      chain.nodes.push_back(MakeEffectNode(brp, en));
    }
    else if (t == static_cast<int>(EffectType::Overdrive))
    {
      OverdriveParams p;
      if (!ReadDouble(chunk, pos, p.drive)) return false;
      if (!ReadDouble(chunk, pos, p.tone)) return false;
      if (!ReadDouble(chunk, pos, p.level)) return false;
      if (!ReadDouble(chunk, pos, p.blend)) return false;
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::Distortion))
    {
      DistortionParams p;
      if (!ReadDouble(chunk, pos, p.dist)) return false;
      if (!ReadDouble(chunk, pos, p.filter)) return false;
      if (!ReadDouble(chunk, pos, p.level)) return false;
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::Fuzz))
    {
      FuzzParams p;
      if (!ReadDouble(chunk, pos, p.fuzz)) return false;
      if (!ReadDouble(chunk, pos, p.tone)) return false;
      if (!ReadDouble(chunk, pos, p.level)) return false;
      if (!ReadDouble(chunk, pos, p.gate)) return false;
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::BassOverdrive))
    {
      BassOverdriveParams p;
      if (!ReadDouble(chunk, pos, p.drive)) return false;
      if (!ReadDouble(chunk, pos, p.tone)) return false;
      if (!ReadDouble(chunk, pos, p.blend)) return false;
      if (!ReadDouble(chunk, pos, p.level)) return false;
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::Saturation))
    {
      SaturationParams p;
      if (!ReadDouble(chunk, pos, p.drive)) return false;
      if (!ReadDouble(chunk, pos, p.tone)) return false;
      if (!ReadDouble(chunk, pos, p.mix)) return false;
      if (!ReadDouble(chunk, pos, p.level)) return false;
      int model = 0;
      if (!ReadInt(chunk, pos, model) || !IsEnumId(model, 4)) return false;
      p.model = static_cast<SaturationModel>(model);
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::BassSaturation))
    {
      BassSaturationParams p;
      if (!ReadDouble(chunk, pos, p.drive)) return false;
      if (!ReadDouble(chunk, pos, p.tone)) return false;
      if (!ReadDouble(chunk, pos, p.blend)) return false;
      if (!ReadDouble(chunk, pos, p.level)) return false;
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::Chorus))
    {
      ChorusParams p;
      if (!ReadDouble(chunk, pos, p.rate)) return false;
      if (!ReadDouble(chunk, pos, p.depth)) return false;
      if (!ReadDouble(chunk, pos, p.mix)) return false;
      if (!ReadDouble(chunk, pos, p.tone)) return false;
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::Phaser))
    {
      PhaserParams p;
      if (!ReadDouble(chunk, pos, p.rate)) return false;
      if (!ReadDouble(chunk, pos, p.depth)) return false;
      if (!ReadDouble(chunk, pos, p.feedback)) return false;
      if (!ReadDouble(chunk, pos, p.mix)) return false;
      int stages = 1;
      if (!ReadInt(chunk, pos, stages) || !IsEnumId(stages, 4)) return false;
      p.stages = static_cast<double>(stages);
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::Tremolo))
    {
      TremoloParams p;
      if (!ReadDouble(chunk, pos, p.rate)) return false;
      if (!ReadDouble(chunk, pos, p.depth)) return false;
      int shape = 0;
      int stereo = 0;
      if (!ReadInt(chunk, pos, shape) || !IsEnumId(shape, 3)) return false;
      if (!ReadInt(chunk, pos, stereo) || !IsEnumId(stereo, 2)) return false;
      p.shape = static_cast<double>(shape);
      p.stereo = static_cast<double>(stereo);
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::EnvelopeFilter))
    {
      EnvelopeFilterParams p;
      if (!ReadDouble(chunk, pos, p.sens)) return false;
      if (!ReadDouble(chunk, pos, p.q)) return false;
      if (!ReadDouble(chunk, pos, p.range)) return false;
      int direction = 0;
      if (!ReadInt(chunk, pos, direction) || !IsEnumId(direction, 2)) return false;
      p.direction = static_cast<double>(direction);
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::AnalogDelay))
    {
      AnalogDelayParams p;
      if (!ReadDouble(chunk, pos, p.timeMs)) return false;
      if (!ReadDouble(chunk, pos, p.feedback)) return false;
      if (!ReadDouble(chunk, pos, p.mix)) return false;
      if (!ReadDouble(chunk, pos, p.tone)) return false;
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::TapeDelay))
    {
      TapeDelayParams p;
      if (!ReadDouble(chunk, pos, p.timeMs)) return false;
      if (!ReadDouble(chunk, pos, p.feedback)) return false;
      if (!ReadDouble(chunk, pos, p.mix)) return false;
      if (!ReadDouble(chunk, pos, p.wow)) return false;
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::Slapback))
    {
      SlapbackParams p;
      if (!ReadDouble(chunk, pos, p.timeMs)) return false;
      if (!ReadDouble(chunk, pos, p.mix)) return false;
      if (!ReadDouble(chunk, pos, p.tone)) return false;
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::Octaver))
    {
      OctaverParams p;
      if (!ReadDouble(chunk, pos, p.octDown)) return false;
      if (!ReadDouble(chunk, pos, p.octUp)) return false;
      if (!ReadDouble(chunk, pos, p.mix)) return false;
      if (!ReadDouble(chunk, pos, p.tone)) return false;
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::BassChorus))
    {
      BassChorusParams p;
      if (!ReadDouble(chunk, pos, p.rate)) return false;
      if (!ReadDouble(chunk, pos, p.depth)) return false;
      if (!ReadDouble(chunk, pos, p.mix)) return false;
      if (!ReadDouble(chunk, pos, p.cross)) return false;
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::BassPreamp))
    {
      BassPreampParams p;
      if (!ReadDouble(chunk, pos, p.gain)) return false;
      if (!ReadDouble(chunk, pos, p.bass)) return false;
      if (!ReadDouble(chunk, pos, p.mid)) return false;
      if (!ReadDouble(chunk, pos, p.treble)) return false;
      if (!ReadDouble(chunk, pos, p.level)) return false;
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::OptoCompressor))
    {
      OptoCompressorParams p;
      if (!ReadDouble(chunk, pos, p.amount)) return false;
      if (!ReadDouble(chunk, pos, p.releaseMs)) return false;
      if (!ReadDouble(chunk, pos, p.mix)) return false;
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::FetCompressor))
    {
      FetCompressorParams p;
      if (!ReadDouble(chunk, pos, p.inputDb)) return false;
      if (!ReadDouble(chunk, pos, p.attackMs)) return false;
      if (!ReadDouble(chunk, pos, p.releaseMs)) return false;
      int ratio = 0;
      if (!ReadInt(chunk, pos, ratio) || !IsEnumId(ratio, 4)) return false;
      p.ratio = static_cast<double>(ratio);
      if (!ReadDouble(chunk, pos, p.mix)) return false;
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::ShimmerReverb))
    {
      ShimmerReverbParams p;
      if (!ReadDouble(chunk, pos, p.reverb)) return false;
      if (!ReadDouble(chunk, pos, p.shimmer)) return false;
      if (!ReadDouble(chunk, pos, p.tone)) return false;
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else if (t == static_cast<int>(EffectType::GraphicEq))
    {
      GraphicEqParams p;
      for (double& band : p.bands)
        if (!ReadDouble(chunk, pos, band)) return false;
      if (!ReadDouble(chunk, pos, p.level)) return false;
      chain.nodes.push_back(MakeEffectNode(p, en));
    }
    else
    {
      return false;
    }
  }
  return true;
}

// Descriptions only: the state format never carries runtime DSP instances.
using ChainSet = FxChainSet;

inline bool WriteState(iplug::IByteChunk& chunk,
                       const double* params,
                       const std::array<std::string, kNumModelPaths>& modelPaths,
                       const std::array<std::string, kNumIRPaths>& irPaths,
                       const ChainSet& chains,
                       const PathHashMap& pathHashes = {})
{
  if (!WriteHeader(chunk))
    return false;
  for (int i = 0; i < kNumParams; i++)
    if (!WriteDouble(chunk, params[i])) return false;
  for (const auto& p : modelPaths)
    if (!WriteString(chunk, p)) return false;
  for (const auto& p : irPaths)
    if (!WriteString(chunk, p)) return false;
  for (int path = 0; path < 3; path++)
    if (!WriteEffectChain(chunk, chains.globalPre[path])) return false;
  for (int path = 0; path < 3; path++)
    if (!WriteEffectChain(chunk, chains.globalPost[path])) return false;
  for (int b = 0; b < 3; b++)
    for (int path = 0; path < 3; path++)
      if (!WriteEffectChain(chunk, chains.blockPre[b][path])) return false;
  for (int b = 0; b < 3; b++)
    for (int path = 0; path < 3; path++)
      if (!WriteEffectChain(chunk, chains.blockPost[b][path])) return false;
  if (!WriteInt(chunk, kLayoutTagMagic)) return false;
  if (!WriteInt(chunk, kNumParams)) return false;
  if (!WriteInt(chunk, kEffectChainCount)) return false;

  if (!pathHashes.empty())
  {
    iplug::IByteChunk payload;

    for (const auto& entry : pathHashes)
    {
      if (!WriteString(payload, entry.first)) return false;
      if (payload.PutBytes(entry.second.data(), static_cast<int>(entry.second.size())) <= 0) return false;
    }

    if (!WriteInt(chunk, kHashSectionMagic)) return false;
    if (!WriteInt(chunk, kHashSectionVersion)) return false;
    if (!WriteInt(chunk, payload.Size())) return false;
    if (payload.Size() > 0 && chunk.PutBytes(payload.GetData(), payload.Size()) <= 0) return false;
  }

  return true;
}

// Read state into the param array + models + irs + chains. Returns end pos or -1.
inline int ReadState(iplug::IByteChunk& chunk,
                     int startPos,
                     double* params,
                     std::array<std::string, kNumModelPaths>& modelPaths,
                     std::array<std::string, kNumIRPaths>& irPaths,
                     ChainSet& chains,
                     PathHashMap* pathHashes = nullptr)
{
  int pos = startPos;
  int version = 0;
  if (!ReadHeader(chunk, pos, version))
    return -1;
  // Only the current version is accepted; there is no legacy migration.
  if (version != kStateVersion)
    return -1;

  try
  {
    for (int i = 0; i < kNumParams; i++)
      if (!ReadDouble(chunk, pos, params[i])) return -1;
    for (auto& p : modelPaths) if (!ReadString(chunk, pos, p)) return -1;
    for (auto& p : irPaths) if (!ReadString(chunk, pos, p)) return -1;
    for (int path = 0; path < 3; path++) if (!ReadEffectChain(chunk, pos, chains.globalPre[path])) return -1;
    for (int path = 0; path < 3; path++) if (!ReadEffectChain(chunk, pos, chains.globalPost[path])) return -1;
    for (int b = 0; b < 3; b++) for (int path = 0; path < 3; path++) if (!ReadEffectChain(chunk, pos, chains.blockPre[b][path])) return -1;
    for (int b = 0; b < 3; b++) for (int path = 0; path < 3; path++) if (!ReadEffectChain(chunk, pos, chains.blockPost[b][path])) return -1;

    // Optional trailing layout tag (see kLayoutTagMagic). Absent in older
    // chunks and in host payloads with extra data, so only verify a real tag.
    const int remaining = chunk.Size() - pos;

    if (remaining >= static_cast<int>(sizeof(int)))
    {
      int tagPos = pos;
      int magic = 0;

      if (ReadInt(chunk, tagPos, magic) && magic == kLayoutTagMagic)
      {
        int taggedParams = 0;
        int taggedChains = 0;

        // A tag cut short is a truncated chunk, not host padding.
        if (remaining < static_cast<int>(sizeof(int) * 3)) return -1;
        if (!ReadInt(chunk, tagPos, taggedParams) || taggedParams != kNumParams) return -1;
        if (!ReadInt(chunk, tagPos, taggedChains) || taggedChains != kEffectChainCount) return -1;
        pos = tagPos;
      }
    }

    if (pathHashes != nullptr)
      pathHashes->clear();

    // Optional content-identity section (see kHashSectionMagic). Ignored when
    // absent, malformed or from an unknown version: the stored paths still work.
    const int hashRemaining = chunk.Size() - pos;

    if (hashRemaining >= static_cast<int>(sizeof(int) * 3))
    {
      int hashPos = pos;
      int magic = 0;
      int sectionVersion = 0;
      int byteLength = 0;

      if (ReadInt(chunk, hashPos, magic) && magic == kHashSectionMagic &&
          ReadInt(chunk, hashPos, sectionVersion) && sectionVersion == kHashSectionVersion &&
          ReadInt(chunk, hashPos, byteLength) && byteLength >= 0 &&
          byteLength <= chunk.Size() - hashPos)
      {
        const int end = hashPos + byteLength;
        PathHashMap parsed;
        bool valid = true;

        while (valid && hashPos < end)
        {
          std::string path;

          if (!ReadString(chunk, hashPos, path) ||
              end - hashPos < static_cast<int>(sizeof(ContentHash)))
          {
            valid = false;
            break;
          }

          ContentHash hash{};
          std::memcpy(hash.data(), chunk.GetData() + hashPos, hash.size());
          hashPos += static_cast<int>(hash.size());

          if (!path.empty())
            parsed.emplace_back(std::move(path), hash);
        }

        if (valid && hashPos == end)
        {
          pos = end;

          if (pathHashes != nullptr)
            *pathHashes = std::move(parsed);
        }
      }
    }

    return pos;
  }
  catch (...)
  {
    // Allocation or container failures from a malformed chunk must not escape
    // into the host's state-restore callback.
    return -1;
  }
}

} // namespace StateFormat
