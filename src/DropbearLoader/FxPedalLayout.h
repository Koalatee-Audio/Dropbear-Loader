#pragma once

#include <algorithm>

#include "IControl.h"

// Pedal-board geometry: the pedal row layout, its scroll metrics and the
// dial geometry shared by drawing, hit-testing and mouse handling.
struct FxPedalLayout
{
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

  iplug::igraphics::IRECT bounds;
  int nodeCount = 0;
  float scrollX = 0.f;

  void Refresh(const iplug::igraphics::IRECT& r, int count, float scroll)
  {
    bounds = r;
    nodeCount = count;
    scrollX = scroll;
  }
  static float PedalWidthForRow(float rowWidth)
  {
    return std::min(kPedalMaxW, (rowWidth - kPedalGap) / 2.f);
  }

  iplug::igraphics::IRECT SlotRow() const
  {
    // Standard spacing only: 8 px above the pedals and 8 px between the pedal
    // bottom and the scrollbar (which sits at B-14..B-8).
    constexpr float kPad = 8.f;
    constexpr float kScrollZone = 22.f;
    return iplug::igraphics::IRECT(bounds.L + kPad, bounds.T + kPad, bounds.R - kPad, bounds.B - kScrollZone);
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
    iplug::igraphics::IRECT track;
    iplug::igraphics::IRECT thumb;
    bool scrollable = false;
  };

  ScrollbarMetrics ComputeScrollbarMetrics(const ScrollMetrics& metrics) const
  {
    constexpr float kThumbH = 6.f;
    constexpr float kThumbMinW = 24.f;
    const iplug::igraphics::IRECT row = SlotRow();
    const float sbY = bounds.B - 14.f;

    ScrollbarMetrics sb;
    sb.track = iplug::igraphics::IRECT(row.L, sbY, row.R, sbY + kThumbH);
    sb.scrollable = metrics.maxScroll > 0.5f;

    const float thumbW =
      sb.scrollable ? std::max(kThumbMinW, row.W() * (row.W() / (row.W() + metrics.maxScroll))) : sb.track.W();
    const float thumbX =
      sb.scrollable ? (sb.track.L + (sb.track.W() - thumbW) * (scrollX / metrics.maxScroll)) : sb.track.L;
    sb.thumb = iplug::igraphics::IRECT(thumbX, sbY, thumbX + thumbW, sbY + kThumbH);
    return sb;
  }

  iplug::igraphics::IRECT KnobRect(const iplug::igraphics::IRECT& pedal, int index) const
  {
    const float cols = 2.f;
    const float cellW = (pedal.W() - kKnobPad * 2.f) / cols;
    const int col = index % 2;
    const int row = index / 2;
    return iplug::igraphics::IRECT(pedal.L + kKnobPad + static_cast<float>(col) * cellW,
                 pedal.T + kKnobTop + static_cast<float>(row) * kKnobCellH,
                 pedal.L + kKnobPad + static_cast<float>(col) * cellW + cellW,
                 pedal.T + kKnobTop + static_cast<float>(row) * kKnobCellH + kKnobCellH);
  }

  /**
   * Full-width selector rows stacked above the footswitch. \p order is the
   * selector's position among the pedal's selectors (0 = topmost), \p total the
   * number of rows, so the last selector sits closest to the footswitch.
   */
  iplug::igraphics::IRECT ChoiceRowRect(const iplug::igraphics::IRECT& pedal, int order, int total) const
  {
    const iplug::igraphics::IRECT foot = FootswitchRect(pedal);
    constexpr float kRowH = 24.f;
    constexpr float kRowGap = 6.f;
    const float bottom = foot.T - 18.f - static_cast<float>(total - 1 - order) * (kRowH + kRowGap);
    return iplug::igraphics::IRECT(pedal.L + 10.f, bottom - kRowH, pedal.R - 10.f, bottom);
  }

  iplug::igraphics::IRECT FootswitchRect(const iplug::igraphics::IRECT& pedal) const
  {
    return iplug::igraphics::IRECT(pedal.MW() - 20.f, pedal.B - 38.f, pedal.MW() + 20.f, pedal.B - 2.f);
  }

  // Slim split selector: bottom-anchored, a standard gap above the LED and
  // footswitch group.
  iplug::igraphics::IRECT SplitRect(const iplug::igraphics::IRECT& pedal) const
  {
    const iplug::igraphics::IRECT foot = FootswitchRect(pedal);
    return iplug::igraphics::IRECT(pedal.L + 10.f, foot.T - 18.f - kSplitH, pedal.R - 10.f, foot.T - 18.f);
  }

  static iplug::igraphics::IRECT SplitLeftRect(const iplug::igraphics::IRECT& strip)
  {
    return iplug::igraphics::IRECT(strip.L, strip.T, strip.L + kSplitArrowW, strip.B);
  }

  static iplug::igraphics::IRECT SplitRightRect(const iplug::igraphics::IRECT& strip)
  {
    return iplug::igraphics::IRECT(strip.R - kSplitArrowW, strip.T, strip.R, strip.B);
  }

  // Position/remove controls live inside the pedal as plain clickable icons.
  // Left/right carets flank the footswitch at the bottom; the trash icon sits
  // in the top-right corner with a standard margin.
  iplug::igraphics::IRECT MoveLeftRect(const iplug::igraphics::IRECT& pedal) const
  {
    const iplug::igraphics::IRECT foot = FootswitchRect(pedal);
    return iplug::igraphics::IRECT(pedal.L + kIconPad, foot.MH() - 12.f, pedal.L + kIconPad + 24.f, foot.MH() + 12.f);
  }

  iplug::igraphics::IRECT MoveRightRect(const iplug::igraphics::IRECT& pedal) const
  {
    const iplug::igraphics::IRECT foot = FootswitchRect(pedal);
    return iplug::igraphics::IRECT(pedal.R - kIconPad - 24.f, foot.MH() - 12.f, pedal.R - kIconPad, foot.MH() + 12.f);
  }

  iplug::igraphics::IRECT RemoveRect(const iplug::igraphics::IRECT& pedal) const
  {
    return iplug::igraphics::IRECT(pedal.R - kIconPad - 16.f, pedal.T + kIconPad, pedal.R - kIconPad, pedal.T + kIconPad + 16.f);
  }

  // IR file row: a slim main-section-style strip above the footswitch.
  iplug::igraphics::IRECT IRRect(const iplug::igraphics::IRECT& pedal) const
  {
    const iplug::igraphics::IRECT foot = FootswitchRect(pedal);
    return iplug::igraphics::IRECT(pedal.L + 10.f, foot.T - 50.f, pedal.R - 10.f, foot.T - 22.f);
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

  static DialGeom DialGeometry(const iplug::igraphics::IRECT& cell, float scale = 1.f)
  {
    const float r = kKnobRadius * scale;
    const float groupH = 2.f * r + 31.f;
    const float groupTop = cell.T + std::max(0.f, (cell.H() - groupH) * 0.5f);
    return { cell.MW(), groupTop + r, r };
  }

  static iplug::igraphics::IRECT ValueRect(const iplug::igraphics::IRECT& cell, float scale = 1.f)
  {
    const DialGeom d = DialGeometry(cell, scale);
    return iplug::igraphics::IRECT(cell.L, d.cy + d.r + 16.f, cell.R, d.cy + d.r + 31.f);
  }

  // One source of truth for the reverb pedal's large dial: the circle is
  // centred in the free area between the name and the split selector, with the
  // label/value text right below it. Draw and hit-testing both use this.
  struct ReverbDialGeom
  {
    iplug::igraphics::IRECT circle;
    iplug::igraphics::IRECT label;
    iplug::igraphics::IRECT value;
  };

  ReverbDialGeom ReverbDial(const iplug::igraphics::IRECT& pedal) const
  {
    // Rebuilt from scratch: the dial is centred in the whole pedal body (not
    // in the leftover space above the selector), so its position is obvious
    // and never depends on the split distance.
    const iplug::igraphics::IRECT area(pedal.L + 16.f, kKnobTop, pedal.R - 16.f, SplitRect(pedal).T - 8.f);
    const float r = kKnobRadius * 1.6f;
    const float cx = area.MW();
    const float cy = pedal.MH() - 8.f;
    return { iplug::igraphics::IRECT(cx - r, cy - r, cx + r, cy + r),
             iplug::igraphics::IRECT(area.L, cy + r + 1.f, area.R, cy + r + 16.f),
             iplug::igraphics::IRECT(area.L, cy + r + 16.f, area.R, cy + r + 31.f) };
  }

  static iplug::igraphics::IRECT DialBounds(const iplug::igraphics::IRECT& cell, float scale = 1.f)
  {
    const DialGeom d = DialGeometry(cell, scale);
    return iplug::igraphics::IRECT(d.cx - d.r, d.cy - d.r, d.cx + d.r, d.cy + d.r);
  }
};
