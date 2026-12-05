#pragma once

#include <algorithm>
#include <array>
#include <climits>
#include <string>
#include <vector>

#include "IPlugStructs.h"
#include "EffectChain.h"

/**
 * State format versions:
 * - v1: 79 params + 3 model paths + 3 IR paths (legacy reverb percent migrated)
 * - v2: 81 params (added IR trim + reverb match) + paths (reverb level now dB slot)
 * - v3: shrunk param block (63) + 3 model paths + 3 IR paths + effect chains (8 chains)
 */
namespace StateFormat
{
constexpr int kStateMagic = 0x44424C52; // 'DBLR'
constexpr int kStateVersion = 3;
constexpr int kMinMigratableVersion = 1;

constexpr int kNumParamsV2 = 81;
constexpr int kNumParamsV1 = 79;
constexpr int kLegacyReverbLevelIndexV2 = 76;
constexpr int kNumParamsV3 = 63;

constexpr int kNumModelPaths = 3;
constexpr int kNumIRPaths = 3;

inline bool IsV2CompParamIndex(int idx)
{
  return idx >= 40 && idx <= 57; // 18 params
}

inline void V2ParamsToV3Params(const double* v2Params, double* v3Params)
{
  int out = 0;
  for (int i = 0; i < kNumParamsV2; i++)
  {
    if (IsV2CompParamIndex(i))
      continue;
    v3Params[out++] = v2Params[i];
  }
}

inline void V3ParamsFromV2WithDefaults(const std::array<double, kNumParamsV2>& v2p, double* v3Params)
{
  V2ParamsToV3Params(v2p.data(), v3Params);
}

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
  const int count = static_cast<int>(chain.nodes.size());
  if (!WriteInt(chunk, count)) return false;
  for (const auto& node : chain.nodes)
  {
    int t = static_cast<int>(node.type);
    if (!WriteInt(chunk, t)) return false;
    if (!WriteBool(chunk, node.enabled)) return false;
    if (node.type == EffectType::PostComp)
    {
      if (!WriteBool(chunk, node.postComp.enabled)) return false;
      if (!WriteDouble(chunk, node.postComp.amount)) return false;
      if (!WriteDouble(chunk, node.postComp.attackMs)) return false;
      if (!WriteDouble(chunk, node.postComp.releaseMs)) return false;
      if (!WriteDouble(chunk, node.postComp.ratio)) return false;
      if (!WriteDouble(chunk, node.postComp.mix)) return false;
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
    EffectNode node;
    node.enabled = en;
    if (t == static_cast<int>(EffectType::PostComp))
    {
      node.type = EffectType::PostComp;
      bool cEn = false;
      if (!ReadBool(chunk, pos, cEn)) return false;
      node.postComp.enabled = cEn;
      if (!ReadDouble(chunk, pos, node.postComp.amount)) return false;
      if (!ReadDouble(chunk, pos, node.postComp.attackMs)) return false;
      if (!ReadDouble(chunk, pos, node.postComp.releaseMs)) return false;
      if (!ReadDouble(chunk, pos, node.postComp.ratio)) return false;
      if (!ReadDouble(chunk, pos, node.postComp.mix)) return false;
    }
    else
    {
      return false;
    }
    chain.nodes.push_back(node);
  }
  return true;
}

inline double MigrateReverbLevelDb(double oldPercent)
{
  const double clamped = std::clamp(oldPercent, 0.0, 100.0);
  if (clamped <= 50.0)
    return -60.0 + (clamped / 50.0) * 60.0;
  return ((clamped - 50.0) / 50.0) * 12.0;
}

struct ChainSet
{
  EffectChain globalPre[3];
  EffectChain globalPost[3];
  EffectChain blockPre[3][3];
  EffectChain blockPost[3][3];
};

inline bool WriteState(iplug::IByteChunk& chunk,
                       const double* params63,
                       const std::array<std::string, kNumModelPaths>& modelPaths,
                       const std::array<std::string, kNumIRPaths>& irPaths,
                       const ChainSet& chains)
{
  if (!WriteHeader(chunk))
    return false;
  for (int i = 0; i < kNumParamsV3; i++)
  {
    if (!WriteDouble(chunk, params63[i]))
      return false;
  }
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

// Read state into v3 param array (63) + models + irs + chains. Returns end pos or -1.
inline int ReadState(iplug::IByteChunk& chunk,
                     int startPos,
                     double* params63,
                     std::array<std::string, kNumModelPaths>& modelPaths,
                     std::array<std::string, kNumIRPaths>& irPaths,
                     ChainSet& chains)
{
  int pos = startPos;
  int version = 0;
  if (!ReadHeader(chunk, pos, version) || version < kMinMigratableVersion || version > kStateVersion)
    return -1;

  if (version == 3)
  {
    for (int i = 0; i < kNumParamsV3; i++)
      if (!ReadDouble(chunk, pos, params63[i])) return -1;
    for (auto& p : modelPaths) if (!ReadString(chunk, pos, p)) return -1;
    for (auto& p : irPaths) if (!ReadString(chunk, pos, p)) return -1;
    for (int path = 0; path < 3; path++) if (!ReadEffectChain(chunk, pos, chains.globalPre[path])) return -1;
    for (int path = 0; path < 3; path++) if (!ReadEffectChain(chunk, pos, chains.globalPost[path])) return -1;
    for (int b = 0; b < 3; b++) for (int path = 0; path < 3; path++) if (!ReadEffectChain(chunk, pos, chains.blockPre[b][path])) return -1;
    for (int b = 0; b < 3; b++) for (int path = 0; path < 3; path++) if (!ReadEffectChain(chunk, pos, chains.blockPost[b][path])) return -1;
    return pos;
  }
  else if (version == 2 || version == 1)
  {
    const int storedParams = (version == 1) ? kNumParamsV1 : kNumParamsV2;
    std::array<double, kNumParamsV2> v2Params{};
    for (int i = 0; i < storedParams; i++)
    {
      double v = 0.0;
      if (!ReadDouble(chunk, pos, v)) return -1;
      v2Params[static_cast<size_t>(i)] = v;
    }
    if (version == 1)
    {
      v2Params[static_cast<size_t>(kLegacyReverbLevelIndexV2)] = MigrateReverbLevelDb(v2Params[static_cast<size_t>(kLegacyReverbLevelIndexV2)]);
      v2Params[79] = 0.0;
      v2Params[80] = 1.0;
    }
    V2ParamsToV3Params(v2Params.data(), params63);
    for (auto& p : modelPaths) if (!ReadString(chunk, pos, p)) return -1;
    for (auto& p : irPaths) if (!ReadString(chunk, pos, p)) return -1;
    for (int path = 0; path < 3; path++) { chains.globalPre[path] = EffectChain(); chains.globalPost[path] = EffectChain(); }
    for (int b = 0; b < 3; b++) for (int path = 0; path < 3; path++) { chains.blockPre[b][path] = EffectChain(); chains.blockPost[b][path] = EffectChain(); }
    for (int b = 0; b < 3; b++)
    {
      const int base = 40 + b * 6;
      PostCompParams pcp;
      pcp.enabled = (v2Params[static_cast<size_t>(base + 0)] > 0.5);
      pcp.amount = v2Params[static_cast<size_t>(base + 1)];
      pcp.attackMs = v2Params[static_cast<size_t>(base + 2)];
      pcp.releaseMs = v2Params[static_cast<size_t>(base + 3)];
      pcp.ratio = v2Params[static_cast<size_t>(base + 4)];
      pcp.mix = v2Params[static_cast<size_t>(base + 5)];
      EffectNode node;
      node.type = EffectType::PostComp;
      node.enabled = true;
      node.postComp = pcp;
      for (int path = 0; path < 3; path++)
      {
        chains.blockPost[b][path].enabled = true;
        chains.blockPost[b][path].nodes.clear();
        chains.blockPost[b][path].nodes.push_back(node);
      }
    }
    return pos;
  }
  return -1;
}

} // namespace StateFormat