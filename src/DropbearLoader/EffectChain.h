#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#include "BandCompressor.h"
#include "IPlugConstants.h"

enum class EffectType : int
{
  PostComp = 1
};

struct PostCompParams
{
  bool enabled = false;
  double amount = BandCompressor::kDefaultAmountPercent;   // 0..100
  double attackMs = BandCompressor::kDefaultAttackMs;
  double releaseMs = BandCompressor::kDefaultReleaseMs;
  double ratio = BandCompressor::kDefaultRatio;
  double mix = BandCompressor::kDefaultMixPercent;         // 0..100
};

struct EffectNode
{
  EffectType type = EffectType::PostComp;
  bool enabled = true;
  PostCompParams postComp;
};

class PostCompEffect final
{
public:
  void Reset(double sampleRate) { mComp.Reset(sampleRate); mParams = {}; }
  void Flush() { mComp.Flush(); }

  void SetParams(const PostCompParams& p)
  {
    mParams = p;
    mComp.SetEnabled(p.enabled);
    mComp.SetParams(p.attackMs, p.releaseMs, p.ratio, p.amount / 100.0, p.mix / 100.0);
  }

  const PostCompParams& Params() const { return mParams; }

  void Process(iplug::sample* buffer, int nFrames)
  {
    if (buffer == nullptr || nFrames <= 0)
      return;
    // If the node is disabled, do nothing.
    if (!mParams.enabled)
      return;
    mComp.Process(buffer, nFrames);
  }

private:
  BandCompressor mComp;
  PostCompParams mParams;
};

class EffectChain final
{
public:
  bool enabled = false;
  std::vector<EffectNode> nodes;

  void Reset(double sampleRate)
  {
    mPostComps.clear();
    mPostComps.resize(nodes.size());
    for (size_t i = 0; i < nodes.size(); i++)
    {
      if (nodes[i].type == EffectType::PostComp)
      {
        mPostComps[i].Reset(sampleRate);
        mPostComps[i].SetParams(nodes[i].postComp);
      }
    }
  }

  void Flush()
  {
    for (auto& c : mPostComps)
      c.Flush();
  }

  void SyncNodesToRuntime(double sampleRate)
  {
    // Rebuild runtime list to match nodes length/types.
    mPostComps.clear();
    mPostComps.resize(nodes.size());
    for (size_t i = 0; i < nodes.size(); i++)
    {
      if (nodes[i].type == EffectType::PostComp)
      {
        mPostComps[i].Reset(sampleRate);
        mPostComps[i].SetParams(nodes[i].postComp);
      }
    }
  }

  void Process(iplug::sample* buffer, int nFrames)
  {
    if (!enabled || buffer == nullptr || nFrames <= 0)
      return;
    for (size_t i = 0; i < nodes.size(); i++)
    {
      if (!nodes[i].enabled)
        continue;
      if (nodes[i].type == EffectType::PostComp && i < mPostComps.size())
        mPostComps[i].Process(buffer, nFrames);
    }
  }

private:
  std::vector<PostCompEffect> mPostComps;
};
