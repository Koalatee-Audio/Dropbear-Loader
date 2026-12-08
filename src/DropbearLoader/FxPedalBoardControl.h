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
#include "IconsFontaudio.h"
#include "IconsFontRemix.h"
#include "UiFont.h"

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
const IColor kCompressor(255, 56, 42, 28);
const IColor kCompressorDark(255, 36, 27, 18);
const IColor kCompressorAccent(255, 224, 158, 70);
const IColor kReverb(255, 28, 42, 56);
const IColor kReverbDark(255, 17, 27, 38);
const IColor kReverbAccent(255, 96, 168, 220);
const IColor kDelay(255, 30, 46, 34);
const IColor kDelayDark(255, 18, 30, 22);
const IColor kDelayAccent(255, 110, 210, 150);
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
  // Open the ADD EFFECT picker; front=true inserts at the front, false appends.
  // The board itself no longer draws a menu - it is a separate modal popup.
  std::function<void(bool front)> openAddEffect;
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

inline const std::vector<FxKnobSpec>& BasicReverbKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"MODE", 0.0, 2.0, 1.0, "revmode"},
    {"REVERB", 0.0, 100.0, 35.0, "%"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& DigitalDelayKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"MIX", 0.0, 100.0, 50.0, "%"},
    {"FEEDBACK", 0.0, 95.0, 35.0, "%"},
    {"TIME", 1.0, 3000.0, 375.0, "ms"},
  };
  return specs;
}

inline const std::vector<FxKnobSpec>& TempoDigitalDelayKnobs()
{
  static const std::vector<FxKnobSpec> specs = {
    {"MIX", 0.0, 100.0, 50.0, "%"},
    {"FEEDBACK", 0.0, 95.0, 35.0, "%"},
    // TIME replaced by subdivision selector in UI
    {"SUBDIV", 0.0, 4.0, 1.0, "sub"},
  };
  return specs;
}

/**
 * One selectable entry in the pedal-board add menu. Display name and category
 * come from the effect classes themselves, so adding an effect only needs a
 * descriptor here plus the usual EffectChain/StateFormat cases.
 */
struct FxEffectDescriptor
{
  const char* name;
  EffectCategory category;
  std::function<EffectNode()> makeNode;
};

inline const std::vector<FxEffectDescriptor>& AvailableEffects()
{
  static const std::vector<FxEffectDescriptor> effects = {
    { CompressorEffect::DisplayName, CompressorEffect::Category,
      []() { return MakeEffectNode(CompressorParams{}, true); } },
    { DigitalDelayEffect::DisplayName, DigitalDelayEffect::Category,
      []() { return MakeEffectNode(DigitalDelayParams{}, true); } },
    { TempoDigitalDelayEffect::DisplayName, TempoDigitalDelayEffect::Category,
      []() { return MakeEffectNode(TempoDigitalDelayParams{}, true); } },
    { BasicReverbEffect::DisplayName, BasicReverbEffect::Category,
      []() { return MakeEffectNode(BasicReverbParams{}, true); } },
    { ConvolutionReverbEffect::DisplayName, ConvolutionReverbEffect::Category,
      []() { return MakeEffectNode(ConvolutionReverbParams{}, true); } },
  };
  return effects;
}

inline const std::vector<FxKnobSpec>& KnobSpecs(const EffectNode& node)
{
  if (std::holds_alternative<CompressorParams>(node.params)) return CompressorKnobs();
  if (std::holds_alternative<ConvolutionReverbParams>(node.params)) return ReverbKnobs();
  if (std::holds_alternative<DigitalDelayParams>(node.params)) return DigitalDelayKnobs();
  if (std::holds_alternative<TempoDigitalDelayParams>(node.params)) return TempoDigitalDelayKnobs();
  return BasicReverbKnobs();
}

inline const char* EffectShortName(const EffectNode& node)
{
  if (std::holds_alternative<CompressorParams>(node.params)) return "COMP";
  if (std::holds_alternative<ConvolutionReverbParams>(node.params)) return "IRVB";
  if (std::holds_alternative<DigitalDelayParams>(node.params)) return "DLY";
  if (std::holds_alternative<TempoDigitalDelayParams>(node.params)) return "TDLY";
  return "RVRB";
}

inline const char* EffectLongName(const EffectNode& node)
{
  if (std::holds_alternative<CompressorParams>(node.params)) return "COMPRESSOR";
  if (std::holds_alternative<ConvolutionReverbParams>(node.params)) return "IR REVERB";
  if (std::holds_alternative<DigitalDelayParams>(node.params)) return "DIGITAL DELAY";
  if (std::holds_alternative<TempoDigitalDelayParams>(node.params)) return "TEMPO DIGITAL DELAY";
  return "REVERB";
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
      case 0: brp->mode = static_cast<BasicReverbMode>(std::clamp(static_cast<int>(std::lround(value)), 0, 2)); break;
      case 1: brp->reverb = value / 100.0; break;
    }
  }
}

inline void FormatKnob(WDL_String& out, double value, const FxKnobSpec& spec)
{
  if (std::strcmp(spec.unit, "sub") == 0)
  {
    const int si = std::clamp(static_cast<int>(std::lround(value)), 0, 4);
    out.Set(DelaySubdivisionLabel(static_cast<DelaySubdivision>(si)));
    return;
  }
  if (std::strcmp(spec.unit, "revmode") == 0)
  {
    const int mi = std::clamp(static_cast<int>(std::lround(value)), 0, 2);
    out.Set(BasicReverbModeLabel(static_cast<BasicReverbMode>(mi)));
    return;
  }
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
 * double-click (reset). Each pedal has a footswitch (node enable), a trash icon
 * in its top-right corner and bare left/right caret icons inside its side edges
 * for reordering. Convolution Reverb pedals also show their IR and a LOAD
 * button.
 *
 * Everything is drawn by this single control, so adding/removing/reordering
 * nodes never has to add or remove child controls.
 */
class FxPedalBoardControl final : public IControl
{
public:
  static constexpr int kMaxNodes = 99; // effectively unbounded; scrolls horizontally
  // Shared pedal geometry so drawing and hit-testing never drift apart.
  static constexpr float kKnobTop = 38.f;
  static constexpr float kKnobCellH = 58.f;
  static constexpr float kKnobRadius = 13.f;
  static constexpr float kKnobPad = 6.f;

  FxPedalBoardControl(const IRECT& bounds, FxBoardCallbacks callbacks, const IText& labelText)
  : IControl(bounds)
  , mCallbacks(std::move(callbacks))
  , mText(labelText)
  {
    // Sizes follow the shared UiFont scale (small-control variant), so pedal
    // text matches the rest of the editor instead of using ad-hoc sizes.
    mSmallText = IText(UiFont::kSmallLabel, EAlign::Center, FxBoardColors::kDimText);
    mValueText = IText(UiFont::kSmallValue, EAlign::Center, FxBoardColors::kText);
    mNameText = IText(UiFont::kValue, EAlign::Center, FxBoardColors::kText);
    mIconText = IText(UiFont::kIcon, EAlign::Center, FxBoardColors::kText);
    mArrowText = IText(UiFont::kIcon, IColor(255, 236, 238, 242), "Fontaudio", EAlign::Center, EVAlign::Middle);
    mTrashText = IText(UiFont::kIcon, IColor(255, 236, 238, 242), "RemixIcon", EAlign::Center, EVAlign::Middle);
  }

  void SetContext(const char* title, const EffectChain& initial, FxBoardCallbacks callbacks)
  {
    mTitle.Set(title);
    mView.enabled = initial.enabled;
    mView.nodes = initial.nodes;
    mView.outputGainDb = initial.outputGainDb;
    mCallbacks = std::move(callbacks);
    mDragKnob = -1;
    mDragPedal = -1;
    SetDirty(false);
  }

  /** UI-owned description, safe to read from the UI thread. */
  const EffectChain& View() const { return mView; }

  /** Keep the board's description in sync with a gain set outside the board. */
  void SetOutputGain(double db) { mView.outputGainDb = db; SetDirty(false); }

  /** Adds a pedal chosen in the picker; front inserts at the chain start. */
  void AddEffect(const FxEffectDescriptor& effect, bool front)
  {
    AddNode(effect, front);
  }

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(FxBoardColors::kBoardBack, mRECT, 6.f);

    const EffectChain* chain = &mView;
    const int count = chain ? static_cast<int>(chain->nodes.size()) : 0;

    const IRECT row = SlotRow();
    const float gap = 8.f;
    const float pedalW = std::min(148.f, (row.W() - gap) / 2.f);
    const float itemW = pedalW + gap;
    const int frontSlots = (count > 0 && count < kMaxNodes) ? 1 : 0;
    const int endSlots = (count < kMaxNodes) ? 1 : 0;
    const int totalSlots = count + frontSlots + endSlots;
    const float contentW = totalSlots > 0 ? (static_cast<float>(totalSlots) * itemW - gap) : 0.f;
    const float maxScroll = std::max(0.f, contentW - row.W());
    mScrollX = std::clamp(mScrollX, 0.f, maxScroll);

    const IRECT drawClip(row.L, row.T, row.R, std::min(mRECT.B - 2.f, row.B + 2.f));
    g.PathClipRegion(drawClip);
    float x = -mScrollX;
    if (frontSlots > 0)
    {
      const IRECT addFrontScreen(row.L + x, row.T, row.L + x + pedalW, row.B);
      DrawAddSlot(g, addFrontScreen, true);
      x += itemW;
    }
    for (int i = 0; i < count; i++)
    {
      const IRECT pedalScreen(row.L + x, row.T, row.L + x + pedalW, row.B);
      DrawPedal(g, pedalScreen, chain->nodes[static_cast<size_t>(i)], i);
      x += itemW;
    }
    if (endSlots > 0)
    {
      const IRECT addEndScreen(row.L + x, row.T, row.L + x + pedalW, row.B);
      DrawAddSlot(g, addEndScreen, false);
    }
    g.PathClipRegion();
    // Scroll indicators
    if (mScrollX > 0.5f)
      g.FillRoundRect(IColor(180, 0, 0, 0), IRECT(row.L + 1.f, row.T + 1.f, row.L + 12.f, row.B - 1.f), 2.f);
    if (maxScroll > 0.5f && mScrollX < maxScroll - 0.5f)
      g.FillRoundRect(IColor(180, 0, 0, 0), IRECT(row.R - 12.f, row.T + 1.f, row.R - 1.f, row.B - 1.f), 2.f);
    // Horizontal scrollbar (always visible)
    {
      const float sbH = 6.f;
      const float sbY = mRECT.B - 14.f;
      const IRECT track(row.L, sbY, row.R, sbY + sbH);
      g.FillRoundRect(IColor(80, 255, 255, 255), track, 3.f);
      const float thumbW = maxScroll > 0.5f ? std::max(24.f, row.W() * (row.W() / (row.W() + maxScroll))) : track.W();
      const float thumbX = maxScroll > 0.5f ? (track.L + (track.W() - thumbW) * (mScrollX / maxScroll)) : track.L;
      const IColor thumbCol = (maxScroll > 0.5f) ? IColor(220, 255, 255, 255) : IColor(120, 200, 200, 200);
      g.FillRoundRect(thumbCol, IRECT(thumbX, sbY, thumbX + thumbW, sbY + sbH), 3.f);
    }
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    if (!mod.L)
      return;
    mDragPedal = -1;
    mDragKnob = -1;
    mDragStartY = y;
    mDragStartValue = 0.0;
    mScrollDrag = false;

    const EffectChain* chain = &mView;
    const int count = chain ? static_cast<int>(chain->nodes.size()) : 0;
    const IRECT row = SlotRow();
    const float gap = 8.f;
    const float pedalW = std::min(148.f, (row.W() - gap) / 2.f);
    const float itemW = pedalW + gap;
    const int frontSlots = (count > 0 && count < kMaxNodes) ? 1 : 0;
    const int endSlots = (count < kMaxNodes) ? 1 : 0;
    const int totalSlots = count + frontSlots + endSlots;
    const float contentW = totalSlots > 0 ? (static_cast<float>(totalSlots) * itemW - gap) : 0.f;
    const float maxScroll = std::max(0.f, contentW - row.W());
    const float sbH = 6.f;
    const float sbY = mRECT.B - 14.f;
    const IRECT track(row.L, sbY, row.R, sbY + sbH);
    if (track.Contains(x, y) && maxScroll > 0.5f)
    {
      const float thumbW = std::max(24.f, row.W() * (row.W() / (row.W() + maxScroll)));
      const float thumbX = track.L + (track.W() - thumbW) * (mScrollX / maxScroll);
      const IRECT thumbRect(thumbX, sbY, thumbX + thumbW, sbY + sbH);
      if (thumbRect.Contains(x, y))
      {
        mScrollDrag = true;
        mScrollDragOffsetX = x - thumbX;
      }
      else
      {
        const float t = std::clamp((x - track.L - thumbW * 0.5f) / (track.W() - thumbW), 0.f, 1.f);
        mScrollX = t * maxScroll;
        mScrollDrag = true;
        mScrollDragOffsetX = thumbW * 0.5f;
      }
      SetDirty(false);
      return;
    }

    HitResult hit = HitTest(x, y);
    switch (hit.action)
    {
      case Hit::Knob:
      {
        if (chain && hit.pedal >= 0 && hit.pedal < static_cast<int>(chain->nodes.size()))
        {
          const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(hit.pedal)]);
          if (hit.index >= 0 && hit.index < static_cast<int>(specs.size()) &&
              std::strcmp(specs[static_cast<size_t>(hit.index)].unit, "sub") == 0)
          {
            const double cur = ReadKnob(chain->nodes[static_cast<size_t>(hit.pedal)], hit.index);
            const int next = (static_cast<int>(std::lround(cur)) >= 4) ? 0 : (static_cast<int>(std::lround(cur)) + 1);
            EffectChain edited = CopyDescription(*chain);
            WriteKnob(edited.nodes[static_cast<size_t>(hit.pedal)], hit.index, static_cast<double>(next));
            CommitEdit(edited, false);
            SetDirty(false);
          }
          else
          {
            mDragPedal = hit.pedal;
            mDragKnob = hit.index;
            mDragStartValue = ReadKnob(chain->nodes[static_cast<size_t>(hit.pedal)], hit.index);
          }
        }
        break;
      }
      case Hit::ReverbModePrev:
      case Hit::ReverbModeNext:
      {
        if (chain && hit.pedal >= 0 && hit.pedal < static_cast<int>(chain->nodes.size()) && hit.index >= 0)
        {
          const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(hit.pedal)]);
          if (hit.index < static_cast<int>(specs.size()))
          {
            const FxKnobSpec& spec = specs[static_cast<size_t>(hit.index)];
            const double cur = ReadKnob(chain->nodes[static_cast<size_t>(hit.pedal)], hit.index);
            int curi = static_cast<int>(std::lround(cur));
            const int imin = static_cast<int>(std::lround(spec.minValue));
            const int imax = static_cast<int>(std::lround(spec.maxValue));
            int nexti = curi;
            if (hit.action == Hit::ReverbModePrev) nexti = (curi <= imin) ? imax : (curi - 1);
            else nexti = (curi >= imax) ? imin : (curi + 1);
            EffectChain edited = CopyDescription(*chain);
            WriteKnob(edited.nodes[static_cast<size_t>(hit.pedal)], hit.index, static_cast<double>(nexti));
            CommitEdit(edited, false);
            SetDirty(false);
          }
        }
        break;
      }
      case Hit::KnobEdit:
      {
        if (chain && hit.pedal >= 0 && hit.pedal < static_cast<int>(chain->nodes.size()) && mCallbacks.commit)
        {
          OpenKnobTextEntry(hit.pedal, hit.index);
        }
        break;
      }
      case Hit::Footswitch: ToggleNode(hit.pedal); break;
      case Hit::Remove: RemoveNode(hit.pedal); break;
      case Hit::MoveLeft: MoveNode(hit.pedal, -1); break;
      case Hit::MoveRight: MoveNode(hit.pedal, +1); break;
      case Hit::AddFront:
        if (mCallbacks.openAddEffect) mCallbacks.openAddEffect(true);
        break;
      case Hit::AddEnd:
        if (mCallbacks.openAddEffect) mCallbacks.openAddEffect(false);
        break;
      case Hit::LoadIR: LoadIR(hit.pedal); break;
      case Hit::None: break;
    }
    SetDirty(false);
  }

  void OnMouseDrag(float x, float y, float dX, float dY, const IMouseMod& mod) override
  {
    if (mScrollDrag)
    {
      const EffectChain* chain = &mView;
      const int count = chain ? static_cast<int>(chain->nodes.size()) : 0;
      const IRECT row = SlotRow();
      const float gap = 8.f;
      const float pedalW = std::min(148.f, (row.W() - gap) / 2.f);
      const float itemW = pedalW + gap;
      const int frontSlots = (count > 0 && count < kMaxNodes) ? 1 : 0;
      const int endSlots = (count < kMaxNodes) ? 1 : 0;
      const int totalSlots = count + frontSlots + endSlots;
      const float contentW = totalSlots > 0 ? (static_cast<float>(totalSlots) * itemW - gap) : 0.f;
      const float maxScroll = std::max(0.f, contentW - row.W());
      if (maxScroll > 0.5f)
      {
        const float sbY = mRECT.B - 14.f;
        const IRECT track(row.L, sbY, row.R, sbY + 6.f);
        const float thumbW = std::max(24.f, row.W() * (row.W() / (row.W() + maxScroll)));
        const float thumbLeft = x - mScrollDragOffsetX;
        const float t = std::clamp((thumbLeft - track.L) / (track.W() - thumbW), 0.f, 1.f);
        mScrollX = t * maxScroll;
        SetDirty(false);
      }
      return;
    }
    if (mDragKnob < 0 || mDragPedal < 0 || !mCallbacks.commit)
      return;
    const EffectChain* chain = &mView;
    if (!chain || mDragPedal >= static_cast<int>(chain->nodes.size()))
      return;

    const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(mDragPedal)]);
    if (mDragKnob >= static_cast<int>(specs.size()))
      return;
    const FxKnobSpec& spec = specs[static_cast<size_t>(mDragKnob)];
    double cur = ReadKnob(chain->nodes[static_cast<size_t>(mDragPedal)], mDragKnob);
    double nv = cur;
    if (std::strcmp(spec.unit, "sub") == 0)
    {
      const int steps = static_cast<int>(std::lround((-dY) / 24.0));
      if (steps != 0)
        nv = static_cast<double>(std::clamp(static_cast<int>(std::lround(cur)) + steps, static_cast<int>(spec.minValue), static_cast<int>(spec.maxValue)));
    }
    else
    {
      const double range = spec.maxValue - spec.minValue;
      const double delta = (-dY / 120.0) * range;
      nv = cur + delta;
    }
    if (std::fabs(nv - cur) > 1e-9)
    {
      EffectChain edited = CopyDescription(*chain);
      WriteKnob(edited.nodes[static_cast<size_t>(mDragPedal)], mDragKnob, nv);
      CommitEdit(edited, false);
      SetDirty(false);
    }
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    mDragKnob = -1;
    mDragPedal = -1;
    mScrollDrag = false;
    SetDirty(false);
  }

  void OnMouseWheel(float x, float y, const IMouseMod& mod, float d) override
  {
    // Scroll horizontally if over board
    if (mRECT.Contains(x, y))
    {
      mScrollX -= d * 30.f;
      SetDirty(false);
    }
    HitResult hit = HitTest(x, y);
    if ((hit.action != Hit::Knob && hit.action != Hit::KnobEdit) || !mCallbacks.commit)
      return;
    const EffectChain* chain = &mView;
    if (!chain || hit.pedal < 0 || hit.pedal >= static_cast<int>(chain->nodes.size()))
      return;
    const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(hit.pedal)]);
    if (hit.index >= static_cast<int>(specs.size()))
      return;
    const FxKnobSpec& spec = specs[static_cast<size_t>(hit.index)];
    double curv = ReadKnob(chain->nodes[static_cast<size_t>(hit.pedal)], hit.index);
    double nv = curv;
    if (std::strcmp(spec.unit, "sub") == 0)
    {
      const int step = (d > 0 ? 1 : -1);
      nv = static_cast<double>(std::clamp(static_cast<int>(std::lround(curv)) + step, static_cast<int>(spec.minValue), static_cast<int>(spec.maxValue)));
    }
    else
    {
      const double step = (spec.maxValue - spec.minValue) * 0.02 * (d > 0 ? 1.0 : -1.0);
      nv = curv + step;
    }
    if (std::fabs(nv - curv) > 1e-9)
    {
      EffectChain edited = CopyDescription(*chain);
      WriteKnob(edited.nodes[static_cast<size_t>(hit.pedal)], hit.index, nv);
      CommitEdit(edited, false);
      SetDirty(false);
    }
  }

  void OnMouseDblClick(float x, float y, const IMouseMod& mod) override
  {
    HitResult hit = HitTest(x, y);
    if ((hit.action != Hit::Knob && hit.action != Hit::KnobEdit) || !mCallbacks.commit)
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
    mView.outputGainDb = edited.outputGainDb;
    if (mCallbacks.commit)
      mCallbacks.commit(edited, structural);
  }

private:
  enum class Hit
  {
    None,
    Knob,
    KnobEdit,
    Footswitch,
    Remove,
    MoveLeft,
    MoveRight,
    AddFront,
    AddEnd,
    LoadIR,
    ReverbModePrev,
    ReverbModeNext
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
    copy.outputGainDb = src.outputGainDb;
    return copy;
  }

  IRECT SlotRow() const
  {
    // All controls now live inside the pedal; centre the pedal body in the
    // space above the scrollbar.
    constexpr float kTopInset = 8.f;
    constexpr float kScrollZone = 30.f;
    const float availableH = mRECT.H() - kTopInset - kScrollZone;
    const float pedalH = std::clamp(availableH, 160.f, 270.f);
    const float top = mRECT.T + kTopInset + (availableH - pedalH) * 0.5f;
    return IRECT(mRECT.L + 8.f, top, mRECT.R - 8.f, top + pedalH);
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
    const float cellW = (pedal.W() - kKnobPad * 2.f) / cols;
    const int col = index % 2;
    const int row = index / 2;
    return IRECT(pedal.L + kKnobPad + static_cast<float>(col) * cellW,
                 pedal.T + kKnobTop + static_cast<float>(row) * kKnobCellH,
                 pedal.L + kKnobPad + static_cast<float>(col) * cellW + cellW,
                 pedal.T + kKnobTop + static_cast<float>(row) * kKnobCellH + kKnobCellH);
  }

  IRECT FootswitchRect(const IRECT& pedal) const
  {
    return IRECT(pedal.MW() - 20.f, pedal.B - 38.f, pedal.MW() + 20.f, pedal.B - 2.f);
  }



  // Position/remove controls live inside the pedal as plain clickable icons.
  // Left/right carets sit at the vertical centre of the side edges; the trash
  // icon sits in the top-right corner.
  IRECT MoveLeftRect(const IRECT& pedal) const
  {
    return IRECT(pedal.L + 1.f, pedal.MH() - 15.f, pedal.L + 21.f, pedal.MH() + 15.f);
  }

  IRECT MoveRightRect(const IRECT& pedal) const
  {
    return IRECT(pedal.R - 21.f, pedal.MH() - 15.f, pedal.R - 1.f, pedal.MH() + 15.f);
  }

  IRECT RemoveRect(const IRECT& pedal) const
  {
    return IRECT(pedal.R - 22.f, pedal.T + 2.f, pedal.R - 2.f, pedal.T + 22.f);
  }

  IRECT IRRect(const IRECT& pedal) const
  {
    return IRECT(pedal.L + 6.f, pedal.T + kKnobTop + 2.f * kKnobCellH + 4.f, pedal.R - 6.f, pedal.B - 52.f);
  }

  HitResult HitTest(float x, float y) const
  {
    HitResult result;
    const EffectChain* chain = &mView;
    const int count = chain ? static_cast<int>(chain->nodes.size()) : 0;
    const IRECT row = SlotRow();
    const float gap = 8.f;
    const float pedalW = std::min(148.f, (row.W() - gap) / 2.f);
    const float itemW = pedalW + gap;
    const int frontSlots = (count > 0 && count < kMaxNodes) ? 1 : 0;
    const float lx = (x - row.L) + mScrollX;
    const float ly = (y - row.T);

    // check front add slot (in local coords)
    if (frontSlots > 0)
    {
      const IRECT addFrontLocal(0.f, 0.f, pedalW, row.H());
      if (addFrontLocal.Contains(lx, ly))
      {
        result.action = Hit::AddFront;
        return result;
      }
    }
    for (int i = 0; i < count; i++)
    {
      const float px = (frontSlots > 0 ? itemW : 0.f) + static_cast<float>(i) * itemW;
      const IRECT pedalLocal(px, 0.f, px + pedalW, row.H());
      if (!pedalLocal.Contains(lx, ly))
        continue;
      result.pedal = i;
      // pedal internals: test in local coords (same space as drawing)
      const IRECT pl = pedalLocal;
      // In-pedal icon controls take precedence over knobs.
      if (MoveLeftRect(pl).Contains(lx, ly)) { result.action = Hit::MoveLeft; return result; }
      if (MoveRightRect(pl).Contains(lx, ly)) { result.action = Hit::MoveRight; return result; }
      if (RemoveRect(pl).Contains(lx, ly)) { result.action = Hit::Remove; return result; }
      const IRECT foot(pl.MW() - 20.f, pl.B - 38.f, pl.MW() + 20.f, pl.B - 2.f);
      if (foot.Contains(lx, ly)) { result.action = Hit::Footswitch; return result; }
      if (std::holds_alternative<ConvolutionReverbParams>(chain->nodes[static_cast<size_t>(i)].params))
      {
        const IRECT ir(pl.L + 6.f, pl.T + kKnobTop + 2.f * kKnobCellH + 4.f, pl.R - 6.f, pl.B - 52.f);
        if (ir.Contains(lx, ly)) { result.action = Hit::LoadIR; return result; }
      }
      const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(i)]);
      if (std::holds_alternative<BasicReverbParams>(chain->nodes[static_cast<size_t>(i)].params))
      {
        // Reverb knob row (top)
        const IRECT revCell(pl.L + 22.f, pl.T + 38.f, pl.R - 22.f, pl.T + 118.f);
        if (revCell.Contains(lx, ly) && specs.size() > 1)
        {
          const float cy = revCell.T + 15.f * 1.6f;
          const float r = kKnobRadius * 1.6f;
          const IRECT valRect(revCell.L, cy + r + 16.f, revCell.R, cy + r + 31.f);
          if (valRect.Contains(lx, ly)) { result.action = Hit::KnobEdit; result.index = 1; return result; }
          result.action = Hit::Knob; result.index = 1; return result;
        }
        // Mode row (bottom)
        const IRECT modeCell(pl.L + 8.f, pl.T + 124.f, pl.R - 8.f, pl.T + 170.f);
        if (modeCell.Contains(lx, ly) && specs.size() > 0)
        {
          const IRECT strip(modeCell.L + 4.f, modeCell.T + 6.f, modeCell.R - 4.f, modeCell.T + 44.f);
          const IRECT leftBtn(strip.L, strip.T, strip.L + 26.f, strip.B);
          const IRECT rightBtn(strip.R - 26.f, strip.T, strip.R, strip.B);
          if (leftBtn.Contains(lx, ly)) { result.action = Hit::ReverbModePrev; result.index = 0; return result; }
          if (rightBtn.Contains(lx, ly)) { result.action = Hit::ReverbModeNext; result.index = 0; return result; }
          return result;
        }
      }
      else if (std::holds_alternative<TempoDigitalDelayParams>(chain->nodes[static_cast<size_t>(i)].params))
      {
        // top two knobs
        if (specs.size() >= 2)
        {
          const float cols = 2.f, cellW = (pl.W() - kKnobPad * 2.f) / cols;
          for (int k = 0; k < 2 && k < static_cast<int>(specs.size()); k++)
          {
            const int col = k % 2;
            const IRECT kc(pl.L + kKnobPad + static_cast<float>(col) * cellW, pl.T + kKnobTop,
                           pl.L + kKnobPad + static_cast<float>(col + 1) * cellW, pl.T + kKnobTop + kKnobCellH);
            if (kc.Contains(lx, ly))
            {
              const float cy = kc.T + 15.f;
              const float r = kKnobRadius;
              const IRECT valRect(kc.L, cy + r + 16.f, kc.R, cy + r + 31.f);
              if (valRect.Contains(lx, ly)) { result.action = Hit::KnobEdit; result.index = k; return result; }
              result.action = Hit::Knob; result.index = k; return result;
            }
          }
        }
        if (specs.size() > 2)
        {
          const IRECT subCell(pl.L + 8.f, pl.T + kKnobTop + kKnobCellH + 6.f, pl.R - 8.f, pl.T + kKnobTop + kKnobCellH + 46.f);
          if (subCell.Contains(lx, ly))
          {
            const IRECT strip(subCell.L + 4.f, subCell.T + 6.f, subCell.R - 4.f, subCell.T + 44.f);
            const IRECT leftBtn(strip.L, strip.T, strip.L + 26.f, strip.B);
            const IRECT rightBtn(strip.R - 26.f, strip.T, strip.R, strip.B);
            if (leftBtn.Contains(lx, ly)) { result.action = Hit::ReverbModePrev; result.index = 2; return result; }
            if (rightBtn.Contains(lx, ly)) { result.action = Hit::ReverbModeNext; result.index = 2; return result; }
            return result;
          }
        }
      }
      else
      {
        for (int k = 0; k < static_cast<int>(specs.size()); k++)
        {
          const float cols = 2.f, cellW = (pl.W() - kKnobPad * 2.f) / cols;
          const int col = k % 2, rowk = k / 2;
          const IRECT kc(pl.L + kKnobPad + static_cast<float>(col) * cellW,
                         pl.T + kKnobTop + static_cast<float>(rowk) * kKnobCellH,
                         pl.L + kKnobPad + static_cast<float>(col) * cellW + cellW,
                         pl.T + kKnobTop + static_cast<float>(rowk) * kKnobCellH + kKnobCellH);
          if (kc.Contains(lx, ly))
          {
            if (std::strcmp(specs[static_cast<size_t>(k)].unit, "revmode") == 0 || std::strcmp(specs[static_cast<size_t>(k)].unit, "sub") == 0)
            {
              const IRECT strip(kc.L + 4.f, kc.T + 6.f, kc.R - 4.f, kc.T + 44.f);
              const IRECT leftBtn(strip.L, strip.T, strip.L + 24.f, strip.B);
              const IRECT rightBtn(strip.R - 24.f, strip.T, strip.R, strip.B);
              if (leftBtn.Contains(lx, ly)) { result.action = Hit::ReverbModePrev; result.index = k; return result; }
              if (rightBtn.Contains(lx, ly)) { result.action = Hit::ReverbModeNext; result.index = k; return result; }
              return result;
            }
            const float cy = kc.T + 15.f;
            const float r = kKnobRadius;
            const IRECT valRect(kc.L, cy + r + 16.f, kc.R, cy + r + 31.f);
            if (valRect.Contains(lx, ly))
            {
              result.action = Hit::KnobEdit;
              result.index = k;
              return result;
            }
            result.action = Hit::Knob;
            result.index = k;
            return result;
          }
        }
      }
      return result;
    }
    // end add slot
    if (count < kMaxNodes)
    {
      const float ex = (frontSlots > 0 ? itemW : 0.f) + static_cast<float>(count) * itemW;
      const IRECT addEndLocal(ex, 0.f, ex + pedalW, row.H());
      if (addEndLocal.Contains(lx, ly))
      {
        result.action = Hit::AddEnd;
        return result;
      }
    }
    return result;
  }

  void DrawPedal(IGraphics& g, const IRECT& pedal, const EffectNode& node, int /*index*/)
  {
    const bool compressor = std::holds_alternative<CompressorParams>(node.params);
    const bool isReverb = std::holds_alternative<ConvolutionReverbParams>(node.params);
    const bool isAnyReverb = isReverb || std::holds_alternative<BasicReverbParams>(node.params);
    IColor body = FxBoardColors::kDelay;
    IColor bodyDark = FxBoardColors::kDelayDark;
    IColor accent = FxBoardColors::kDelayAccent;
    if (compressor)
    {
      body = FxBoardColors::kCompressor;
      bodyDark = FxBoardColors::kCompressorDark;
      accent = FxBoardColors::kCompressorAccent;
    }
    else if (isAnyReverb)
    {
      body = FxBoardColors::kReverb;
      bodyDark = FxBoardColors::kReverbDark;
      accent = FxBoardColors::kReverbAccent;
    }

    g.FillRoundRect(body, pedal, 8.f);
    g.DrawRoundRect(bodyDark, pedal, 8.f, nullptr, 2.f);

    // Enclosure screws.
    for (float sx : {pedal.L + 7.f, pedal.R - 7.f})
      for (float sy : {pedal.T + 20.f, pedal.B - 7.f})
        g.FillCircle(bodyDark, sx, sy, 2.f, nullptr);

    // Name, drawn larger and directly on the body.
    g.DrawText(mNameText, EffectShortName(node),
               IRECT(pedal.L + 10.f, pedal.T + 16.f, pedal.R - 10.f, pedal.T + 36.f));

    // Knobs/layout
    const auto& specs = KnobSpecs(node);
    if (std::holds_alternative<BasicReverbParams>(node.params))
    {
      // Row 1: REVERB knob centered, larger (top)
      const IRECT revCell(pedal.L + 22.f, pedal.T + 38.f, pedal.R - 22.f, pedal.T + 118.f);
      if (specs.size() > 1) DrawKnob(g, revCell, node, 1, specs[1], 1.6f);
      // Row 2: MODE split (full width, below)
      const IRECT modeCell(pedal.L + 8.f, pedal.T + 124.f, pedal.R - 8.f, pedal.T + 170.f);
      if (specs.size() > 0) DrawKnob(g, modeCell, node, 0, specs[0], 1.0f);
    }
    else if (std::holds_alternative<TempoDigitalDelayParams>(node.params))
    {
      // LEVEL, FEEDBACK as knobs on top row(s), SUBDIV full width below
      if (specs.size() >= 2)
      {
        const float cols = 2.f, cellW = (pedal.W() - kKnobPad * 2.f) / cols;
        for (int k = 0; k < 2 && k < static_cast<int>(specs.size()); k++)
        {
          const int col = k % 2;
          const IRECT kc(pedal.L + kKnobPad + static_cast<float>(col) * cellW, pedal.T + kKnobTop,
                         pedal.L + kKnobPad + static_cast<float>(col + 1) * cellW, pedal.T + kKnobTop + kKnobCellH);
          DrawKnob(g, kc, node, k, specs[static_cast<size_t>(k)]);
        }
      }
      if (specs.size() > 2)
      {
        const IRECT subCell(pedal.L + 8.f, pedal.T + kKnobTop + kKnobCellH + 6.f, pedal.R - 8.f, pedal.T + kKnobTop + kKnobCellH + 46.f);
        DrawKnob(g, subCell, node, 2, specs[2], 1.0f);
      }
    }
    else
    {
      for (int k = 0; k < static_cast<int>(specs.size()); k++)
        DrawKnob(g, KnobRect(pedal, k), node, k, specs[static_cast<size_t>(k)]);
    }

    // Convolution reverb IR strip.
    if (isReverb)
    {
      const auto* rp = std::get_if<ConvolutionReverbParams>(&node.params);
      const IRECT ir = IRRect(pedal);
      g.FillRoundRect(FxBoardColors::kKnob, ir, 4.f);
      g.DrawRoundRect(accent, ir, 4.f, nullptr, 1.f);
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
                 pedal.MW(), foot.T - 6.f, ledR, nullptr);
    g.FillCircle(FxBoardColors::kKnob, foot.MW(), foot.MH(), 15.f, nullptr);
    g.DrawCircle(node.enabled ? accent : FxBoardColors::kKnobRing, foot.MW(), foot.MH(), 15.f, nullptr, 2.f);

    // In-pedal controls: bare clickable icons, no button plates.
    g.DrawText(mArrowText.WithFGColor(FxBoardColors::kDimText), ICON_FAU_CARET_LEFT, MoveLeftRect(pedal));
    g.DrawText(mArrowText.WithFGColor(FxBoardColors::kDimText), ICON_FAU_CARET_RIGHT, MoveRightRect(pedal));
    g.DrawText(mTrashText, ICON_RI_DELETE_BIN_LINE, RemoveRect(pedal));
  }

  void DrawSplitStep(IGraphics& g, const IRECT& rect, const char* label, const char* valueText)
  {
    const float r = 4.f;
    g.FillRoundRect(FxBoardColors::kKnob, rect, r);
    g.DrawRoundRect(FxBoardColors::kKnobRing, rect, r, nullptr, 1.f);
    const IRECT leftBtn(rect.L, rect.T, rect.L + 26.f, rect.B);
    const IRECT rightBtn(rect.R - 26.f, rect.T, rect.R, rect.B);
    g.DrawLine(FxBoardColors::kKnobRing, leftBtn.R, rect.T + 4.f, leftBtn.R, rect.B - 4.f, nullptr, 1.f);
    g.DrawLine(FxBoardColors::kKnobRing, rightBtn.L, rect.T + 4.f, rightBtn.L, rect.B - 4.f, nullptr, 1.f);
    g.DrawText(mArrowText, ICON_FAU_CARET_LEFT, leftBtn);
    g.DrawText(mValueText, valueText, IRECT(leftBtn.R, rect.T, rightBtn.L, rect.B));
    g.DrawText(mArrowText, ICON_FAU_CARET_RIGHT, rightBtn);
    if (label && label[0])
      g.DrawText(mSmallText, label, IRECT(rect.L, rect.B + 2.f, rect.R, rect.B + 16.f));
  }

  void DrawKnob(IGraphics& g, const IRECT& cell, const EffectNode& node, int index, const FxKnobSpec& spec, float radiusScale = 1.0f)
  {
    const double value = ReadKnob(node, index);

    if (std::strcmp(spec.unit, "revmode") == 0 || std::strcmp(spec.unit, "sub") == 0)
    {
      const IRECT strip(cell.L + 4.f, cell.T + 6.f, cell.R - 4.f, cell.T + 44.f);
      WDL_String formatted;
      FormatKnob(formatted, value, spec);
      DrawSplitStep(g, strip, spec.label, formatted.Get());
      return;
    }

    const double norm = (spec.maxValue > spec.minValue)
                          ? std::clamp((value - spec.minValue) / (spec.maxValue - spec.minValue), 0.0, 1.0)
                          : 0.0;
    const float cx = cell.MW();
    const float cy = cell.T + 15.f * radiusScale;
    const float r = kKnobRadius * radiusScale;

    g.FillCircle(FxBoardColors::kKnob, cx, cy, r, nullptr);
    g.DrawCircle(FxBoardColors::kKnobRing, cx, cy, r, nullptr, 2.f);

    const double angle = (-135.0 + 270.0 * norm) * 3.141592653589793 / 180.0;
    const float px = cx + static_cast<float>(std::sin(angle)) * (r - 4.f);
    const float py = cy - static_cast<float>(std::cos(angle)) * (r - 4.f);
    g.DrawLine(FxBoardColors::kPointer, cx, cy, px, py, nullptr, 2.f);

    g.DrawText(mSmallText, spec.label,
               IRECT(cell.L, cy + r + 1.f, cell.R, cy + r + 16.f));
    WDL_String formatted;
    FormatKnob(formatted, value, spec);
    g.DrawText(mValueText, formatted.Get(),
               IRECT(cell.L, cy + r + 16.f, cell.R, cy + r + 31.f));
  }

  void DrawAddSlot(IGraphics& g, const IRECT& slot, bool /*front*/)
  {
    // One pedal-sized button with a centred plus. Clicking it opens the effect
    // picker; the front slot inserts at the front, the end slot appends.
    g.FillRoundRect(FxBoardColors::kButton, slot, 8.f);
    g.DrawRoundRect(FxBoardColors::kBorder, slot, 8.f, nullptr, 1.f);
    const IText plusText(UiFont::kArrow, FxBoardColors::kDimText, nullptr, EAlign::Center, EVAlign::Middle);
    g.DrawText(plusText, "+", slot);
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

  void AddNode(const FxEffectDescriptor& effect, bool front)
  {
    if (!mCallbacks.commit) return;
    const EffectChain* chain = &mView;
    if (!chain || static_cast<int>(chain->nodes.size()) >= kMaxNodes) return;
    EffectChain edited = CopyDescription(*chain);
    EffectNode node = effect.makeNode();
    if (front)
      edited.nodes.insert(edited.nodes.begin(), node);
    else
      edited.nodes.push_back(node);
    edited.enabled = true;
    CommitEdit(edited, true);
    if (front)
      mScrollX = 0.f; // show the newly added front pedal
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
  IText mArrowText;
  IText mTrashText;
  void OpenKnobTextEntry(int pedal, int knob)
  {
    if (!mCallbacks.commit) return;
    const EffectChain* chain = &mView;
    if (!chain || pedal < 0 || pedal >= static_cast<int>(chain->nodes.size()))
      return;
    const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(pedal)]);
    if (knob < 0 || knob >= static_cast<int>(specs.size()))
      return;
    mEditPedal = pedal;
    mEditKnob = knob;

    IGraphics* g = GetUI();
    if (!g) return;

    const IRECT row = SlotRow();
    const float gap = 8.f;
    const float pedalW = std::min(148.f, (row.W() - gap) / 2.f);
    const float itemW = pedalW + gap;
    const int cnt = static_cast<int>(chain->nodes.size());
    const int fSlots = (cnt > 0 && cnt < kMaxNodes) ? 1 : 0;
    const float xPedal = row.L + static_cast<float>(fSlots + pedal) * itemW - mScrollX;
    const IRECT pedalRect(xPedal, row.T, xPedal + pedalW, row.B);

    IRECT valRect;
    const FxKnobSpec& spec = specs[static_cast<size_t>(knob)];
    if (std::strcmp(spec.unit, "revmode") == 0 || std::strcmp(spec.unit, "sub") == 0)
    {
      return; // no text entry for split controls
    }
    if (std::holds_alternative<BasicReverbParams>(chain->nodes[static_cast<size_t>(pedal)].params))
    {
      if (knob == 1) { const IRECT revCell(pedalRect.L + 22.f, pedalRect.T + 38.f, pedalRect.R - 22.f, pedalRect.T + 118.f); const float cy = revCell.T + 15.f * 1.6f; const float r = kKnobRadius * 1.6f; valRect = IRECT(revCell.L, cy + r + 16.f, revCell.R, cy + r + 31.f); }
      else return;
    }
    else
    {
      const IRECT cell = KnobRect(pedalRect, knob);
      const float cy = cell.T + 15.f;
      const float r = kKnobRadius;
      valRect = IRECT(cell.L, cy + r + 16.f, cell.R, cy + r + 31.f);
    }

    const double v = ReadKnob(chain->nodes[static_cast<size_t>(pedal)], knob);
    WDL_String current;
    if (std::strcmp(spec.unit, "sub") == 0)
    {
      const int si = std::clamp(static_cast<int>(std::lround(v)), 0, 4);
      current.Set(DelaySubdivisionLabel(static_cast<DelaySubdivision>(si)));
    }
    else if (std::strcmp(spec.unit, "revmode") == 0)
    {
      const int mi = std::clamp(static_cast<int>(std::lround(v)), 0, 2);
      current.Set(BasicReverbModeLabel(static_cast<BasicReverbMode>(mi)));
    }
    else if (std::strcmp(spec.unit, ":1") == 0)
      current.SetFormatted(64, "%.1f", v);
    else if (std::strcmp(spec.unit, "ms") == 0)
      current.SetFormatted(64, v >= 100.0 ? "%.0f" : "%.1f", v);
    else if (std::strcmp(spec.unit, "%") == 0)
      current.SetFormatted(64, "%.0f", v);
    else
      current.SetFormatted(64, "%.1f", v);

    IColor teBg = FxBoardColors::kDelay;
    {
      const auto& node = chain->nodes[static_cast<size_t>(pedal)];
      if (std::holds_alternative<CompressorParams>(node.params)) teBg = FxBoardColors::kCompressor;
      else if (std::holds_alternative<ConvolutionReverbParams>(node.params) || std::holds_alternative<BasicReverbParams>(node.params)) teBg = FxBoardColors::kReverb;
      else teBg = FxBoardColors::kDelay;
    }
    const IText entryText = IText(UiFont::kCaption, EAlign::Center, FxBoardColors::kText).WithTEColors(teBg, FxBoardColors::kText);
    g->CreateTextEntry(*this, entryText, valRect, current.Get());
  }

  void OnTextEntryCompletion(const char* str, int /*valIdx*/) override
  {
    if (!mCallbacks.commit || mEditPedal < 0 || mEditKnob < 0)
      return;
    const EffectChain* chain = &mView;
    if (!chain || mEditPedal >= static_cast<int>(chain->nodes.size()))
      return;
    const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(mEditPedal)]);
    if (mEditKnob >= static_cast<int>(specs.size()))
      return;
    const FxKnobSpec& spec = specs[static_cast<size_t>(mEditKnob)];
    double v = 0.0;
    if (std::strcmp(spec.unit, "sub") == 0)
    {
      const char* s = str ? str : "";
      // Accept labels or numbers
      if (std::strstr(s, "1/16")) v = 4;
      else if (std::strstr(s, "1/8D") || std::strstr(s, "1/8d")) v = 2;
      else if (std::strstr(s, "1/8T") || std::strstr(s, "1/8t")) v = 3;
      else if (std::strstr(s, "1/8")) v = 1;
      else if (std::strstr(s, "1/4")) v = 0;
      else v = static_cast<double>(std::clamp(std::atoi(s), 0, 4));
    }
    else
    {
      v = std::atof(str ? str : "0");
    }
    v = std::clamp(v, spec.minValue, spec.maxValue);
    EffectChain edited = CopyDescription(*chain);
    WriteKnob(edited.nodes[static_cast<size_t>(mEditPedal)], mEditKnob, v);
    CommitEdit(edited, false);
    mEditPedal = -1;
    mEditKnob = -1;
    SetDirty(false);
  }

  int mDragKnob = -1;
  int mDragPedal = -1;
  int mEditKnob = -1;
  int mEditPedal = -1;
  double mDragStartY = 0.0;
  double mDragStartValue = 0.0;
  float mScrollX = 0.f;
  bool mScrollDrag = false;
  float mScrollDragOffsetX = 0.f;
};

/**
 * Compact footer tempo control: a Fontaudio metronome glyph followed by a black
 * click-to-edit text box. In plugin builds it shows the DAW BPM and is read-only;
 * in standalone builds clicking the box opens a text entry that writes the kBpm
 * parameter. Future time-based effects read the value through CurrentBpm().
 */
class BpmControl final : public IControl
{
public:
  static constexpr float kIconWidth = 24.f;

  BpmControl(const IRECT& bounds, bool editable, std::function<double()> getBpm,
             std::function<void(double)> setBpm, const IText& text)
  : IControl(bounds)
  , mEditable(editable)
  , mGetBpm(std::move(getBpm))
  , mSetBpm(std::move(setBpm))
  , mText(text)
  , mIconText(14.f, FxBoardColors::kDimText, "Fontaudio", EAlign::Center, EVAlign::Middle)
  {
    mText.mAlign = EAlign::Center;
    mText.mVAlign = EVAlign::Middle;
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
    const IRECT iconRect(mRECT.L, mRECT.T, mRECT.L + kIconWidth, mRECT.B);
    const IRECT fieldRect = FieldRect();

    // The glyph is brighter in standalone builds, where the field is editable.
    const IColor iconColor = mEditable ? FxBoardColors::kText : FxBoardColors::kDimText;
    g.DrawText(mIconText.WithFGColor(iconColor), ICON_FAU_METRONOME, iconRect, blend);

    // Plain black text box, borderless and just wide enough for three digits.
    const IColor kBlack(255, 0, 0, 0);
    g.FillRect(kBlack, fieldRect, blend);

    WDL_String value;
    value.SetFormatted(24, "%.0f", std::clamp(mGetBpm ? mGetBpm() : 120.0, 20.0, 300.0));
    g.DrawText(mText, value.Get(), fieldRect, blend);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressed = mod.L && mEditable && !IsDisabled() && FieldRect().Contains(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressed)
      return;
    mPressed = false;
    if (!mEditable || !FieldRect().Contains(x, y) || IsDisabled())
      return;
    if (IGraphics* pGraphics = GetUI())
    {
      WDL_String current;
      current.SetFormatted(24, "%.0f", std::clamp(mGetBpm ? mGetBpm() : 120.0, 20.0, 300.0));
      const IColor kBlack(255, 0, 0, 0);
      const IText entryText = mText.WithTEColors(kBlack, FxBoardColors::kText);
      pGraphics->CreateTextEntry(*this, entryText, FieldRect(), current.Get());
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
  IRECT FieldRect() const
  {
    return IRECT(mRECT.L + kIconWidth, mRECT.T, mRECT.R, mRECT.B);
  }

  bool mEditable = false;
  std::function<double()> mGetBpm;
  std::function<void(double)> mSetBpm;
  IText mText;
  IText mIconText;
  double mLastBpm = -1.0;
  bool mPressed = false;
};

/**
 * Compact FX-chain output volume readout for the pedal-board popup header.
 * Shows "FX OUT +/-x.x dB"; drag vertically, wheel or click to type a value,
 * double-click resets to 0 dB. The adjacent magic button (an
 * ActionButtonControl) is owned by the popup and fires the auto-level job.
 */
class FxChainGainControl final : public IControl
{
public:
  static constexpr double kMinDb = -24.0;
  static constexpr double kMaxDb = 24.0;

  FxChainGainControl(const IRECT& bounds, std::function<void(double)> onCommit, const IText& text)
  : IControl(bounds)
  , mOnCommit(std::move(onCommit))
  , mText(text)
  {
    mText.mAlign = EAlign::Center;
    mText.mVAlign = EVAlign::Middle;
  }

  /** Update the displayed value without firing the commit callback. */
  void SetDb(double db)
  {
    const double snapped = Snap(std::clamp(db, kMinDb, kMaxDb));
    if (std::fabs(snapped - mDb) < 1e-9)
      return;
    mDb = snapped;
    SetDirty(false);
  }
  double GetDb() const { return mDb; }

  void Draw(IGraphics& g) override
  {
    const IBlend* blend = IsDisabled() ? &mBlend : nullptr;
    g.FillRoundRect(FxBoardColors::kKnob, mRECT, 4.f, blend);
    g.DrawRoundRect(FxBoardColors::kBorder, mRECT, 4.f, nullptr, 1.f);
    WDL_String label;
    label.SetFormatted(32, "FX OUT  %+.1f dB", mDb);
    g.DrawText(mText, label.Get(), mRECT, blend);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressed = mod.L && !IsDisabled() && mRECT.Contains(x, y);
    mStartY = y;
    mStartDb = mDb;
    mDragged = false;
    SetDirty(false);
  }

  void OnMouseDrag(float x, float y, float dX, float dY, const IMouseMod& mod) override
  {
    if (!mPressed)
      return;
    if (std::fabs(y - mStartY) > 2.f)
      mDragged = true;
    Commit(Snap(std::clamp(mStartDb - static_cast<double>(y - mStartY) * 0.1, kMinDb, kMaxDb)));
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressed)
      return;
    mPressed = false;
    if (mDragged || !mRECT.Contains(x, y))
      return;
    if (IGraphics* pGraphics = GetUI())
    {
      WDL_String current;
      current.SetFormatted(24, "%+.1f", mDb);
      const IText entryText = mText.WithTEColors(FxBoardColors::kKnob, FxBoardColors::kText);
      pGraphics->CreateTextEntry(*this, entryText, mRECT, current.Get());
    }
  }

  void OnMouseWheel(float x, float y, const IMouseMod& mod, float d) override
  {
    if (!mRECT.Contains(x, y) || IsDisabled())
      return;
    Commit(Snap(std::clamp(mDb + static_cast<double>(d) * 0.5, kMinDb, kMaxDb)));
  }

  void OnMouseDblClick(float x, float y, const IMouseMod& mod) override
  {
    if (!mRECT.Contains(x, y) || IsDisabled())
      return;
    Commit(0.0);
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressed = false;
  }

  void OnTextEntryCompletion(const char* str, int /*valIdx*/) override
  {
    const double parsed = std::atof(str != nullptr ? str : "");
    Commit(Snap(std::clamp(parsed, kMinDb, kMaxDb)));
  }

private:
  static double Snap(double value) { return std::round(value * 10.0) / 10.0; }

  void Commit(double db)
  {
    if (std::fabs(db - mDb) < 1e-9)
      return;
    mDb = db;
    if (mOnCommit)
      mOnCommit(mDb);
    SetDirty(false);
  }

  std::function<void(double)> mOnCommit;
  IText mText;
  double mDb = 0.0;
  double mStartDb = 0.0;
  float mStartY = 0.f;
  bool mPressed = false;
  bool mDragged = false;
};
