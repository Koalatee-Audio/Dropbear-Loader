#pragma once

// Standalone status readout: CPU load and reported latency in the footer.

#include "IconsFontRemix.h"
#include "UiStyle.h"

// Standalone status uses Remix's CPU and timer glyphs followed by compact
// numbers, left aligned in the footer instead of centred in a left column.
class StatusIconsControl final : public IControl
{
public:
  StatusIconsControl(const IRECT& bounds)
  : IControl(bounds)
  , mIconText(UiFont::kIcon, IColor(255, 178, 186, 198), "RemixIcon", EAlign::Near, EVAlign::Middle)
  , mValueText(UiFont::kFlag, IColor(255, 225, 228, 234), nullptr, EAlign::Near, EVAlign::Middle)
  {
    mIgnoreMouse = true;
    mCpuText.Set("--");
    mLatencyText.Set("-- ms");
  }

  void Draw(IGraphics& g) override
  {
    constexpr float iconWidth = 18.f;
    constexpr float gap = 5.f;
    constexpr float groupGap = 7.f;
    constexpr float cpuValueWidth = 40.f;
    constexpr float latencyValueWidth = 66.f;

    const IRECT cpuIcon(mRECT.L, mRECT.T, mRECT.L + iconWidth, mRECT.B);
    const IRECT cpuValue(cpuIcon.R + gap, mRECT.T, cpuIcon.R + gap + cpuValueWidth, mRECT.B);
    const IRECT timerIcon(cpuValue.R + groupGap, mRECT.T, cpuValue.R + groupGap + iconWidth, mRECT.B);
    const IRECT timerValue(timerIcon.R + gap, mRECT.T, timerIcon.R + gap + latencyValueWidth, mRECT.B);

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
  IText mIconText;
  IText mValueText;
  WDL_String mCpuText;
  WDL_String mLatencyText;
};
