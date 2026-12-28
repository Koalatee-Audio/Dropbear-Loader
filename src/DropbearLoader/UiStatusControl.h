#pragma once

// Standalone status readout: CPU load and reported latency in the footer.

#include "IconsFontRemix.h"
#include "UiStyle.h"

// Standalone status uses Remix's CPU and timer glyphs followed by compact
// numbers, left aligned in the footer instead of centred in a left column.
class StatusIconsControl final : public iplug::igraphics::IControl
{
public:
  StatusIconsControl(const iplug::igraphics::IRECT& bounds)
  : iplug::igraphics::IControl(bounds)
  , mIconText(UiFont::kIcon, iplug::igraphics::IColor(255, 178, 186, 198), "RemixIcon", iplug::igraphics::EAlign::Near, iplug::igraphics::EVAlign::Middle)
  , mValueText(UiFont::kFlag, iplug::igraphics::IColor(255, 225, 228, 234), nullptr, iplug::igraphics::EAlign::Near, iplug::igraphics::EVAlign::Middle)
  {
    mIgnoreMouse = true;
    mCpuText.Set("--");
    mLatencyText.Set("-- ms");
  }

  void Draw(iplug::igraphics::IGraphics& g) override
  {
    constexpr float iconWidth = 18.f;
    constexpr float gap = 5.f;
    constexpr float groupGap = 7.f;
    constexpr float cpuValueWidth = 40.f;
    constexpr float latencyValueWidth = 66.f;

    const iplug::igraphics::IRECT cpuIcon(mRECT.L, mRECT.T, mRECT.L + iconWidth, mRECT.B);
    const iplug::igraphics::IRECT cpuValue(cpuIcon.R + gap, mRECT.T, cpuIcon.R + gap + cpuValueWidth, mRECT.B);
    const iplug::igraphics::IRECT timerIcon(cpuValue.R + groupGap, mRECT.T, cpuValue.R + groupGap + iconWidth, mRECT.B);
    const iplug::igraphics::IRECT timerValue(timerIcon.R + gap, mRECT.T, timerIcon.R + gap + latencyValueWidth, mRECT.B);

    g.DrawText(mIconText, ICON_RI_CPU_LINE, cpuIcon, &mBlend);
    g.DrawText(mValueText, mCpuText.Get(), cpuValue, &mBlend);
    g.DrawText(mIconText, ICON_RI_TIMER_LINE, timerIcon, &mBlend);
    g.DrawText(mValueText, mLatencyText.Get(), timerValue, &mBlend);
  }

  void SetStatus(double cpuPercent, double latencyMs)
  {
    mCpuText.SetFormatted(16, "%.0f%%", cpuPercent);
    mLatencyText.SetFormatted(24, "%.1f ms", latencyMs);
    SetDirty(false);
  }

private:
  iplug::igraphics::IText mIconText;
  iplug::igraphics::IText mValueText;
  WDL_String mCpuText;
  WDL_String mLatencyText;
};
