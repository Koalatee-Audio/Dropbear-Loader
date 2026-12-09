#pragma once

// Pedal-board control: draws and edits one EffectChain as guitar pedals.
#include "FxPedalModel.h"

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
  static constexpr float kPedalGap = 8.f;
  static constexpr float kPedalMaxW = 172.f;
  static constexpr float kKnobTop = 52.f;   // below the name (which clears the trash icon)
  static constexpr float kKnobCellH = 64.f;
  static constexpr float kKnobRadius = 16.f;
  static constexpr float kKnobPad = 8.f;
  static constexpr float kIconPad = 8.f;    // standard spacing from a pedal edge
  static constexpr float kSplitH = 24.f;    // slim split selector height
  static constexpr float kSplitArrowW = 28.f;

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
    // Low-contrast brand mark painted on the pedal body.
    mBrandText = IText(UiFont::kFlag, IColor(80, 236, 238, 242), "SpaceGrotesk", EAlign::Center, EVAlign::Middle);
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
    const ScrollMetrics metrics = ComputeScrollMetrics();
    const float pedalW = metrics.pedalW;
    const float itemW = metrics.itemW;
    const int frontSlots = metrics.frontSlots;
    const int endSlots = metrics.endSlots;
    const float maxScroll = metrics.maxScroll;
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
    const IRECT row = SlotRow();
    const float maxScroll = ComputeScrollMetrics().maxScroll;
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
      const IRECT row = SlotRow();
      const float maxScroll = ComputeScrollMetrics().maxScroll;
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
    if (std::strcmp(spec.unit, "sub") == 0 || std::strcmp(spec.unit, "choice") == 0)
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
    if (std::strcmp(spec.unit, "sub") == 0 || std::strcmp(spec.unit, "choice") == 0)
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

  static float PedalWidthForRow(float rowWidth)
  {
    return std::min(kPedalMaxW, (rowWidth - kPedalGap) / 2.f);
  }

  IRECT SlotRow() const
  {
    // Standard spacing only: 8 px above the pedals and 8 px between the pedal
    // bottom and the scrollbar (which sits at B-14..B-8).
    constexpr float kPad = 8.f;
    constexpr float kScrollZone = 22.f;
    return IRECT(mRECT.L + kPad, mRECT.T + kPad, mRECT.R - kPad, mRECT.B - kScrollZone);
  }

  // One source of truth for the horizontal slot layout (pedal width, add-slot
  // count, content width and scroll clamp) so Draw, hit-testing and dragging
  // can never drift apart.
  struct ScrollMetrics
  {
    int count = 0;
    int frontSlots = 0;
    int endSlots = 0;
    int totalSlots = 0;
    float pedalW = 0.f;
    float itemW = 0.f;
    float contentW = 0.f;
    float maxScroll = 0.f;
  };

  ScrollMetrics ComputeScrollMetrics() const
  {
    ScrollMetrics m;
    m.count = static_cast<int>(mView.nodes.size());
    m.pedalW = PedalWidthForRow(SlotRow().W());
    m.itemW = m.pedalW + kPedalGap;
    m.frontSlots = (m.count > 0 && m.count < kMaxNodes) ? 1 : 0;
    m.endSlots = (m.count < kMaxNodes) ? 1 : 0;
    m.totalSlots = m.count + m.frontSlots + m.endSlots;
    m.contentW = m.totalSlots > 0 ? (static_cast<float>(m.totalSlots) * m.itemW - kPedalGap) : 0.f;
    m.maxScroll = std::max(0.f, m.contentW - SlotRow().W());
    return m;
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
    return std::min(kPedalMaxW, (row.W() - 8.f * static_cast<float>(slots - 1)) / static_cast<float>(slots));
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

  /** Choice selectors draw as full-width rows instead of knob cells. */
  static bool IsChoiceSpec(const FxKnobSpec& spec)
  {
    return std::strcmp(spec.unit, "choice") == 0;
  }

  /** Grid slot for a spec index, skipping choice selectors (which have rows). */
  static int KnobGridSlot(const std::vector<FxKnobSpec>& specs, int specIndex)
  {
    int slot = 0;
    for (int i = 0; i < specIndex && i < static_cast<int>(specs.size()); i++)
      if (!IsChoiceSpec(specs[static_cast<size_t>(i)]))
        slot++;
    return slot;
  }

  /**
   * Full-width selector rows stacked above the footswitch. \p order is the
   * selector's position among the pedal's selectors (0 = topmost), \p total the
   * number of rows, so the last selector sits closest to the footswitch.
   */
  IRECT ChoiceRowRect(const IRECT& pedal, int order, int total) const
  {
    const IRECT foot = FootswitchRect(pedal);
    constexpr float kRowH = 24.f;
    constexpr float kRowGap = 6.f;
    const float bottom = foot.T - 18.f - static_cast<float>(total - 1 - order) * (kRowH + kRowGap);
    return IRECT(pedal.L + 10.f, bottom - kRowH, pedal.R - 10.f, bottom);
  }

  IRECT FootswitchRect(const IRECT& pedal) const
  {
    return IRECT(pedal.MW() - 20.f, pedal.B - 38.f, pedal.MW() + 20.f, pedal.B - 2.f);
  }

  // Slim split selector: bottom-anchored, a standard gap above the LED and
  // footswitch group.
  IRECT SplitRect(const IRECT& pedal) const
  {
    const IRECT foot = FootswitchRect(pedal);
    return IRECT(pedal.L + 10.f, foot.T - 18.f - kSplitH, pedal.R - 10.f, foot.T - 18.f);
  }

  static IRECT SplitLeftRect(const IRECT& strip)
  {
    return IRECT(strip.L, strip.T, strip.L + kSplitArrowW, strip.B);
  }

  static IRECT SplitRightRect(const IRECT& strip)
  {
    return IRECT(strip.R - kSplitArrowW, strip.T, strip.R, strip.B);
  }

  // Position/remove controls live inside the pedal as plain clickable icons.
  // Left/right carets flank the footswitch at the bottom; the trash icon sits
  // in the top-right corner with a standard margin.
  IRECT MoveLeftRect(const IRECT& pedal) const
  {
    const IRECT foot = FootswitchRect(pedal);
    return IRECT(pedal.L + kIconPad, foot.MH() - 12.f, pedal.L + kIconPad + 24.f, foot.MH() + 12.f);
  }

  IRECT MoveRightRect(const IRECT& pedal) const
  {
    const IRECT foot = FootswitchRect(pedal);
    return IRECT(pedal.R - kIconPad - 24.f, foot.MH() - 12.f, pedal.R - kIconPad, foot.MH() + 12.f);
  }

  IRECT RemoveRect(const IRECT& pedal) const
  {
    return IRECT(pedal.R - kIconPad - 16.f, pedal.T + kIconPad, pedal.R - kIconPad, pedal.T + kIconPad + 16.f);
  }

  // IR file row: a slim main-section-style strip above the footswitch.
  IRECT IRRect(const IRECT& pedal) const
  {
    const IRECT foot = FootswitchRect(pedal);
    return IRECT(pedal.L + 10.f, foot.T - 50.f, pedal.R - 10.f, foot.T - 22.f);
  }



  // Dial geometry shared by drawing and hit-testing. The dial + label + value
  // group is centred vertically in its cell so large single-knob layouts and
  // the standard two-column grid both look right.
  struct DialGeom
  {
    float cx;
    float cy;
    float r;
  };

  static DialGeom DialGeometry(const IRECT& cell, float scale = 1.f)
  {
    const float r = kKnobRadius * scale;
    const float groupH = 2.f * r + 31.f;
    const float groupTop = cell.T + std::max(0.f, (cell.H() - groupH) * 0.5f);
    return { cell.MW(), groupTop + r, r };
  }

  static IRECT ValueRect(const IRECT& cell, float scale = 1.f)
  {
    const DialGeom d = DialGeometry(cell, scale);
    return IRECT(cell.L, d.cy + d.r + 16.f, cell.R, d.cy + d.r + 31.f);
  }

  // One source of truth for the reverb pedal's large dial: the circle is
  // centred in the free area between the name and the split selector, with the
  // label/value text right below it. Draw and hit-testing both use this.
  struct ReverbDialGeom
  {
    IRECT circle;
    IRECT label;
    IRECT value;
  };

  ReverbDialGeom ReverbDial(const IRECT& pedal) const
  {
    // Rebuilt from scratch: the dial is centred in the whole pedal body (not
    // in the leftover space above the selector), so its position is obvious
    // and never depends on the split distance.
    const IRECT area(pedal.L + 16.f, kKnobTop, pedal.R - 16.f, SplitRect(pedal).T - 8.f);
    const float r = kKnobRadius * 1.6f;
    const float cx = area.MW();
    const float cy = pedal.MH() - 8.f;
    return { IRECT(cx - r, cy - r, cx + r, cy + r),
             IRECT(area.L, cy + r + 1.f, area.R, cy + r + 16.f),
             IRECT(area.L, cy + r + 16.f, area.R, cy + r + 31.f) };
  }

  static IRECT DialBounds(const IRECT& cell, float scale = 1.f)
  {
    const DialGeom d = DialGeometry(cell, scale);
    return IRECT(d.cx - d.r, d.cy - d.r, d.cx + d.r, d.cy + d.r);
  }

  HitResult HitTest(float x, float y) const
  {
    HitResult result;
    const EffectChain* chain = &mView;
    const int count = chain ? static_cast<int>(chain->nodes.size()) : 0;
    const IRECT row = SlotRow();
    const ScrollMetrics metrics = ComputeScrollMetrics();
    const float pedalW = metrics.pedalW;
    const float itemW = metrics.itemW;
    const int frontSlots = metrics.frontSlots;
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
        if (IRRect(pl).Contains(lx, ly)) { result.action = Hit::LoadIR; return result; }
      }
      const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(i)]);
      if (std::holds_alternative<BasicReverbParams>(chain->nodes[static_cast<size_t>(i)].params))
      {
        // Large reverb dial (top)
        const ReverbDialGeom reverb = ReverbDial(pl);
        if (specs.size() > 1)
        {
          // Only the drawn dial and its value text are interactive; the empty
          // body around them is not.
          if (reverb.value.Contains(lx, ly)) { result.action = Hit::KnobEdit; result.index = 1; return result; }
          if (reverb.circle.Contains(lx, ly)) { result.action = Hit::Knob; result.index = 1; return result; }
        }
        // Split selector (bottom): only the arrows respond.
        const IRECT strip = SplitRect(pl);
        if (strip.Contains(lx, ly) && specs.size() > 0)
        {
          if (SplitLeftRect(strip).Contains(lx, ly)) { result.action = Hit::ReverbModePrev; result.index = 0; return result; }
          if (SplitRightRect(strip).Contains(lx, ly)) { result.action = Hit::ReverbModeNext; result.index = 0; return result; }
          return result;
        }
      }
      else if (std::holds_alternative<TempoDigitalDelayParams>(chain->nodes[static_cast<size_t>(i)].params))
      {
        // top two knobs
        for (int k = 0; k < 2 && k < static_cast<int>(specs.size()); k++)
        {
          const IRECT kc = KnobRect(pl, k);
          if (kc.Contains(lx, ly))
          {
            if (ValueRect(kc).Contains(lx, ly)) { result.action = Hit::KnobEdit; result.index = k; return result; }
            result.action = Hit::Knob; result.index = k; return result;
          }
        }
        // Split selector (bottom): only the arrows respond.
        const IRECT strip = SplitRect(pl);
        if (strip.Contains(lx, ly) && specs.size() > 2)
        {
          if (SplitLeftRect(strip).Contains(lx, ly)) { result.action = Hit::ReverbModePrev; result.index = 2; return result; }
          if (SplitRightRect(strip).Contains(lx, ly)) { result.action = Hit::ReverbModeNext; result.index = 2; return result; }
          return result;
        }
      }
      else
      {
        // Full-width choice rows sit above the footswitch, outside the grid.
        int choiceTotal = 0;
        for (const auto& spec : specs)
          if (IsChoiceSpec(spec))
            choiceTotal++;

        int choiceOrder = 0;
        for (int k = 0; k < static_cast<int>(specs.size()); k++)
        {
          if (!IsChoiceSpec(specs[static_cast<size_t>(k)]))
            continue;
          const IRECT row = ChoiceRowRect(pl, choiceOrder, choiceTotal);
          choiceOrder++;
          if (!row.Contains(lx, ly))
            continue;
          if (SplitLeftRect(row).Contains(lx, ly)) { result.action = Hit::ReverbModePrev; result.index = k; return result; }
          if (SplitRightRect(row).Contains(lx, ly)) { result.action = Hit::ReverbModeNext; result.index = k; return result; }
          return result;
        }

        for (int k = 0; k < static_cast<int>(specs.size()); k++)
        {
          if (IsChoiceSpec(specs[static_cast<size_t>(k)]))
            continue;
          const IRECT kc = KnobRect(pl, KnobGridSlot(specs, k));
          if (!kc.Contains(lx, ly))
            continue;
          if (std::strcmp(specs[static_cast<size_t>(k)].unit, "revmode") == 0 ||
              std::strcmp(specs[static_cast<size_t>(k)].unit, "sub") == 0)
          {
            const IRECT strip(kc.L + 2.f, kc.T + 4.f, kc.R - 2.f, kc.T + 4.f + kSplitH);
            if (SplitLeftRect(strip).Contains(lx, ly)) { result.action = Hit::ReverbModePrev; result.index = k; return result; }
            if (SplitRightRect(strip).Contains(lx, ly)) { result.action = Hit::ReverbModeNext; result.index = k; return result; }
            return result;
          }
          if (ValueRect(kc).Contains(lx, ly))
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
    const bool isReverb = std::holds_alternative<ConvolutionReverbParams>(node.params);
    const FxPedalTheme theme = PedalThemeFor(node);
    const IColor body = theme.body;
    const IColor bodyDark = theme.bodyDark;
    const IColor accent = theme.accent;

    g.FillRoundRect(body, pedal, 8.f);
    g.DrawRoundRect(bodyDark, pedal, 8.f, nullptr, 2.f);

    // Enclosure screws.
    for (float sx : {pedal.L + 7.f, pedal.R - 7.f})
      for (float sy : {pedal.T + 20.f, pedal.B - 7.f})
        g.FillCircle(bodyDark, sx, sy, 2.f, nullptr);

    // Brand mark in the top-left corner, mirroring the trash icon on the right.
    g.DrawText(mBrandText.WithFGColor(theme.brandText), "STD",
               IRECT(pedal.L + kIconPad, pedal.T + kIconPad, pedal.L + kIconPad + 44.f,
                     pedal.T + kIconPad + 16.f));

    // Name, below the brand/trash row and directly on the body.
    g.DrawText(mNameText.WithFGColor(theme.text), EffectTitle(node),
               IRECT(pedal.L + 10.f, pedal.T + 28.f, pedal.R - 10.f, pedal.T + 46.f));

    // Knobs/layout
    const auto& specs = KnobSpecs(node);
    if (std::holds_alternative<BasicReverbParams>(node.params))
    {
      // Large REVERB dial on top, slim MODE split at the bottom.
      if (specs.size() > 1) DrawReverbDial(g, pedal, node, 1, specs[1], theme);
      if (specs.size() > 0) DrawSplit(g, SplitRect(pedal), node, 0, specs[0], theme);
    }
    else if (std::holds_alternative<TempoDigitalDelayParams>(node.params))
    {
      // MIX / FEEDBACK knobs on top, slim SUBDIV split at the bottom.
      for (int k = 0; k < 2 && k < static_cast<int>(specs.size()); k++)
        DrawKnob(g, KnobRect(pedal, k), node, k, specs[static_cast<size_t>(k)], theme);
      if (specs.size() > 2) DrawSplit(g, SplitRect(pedal), node, 2, specs[2], theme);
    }
    else
    {
      int choiceTotal = 0;
      for (const auto& spec : specs)
        if (IsChoiceSpec(spec))
          choiceTotal++;

      int choiceOrder = 0;
      int gridSlot = 0;
      for (int k = 0; k < static_cast<int>(specs.size()); k++)
      {
        const FxKnobSpec& spec = specs[static_cast<size_t>(k)];
        if (IsChoiceSpec(spec))
        {
          // Selectors take a full row above the footswitch, outside the grid.
          DrawSplit(g, ChoiceRowRect(pedal, choiceOrder, choiceTotal), node, k, spec, theme);
          choiceOrder++;
        }
        else if (std::strcmp(spec.unit, "revmode") == 0 || std::strcmp(spec.unit, "sub") == 0)
        {
          const IRECT cell = KnobRect(pedal, gridSlot++);
          DrawSplit(g, IRECT(cell.L + 2.f, cell.T + 4.f, cell.R - 2.f, cell.T + 4.f + kSplitH), node, k, spec, theme);
        }
        else
        {
          DrawKnob(g, KnobRect(pedal, gridSlot++), node, k, spec, theme);
        }
      }
    }

    // Convolution reverb IR strip: one clickable field in the current control
    // position, showing the loaded IR name or the load prompt.
    if (isReverb)
    {
      const auto* rp = std::get_if<ConvolutionReverbParams>(&node.params);
      const IRECT ir = IRRect(pedal);
      g.FillRoundRect(theme.knob, ir, 4.f);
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
      g.DrawText(mSmallText.WithFGColor(theme.dimText), label.Get(), IRECT(ir.L + 4.f, ir.T, ir.R - 4.f, ir.B));
    }

    // Footswitch + LED.
    const IRECT foot = FootswitchRect(pedal);
    const float ledR = 4.f;
    g.FillCircle(node.enabled ? theme.ledOn : theme.ledOff, pedal.MW(), foot.T - 6.f, ledR, nullptr);
    g.FillCircle(theme.knob, foot.MW(), foot.MH(), 15.f, nullptr);
    g.DrawCircle(node.enabled ? accent : theme.knobRing, foot.MW(), foot.MH(), 15.f, nullptr, 2.f);

    // In-pedal controls: bare clickable icons, no button plates.
    g.DrawText(mArrowText.WithFGColor(theme.dimText), ICON_FAU_CARET_LEFT, MoveLeftRect(pedal));
    g.DrawText(mArrowText.WithFGColor(theme.dimText), ICON_FAU_CARET_RIGHT, MoveRightRect(pedal));
    g.DrawText(mTrashText.WithFGColor(theme.iconText), ICON_RI_DELETE_BIN_LINE, RemoveRect(pedal));
  }

  // Slim [<] value [>] selector, matching the preset-nav split style.
  void DrawSplit(IGraphics& g, const IRECT& rect, const EffectNode& node, int index, const FxKnobSpec& spec,
                 const FxPedalTheme& theme)
  {
    const double value = ReadKnob(node, index);
    WDL_String formatted;
    FormatKnob(formatted, value, spec);

    g.FillRoundRect(theme.knob, rect, 4.f);
    g.DrawRoundRect(theme.knobRing, rect, 4.f, nullptr, 1.f);

    const IRECT leftBtn = SplitLeftRect(rect);
    const IRECT rightBtn = SplitRightRect(rect);
    g.DrawLine(theme.knobRing, leftBtn.R, rect.T + 2.f, leftBtn.R, rect.B - 2.f, nullptr, 1.f);
    g.DrawLine(theme.knobRing, rightBtn.L, rect.T + 2.f, rightBtn.L, rect.B - 2.f, nullptr, 1.f);

    g.DrawText(mArrowText.WithFGColor(theme.text), ICON_FAU_CARET_LEFT, leftBtn);
    g.DrawText(mValueText.WithFGColor(theme.text), formatted.Get(), IRECT(leftBtn.R, rect.T, rightBtn.L, rect.B));
    g.DrawText(mArrowText.WithFGColor(theme.text), ICON_FAU_CARET_RIGHT, rightBtn);
  }

  // Large reverb dial drawn from ReverbDial(), so the visible circle, its label
  // and value text always match what HitTest() reports.
  void DrawReverbDial(IGraphics& g, const IRECT& pedal, const EffectNode& node, int index, const FxKnobSpec& spec,
                      const FxPedalTheme& theme)
  {
    const double value = ReadKnob(node, index);
    const ReverbDialGeom d = ReverbDial(pedal);
    const float cx = d.circle.MW();
    const float cy = d.circle.MH();
    const float r = d.circle.W() * 0.5f;

    g.FillCircle(theme.knob, cx, cy, r, nullptr);
    g.DrawCircle(theme.knobRing, cx, cy, r, nullptr, 2.f);

    const double norm = (spec.maxValue > spec.minValue)
                          ? std::clamp((value - spec.minValue) / (spec.maxValue - spec.minValue), 0.0, 1.0)
                          : 0.0;
    const double angle = (-135.0 + 270.0 * norm) * 3.141592653589793 / 180.0;
    const float px = cx + static_cast<float>(std::sin(angle)) * (r - 4.f);
    const float py = cy - static_cast<float>(std::cos(angle)) * (r - 4.f);
    g.DrawLine(theme.pointer, cx, cy, px, py, nullptr, 2.f);

    g.DrawText(mSmallText.WithFGColor(theme.dimText), spec.label, d.label);
    WDL_String formatted;
    FormatKnob(formatted, value, spec);
    g.DrawText(mValueText.WithFGColor(theme.text), formatted.Get(), d.value);
  }

  void DrawKnob(IGraphics& g, const IRECT& cell, const EffectNode& node, int index, const FxKnobSpec& spec,
                const FxPedalTheme& theme, float radiusScale = 1.0f)
  {
    const double value = ReadKnob(node, index);
    const DialGeom d = DialGeometry(cell, radiusScale);

    const double norm = (spec.maxValue > spec.minValue)
                          ? std::clamp((value - spec.minValue) / (spec.maxValue - spec.minValue), 0.0, 1.0)
                          : 0.0;

    g.FillCircle(theme.knob, d.cx, d.cy, d.r, nullptr);
    g.DrawCircle(theme.knobRing, d.cx, d.cy, d.r, nullptr, 2.f);

    const double angle = (-135.0 + 270.0 * norm) * 3.141592653589793 / 180.0;
    const float px = d.cx + static_cast<float>(std::sin(angle)) * (d.r - 4.f);
    const float py = d.cy - static_cast<float>(std::cos(angle)) * (d.r - 4.f);
    g.DrawLine(theme.pointer, d.cx, d.cy, px, py, nullptr, 2.f);

    g.DrawText(mSmallText.WithFGColor(theme.dimText), spec.label,
               IRECT(cell.L, d.cy + d.r + 1.f, cell.R, d.cy + d.r + 16.f));
    WDL_String formatted;
    FormatKnob(formatted, value, spec);
    g.DrawText(mValueText.WithFGColor(theme.text), formatted.Get(),
               IRECT(cell.L, d.cy + d.r + 16.f, cell.R, d.cy + d.r + 31.f));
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
  IText mBrandText;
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
    const float pedalW = PedalWidthForRow(row.W());
    const float itemW = pedalW + gap;
    const int cnt = static_cast<int>(chain->nodes.size());
    const int fSlots = (cnt > 0 && cnt < kMaxNodes) ? 1 : 0;
    const float xPedal = row.L + static_cast<float>(fSlots + pedal) * itemW - mScrollX;
    const IRECT pedalRect(xPedal, row.T, xPedal + pedalW, row.B);

    IRECT valRect;
    const FxKnobSpec& spec = specs[static_cast<size_t>(knob)];
    if (std::strcmp(spec.unit, "revmode") == 0 || std::strcmp(spec.unit, "sub") == 0 ||
        std::strcmp(spec.unit, "choice") == 0)
    {
      return; // no text entry for split controls
    }
    if (std::holds_alternative<BasicReverbParams>(chain->nodes[static_cast<size_t>(pedal)].params))
    {
      if (knob == 1) valRect = ReverbDial(pedalRect).value;
      else return;
    }
    else
    {
      valRect = ValueRect(KnobRect(pedalRect, KnobGridSlot(specs, knob)));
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
      const int mi = std::clamp(static_cast<int>(std::lround(v)), 0, 4);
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

    const FxPedalTheme theme = PedalThemeFor(chain->nodes[static_cast<size_t>(pedal)]);
    const IText entryText = IText(UiFont::kCaption, EAlign::Center, theme.text).WithTEColors(theme.body, theme.text);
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
