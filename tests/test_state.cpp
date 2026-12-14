// Plugin state format tests.


#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "AutoLevel.h"
#include "BandCompressor.h"
#include "BandSplitter.h"
#include "DspUtils.h"
#include "FxHandoff.h"
#include "GainRange.h"
#include "IPlugParameter.h"
#include "MeterMath.h"
#include "config.h"
#include "ModelSweep.h"
#include "NoiseGate.h"
#include "PresetManager.h"
#include "PresetList.h"
#include "ReverbMix.h"
#include "ReverbNormalizer.h"
#include "ReverbStage.h"
#include "StateFormat.h"
#include "ToneEq.h"
#include "UiListingCache.h"

#include "test_harness.h"

namespace
{
void TestMultiEffectChainStateRoundTrip()
{
  std::array<double, StateFormat::kNumParams> params{};
  for (int i = 0; i < StateFormat::kNumParams; i++)
    params[static_cast<size_t>(i)] = 0.5 * static_cast<double>(i);
  const std::array<std::string, StateFormat::kNumModelPaths> models = {"m0", "m1", "m2"};
  const std::array<std::string, StateFormat::kNumIRPaths> irs = {"i0", "i1", "i2"};

  CompressorParams c1;
  c1.amount = 42.0;
  c1.attackMs = 7.0;
  c1.releaseMs = 333.0;
  c1.ratio = 6.0;
  c1.mix = 80.0;
  ConvolutionReverbParams r1;
  r1.mix = 0.6;
  r1.preDelayMs = 17.0;
  r1.irPath = "C:/irs/room.wav";
  ConvolutionReverbParams r2;
  r2.mix = 0.1;
  r2.preDelayMs = 0.0;

  StateFormat::ChainSet chains;
  chains.blockPost[1][2].enabled = true;
  chains.blockPost[1][2].nodes.push_back(MakeEffectNode(r1, true));
  chains.blockPost[1][2].nodes.push_back(MakeEffectNode(c1, true));
  chains.blockPost[1][2].nodes.push_back(MakeEffectNode(r2, false));
  chains.globalPre[0].enabled = true;
  chains.globalPre[0].nodes.push_back(MakeEffectNode(c1, true));

  iplug::IByteChunk chunk;
  chains.blockPost[1][2].outputGainDb = -3.5;
  CHECK(StateFormat::WriteState(chunk, params.data(), models, irs, chains));

  std::array<double, StateFormat::kNumParams> readParams{};
  std::array<std::string, StateFormat::kNumModelPaths> readModels;
  std::array<std::string, StateFormat::kNumIRPaths> readIRs;
  StateFormat::ChainSet read;
  CHECK(StateFormat::ReadState(chunk, 0, readParams.data(), readModels, readIRs, read) == chunk.Size());
  CHECK_CLOSE(readParams[7], params[7], 1e-12);
  CHECK(readModels[0] == models[0]);
  CHECK(readIRs[2] == irs[2]);

  const auto& nodes = read.blockPost[1][2].nodes;
  CHECK(read.blockPost[1][2].enabled);
  CHECK_CLOSE(read.blockPost[1][2].outputGainDb, -3.5, 1e-12);
  CHECK(nodes.size() == 3);
  CHECK(std::holds_alternative<ConvolutionReverbParams>(nodes[0].params));
  CHECK_CLOSE(std::get<ConvolutionReverbParams>(nodes[0].params).preDelayMs, 17.0, 1e-12);
  CHECK(std::get<ConvolutionReverbParams>(nodes[0].params).irPath == "C:/irs/room.wav");
  CHECK(std::holds_alternative<CompressorParams>(nodes[1].params));
  CHECK_CLOSE(std::get<CompressorParams>(nodes[1].params).amount, 42.0, 1e-12);
  CHECK(!nodes[2].enabled);
  CHECK(std::holds_alternative<ConvolutionReverbParams>(nodes[2].params));
  CHECK(read.globalPre[0].nodes.size() == 1);
  CHECK(std::holds_alternative<CompressorParams>(read.globalPre[0].nodes[0].params));
}

void TestStateRejectsLegacyVersions()
{
  // There is no migration: any chunk whose version is not the current one must
  // be rejected. v1/v2 predate the per-chain output gain; v4 never existed.
  std::array<double, StateFormat::kNumParams> params{};
  const std::array<std::string, StateFormat::kNumModelPaths> models = {"a", "b", "c"};
  const std::array<std::string, StateFormat::kNumIRPaths> irs = {"d", "e", "f"};
  StateFormat::ChainSet chains;

  iplug::IByteChunk chunk;
  CHECK(StateFormat::WriteState(chunk, params.data(), models, irs, chains));

  for (int legacyVersion : {1, 2, 4})
  {
    std::memcpy(chunk.GetData() + sizeof(int), &legacyVersion, sizeof(int));
    std::array<double, StateFormat::kNumParams> readParams{};
    std::array<std::string, StateFormat::kNumModelPaths> readModels;
    std::array<std::string, StateFormat::kNumIRPaths> readIRs;
    StateFormat::ChainSet read;
    CHECK(StateFormat::ReadState(chunk, 0, readParams.data(), readModels, readIRs, read) < 0);
  }
}

void TestStateRoundTrip()
{
  // use StateFormat::kNumParams
  CHECK(StateFormat::kStateMagic == 0x44424C52);
  CHECK(StateFormat::kStateVersion == 3);

  std::array<double, StateFormat::kNumParams> written{};
  for (int i = 0; i < StateFormat::kNumParams; i++)
    written[static_cast<size_t>(i)] = 0.25 * static_cast<double>(i) - 3.0;

  const std::array<std::string, StateFormat::kNumModelPaths> modelPaths = {
    "C:\\models\\low.nam", "C:\\models\\mid.nam", "C:\\models\\high.nam"};
  const std::array<std::string, StateFormat::kNumIRPaths> irPaths = {"C:\\irs\\a.wav", "C:\\irs\\b.wav",
                                                                    "C:\\irs\\reverb.wav"};

  iplug::IByteChunk chunk;
  StateFormat::ChainSet chains;
  CHECK(StateFormat::WriteState(chunk, written.data(), modelPaths, irPaths, chains));

  // State stores no preset folder/name: the file path is the only identity.
  int expectedSize = 2 * static_cast<int>(sizeof(int)) + static_cast<int>(written.size()) * static_cast<int>(sizeof(double));

  for (const auto& path : modelPaths)
    expectedSize += static_cast<int>(sizeof(int)) + static_cast<int>(path.size());

  for (const auto& path : irPaths)
    expectedSize += static_cast<int>(sizeof(int)) + static_cast<int>(path.size());

  // Each of the 24 chains writes enabled (int), output gain (double) and the
  // node count (int): 16 bytes when empty.
  expectedSize += 24 * (2 * static_cast<int>(sizeof(int)) + static_cast<int>(sizeof(double)));

  CHECK(chunk.Size() >= expectedSize);

  std::vector<double> read(static_cast<size_t>(written.size()), -999.0);
  std::array<std::string, StateFormat::kNumModelPaths> readModels;
  std::array<std::string, StateFormat::kNumIRPaths> readIRs;
  StateFormat::ChainSet readChains;
  const int endPos = StateFormat::ReadState(chunk, 0, read.data(), readModels, readIRs, readChains);
  CHECK(endPos == chunk.Size());

  for (size_t i = 0; i < written.size(); i++)
    CHECK_CLOSE(read[i], written[i], 1e-12);

  for (size_t i = 0; i < modelPaths.size(); i++)
    CHECK(readModels[i] == modelPaths[i]);

  for (size_t i = 0; i < irPaths.size(); i++)
    CHECK(readIRs[i] == irPaths[i]);
}

void TestStateRejectsOldDevChunk()
{
  // Older development chunks also used version 1, but with a 79-param layout
  // and no effect-chain bytes. There is no migration: such a chunk must be
  // rejected rather than silently misread.
  iplug::IByteChunk chunk;
  int magic = StateFormat::kStateMagic;
  int version = 1;
  chunk.Put(&magic);
  chunk.Put(&version);
  for (int i = 0; i < 79; i++)
  {
    double v = static_cast<double>(i);
    chunk.Put(&v);
  }
  for (const char* p : {"a.nam", "b.nam", "c.nam"}) CHECK(StateFormat::WriteString(chunk, p));
  for (const char* p : {"a.wav", "b.wav", "reverb.wav"}) CHECK(StateFormat::WriteString(chunk, p));

  std::array<double, StateFormat::kNumParams> read{};
  std::array<std::string, StateFormat::kNumModelPaths> readModels;
  std::array<std::string, StateFormat::kNumIRPaths> readIRs;
  StateFormat::ChainSet readChains;
  CHECK(StateFormat::ReadState(chunk, 0, read.data(), readModels, readIRs, readChains) < 0);
}

void TestStateRejectsWrongMagicAndVersion()
{
  CHECK(StateFormat::kStateVersion == 3);

  std::array<double, StateFormat::kNumParams> values{};
  values.fill(123.0);
  std::array<std::string, StateFormat::kNumModelPaths> modelPaths;
  std::array<std::string, StateFormat::kNumIRPaths> irPaths;
  StateFormat::ChainSet chains, chains2;
  const int goodVersion = StateFormat::kStateVersion;

  iplug::IByteChunk wrongMagic;
  const int badMagic = StateFormat::kStateMagic + 1;
  wrongMagic.Put(&badMagic);
  wrongMagic.Put(&goodVersion);

  CHECK(StateFormat::ReadState(wrongMagic, 0, values.data(), modelPaths, irPaths, chains) < 0);

  iplug::IByteChunk legacyMagic;
  const int aplgMagic = 0x41504C47;
  legacyMagic.Put(&aplgMagic);
  legacyMagic.Put(&goodVersion);
  CHECK(StateFormat::ReadState(legacyMagic, 0, values.data(), modelPaths, irPaths, chains2) < 0);

  iplug::IByteChunk wrongVersion;
  const int badVersion = StateFormat::kStateVersion + 1;
  wrongVersion.Put(&StateFormat::kStateMagic);
  wrongVersion.Put(&badVersion);
  CHECK(StateFormat::ReadState(wrongVersion, 0, values.data(), modelPaths, irPaths, chains) < 0);

  iplug::IByteChunk tooOldVersion;
  const int unsupportedVersion = StateFormat::kStateVersion - 1;
  tooOldVersion.Put(&StateFormat::kStateMagic);
  tooOldVersion.Put(&unsupportedVersion);
  CHECK(StateFormat::ReadState(tooOldVersion, 0, values.data(), modelPaths, irPaths, chains) < 0);
}

void TestStateRejectsTruncatedChunk()
{
  // use StateFormat::kNumParams
  std::array<double, StateFormat::kNumParams> written{};
  for (int i = 0; i < StateFormat::kNumParams; i++) written[static_cast<size_t>(i)] = 1.0 + static_cast<double>(i);

  const std::array<std::string, StateFormat::kNumModelPaths> modelPaths = {"a", "b", "c"};
  const std::array<std::string, StateFormat::kNumIRPaths> irPaths = {"d", "e", "f"};
  StateFormat::ChainSet chains;

  iplug::IByteChunk valid;
  CHECK(StateFormat::WriteState(valid, written.data(), modelPaths, irPaths, chains));
  CHECK(valid.Size() > 1);

  iplug::IByteChunk truncated;
  truncated.PutBytes(valid.GetData(), valid.Size() - 1);

  std::array<double, StateFormat::kNumParams> read{};
  read.fill(-1.0);
  std::array<std::string, StateFormat::kNumModelPaths> readModels = {"keep-a", "keep-b", "keep-c"};
  std::array<std::string, StateFormat::kNumIRPaths> readIRs = {"keep-d", "keep-e", "keep-f"};
  StateFormat::ChainSet readChains;
  CHECK(StateFormat::ReadState(truncated, 0, read.data(), readModels, readIRs, readChains) < 0);
}

void TestStateRejectsHostilePayloads()
{
  // A tiny chunk claiming INT_MAX nodes must be rejected before reserving.
  iplug::IByteChunk hostileCount;
  CHECK(StateFormat::WriteHeader(hostileCount));
  for (int i = 0; i < StateFormat::kNumParams; i++)
    CHECK(StateFormat::WriteDouble(hostileCount, 0.0));
  for (int i = 0; i < StateFormat::kNumModelPaths; i++)
    CHECK(StateFormat::WriteString(hostileCount, std::string()));
  for (int i = 0; i < StateFormat::kNumIRPaths; i++)
    CHECK(StateFormat::WriteString(hostileCount, std::string()));
  CHECK(StateFormat::WriteBool(hostileCount, true));
  CHECK(StateFormat::WriteDouble(hostileCount, 0.0));
  CHECK(StateFormat::WriteInt(hostileCount, std::numeric_limits<int>::max()));

  std::array<double, StateFormat::kNumParams> read{};
  std::array<std::string, StateFormat::kNumModelPaths> readModels;
  std::array<std::string, StateFormat::kNumIRPaths> readIRs;
  StateFormat::ChainSet readChains;
  CHECK(StateFormat::ReadState(hostileCount, 0, read.data(), readModels, readIRs, readChains) < 0);

  // NaN/Inf doubles anywhere in the payload are rejected.
  std::array<double, StateFormat::kNumParams> params{};
  const std::array<std::string, StateFormat::kNumModelPaths> modelPaths = {"a", "b", "c"};
  const std::array<std::string, StateFormat::kNumIRPaths> irPaths = {"d", "e", "f"};
  StateFormat::ChainSet chains;
  iplug::IByteChunk valid;
  CHECK(StateFormat::WriteState(valid, params.data(), modelPaths, irPaths, chains));

  const int firstParamOffset = static_cast<int>(sizeof(int) * 2);
  for (const double bad : {std::numeric_limits<double>::quiet_NaN(),
                           std::numeric_limits<double>::infinity(),
                           -std::numeric_limits<double>::infinity()})
  {
    iplug::IByteChunk corrupt;
    corrupt.PutBytes(valid.GetData(), valid.Size());
    std::memcpy(corrupt.GetData() + firstParamOffset, &bad, sizeof(bad));
    CHECK(StateFormat::ReadState(corrupt, 0, read.data(), readModels, readIRs, readChains) < 0);
  }
}

void TestStateLayoutTag()
{
  std::array<double, StateFormat::kNumParams> params{};
  std::array<std::string, StateFormat::kNumModelPaths> models;
  std::array<std::string, StateFormat::kNumIRPaths> irs;
  StateFormat::ChainSet chains;
  iplug::IByteChunk chunk;
  CHECK(StateFormat::WriteState(chunk, params.data(), models, irs, chains));

  std::array<double, StateFormat::kNumParams> read{};
  std::array<std::string, StateFormat::kNumModelPaths> readModels;
  std::array<std::string, StateFormat::kNumIRPaths> readIRs;
  StateFormat::ChainSet readChains;

  // A legacy chunk without the trailing tag is still accepted.
  iplug::IByteChunk legacy;
  legacy.PutBytes(chunk.GetData(), chunk.Size() - 12);
  CHECK(StateFormat::ReadState(legacy, 0, read.data(), readModels, readIRs, readChains) == legacy.Size());

  // A tag from a different chain layout is rejected.
  iplug::IByteChunk wrongChains;
  wrongChains.PutBytes(chunk.GetData(), chunk.Size());
  const int wrongCount = 99;
  std::memcpy(wrongChains.GetData() + chunk.Size() - sizeof(int), &wrongCount, sizeof(wrongCount));
  CHECK(StateFormat::ReadState(wrongChains, 0, read.data(), readModels, readIRs, readChains) < 0);

  // Same for a different parameter count.
  iplug::IByteChunk wrongParams;
  wrongParams.PutBytes(chunk.GetData(), chunk.Size());
  const int wrongParamCount = StateFormat::kNumParams + 1;
  std::memcpy(wrongParams.GetData() + chunk.Size() - 2 * sizeof(int), &wrongParamCount, sizeof(wrongParamCount));
  CHECK(StateFormat::ReadState(wrongParams, 0, read.data(), readModels, readIRs, readChains) < 0);
}

void TestStateRejectsUnknownEnumId()
{
  // A syntactically valid chunk with an out-of-range enum id must be rejected,
  // not clamped into a different effect.
  iplug::IByteChunk chunk;
  CHECK(StateFormat::WriteHeader(chunk));
  for (int i = 0; i < StateFormat::kNumParams; i++)
    CHECK(StateFormat::WriteDouble(chunk, 0.0));
  for (int i = 0; i < StateFormat::kNumModelPaths; i++)
    CHECK(StateFormat::WriteString(chunk, std::string()));
  for (int i = 0; i < StateFormat::kNumIRPaths; i++)
    CHECK(StateFormat::WriteString(chunk, std::string()));

  CHECK(StateFormat::WriteBool(chunk, true));
  CHECK(StateFormat::WriteDouble(chunk, 0.0));
  CHECK(StateFormat::WriteInt(chunk, 1)); // one node
  CHECK(StateFormat::WriteInt(chunk, static_cast<int>(EffectType::BasicReverb)));
  CHECK(StateFormat::WriteBool(chunk, true));
  CHECK(StateFormat::WriteInt(chunk, 99)); // invalid mode id
  CHECK(StateFormat::WriteDouble(chunk, 0.5));

  std::array<double, StateFormat::kNumParams> read{};
  std::array<std::string, StateFormat::kNumModelPaths> readModels;
  std::array<std::string, StateFormat::kNumIRPaths> readIRs;
  StateFormat::ChainSet readChains;
  CHECK(StateFormat::ReadState(chunk, 0, read.data(), readModels, readIRs, readChains) < 0);
}

void TestStateHashSection()
{
  std::array<double, StateFormat::kNumParams> params{};
  const std::array<std::string, StateFormat::kNumModelPaths> models = {"C:/models/a.nam", "", ""};
  const std::array<std::string, StateFormat::kNumIRPaths> irs = {"C:/irs/a.wav", "", ""};
  StateFormat::ChainSet chains;

  StateFormat::ContentHash hash{};
  for (size_t i = 0; i < hash.size(); i++)
    hash[i] = static_cast<std::uint8_t>(i);

  StateFormat::PathHashMap hashes;
  hashes.emplace_back("C:/models/a.nam", hash);
  hashes.emplace_back("C:/irs/a.wav", hash);

  iplug::IByteChunk chunk;
  CHECK(StateFormat::WriteState(chunk, params.data(), models, irs, chains, hashes));

  std::array<double, StateFormat::kNumParams> readParams{};
  std::array<std::string, StateFormat::kNumModelPaths> readModels;
  std::array<std::string, StateFormat::kNumIRPaths> readIRs;
  StateFormat::ChainSet readChains;
  StateFormat::PathHashMap readHashes;
  CHECK(StateFormat::ReadState(chunk, 0, readParams.data(), readModels, readIRs, readChains, &readHashes) ==
        chunk.Size());
  CHECK(readHashes.size() == 2);
  CHECK(readHashes[0].first == "C:/models/a.nam");
  CHECK(readHashes[0].second == hash);

  // A chunk without the section still loads and reports no hashes.
  iplug::IByteChunk plain;
  CHECK(StateFormat::WriteState(plain, params.data(), models, irs, chains));
  readHashes.emplace_back("stale", hash);
  CHECK(StateFormat::ReadState(plain, 0, readParams.data(), readModels, readIRs, readChains, &readHashes) ==
        plain.Size());
  CHECK(readHashes.empty());

  // A malformed section is ignored: the stored paths still load.
  iplug::IByteChunk malformed;
  CHECK(StateFormat::WriteState(malformed, params.data(), models, irs, chains));
  CHECK(StateFormat::WriteInt(malformed, StateFormat::kHashSectionMagic));
  CHECK(StateFormat::WriteInt(malformed, StateFormat::kHashSectionVersion));
  CHECK(StateFormat::WriteInt(malformed, 999999)); // length past the end
  CHECK(StateFormat::ReadState(malformed, 0, readParams.data(), readModels, readIRs, readChains, &readHashes) > 0);
  CHECK(readHashes.empty());

  // An unknown section version is ignored.
  iplug::IByteChunk future;
  CHECK(StateFormat::WriteState(future, params.data(), models, irs, chains));
  CHECK(StateFormat::WriteInt(future, StateFormat::kHashSectionMagic));
  CHECK(StateFormat::WriteInt(future, StateFormat::kHashSectionVersion + 1));
  CHECK(StateFormat::WriteInt(future, 0));
  CHECK(StateFormat::ReadState(future, 0, readParams.data(), readModels, readIRs, readChains, &readHashes) > 0);
  CHECK(readHashes.empty());

  // A declared length that cuts an entry short is ignored as well.
  iplug::IByteChunk truncated;
  CHECK(StateFormat::WriteState(truncated, params.data(), models, irs, chains));
  iplug::IByteChunk partialPayload;
  CHECK(StateFormat::WriteString(partialPayload, "C:/models/a.nam"));
  CHECK(StateFormat::WriteInt(truncated, StateFormat::kHashSectionMagic));
  CHECK(StateFormat::WriteInt(truncated, StateFormat::kHashSectionVersion));
  CHECK(StateFormat::WriteInt(truncated, partialPayload.Size()));
  CHECK(truncated.PutBytes(partialPayload.GetData(), partialPayload.Size()) > 0);
  CHECK(StateFormat::ReadState(truncated, 0, readParams.data(), readModels, readIRs, readChains,
                               &readHashes) > 0);
  CHECK(readHashes.empty());

  // Host trailing data after the section is tolerated.
  iplug::IByteChunk trailing;
  CHECK(StateFormat::WriteState(trailing, params.data(), models, irs, chains, hashes));
  const int hostData = 0x12345678;
  CHECK(trailing.Put(&hostData) > 0);
  CHECK(StateFormat::ReadState(trailing, 0, readParams.data(), readModels, readIRs, readChains, &readHashes) > 0);
  CHECK(readHashes.size() == 2);
}

} // namespace

void RunStateTests()
{
  TestMultiEffectChainStateRoundTrip();
  TestStateRejectsLegacyVersions();
  TestStateRoundTrip();
  TestStateRejectsOldDevChunk();
  TestStateRejectsWrongMagicAndVersion();
  TestStateRejectsTruncatedChunk();
  TestStateRejectsHostilePayloads();
  TestStateLayoutTag();
  TestStateRejectsUnknownEnumId();
  TestStateHashSection();
}

