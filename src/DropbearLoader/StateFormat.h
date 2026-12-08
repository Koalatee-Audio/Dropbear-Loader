#pragma once

#include <algorithm>
#include <array>
#include <climits>
#include <string>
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
constexpr int kMinMigratableVersion = 3;

// Must equal DropbearLoader::kNumParams (checked with a static_assert there).
constexpr int kNumParams = 62;

constexpr int kNumModelPaths = 3;
constexpr int kNumIRPaths = 3;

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

inline bool WriteEffectChain(iplug::IByteChunk& chunk, const EffectChain& chain)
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
    else
    {
      return false;
    }
  }
  return true;
}

inline bool ReadEffectChain(iplug::IByteChunk& chunk, int& pos, EffectChain& chain)
{
  if (!ReadBool(chunk, pos, chain.enabled)) return false;
  double outputGainDb = 0.0;
  if (!ReadDouble(chunk, pos, outputGainDb)) return false;
  chain.outputGainDb = std::clamp(outputGainDb, -24.0, 24.0);
  int count = 0;
  if (!ReadInt(chunk, pos, count) || count < 0) return false;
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
      if (!ReadInt(chunk, pos, sub)) return false;
      tp.subdivision = static_cast<DelaySubdivision>(std::clamp(sub, 0, 4));
      if (!ReadDouble(chunk, pos, tp.feedback)) return false;
      if (!ReadDouble(chunk, pos, tp.level)) return false;
      chain.nodes.push_back(MakeEffectNode(tp, en));
    }
    else if (t == static_cast<int>(EffectType::BasicReverb))
    {
      BasicReverbParams brp;
      int mode = 0;
      if (!ReadInt(chunk, pos, mode)) return false;
      mode = std::clamp(mode, 0, 2);
      brp.mode = static_cast<BasicReverbMode>(mode);
      if (!ReadDouble(chunk, pos, brp.reverb)) return false;
      brp.reverb = std::clamp(brp.reverb, 0.0, 1.0);
      chain.nodes.push_back(MakeEffectNode(brp, en));
    }
    else
    {
      return false;
    }
  }
  return true;
}

struct ChainSet
{
  EffectChain globalPre[3];
  EffectChain globalPost[3];
  EffectChain blockPre[3][3];
  EffectChain blockPost[3][3];
};

inline bool WriteState(iplug::IByteChunk& chunk,
                       const double* params,
                       const std::array<std::string, kNumModelPaths>& modelPaths,
                       const std::array<std::string, kNumIRPaths>& irPaths,
                       const ChainSet& chains)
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
  return true;
}

// Read state into the param array + models + irs + chains. Returns end pos or -1.
inline int ReadState(iplug::IByteChunk& chunk,
                     int startPos,
                     double* params,
                     std::array<std::string, kNumModelPaths>& modelPaths,
                     std::array<std::string, kNumIRPaths>& irPaths,
                     ChainSet& chains)
{
  int pos = startPos;
  int version = 0;
  if (!ReadHeader(chunk, pos, version))
    return -1;
  // Only the current version is accepted; there is no legacy migration.
  if (version != kStateVersion)
    return -1;

  for (int i = 0; i < kNumParams; i++)
    if (!ReadDouble(chunk, pos, params[i])) return -1;
  for (auto& p : modelPaths) if (!ReadString(chunk, pos, p)) return -1;
  for (auto& p : irPaths) if (!ReadString(chunk, pos, p)) return -1;
  for (int path = 0; path < 3; path++) if (!ReadEffectChain(chunk, pos, chains.globalPre[path])) return -1;
  for (int path = 0; path < 3; path++) if (!ReadEffectChain(chunk, pos, chains.globalPost[path])) return -1;
  for (int b = 0; b < 3; b++) for (int path = 0; path < 3; path++) if (!ReadEffectChain(chunk, pos, chains.blockPre[b][path])) return -1;
  for (int b = 0; b < 3; b++) for (int path = 0; path < 3; path++) if (!ReadEffectChain(chunk, pos, chains.blockPost[b][path])) return -1;
  return pos;
}

} // namespace StateFormat
