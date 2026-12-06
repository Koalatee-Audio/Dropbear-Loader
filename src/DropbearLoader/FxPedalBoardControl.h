#pragma once

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "IControls.h"

#include "EffectChain.h"

// Colors for the pedal enclosures. Deliberately local so this header does not
// depend on the main editor's anonymous-namespace palette.
namespace FxBoardColors
{
const IColor kBoardBack(255, 26, 29, 35);
const IColor kBack(255, 38, 41, 48);
const IColor kBorder(255, 96, 104, 122);
const IColor kText(255, 232, 236, 240);
const IColor kDimText(255, 150, 158, 172);
const IColor kCompressor(255, 196, 132, 52);
const IColor kCompressorDark(255, 120, 80, 32);
const IColor kReverb(255, 74, 128, 168);
const IColor kReverbDark(255, 42, 84, 116);
const IColor kKnob(255, 30, 33, 39);
const IColor kKnobRing(255, 90, 96, 108);
const IColor kPointer(255, 240, 240, 240);
const IColor kLedOn(255, 120, 230, 140);
const IColor kLedOff(255, 70, 74, 82);
const IColor kButton(255, 58, 63, 72);
const IColor kDanger(255, 190, 84, 84);
} // namespace FxBoardColors

/**
 * Callbacks that connect the pedal board to the plugin's chain storage. The
 * board only ever draws and edits a plain EffectChain description; it never
 * touches DSP runtime directly.
 */
struct FxBoardCallbacks
{
  // Apply an edited description to every path in the group. `structural` is
  // true for add/remove/reorder (runtime must be rebuilt), false for a knob or
  // footswitch tweak (parameter refresh only).
  std::function<void(const EffectChain& edited, bool structural)> commit;
  // Open a WAV IR picker for a Convolution Reverb node; call onChosen(path)
  // with the chosen path ("" = cancelled).
  std::function<void(int nodeIndex, std::function<void(const char*)> onChosen)> chooseIR;
};

// Knob metadata for one effect type.
struct FxKnobSpec
{
  const char* label;
  double minValue;
  double maxValue;
  double defaultValue;
  const char* unit;
};

inline const std::vector<FxKnobSpec>& CompressorKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"AMOUNT", 0.0, 100.0, BandCompressor::kDefaultAmountPercent, "%"},
    {"ATTACK", 0.1, 100.0, BandCompressor::kDefaultAttackMs, "ms"},
    {"RELEASE", 10.0, 2000.0, BandCompressor::kDefaultReleaseMs, "ms"},
    {"RATIO", 1.0, 20.0, BandCompressor::kDefaultRatio, ":1"},
    {"MIX", 0.0, 100.0, BandCompressor::kDefaultMixPercent, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& ReverbKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"MIX", 0.0, 100.0, 35.0, "%"},
    {"PRE-DELAY", 0.0, 250.0, 20.0, "ms"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& KnobSpecs(const EffectNode& node)
{
  return std::holds_alternative<CompressorParams>(node.params) ? CompressorKnobs() : ReverbKnobs();
}

inline const char* EffectShortName(const EffectNode& node)
{
  return std::holds_alternative<CompressorParams>(node.params) ? "COMP" : "VERB";
}

inline const char* EffectLongName(const EffectNode& node)
{
  return std::holds_alternative<CompressorParams>(node.params) ? "COMPRESSOR" : "CONVOLUTION REVERB";
}

inline double ReadKnob(const EffectNode& node, int index)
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
  return 0.0;
}

inline void WriteKnob(EffectNode& node, int index, double value)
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
}

inline void FormatKnob(WDL_String& out, double value, const FxKnobSpec& spec)
{
  if (std::strcmp(spec.unit, ":1") == 0)
    out.SetFormatted(32, "%.1f:1", value);
  else if (std::strcmp(spec.unit, "ms") == 0 && value >= 100.0)
    out.SetFormatted(32, "%.0f ms", value);
  else if (std::strcmp(spec.unit, "ms") == 0)
    out.SetFormatted(32, "%.1f ms", value);
  else if (std::strcmp(spec.unit, "%") == 0)
    out.SetFormatted(32, "%.0f%%", value);
  else
    out.SetFormatted(32, "%.1f", value);
}

/**
 * A row of guitar-pedal style enclosures, one per effect node, plus an "add"
 * slot. Knobs are drawn as pointer dials and edited by vertical drag / wheel /
 * double-click (reset). Each pedal has a footswitch (node enable), a remove
 * button and left/right reorder arrows. Convolution Reverb pedals also show
 * their IR and a LOAD button.
 *
 * Everything is drawn by this single control, so adding/removing/reordering
 * nodes never has to add or remove child controls.
 */
class FxPedalBoardControl final : public IControl
{
public:
  static constexpr int kMaxNodes = 5;

  FxPedalBoardControl(const IRECT& bounds, FxBoardCallbacks callbacks, const IText& labelText)
  : IControl(bounds)
  , mCallbacks(std::move(callbacks))
  , mText(labelText)
  {
    mSmallText = IText(8.f, EAlign::Center, FxBoardColors::kDimText);
    mValueText = IText(8.5f, EAlign::Center, FxBoardColors::kText);
    mNameText = IText(13.f, EAlign::Center, FxBoardColors::kText);
    mIconText = IText(11.f, EAlign::Center, FxBoardColors::kText);
  }

  void SetContext(const char* title, const EffectChain& initial, FxBoardCallbacks callbacks)
  {
    mTitle.Set(title);
    mView.enabled = initial.enabled;
    mView.nodes = initial.nodes;
    mCallbacks = std::move(callbacks);
    mDragKnob = -1;
    mDragPedal = -1;
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(FxBoardColors::kBoardBack, mRECT, 6.f);

    const EffectChain* chain = &mView;
    const int count = chain ? static_cast<int>(chain->nodes.size()) : 0;

    const IRECT row = SlotRow();
    const int slots = std::min(count, kMaxNodes) + 1; // + add slot
    const float gap = 8.f;
    const float pedalW = std::min(148.f, (row.W() - gap * static_cast<float>(slots - 1)) / static_cast<float>(slots));

    for (int i = 0; i < std::min(count, kMaxNodes); i++)
    {
      const IRECT pedal(row.L + static_cast<float>(i) * (pedalW + gap), row.T,
                        row.L + static_cast<float>(i) * (pedalW + gap) + pedalW, row.B);
      DrawPedal(g, pedal, chain->nodes[static_cast<size_t>(i)], i);
    }

    if (count < kMaxNodes)
    {
      const IRECT addSlot(row.L + static_cast<float>(std::min(count, kMaxNodes)) * (pedalW + gap), row.T,
                          row.L + static_cast<float>(std::min(count, kMaxNodes)) * (pedalW + gap) + pedalW, row.B);
      DrawAddSlot(g, addSlot);
    }

    // Hint line at the bottom.
    if (mTitle.GetLength() > 0)
      g.DrawText(mSmallText, mTitle.Get(), IRECT(mRECT.L, mRECT.B - 18.f, mRECT.R, mRECT.B - 2.f));
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    if (!mod.L)
      return;
    mDragPedal = -1;
    mDragKnob = -1;
    mDragStartY = y;
    mDragStartValue = 0.0;

    HitResult hit = HitTest(x, y);
    switch (hit.action)
    {
      case Hit::Knob:
      {
        const EffectChain* chain = &mView;
        if (chain && hit.pedal >= 0 && hit.pedal < static_cast<int>(chain->nodes.size()))
        {
          mDragPedal = hit.pedal;
          mDragKnob = hit.index;
          mDragStartValue = ReadKnob(chain->nodes[static_cast<size_t>(hit.pedal)], hit.index);
        }
        break;
      }
      case Hit::Footswitch: ToggleNode(hit.pedal); break;
      case Hit::Remove: RemoveNode(hit.pedal); break;
      case Hit::MoveLeft: MoveNode(hit.pedal, -1); break;
      case Hit::MoveRight: MoveNode(hit.pedal, +1); break;
      case Hit::AddCompressor: AddNode(true); break;
      case Hit::AddReverb: AddNode(false); break;
      case Hit::LoadIR: LoadIR(hit.pedal); break;
      case Hit::None: break;
    }
    SetDirty(false);
  }

  void OnMouseDrag(float x, float y, float dX, float dY, const IMouseMod& mod) override
  {
    if (mDragKnob < 0 || mDragPedal < 0 || !mCallbacks.commit)
      return;
    const EffectChain* chain = &mView;
    if (!chain || mDragPedal >= static_cast<int>(chain->nodes.size()))
      return;

    const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(mDragPedal)]);
    if (mDragKnob >= static_cast<int>(specs.size()))
      return;
    const FxKnobSpec& spec = specs[static_cast<size_t>(mDragKnob)];
    const double range = spec.maxValue - spec.minValue;
    const double delta = (-dY / 120.0) * range;
    EffectChain edited = CopyDescription(*chain);
    WriteKnob(edited.nodes[static_cast<size_t>(mDragPedal)], mDragKnob, ReadKnob(edited.nodes[static_cast<size_t>(mDragPedal)], mDragKnob) + delta);
    CommitEdit(edited, false);
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    mDragKnob = -1;
    mDragPedal = -1;
    SetDirty(false);
  }

  void OnMouseWheel(float x, float y, const IMouseMod& mod, float d) override
  {
    HitResult hit = HitTest(x, y);
    if (hit.action != Hit::Knob || !mCallbacks.commit)
      return;
    const EffectChain* chain = &mView;
    if (!chain || hit.pedal < 0 || hit.pedal >= static_cast<int>(chain->nodes.size()))
      return;
    const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(hit.pedal)]);
    if (hit.index >= static_cast<int>(specs.size()))
      return;
    const FxKnobSpec& spec = specs[static_cast<size_t>(hit.index)];
    const double step = (spec.maxValue - spec.minValue) * 0.02 * (d > 0 ? 1.0 : -1.0);
    EffectChain edited = CopyDescription(*chain);
    WriteKnob(edited.nodes[static_cast<size_t>(hit.pedal)], hit.index,
              ReadKnob(edited.nodes[static_cast<size_t>(hit.pedal)], hit.index) + step);
    CommitEdit(edited, false);
    SetDirty(false);
  }

  void OnMouseDblClick(float x, float y, const IMouseMod& mod) override
  {
    HitResult hit = HitTest(x, y);
    if (hit.action != Hit::Knob || !mCallbacks.commit)
      return;
    const EffectChain* chain = &mView;
    if (!chain || hit.pedal < 0 || hit.pedal >= static_cast<int>(chain->nodes.size()))
      return;
    const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(hit.pedal)]);
    if (hit.index >= static_cast<int>(specs.size()))
      return;
    EffectChain edited = CopyDescription(*chain);
    WriteKnob(edited.nodes[static_cast<size_t>(hit.pedal)], hit.index,
              specs[static_cast<size_t>(hit.index)].defaultValue);
    CommitEdit(edited, false);
    SetDirty(false);
  }

  void CommitEdit(const EffectChain& edited, bool structural)
  {
    mView.enabled = edited.enabled;
    mView.nodes = edited.nodes;
    if (mCallbacks.commit)
      mCallbacks.commit(edited, structural);
  }

private:
  enum class Hit
  {
    None,
    Knob,
    Footswitch,
    Remove,
    MoveLeft,
    MoveRight,
    AddCompressor,
    AddReverb,
    LoadIR
  };

  struct HitResult
  {
    Hit action = Hit::None;
    int pedal = -1;
    int index = -1;
  };

  static EffectChain CopyDescription(const EffectChain& src)
  {
    EffectChain copy;
    copy.enabled = src.enabled;
    copy.nodes = src.nodes;
    return copy;
  }

  IRECT SlotRow() const
  {
    return IRECT(mRECT.L + 8.f, mRECT.T + 8.f, mRECT.R - 8.f, mRECT.B - 24.f);
  }

  int SlotCount() const
  {
    const EffectChain* chain = &mView;
    const int count = chain ? static_cast<int>(chain->nodes.size()) : 0;
    return std::min(count, kMaxNodes) + 1;
  }

  float PedalWidth() const
  {
    const IRECT row = SlotRow();
    const int slots = SlotCount();
    return std::min(148.f, (row.W() - 8.f * static_cast<float>(slots - 1)) / static_cast<float>(slots));
  }

  IRECT PedalRect(int index) const
  {
    const IRECT row = SlotRow();
    const float w = PedalWidth();
    const float left = row.L + static_cast<float>(index) * (w + 8.f);
    return IRECT(left, row.T, left + w, row.B);
  }

  IRECT KnobRect(const IRECT& pedal, int index) const
  {
    const float cols = 2.f;
    const float pad = 6.f;
    const float cellW = (pedal.W() - pad * 2.f) / cols;
    const float cellH = 62.f;
    const float top = pedal.T + 42.f;
    const int col = index % 2;
    const int row = index / 2;
    return IRECT(pedal.L + pad + static_cast<float>(col) * cellW,
                 top + static_cast<float>(row) * cellH,
                 pedal.L + pad + static_cast<float>(col) * cellW + cellW,
                 top + static_cast<float>(row) * cellH + cellH);
  }

  IRECT FootswitchRect(const IRECT& pedal) const
  {
    return IRECT(pedal.MW() - 20.f, pedal.B - 46.f, pedal.MW() + 20.f, pedal.B - 6.f);
  }

  IRECT RemoveRect(const IRECT& pedal) const
  {
    return IRECT(pedal.R - 20.f, pedal.T + 4.f, pedal.R - 4.f, pedal.T + 20.f);
  }

  // Reorder arrows sit in the bottom-left of the enclosure, clear of the name
  // plate (top) and the footswitch (bottom-centre).
  IRECT MoveLeftRect(const IRECT& pedal) const
  {
    return IRECT(pedal.L + 6.f, pedal.B - 32.f, pedal.L + 26.f, pedal.B - 10.f);
  }

  IRECT MoveRightRect(const IRECT& pedal) const
  {
    return IRECT(pedal.L + 28.f, pedal.B - 32.f, pedal.L + 48.f, pedal.B - 10.f);
  }

  IRECT IRRect(const IRECT& pedal) const
  {
    return IRECT(pedal.L + 6.f, pedal.T + 42.f + 2.f * 62.f, pedal.R - 6.f, pedal.B - 52.f);
  }

  HitResult HitTest(float x, float y) const
  {
    HitResult result;
    const EffectChain* chain = &mView;
    const int count = chain ? std::min(static_cast<int>(chain->nodes.size()), kMaxNodes) : 0;

    for (int i = 0; i < count; i++)
    {
      const IRECT pedal = PedalRect(i);
      if (!pedal.Contains(x, y))
        continue;
      result.pedal = i;
      if (RemoveRect(pedal).Contains(x, y)) { result.action = Hit::Remove; return result; }
      if (MoveLeftRect(pedal).Contains(x, y)) { result.action = Hit::MoveLeft; return result; }
      if (MoveRightRect(pedal).Contains(x, y)) { result.action = Hit::MoveRight; return result; }
      if (FootswitchRect(pedal).Contains(x, y)) { result.action = Hit::Footswitch; return result; }
      if (std::holds_alternative<ConvolutionReverbParams>(chain->nodes[static_cast<size_t>(i)].params) &&
          IRRect(pedal).Contains(x, y)) { result.action = Hit::LoadIR; return result; }
      const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(i)]);
      for (int k = 0; k < static_cast<int>(specs.size()); k++)
      {
        if (KnobRect(pedal, k).Contains(x, y))
        {
          result.action = Hit::Knob;
          result.index = k;
          return result;
        }
      }
      return result;
    }

    if (count < kMaxNodes)
    {
      const IRECT slot = PedalRect(count);
      if (slot.Contains(x, y))
      {
        const IRECT upper(slot.L, slot.T, slot.R, slot.MH());
        const IRECT lower(slot.L, slot.MH(), slot.R, slot.B);
        if (upper.Contains(x, y)) { result.action = Hit::AddCompressor; return result; }
        if (lower.Contains(x, y)) { result.action = Hit::AddReverb; return result; }
      }
    }
    return result;
  }

  void DrawPedal(IGraphics& g, const IRECT& pedal, const EffectNode& node, int /*index*/)
  {
    const bool compressor = std::holds_alternative<CompressorParams>(node.params);
    const IColor body = compressor ? FxBoardColors::kCompressor : FxBoardColors::kReverb;
    const IColor bodyDark = compressor ? FxBoardColors::kCompressorDark : FxBoardColors::kReverbDark;

    g.FillRoundRect(body, pedal, 8.f);
    g.DrawRoundRect(bodyDark, pedal, 8.f, nullptr, 2.f);
    g.FillRoundRect(bodyDark, IRECT(pedal.L + 3.f, pedal.T + 26.f, pedal.R - 3.f, pedal.T + 28.f), 1.f);

    // Enclosure screws.
    for (float sx : {pedal.L + 7.f, pedal.R - 7.f})
      for (float sy : {pedal.T + 7.f, pedal.B - 7.f})
        g.FillCircle(bodyDark, sx, sy, 2.f, nullptr);

    // Name plate.
    g.FillRoundRect(bodyDark, IRECT(pedal.L + 22.f, pedal.T + 5.f, pedal.R - 22.f, pedal.T + 26.f), 4.f);
    g.DrawText(mNameText, EffectShortName(node),
               IRECT(pedal.L + 22.f, pedal.T + 5.f, pedal.R - 22.f, pedal.T + 23.f));

    // Remove + reorder buttons.
    g.FillRoundRect(FxBoardColors::kDanger, RemoveRect(pedal), 3.f);
    g.DrawText(mIconText, "X", RemoveRect(pedal));
    g.DrawText(mIconText, "<", MoveLeftRect(pedal));
    g.DrawText(mIconText, ">", MoveRightRect(pedal));

    // Knobs.
    const auto& specs = KnobSpecs(node);
    for (int k = 0; k < static_cast<int>(specs.size()); k++)
      DrawKnob(g, KnobRect(pedal, k), node, k, specs[static_cast<size_t>(k)]);

    // Convolution reverb IR strip.
    if (!compressor)
    {
      const auto* rp = std::get_if<ConvolutionReverbParams>(&node.params);
      const IRECT ir = IRRect(pedal);
      g.FillRoundRect(FxBoardColors::kKnob, ir, 4.f);
      WDL_String label;
      if (rp && !rp->irPath.empty())
      {
        const char* slash = std::strrchr(rp->irPath.c_str(), '/');
        const char* back = std::strrchr(rp->irPath.c_str(), '\\');
        const char* name = rp->irPath.c_str();
        if (slash || back)
          name = (slash && (!back || slash > back)) ? slash + 1 : back + 1;
        label.SetFormatted(64, "IR: %s", name);
      }
      else
        label.Set("LOAD IR (WAV)");
      g.DrawText(mSmallText, label.Get(), IRECT(ir.L + 4.f, ir.T + 2.f, ir.R - 4.f, ir.B - 2.f));
    }

    // Footswitch + LED.
    const IRECT foot = FootswitchRect(pedal);
    const float ledR = 4.f;
    g.FillCircle(node.enabled ? FxBoardColors::kLedOn : FxBoardColors::kLedOff,
                 pedal.MW(), pedal.B - 52.f, ledR, nullptr);
    g.FillCircle(FxBoardColors::kKnob, foot.MW(), foot.MH(), 15.f, nullptr);
    g.DrawCircle(FxBoardColors::kKnobRing, foot.MW(), foot.MH(), 15.f, nullptr, 2.f);
    g.DrawText(mSmallText, node.enabled ? "ON" : "OFF",
               IRECT(foot.L, foot.B - 10.f, foot.R, foot.B + 2.f));
  }

  void DrawKnob(IGraphics& g, const IRECT& cell, const EffectNode& node, int index, const FxKnobSpec& spec)
  {
    const double value = ReadKnob(node, index);
    const double norm = (spec.maxValue > spec.minValue)
                          ? std::clamp((value - spec.minValue) / (spec.maxValue - spec.minValue), 0.0, 1.0)
                          : 0.0;
    const float cx = cell.MW();
    const float cy = cell.T + 22.f;
    const float r = 17.f;

    g.FillCircle(FxBoardColors::kKnob, cx, cy, r, nullptr);
    g.DrawCircle(FxBoardColors::kKnobRing, cx, cy, r, nullptr, 2.f);

    // Pointer from -135 deg to +135 deg, drawn with explicit trig so the
    // control does not depend on the backend's arc angle convention.
    const double angle = (-135.0 + 270.0 * norm) * 3.141592653589793 / 180.0;
    const float px = cx + static_cast<float>(std::sin(angle)) * (r - 4.f);
    const float py = cy - static_cast<float>(std::cos(angle)) * (r - 4.f);
    g.DrawLine(FxBoardColors::kPointer, cx, cy, px, py, nullptr, 2.f);

    g.DrawText(mSmallText, spec.label,
               IRECT(cell.L, cy + r + 2.f, cell.R, cy + r + 14.f));
    WDL_String formatted;
    FormatKnob(formatted, value, spec);
    g.DrawText(mValueText, formatted.Get(),
               IRECT(cell.L, cy + r + 14.f, cell.R, cy + r + 27.f));
  }

  void DrawAddSlot(IGraphics& g, const IRECT& slot)
  {
    const IRECT upper(slot.L, slot.T, slot.R, slot.MH());
    const IRECT lower(slot.L, slot.MH(), slot.R, slot.B);
    g.FillRoundRect(FxBoardColors::kButton, upper, 8.f, 8.f, 0.f, 0.f);
    g.FillRoundRect(FxBoardColors::kButton, lower, 0.f, 0.f, 8.f, 8.f);
    g.DrawText(mSmallText, "+ COMP", IRECT(upper.L, upper.MH() - 10.f, upper.R, upper.MH() + 10.f));
    g.DrawText(mSmallText, "+ VERB", IRECT(lower.L, lower.MH() - 10.f, lower.R, lower.MH() + 10.f));
  }

  void ToggleNode(int index)
  {
    if (!mCallbacks.commit) return;
    const EffectChain* chain = &mView;
    if (!chain || index < 0 || index >= static_cast<int>(chain->nodes.size())) return;
    EffectChain edited = CopyDescription(*chain);
    edited.nodes[static_cast<size_t>(index)].enabled = !edited.nodes[static_cast<size_t>(index)].enabled;
    CommitEdit(edited, false);
  }

  void RemoveNode(int index)
  {
    if (!mCallbacks.commit) return;
    const EffectChain* chain = &mView;
    if (!chain || index < 0 || index >= static_cast<int>(chain->nodes.size())) return;
    EffectChain edited = CopyDescription(*chain);
    edited.nodes.erase(edited.nodes.begin() + index);
    CommitEdit(edited, true);
  }

  void MoveNode(int index, int dir)
  {
    if (!mCallbacks.commit) return;
    const EffectChain* chain = &mView;
    if (!chain || index < 0 || index >= static_cast<int>(chain->nodes.size())) return;
    const int target = index + dir;
    if (target < 0 || target >= static_cast<int>(chain->nodes.size())) return;
    EffectChain edited = CopyDescription(*chain);
    std::swap(edited.nodes[static_cast<size_t>(index)], edited.nodes[static_cast<size_t>(target)]);
    CommitEdit(edited, true);
  }

  void AddNode(bool compressor)
  {
    if (!mCallbacks.commit) return;
    const EffectChain* chain = &mView;
    if (!chain || static_cast<int>(chain->nodes.size()) >= kMaxNodes) return;
    EffectChain edited = CopyDescription(*chain);
    if (compressor)
      edited.nodes.push_back(MakeEffectNode(CompressorParams{}, true));
    else
      edited.nodes.push_back(MakeEffectNode(ConvolutionReverbParams{}, true));
    // Adding a pedal implicitly enables the chain so it is audible.
    edited.enabled = true;
    CommitEdit(edited, true);
  }

  void LoadIR(int index)
  {
    if (!mCallbacks.commit || !mCallbacks.chooseIR) return;
    const EffectChain* chain = &mView;
    if (!chain || index < 0 || index >= static_cast<int>(chain->nodes.size())) return;
    mCallbacks.chooseIR(index, [this, index](const char* path) {
      if (path == nullptr || path[0] == '\0' || !mCallbacks.commit)
        return;
      const EffectChain* chain = &mView;
      if (!chain || index < 0 || index >= static_cast<int>(chain->nodes.size()))
        return;
      EffectChain edited = CopyDescription(*chain);
      if (auto* rp = std::get_if<ConvolutionReverbParams>(&edited.nodes[static_cast<size_t>(index)].params))
      {
        rp->irPath = path;
        // Structural: the runtime ConvolutionReverbEffect must be rebuilt so the
        // newly decoded IR is applied.
        CommitEdit(edited, true);
        SetDirty(false);
      }
    });
  }

  FxBoardCallbacks mCallbacks;
  EffectChain mView; // UI-owned description; never touched by the audio thread
  WDL_String mTitle;
  IText mText;
  IText mSmallText;
  IText mValueText;
  IText mNameText;
  IText mIconText;
  int mDragKnob = -1;
  int mDragPedal = -1;
  double mDragStartY = 0.0;
  double mDragStartValue = 0.0;
};

/**
 * Compact footer tempo readout. In plugin builds it shows the DAW BPM and is
 * read-only; in standalone builds it is click-to-edit and writes the kBpm
 * parameter. Future time-based effects read the value through CurrentBpm().
 */
class BpmControl final : public IControl
{
public:
  BpmControl(const IRECT& bounds, bool editable, std::function<double()> getBpm,
             std::function<void(double)> setBpm, const IText& text)
  : IControl(bounds)
  , mEditable(editable)
  , mGetBpm(std::move(getBpm))
  , mSetBpm(std::move(setBpm))
  , mText(text)
  {
    mCaption = IText(8.f, EAlign::Center, FxBoardColors::kDimText);
  }

  // Called from OnIdle(); only repaints when the value actually changes.
  void Tick()
  {
    const double bpm = mGetBpm ? mGetBpm() : 120.0;
    if (std::fabs(bpm - mLastBpm) > 0.01)
    {
      mLastBpm = bpm;
      SetDirty(false);
    }
  }

  void Draw(IGraphics& g) override
  {
    const IBlend* blend = IsDisabled() ? &mBlend : nullptr;
    g.FillRoundRect(FxBoardColors::kButton, mRECT, 4.f, blend);
    g.DrawRoundRect(FxBoardColors::kBorder, mRECT, 4.f, blend, 1.f);

    const double bpm = mGetBpm ? mGetBpm() : 120.0;
    WDL_String value;
    value.SetFormatted(24, "%.0f", std::clamp(bpm, 20.0, 300.0));
    g.DrawText(mText, value.Get(),
               IRECT(mRECT.L + 30.f, mRECT.T + 1.f, mRECT.R - 2.f, mRECT.B - 1.f), blend);
    g.DrawText(mCaption, "BPM", IRECT(mRECT.L + 2.f, mRECT.T + 1.f, mRECT.L + 30.f, mRECT.B - 1.f), blend);

    if (mEditable)
      g.DrawText(mCaption, "EDIT", IRECT(mRECT.L, mRECT.B - 11.f, mRECT.R, mRECT.B - 1.f), blend);
    else
      g.DrawText(mCaption, "HOST", IRECT(mRECT.L, mRECT.B - 11.f, mRECT.R, mRECT.B - 1.f), blend);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressed = mod.L && mEditable && !IsDisabled() && mRECT.Contains(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressed)
      return;
    mPressed = false;
    if (!mEditable || !mRECT.Contains(x, y) || IsDisabled())
      return;
    if (IGraphics* pGraphics = GetUI())
    {
      WDL_String current;
      current.SetFormatted(24, "%.0f", mGetBpm ? mGetBpm() : 120.0);
      const IText entryText = mText.WithTEColors(FxBoardColors::kBack, FxBoardColors::kText);
      pGraphics->CreateTextEntry(*this, entryText, mRECT, current.Get());
    }
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressed = false;
  }

  void OnTextEntryCompletion(const char* str, int valIdx) override
  {
    const double parsed = std::atof(str != nullptr ? str : "");
    const double bpm = std::clamp(parsed > 0.0 ? parsed : 120.0, 20.0, 300.0);
    if (mSetBpm)
      mSetBpm(bpm);
    SetDirty(false);
  }

private:
  bool mEditable = false;
  std::function<double()> mGetBpm;
  std::function<void(double)> mSetBpm;
  IText mText;
  IText mCaption;
  double mLastBpm = -1.0;
  bool mPressed = false;
};
