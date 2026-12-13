#pragma once

// Pedal-board control: draws and edits one EffectChain as guitar pedals.
#include <functional>
#include <string>

#include "IconsFontaudio.h"
#include "IconsFontRemix.h"
#include "UiFont.h"
#include "UiStyle.h"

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
  // Geometry for the board: one source of truth shared by drawing, hit-testing
  // and the mouse handlers. Refreshed from the control before each use.
  struct Layout
  {
    IRECT bounds;
    int nodeCount = 0;
    float scrollX = 0.f;

    void Refresh(const IRECT& r, int count, float scroll)
    {
      bounds = r;
      nodeCount = count;
      scrollX = scroll;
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
      return IRECT(bounds.L + kPad, bounds.T + kPad, bounds.R - kPad, bounds.B - kScrollZone);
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
      m.count = static_cast<int>(nodeCount);
      m.pedalW = PedalWidthForRow(SlotRow().W());
      m.itemW = m.pedalW + kPedalGap;
      m.frontSlots = (m.count > 0 && m.count < kMaxNodes) ? 1 : 0;
      m.endSlots = (m.count < kMaxNodes) ? 1 : 0;
      m.totalSlots = m.count + m.frontSlots + m.endSlots;
      m.contentW = m.totalSlots > 0 ? (static_cast<float>(m.totalSlots) * m.itemW - kPedalGap) : 0.f;
      m.maxScroll = std::max(0.f, m.contentW - SlotRow().W());
      return m;
    }

    // One source of truth for the horizontal scrollbar: Draw, mouse-down and
    // drag all derive the track and thumb from here.
    struct ScrollbarMetrics
    {
      IRECT track;
      IRECT thumb;
      bool scrollable = false;
    };

    ScrollbarMetrics ComputeScrollbarMetrics(const ScrollMetrics& metrics) const
    {
      constexpr float kThumbH = 6.f;
      constexpr float kThumbMinW = 24.f;
      const IRECT row = SlotRow();
      const float sbY = bounds.B - 14.f;

      ScrollbarMetrics sb;
      sb.track = IRECT(row.L, sbY, row.R, sbY + kThumbH);
      sb.scrollable = metrics.maxScroll > 0.5f;

      const float thumbW =
        sb.scrollable ? std::max(kThumbMinW, row.W() * (row.W() / (row.W() + metrics.maxScroll))) : sb.track.W();
      const float thumbX =
        sb.scrollable ? (sb.track.L + (sb.track.W() - thumbW) * (scrollX / metrics.maxScroll)) : sb.track.L;
      sb.thumb = IRECT(thumbX, sbY, thumbX + thumbW, sbY + kThumbH);
      return sb;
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
  };

  // Interaction state for the board (drag, text edit and scrollbar).
  struct Interaction
  {
    int dragKnob = -1;
    int dragPedal = -1;
    int editKnob = -1;
    int editPedal = -1;
    float scrollX = 0.f;
    bool scrollDrag = false;
    float scrollDragOffsetX = 0.f;
  };

  FxPedalBoardControl(const IRECT& bounds, FxBoardCallbacks callbacks)
  : IControl(bounds)
  , mCallbacks(std::move(callbacks))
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

  void SetContext(const EffectChainDescription& initial, FxBoardCallbacks callbacks)
  {
    mView = initial;
    mCallbacks = std::move(callbacks);
    mInteraction.dragKnob = -1;
    mInteraction.dragPedal = -1;
    SetDirty(false);
  }

  /** UI-owned description, safe to read from the UI thread. */
  const EffectChainDescription& View() const { return mView; }

  /** Keep the board's description in sync with a gain set outside the board. */
  void SetOutputGain(double db) { mView.outputGainDb = db; SetDirty(false); }

  /** Lets library files show their display name instead of the hash filename. */
  void SetDisplayNameResolver(std::function<std::string(const std::string&)> resolver)
  {
    mDisplayNameResolver = std::move(resolver);
    SetDirty(false);
  }

  /** Adds a pedal chosen in the picker; front inserts at the chain start. */
  void AddEffect(const FxEffectDescriptor& effect, bool front)
  {
    AddNode(effect, front);
  }

  void RefreshLayout() const
  {
    mLayout.Refresh(mRECT, static_cast<int>(mView.nodes.size()), mInteraction.scrollX);
  }

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(FxBoardColors::kBoardBack, mRECT, 6.f);

    const EffectChainDescription* chain = &mView;
    const int count = chain ? static_cast<int>(chain->nodes.size()) : 0;

    RefreshLayout();
    const IRECT row = mLayout.SlotRow();
    mInteraction.scrollX =
      std::clamp(mInteraction.scrollX, 0.f, mLayout.ComputeScrollMetrics().maxScroll);
    RefreshLayout();
    const Layout::ScrollMetrics metrics = mLayout.ComputeScrollMetrics();
    const float pedalW = metrics.pedalW;
    const float itemW = metrics.itemW;
    const int frontSlots = metrics.frontSlots;
    const int endSlots = metrics.endSlots;
    const float maxScroll = metrics.maxScroll;
    mInteraction.scrollX = std::clamp(mInteraction.scrollX, 0.f, maxScroll);

    const IRECT drawClip(row.L, row.T, row.R, std::min(mRECT.B - 2.f, row.B + 2.f));
    g.PathClipRegion(drawClip);
    float x = -mInteraction.scrollX;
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
    if (mInteraction.scrollX > 0.5f)
      g.FillRoundRect(IColor(180, 0, 0, 0), IRECT(row.L + 1.f, row.T + 1.f, row.L + 12.f, row.B - 1.f), 2.f);
    if (maxScroll > 0.5f && mInteraction.scrollX < maxScroll - 0.5f)
      g.FillRoundRect(IColor(180, 0, 0, 0), IRECT(row.R - 12.f, row.T + 1.f, row.R - 1.f, row.B - 1.f), 2.f);
    // Horizontal scrollbar (always visible)
    {
      const Layout::ScrollbarMetrics sb = mLayout.ComputeScrollbarMetrics(metrics);
      g.FillRoundRect(IColor(80, 255, 255, 255), sb.track, 3.f);
      const IColor thumbCol = sb.scrollable ? IColor(220, 255, 255, 255) : IColor(120, 200, 200, 200);
      g.FillRoundRect(thumbCol, sb.thumb, 3.f);
    }
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    if (!mod.L)
      return;
    RefreshLayout();
    mInteraction.dragPedal = -1;
    mInteraction.dragKnob = -1;
    mInteraction.scrollDrag = false;

    const EffectChainDescription* chain = &mView;
    const Layout::ScrollMetrics metrics = mLayout.ComputeScrollMetrics();
    const Layout::ScrollbarMetrics sb = mLayout.ComputeScrollbarMetrics(metrics);
    if (sb.track.Contains(x, y) && sb.scrollable)
    {
      if (sb.thumb.Contains(x, y))
      {
        mInteraction.scrollDrag = true;
        mInteraction.scrollDragOffsetX = x - sb.thumb.L;
      }
      else
      {
        const float t = std::clamp((x - sb.track.L - sb.thumb.W() * 0.5f) / (sb.track.W() - sb.thumb.W()), 0.f, 1.f);
        mInteraction.scrollX = t * metrics.maxScroll;
        mInteraction.scrollDrag = true;
        mInteraction.scrollDragOffsetX = sb.thumb.W() * 0.5f;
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
            EffectChainDescription edited = CopyDescription(*chain);
            WriteKnob(edited.nodes[static_cast<size_t>(hit.pedal)], hit.index, static_cast<double>(next));
            CommitEdit(edited, false);
            SetDirty(false);
          }
          else
          {
            mInteraction.dragPedal = hit.pedal;
            mInteraction.dragKnob = hit.index;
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
            EffectChainDescription edited = CopyDescription(*chain);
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
    RefreshLayout();

    if (mInteraction.scrollDrag)
    {
      const Layout::ScrollMetrics metrics = mLayout.ComputeScrollMetrics();
      const Layout::ScrollbarMetrics sb = mLayout.ComputeScrollbarMetrics(metrics);
      if (sb.scrollable)
      {
        const float thumbLeft = x - mInteraction.scrollDragOffsetX;
        const float t = std::clamp((thumbLeft - sb.track.L) / (sb.track.W() - sb.thumb.W()), 0.f, 1.f);
        mInteraction.scrollX = t * metrics.maxScroll;
        SetDirty(false);
      }
      return;
    }
    if (mInteraction.dragKnob < 0 || mInteraction.dragPedal < 0 || !mCallbacks.commit)
      return;
    const EffectChainDescription* chain = &mView;
    if (!chain || mInteraction.dragPedal >= static_cast<int>(chain->nodes.size()))
      return;

    const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(mInteraction.dragPedal)]);
    if (mInteraction.dragKnob >= static_cast<int>(specs.size()))
      return;
    const FxKnobSpec& spec = specs[static_cast<size_t>(mInteraction.dragKnob)];
    double cur = ReadKnob(chain->nodes[static_cast<size_t>(mInteraction.dragPedal)], mInteraction.dragKnob);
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
      EffectChainDescription edited = CopyDescription(*chain);
      WriteKnob(edited.nodes[static_cast<size_t>(mInteraction.dragPedal)], mInteraction.dragKnob, nv);
      CommitEdit(edited, false);
      SetDirty(false);
    }
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    mInteraction.dragKnob = -1;
    mInteraction.dragPedal = -1;
    mInteraction.scrollDrag = false;
    SetDirty(false);
  }

  void OnMouseWheel(float x, float y, const IMouseMod& mod, float d) override
  {
    const HitResult hit = HitTest(x, y);

    // Over a knob the wheel edits the value; it must not scroll the board too.
    if ((hit.action == Hit::Knob || hit.action == Hit::KnobEdit) && mCallbacks.commit)
    {
      const EffectChainDescription* chain = &mView;
      if (chain && hit.pedal >= 0 && hit.pedal < static_cast<int>(chain->nodes.size()))
      {
        const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(hit.pedal)]);
        if (hit.index < static_cast<int>(specs.size()))
        {
          const FxKnobSpec& spec = specs[static_cast<size_t>(hit.index)];
          const double curv = ReadKnob(chain->nodes[static_cast<size_t>(hit.pedal)], hit.index);
          double nv = curv;

          if (std::strcmp(spec.unit, "sub") == 0 || std::strcmp(spec.unit, "choice") == 0)
          {
            const int step = (d > 0 ? 1 : -1);
            nv = static_cast<double>(std::clamp(
              static_cast<int>(std::lround(curv)) + step, static_cast<int>(spec.minValue), static_cast<int>(spec.maxValue)));
          }
          else
          {
            const double step = (spec.maxValue - spec.minValue) * 0.02 * (d > 0 ? 1.0 : -1.0);
            nv = curv + step;
          }

          if (std::fabs(nv - curv) > 1e-9)
          {
            EffectChainDescription edited = CopyDescription(*chain);
            WriteKnob(edited.nodes[static_cast<size_t>(hit.pedal)], hit.index, nv);
            CommitEdit(edited, false);
            SetDirty(false);
          }
        }
      }
      return;
    }

    // Otherwise scroll the board horizontally.
    if (mRECT.Contains(x, y))
    {
      mInteraction.scrollX -= d * 30.f;
      SetDirty(false);
    }
  }

  void OnMouseDblClick(float x, float y, const IMouseMod& mod) override
  {
    HitResult hit = HitTest(x, y);
    if ((hit.action != Hit::Knob && hit.action != Hit::KnobEdit) || !mCallbacks.commit)
      return;
    const EffectChainDescription* chain = &mView;
    if (!chain || hit.pedal < 0 || hit.pedal >= static_cast<int>(chain->nodes.size()))
      return;
    const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(hit.pedal)]);
    if (hit.index >= static_cast<int>(specs.size()))
      return;
    EffectChainDescription edited = CopyDescription(*chain);
    WriteKnob(edited.nodes[static_cast<size_t>(hit.pedal)], hit.index,
              specs[static_cast<size_t>(hit.index)].defaultValue);
    CommitEdit(edited, false);
    SetDirty(false);
  }

  void CommitEdit(const EffectChainDescription& edited, bool structural)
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

  static EffectChainDescription CopyDescription(const EffectChainDescription& src)
  {
    return src;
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


  HitResult HitTest(float x, float y) const
  {
    RefreshLayout();
    HitResult result;
    const EffectChainDescription* chain = &mView;
    const int count = chain ? static_cast<int>(chain->nodes.size()) : 0;
    const IRECT row = mLayout.SlotRow();
    const Layout::ScrollMetrics metrics = mLayout.ComputeScrollMetrics();
    const float pedalW = metrics.pedalW;
    const float itemW = metrics.itemW;
    const int frontSlots = metrics.frontSlots;
    const float lx = (x - row.L) + mInteraction.scrollX;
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
      if (mLayout.MoveLeftRect(pl).Contains(lx, ly)) { result.action = Hit::MoveLeft; return result; }
      if (mLayout.MoveRightRect(pl).Contains(lx, ly)) { result.action = Hit::MoveRight; return result; }
      if (mLayout.RemoveRect(pl).Contains(lx, ly)) { result.action = Hit::Remove; return result; }
      const IRECT foot = mLayout.FootswitchRect(pl);
      if (foot.Contains(lx, ly)) { result.action = Hit::Footswitch; return result; }
      if (std::holds_alternative<ConvolutionReverbParams>(chain->nodes[static_cast<size_t>(i)].params))
      {
        if (mLayout.IRRect(pl).Contains(lx, ly)) { result.action = Hit::LoadIR; return result; }
      }
      const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(i)]);
      if (std::holds_alternative<BasicReverbParams>(chain->nodes[static_cast<size_t>(i)].params))
      {
        // Large reverb dial (top)
        const Layout::ReverbDialGeom reverb = mLayout.ReverbDial(pl);
        if (specs.size() > 1)
        {
          // Only the drawn dial and its value text are interactive; the empty
          // body around them is not.
          if (reverb.value.Contains(lx, ly)) { result.action = Hit::KnobEdit; result.index = 1; return result; }
          if (reverb.circle.Contains(lx, ly)) { result.action = Hit::Knob; result.index = 1; return result; }
        }
        // Split selector (bottom): only the arrows respond.
        const IRECT strip = mLayout.SplitRect(pl);
        if (strip.Contains(lx, ly) && specs.size() > 0)
        {
          if (mLayout.SplitLeftRect(strip).Contains(lx, ly)) { result.action = Hit::ReverbModePrev; result.index = 0; return result; }
          if (mLayout.SplitRightRect(strip).Contains(lx, ly)) { result.action = Hit::ReverbModeNext; result.index = 0; return result; }
          return result;
        }
      }
      else if (std::holds_alternative<TempoDigitalDelayParams>(chain->nodes[static_cast<size_t>(i)].params))
      {
        // top two knobs
        for (int k = 0; k < 2 && k < static_cast<int>(specs.size()); k++)
        {
          const IRECT kc = mLayout.KnobRect(pl, k);
          if (kc.Contains(lx, ly))
          {
            if (mLayout.ValueRect(kc).Contains(lx, ly)) { result.action = Hit::KnobEdit; result.index = k; return result; }
            result.action = Hit::Knob; result.index = k; return result;
          }
        }
        // Split selector (bottom): only the arrows respond.
        const IRECT strip = mLayout.SplitRect(pl);
        if (strip.Contains(lx, ly) && specs.size() > 2)
        {
          if (mLayout.SplitLeftRect(strip).Contains(lx, ly)) { result.action = Hit::ReverbModePrev; result.index = 2; return result; }
          if (mLayout.SplitRightRect(strip).Contains(lx, ly)) { result.action = Hit::ReverbModeNext; result.index = 2; return result; }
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
          const IRECT row = mLayout.ChoiceRowRect(pl, choiceOrder, choiceTotal);
          choiceOrder++;
          if (!row.Contains(lx, ly))
            continue;
          if (mLayout.SplitLeftRect(row).Contains(lx, ly)) { result.action = Hit::ReverbModePrev; result.index = k; return result; }
          if (mLayout.SplitRightRect(row).Contains(lx, ly)) { result.action = Hit::ReverbModeNext; result.index = k; return result; }
          return result;
        }

        for (int k = 0; k < static_cast<int>(specs.size()); k++)
        {
          if (IsChoiceSpec(specs[static_cast<size_t>(k)]))
            continue;
          const IRECT kc = mLayout.KnobRect(pl, KnobGridSlot(specs, k));
          if (!kc.Contains(lx, ly))
            continue;
          if (std::strcmp(specs[static_cast<size_t>(k)].unit, "revmode") == 0 ||
              std::strcmp(specs[static_cast<size_t>(k)].unit, "sub") == 0)
          {
            const IRECT strip(kc.L + 2.f, kc.T + 4.f, kc.R - 2.f, kc.T + 4.f + kSplitH);
            if (mLayout.SplitLeftRect(strip).Contains(lx, ly)) { result.action = Hit::ReverbModePrev; result.index = k; return result; }
            if (mLayout.SplitRightRect(strip).Contains(lx, ly)) { result.action = Hit::ReverbModeNext; result.index = k; return result; }
            return result;
          }
          if (mLayout.ValueRect(kc).Contains(lx, ly))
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
      if (specs.size() > 0) DrawSplit(g, mLayout.SplitRect(pedal), node, 0, specs[0], theme);
    }
    else if (std::holds_alternative<TempoDigitalDelayParams>(node.params))
    {
      // MIX / FEEDBACK knobs on top, slim SUBDIV split at the bottom.
      for (int k = 0; k < 2 && k < static_cast<int>(specs.size()); k++)
        DrawKnob(g, mLayout.KnobRect(pedal, k), node, k, specs[static_cast<size_t>(k)], theme);
      if (specs.size() > 2) DrawSplit(g, mLayout.SplitRect(pedal), node, 2, specs[2], theme);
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
          DrawSplit(g, mLayout.ChoiceRowRect(pedal, choiceOrder, choiceTotal), node, k, spec, theme);
          choiceOrder++;
        }
        else if (std::strcmp(spec.unit, "revmode") == 0 || std::strcmp(spec.unit, "sub") == 0)
        {
          const IRECT cell = mLayout.KnobRect(pedal, gridSlot++);
          DrawSplit(g, IRECT(cell.L + 2.f, cell.T + 4.f, cell.R - 2.f, cell.T + 4.f + kSplitH), node, k, spec, theme);
        }
        else
        {
          DrawKnob(g, mLayout.KnobRect(pedal, gridSlot++), node, k, spec, theme);
        }
      }
    }

    // Convolution reverb IR strip: one clickable field in the current control
    // position, showing the loaded IR name or the load prompt.
    if (isReverb)
    {
      const auto* rp = std::get_if<ConvolutionReverbParams>(&node.params);
      const IRECT ir = mLayout.IRRect(pedal);
      g.FillRoundRect(theme.knob, ir, 4.f);
      g.DrawRoundRect(accent, ir, 4.f, nullptr, 1.f);
      WDL_String label;
      if (rp && !rp->irPath.empty())
      {
        std::string display;

        if (mDisplayNameResolver)
          display = mDisplayNameResolver(rp->irPath);

        if (display.empty())
        {
          const char* slash = std::strrchr(rp->irPath.c_str(), '/');
          const char* back = std::strrchr(rp->irPath.c_str(), '\\');
          const char* name = rp->irPath.c_str();
          if (slash || back)
            name = (slash && (!back || slash > back)) ? slash + 1 : back + 1;
          display = name;
        }

        label.SetFormatted(64, "IR: %s", display.c_str());
      }
      else
        label.Set("LOAD IR (WAV)");

      // Keep long IR names inside the strip instead of letting them run over
      // the neighbouring pedals.
      const IText irText = mSmallText.WithFGColor(theme.dimText);
      const IRECT irTextRect(ir.L + 4.f, ir.T, ir.R - 4.f, ir.B);
      g.DrawText(irText, FitPresetText(g, label.Get(), irText, irTextRect.W()).Get(), irTextRect);
    }

    // Footswitch + LED.
    const IRECT foot = mLayout.FootswitchRect(pedal);
    const float ledR = 4.f;
    g.FillCircle(node.enabled ? theme.ledOn : theme.ledOff, pedal.MW(), foot.T - 6.f, ledR, nullptr);
    g.FillCircle(theme.knob, foot.MW(), foot.MH(), 15.f, nullptr);
    g.DrawCircle(node.enabled ? accent : theme.knobRing, foot.MW(), foot.MH(), 15.f, nullptr, 2.f);

    // In-pedal controls: bare clickable icons, no button plates.
    g.DrawText(mArrowText.WithFGColor(theme.dimText), ICON_FAU_CARET_LEFT, mLayout.MoveLeftRect(pedal));
    g.DrawText(mArrowText.WithFGColor(theme.dimText), ICON_FAU_CARET_RIGHT, mLayout.MoveRightRect(pedal));
    g.DrawText(mTrashText.WithFGColor(theme.iconText), ICON_RI_DELETE_BIN_LINE, mLayout.RemoveRect(pedal));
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

    const IRECT leftBtn = mLayout.SplitLeftRect(rect);
    const IRECT rightBtn = mLayout.SplitRightRect(rect);
    g.DrawLine(theme.knobRing, leftBtn.R, rect.T + 2.f, leftBtn.R, rect.B - 2.f, nullptr, 1.f);
    g.DrawLine(theme.knobRing, rightBtn.L, rect.T + 2.f, rightBtn.L, rect.B - 2.f, nullptr, 1.f);

    g.DrawText(mArrowText.WithFGColor(theme.text), ICON_FAU_CARET_LEFT, leftBtn);
    g.DrawText(mValueText.WithFGColor(theme.text), formatted.Get(), IRECT(leftBtn.R, rect.T, rightBtn.L, rect.B));
    g.DrawText(mArrowText.WithFGColor(theme.text), ICON_FAU_CARET_RIGHT, rightBtn);
  }

  // Large reverb dial drawn from mLayout.ReverbDial(), so the visible circle, its label
  // and value text always match what HitTest() reports.
  void DrawReverbDial(IGraphics& g, const IRECT& pedal, const EffectNode& node, int index, const FxKnobSpec& spec,
                      const FxPedalTheme& theme)
  {
    const double value = ReadKnob(node, index);
    const Layout::ReverbDialGeom d = mLayout.ReverbDial(pedal);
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
    const Layout::DialGeom d = mLayout.DialGeometry(cell, radiusScale);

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
    const EffectChainDescription* chain = &mView;
    if (!chain || index < 0 || index >= static_cast<int>(chain->nodes.size())) return;
    EffectChainDescription edited = CopyDescription(*chain);
    edited.nodes[static_cast<size_t>(index)].enabled = !edited.nodes[static_cast<size_t>(index)].enabled;
    CommitEdit(edited, false);
  }

  void RemoveNode(int index)
  {
    if (!mCallbacks.commit) return;
    const EffectChainDescription* chain = &mView;
    if (!chain || index < 0 || index >= static_cast<int>(chain->nodes.size())) return;
    EffectChainDescription edited = CopyDescription(*chain);
    edited.nodes.erase(edited.nodes.begin() + index);
    CommitEdit(edited, true);
  }

  void MoveNode(int index, int dir)
  {
    if (!mCallbacks.commit) return;
    const EffectChainDescription* chain = &mView;
    if (!chain || index < 0 || index >= static_cast<int>(chain->nodes.size())) return;
    const int target = index + dir;
    if (target < 0 || target >= static_cast<int>(chain->nodes.size())) return;
    EffectChainDescription edited = CopyDescription(*chain);
    std::swap(edited.nodes[static_cast<size_t>(index)], edited.nodes[static_cast<size_t>(target)]);
    CommitEdit(edited, true);
  }

  void AddNode(const FxEffectDescriptor& effect, bool front)
  {
    if (!mCallbacks.commit) return;
    const EffectChainDescription* chain = &mView;
    if (!chain || static_cast<int>(chain->nodes.size()) >= kMaxNodes) return;
    EffectChainDescription edited = CopyDescription(*chain);
    EffectNode node = effect.makeNode();
    if (front)
      edited.nodes.insert(edited.nodes.begin(), node);
    else
      edited.nodes.push_back(node);
    edited.enabled = true;
    CommitEdit(edited, true);
    if (front)
      mInteraction.scrollX = 0.f; // show the newly added front pedal
  }

  void LoadIR(int index)
  {
    if (!mCallbacks.commit || !mCallbacks.chooseIR) return;
    const EffectChainDescription* chain = &mView;
    if (!chain || index < 0 || index >= static_cast<int>(chain->nodes.size())) return;
    // The plugin owns the dialog result: the board may be destroyed by an
    // editor rebuild while the modal dialog is open.
    mCallbacks.chooseIR(index);
  }

  FxBoardCallbacks mCallbacks;
  EffectChainDescription mView; // UI-owned description; never touched by the audio thread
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
    const EffectChainDescription* chain = &mView;
    if (!chain || pedal < 0 || pedal >= static_cast<int>(chain->nodes.size()))
      return;
    const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(pedal)]);
    if (knob < 0 || knob >= static_cast<int>(specs.size()))
      return;
    mInteraction.editPedal = pedal;
    mInteraction.editKnob = knob;

    IGraphics* g = GetUI();
    if (!g) return;

    RefreshLayout();
    const IRECT row = mLayout.SlotRow();
    const Layout::ScrollMetrics metrics = mLayout.ComputeScrollMetrics();
    const float xPedal = row.L + static_cast<float>(metrics.frontSlots + pedal) * metrics.itemW - mInteraction.scrollX;
    const IRECT pedalRect(xPedal, row.T, xPedal + metrics.pedalW, row.B);

    IRECT valRect;
    const FxKnobSpec& spec = specs[static_cast<size_t>(knob)];
    if (std::strcmp(spec.unit, "revmode") == 0 || std::strcmp(spec.unit, "sub") == 0 ||
        std::strcmp(spec.unit, "choice") == 0)
    {
      return; // no text entry for split controls
    }
    if (std::holds_alternative<BasicReverbParams>(chain->nodes[static_cast<size_t>(pedal)].params))
    {
      if (knob == 1) valRect = mLayout.ReverbDial(pedalRect).value;
      else return;
    }
    else
    {
      valRect = mLayout.ValueRect(mLayout.KnobRect(pedalRect, KnobGridSlot(specs, knob)));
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
    if (!mCallbacks.commit || mInteraction.editPedal < 0 || mInteraction.editKnob < 0)
      return;
    const EffectChainDescription* chain = &mView;
    if (!chain || mInteraction.editPedal >= static_cast<int>(chain->nodes.size()))
      return;
    const auto& specs = KnobSpecs(chain->nodes[static_cast<size_t>(mInteraction.editPedal)]);
    if (mInteraction.editKnob >= static_cast<int>(specs.size()))
      return;
    const FxKnobSpec& spec = specs[static_cast<size_t>(mInteraction.editKnob)];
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
    EffectChainDescription edited = CopyDescription(*chain);
    WriteKnob(edited.nodes[static_cast<size_t>(mInteraction.editPedal)], mInteraction.editKnob, v);
    CommitEdit(edited, false);
    mInteraction.editPedal = -1;
    mInteraction.editKnob = -1;
    SetDirty(false);
  }

  mutable Layout mLayout;
  std::function<std::string(const std::string&)> mDisplayNameResolver;
  Interaction mInteraction;
};
