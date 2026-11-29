#pragma once

#include <algorithm>
#include <array>
#include <climits>
#include <string>

#include "IPlugStructs.h"

/**
 * The single supported read/write layout:
 *
 *   magic ('DBLR')
 *   version (2)
 *   NParams doubles (81)
 *   3 model paths (int byte length + UTF-8 bytes)
 *   3 IR paths: A, B and the final reverb IR (int byte length + UTF-8 bytes)
 *
 * Preset folder/name are deliberately NOT stored: the file path is the only
 * authority. Host state therefore restores a plain "New Preset" identity,
 * while preset files take their identity from the path they were loaded from.
 *
 * v1 stored 79 params and one linear 0-100% reverb level. v2 stores 81 params:
 * the reverb level is now a dB send, plus a reverb trim and match enable flag.
 * v1 chunks are migrated on read. Legacy `APLG` chunks and older development
 * formats are rejected.
 */
namespace StateFormat
{
constexpr int kStateMagic = 0x44424C52; // 'DBLR'
constexpr int kStateVersion = 2;
constexpr int kMinMigratableVersion = 1;
constexpr int kNumParams = 81;
constexpr int kNumParamsV1 = 79;
// kReverbLevelDb keeps the old kReverbIRMix slot.
constexpr int kLegacyReverbLevelIndex = 76;
constexpr int kNumModelPaths = 3;
constexpr int kNumIRPaths = 3;

inline bool WriteHeader(iplug::IByteChunk& chunk)
{
  const int magic = kStateMagic;
  const int version = kStateVersion;
  return chunk.Put(&magic) > 0 && chunk.Put(&version) > 0;
}

/** Reads magic + version, leaving pos after the version. Version is not validated here. */
inline bool ReadHeader(const iplug::IByteChunk& chunk, int& pos, int& version)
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

inline bool ReadDouble(const iplug::IByteChunk& chunk, int& pos, double& value)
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

inline bool ReadString(const iplug::IByteChunk& chunk, int& pos, std::string& value)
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

inline bool WriteState(iplug::IByteChunk& chunk,
                       const double* params,
                       int numParams,
                       const std::array<std::string, kNumModelPaths>& modelPaths,
                       const std::array<std::string, kNumIRPaths>& irPaths)
{
  if (numParams != kNumParams || !WriteHeader(chunk))
    return false;

  for (int i = 0; i < numParams; i++)
  {
    if (!WriteDouble(chunk, params[i]))
      return false;
  }

  for (const auto& path : modelPaths)
  {
    if (!WriteString(chunk, path))
      return false;
  }

  for (const auto& path : irPaths)
  {
    if (!WriteString(chunk, path))
      return false;
  }

  return true;
}

/** Maps the old 0-100% reverb level onto the new send range in dB. */
inline double MigrateReverbLevelDb(double oldPercent)
{
  const double clamped = std::clamp(oldPercent, 0.0, 100.0);

  if (clamped <= 50.0)
    return -60.0 + (clamped / 50.0) * 60.0;

  return ((clamped - 50.0) / 50.0) * 12.0;
}

/** Returns the position after the state, or -1 if the chunk is not valid. */
inline int ReadState(const iplug::IByteChunk& chunk,
                     int startPos,
                     int numParams,
                     double* params,
                     std::array<std::string, kNumModelPaths>& modelPaths,
                     std::array<std::string, kNumIRPaths>& irPaths)
{
  if (numParams != kNumParams || params == nullptr)
    return -1;

  int pos = startPos;
  int version = 0;

  if (!ReadHeader(chunk, pos, version) || version < kMinMigratableVersion || version > kStateVersion)
    return -1;

  const int storedParams = version == 1 ? kNumParamsV1 : kNumParams;
  std::array<double, kNumParams> parsedParams{};

  for (int i = 0; i < storedParams; i++)
  {
    if (!ReadDouble(chunk, pos, parsedParams[static_cast<size_t>(i)]))
      return -1;
  }

  if (version == 1)
  {
    parsedParams[static_cast<size_t>(kLegacyReverbLevelIndex)] =
      MigrateReverbLevelDb(parsedParams[static_cast<size_t>(kLegacyReverbLevelIndex)]);
    parsedParams[static_cast<size_t>(kNumParamsV1)] = 0.0; // IR TRIM
    parsedParams[static_cast<size_t>(kNumParamsV1 + 1)] = 1.0; // REVERB MATCH
  }

  std::array<std::string, kNumModelPaths> parsedModels;
  std::array<std::string, kNumIRPaths> parsedIRs;

  for (auto& path : parsedModels)
  {
    if (!ReadString(chunk, pos, path))
      return -1;
  }

  for (auto& path : parsedIRs)
  {
    if (!ReadString(chunk, pos, path))
      return -1;
  }

  // Parse into temporaries so a truncated chunk cannot partially modify the
  // caller's current state.
  for (int i = 0; i < kNumParams; i++)
    params[i] = parsedParams[static_cast<size_t>(i)];

  modelPaths = parsedModels;
  irPaths = parsedIRs;

  return pos;
}
} // namespace StateFormat
