#pragma once

// Row geometry and small drawing helpers for the library browser list. Kept
// apart from the popup so filtering and event handling can be read without
// the row painting code.

#include <algorithm>
#include <cmath>

#include "IControl.h"

namespace LibraryBrowser
{
constexpr float kRowHeight = 22.f;
constexpr float kDetailColumnWidth = 300.f;

struct RowLayout
{
  iplug::igraphics::IRECT cell;
  iplug::igraphics::IRECT name;
  iplug::igraphics::IRECT detail;
  iplug::igraphics::IRECT favourite;
  iplug::igraphics::IRECT rename;
  iplug::igraphics::IRECT details;
  iplug::igraphics::IRECT deleteIcon;
  float contentRight = 0.f;
};

/** One source of truth for row drawing, hit-testing and inline editing. */
inline RowLayout ComputeRowLayout(const iplug::igraphics::IRECT& list, int row, bool manageMode)
{
  RowLayout layout;
  layout.cell = iplug::igraphics::IRECT(list.L, list.T + static_cast<float>(row) * kRowHeight, list.R,
                                        list.T + static_cast<float>(row + 1) * kRowHeight);
  layout.contentRight = layout.cell.R - 16.f;

  const float right = layout.cell.R - 14.f;
  layout.favourite = iplug::igraphics::IRECT(right - 78.f, layout.cell.T + 3.f, right - 60.f, layout.cell.B - 3.f);
  layout.rename = iplug::igraphics::IRECT(right - 58.f, layout.cell.T + 3.f, right - 40.f, layout.cell.B - 3.f);
  layout.details = iplug::igraphics::IRECT(right - 38.f, layout.cell.T + 3.f, right - 20.f, layout.cell.B - 3.f);
  layout.deleteIcon = iplug::igraphics::IRECT(right - 18.f, layout.cell.T + 3.f, right, layout.cell.B - 3.f);

  const float actionsLeft = manageMode ? layout.favourite.L : layout.contentRight;
  layout.detail = iplug::igraphics::IRECT(actionsLeft - kDetailColumnWidth, layout.cell.T, actionsLeft - 6.f,
                                         layout.cell.B);
  layout.name = iplug::igraphics::IRECT(layout.cell.L + 10.f, layout.cell.T, layout.detail.L - 6.f, layout.cell.B);
  return layout;
}

/** Five-point star: filled as pentagon + five triangles, or a line outline. */
inline void DrawStar(iplug::igraphics::IGraphics& g, const iplug::igraphics::IRECT& rect, bool filled,
                     const iplug::igraphics::IColor& color)
{
  constexpr float kPi = 3.14159265f;
  const float cx = rect.MW();
  const float cy = rect.MH();
  const float outer = std::min(rect.W(), rect.H()) * 0.45f;
  const float inner = outer * 0.45f;

  float xs[10];
  float ys[10];

  for (int i = 0; i < 10; i++)
  {
    const float angle = -kPi / 2.f + static_cast<float>(i) * kPi / 5.f;
    const float radius = (i % 2 == 0) ? outer : inner;
    xs[i] = cx + std::cos(angle) * radius;
    ys[i] = cy + std::sin(angle) * radius;
  }

  if (filled)
  {
    float ix[5];
    float iy[5];

    for (int i = 0; i < 5; i++)
    {
      ix[i] = xs[(i * 2 + 1) % 10];
      iy[i] = ys[(i * 2 + 1) % 10];
    }

    g.FillConvexPolygon(color, ix, iy, 5);

    for (int i = 0; i < 5; i++)
    {
      const int outerIndex = i * 2;
      const int innerA = (outerIndex + 9) % 10;
      const int innerB = (outerIndex + 1) % 10;
      float tx[3] = {xs[outerIndex], xs[innerA], xs[innerB]};
      float ty[3] = {ys[outerIndex], ys[innerA], ys[innerB]};
      g.FillConvexPolygon(color, tx, ty, 3);
    }
  }
  else
  {
    for (int i = 0; i < 10; i++)
    {
      const int next = (i + 1) % 10;
      g.DrawLine(color, xs[i], ys[i], xs[next], ys[next], nullptr, 1.2f);
    }
  }
}
} // namespace LibraryBrowser
