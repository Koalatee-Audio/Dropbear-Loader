#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>

/**
 * A preset as shown by the browser. `folder` is empty for the root folder;
 * `name` is the stored file stem. The label adds the folder only for the
 * All Presets view, where presets from different folders can share a name.
 */
struct PresetItem
{
  std::string folder;
  std::string name;

  std::string Label() const { return folder.empty() ? name : folder + " / " + name; }
};

/**
 * Pure scroll/index maths shared by the scrolling preset browser and its tests.
 * Keeping it independent of IGraphics lets the tests cover the exact
 * row-to-item mapping that used to index past the end of a folder list.
 */
namespace PresetList
{
/** Stable identity for click de-duplication and current-row matching. */
inline std::string Key(const PresetItem& item)
{
  return item.folder + '\n' + item.name;
}

/** Number of rows that fit in the fixed-height lists. */
inline int MaxFirst(int rows, std::size_t count)
{
  if (rows <= 0)
    return 0;

  return std::max(0, static_cast<int>(count) - rows);
}

/** Largest valid first visible item, or 0 for a list that fits entirely. */
inline int ClampFirst(int first, int rows, std::size_t count)
{
  if (first < 0)
    return 0;

  return std::min(first, MaxFirst(rows, count));
}

/** Thumb height for a track that always shows a scrollbar. */
inline float ThumbHeight(float trackHeight, int rows, std::size_t count)
{
  if (trackHeight <= 0.f || rows <= 0)
    return 0.f;

  return count <= static_cast<std::size_t>(rows)
           ? trackHeight
           : std::max(18.f, trackHeight * static_cast<float>(rows) / static_cast<float>(count));
}

/** Thumb top for a given first visible item. */
inline float ThumbTop(float trackTop, float trackHeight, int first, int rows, std::size_t count)
{
  const float thumbHeight = ThumbHeight(trackHeight, rows, count);
  const int maxFirst = MaxFirst(rows, count);
  const float position = maxFirst > 0 ? static_cast<float>(ClampFirst(first, rows, count)) /
                                            static_cast<float>(maxFirst)
                                      : 0.f;
  return trackTop + (trackHeight - thumbHeight) * position;
}

/** Inverse of ThumbTop, used while dragging the thumb. */
inline int FirstForThumbTop(float thumbTop, float trackTop, float trackHeight, int rows, std::size_t count)
{
  const float thumbHeight = ThumbHeight(trackHeight, rows, count);
  const float travel = std::max(0.f, trackHeight - thumbHeight);

  if (travel <= 0.f)
    return 0;

  const float position = std::clamp((thumbTop - trackTop) / travel, 0.f, 1.f);
  return ClampFirst(static_cast<int>(std::lround(position * MaxFirst(rows, count))), rows, count);
}

/** Scrolls an item into view, centred when the list is long enough. */
inline int FirstForItem(int index, int rows, std::size_t count)
{
  if (index < 0 || rows <= 0)
    return 0;

  return ClampFirst(index - rows / 2, rows, count);
}

inline int ItemIndex(int first, int row)
{
  return first + row;
}

/**
 * Returns the row within the visible window, or -1 when the point is outside
 * the window or maps to an item that no longer exists. Callers add first.
 */
inline int RowForY(float y, float top, float rowHeight, int first, int rows, std::size_t count)
{
  if (rowHeight <= 0.f || rows <= 0 || y < top)
    return -1;

  const int row = static_cast<int>((y - top) / rowHeight);
  const int index = ItemIndex(first, row);

  return row >= 0 && row < rows && index >= 0 && static_cast<std::size_t>(index) < count ? row : -1;
}

/** Mouse-wheel notches to rows. Positive iPlug2 wheel values scroll up. */
inline int RowsForWheel(float delta, float& accumulator, int rowsPerNotch = 3)
{
  if (rowsPerNotch <= 0)
    return 0;

  accumulator += delta;
  int notches = 0;

  while (accumulator >= 1.f && notches < 2)
  {
    ++notches;
    accumulator -= 1.f;
  }

  while (accumulator <= -1.f && notches > -2)
  {
    --notches;
    accumulator += 1.f;
  }

  if (notches == 2 && accumulator > 0.f)
    accumulator = 0.f;
  if (notches == -2 && accumulator < 0.f)
    accumulator = 0.f;

  return -notches * rowsPerNotch;
}

inline int RowsForWheel(float delta, int rowsPerNotch = 3)
{
  const int notches = std::clamp(static_cast<int>(std::lround(delta)), -2, 2);
  return -notches * rowsPerNotch;
}
} // namespace PresetList
