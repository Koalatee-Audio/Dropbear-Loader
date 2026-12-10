#pragma once

// Preset header controls: icon button, nav split and text entry.
// Split out of the former monolithic UiControls.h; UiControls.h includes
// every UI header as an umbrella.

#include "PresetList.h"
#include "PresetManager.h"
#include "IconsFontRemix.h"
#include "IconsFontaudio.h"
#include "UiStyle.h"

/**
 * Thin scrollbar on the right edge of a fixed-height preset list. Rows reserve
 * this gutter, so the thumb never sits on top of a label or trash icon.
 */
inline IRECT PresetScrollbarRect(const IRECT& list)
{
  return IRECT(list.R - 10.f, list.T + 3.f, list.R - 3.f, list.B - 3.f);
}

inline IRECT PresetScrollbarThumbRect(const IRECT& list, int first, int rows, std::size_t count)
{
  const IRECT track = PresetScrollbarRect(list);
  const float height = PresetList::ThumbHeight(track.H(), rows, count);
  const float top = PresetList::ThumbTop(track.T, track.H(), first, rows, count);
  return IRECT(track.L, top, track.R, top + height);
}

inline void DrawPresetScrollbar(IGraphics& g, const IRECT& list, int first, int rows, std::size_t count)
{
  const IRECT track = PresetScrollbarRect(list);
  g.FillRoundRect(kPresetButtonOffColor, track, 2.f);

  // Keep the full-height thumb visible even when everything fits. It reads as
  // a stable scroll area instead of a control that appears only sometimes.
  g.FillRoundRect(kPresetSecondaryTextColor, PresetScrollbarThumbRect(list, first, rows, count), 2.f);
}

/** Maps a track click to the first item with the thumb centred on the pointer. */
inline int FirstForScrollbarY(float y, const IRECT& list, int rows, std::size_t count)
{
  const IRECT track = PresetScrollbarRect(list);
  const float thumbHeight = PresetList::ThumbHeight(track.H(), rows, count);
  return PresetList::FirstForThumbTop(y - thumbHeight * 0.5f, track.T, track.H(), rows, count);
}

enum class PresetScrollDragTarget
{
  None,
  Folders,
  Presets
};
struct PresetScrollDragState
{
  PresetScrollDragTarget target = PresetScrollDragTarget::None;
  float grabOffset = 0.f;

  void Clear()
  {
    target = PresetScrollDragTarget::None;
    grabOffset = 0.f;
  }

  void Begin(PresetScrollDragTarget nextTarget,
             float y,
             const IRECT& list,
             int first,
             int rows,
             std::size_t count)
  {
    target = nextTarget;
    const IRECT thumb = PresetScrollbarThumbRect(list, first, rows, count);
    grabOffset = std::clamp(y - thumb.T, 0.f, thumb.H());
  }

  bool Apply(float y, int& first, const IRECT& list, int rows, std::size_t count) const
  {
    if (target == PresetScrollDragTarget::None)
      return false;

    const IRECT track = PresetScrollbarRect(list);
    const int next = PresetList::FirstForThumbTop(y - grabOffset, track.T, track.H(), rows, count);
    const int clamped = PresetList::ClampFirst(next, rows, count);

    if (clamped == first)
      return false;

    first = clamped;
    return true;
  }
};

enum class PresetIcon
{
  Save,
  Copy,
  Trash,
  Settings,
  Rename,
  NewPreset,
  Reset,
  AddFolder,
  Plus,
  Folder,
  Close
};
class PresetIconButtonControl final : public IControl
{
public:
  PresetIconButtonControl(const IRECT& bounds, IActionFunction action, PresetIcon icon)
  : IControl(bounds, action)
  , mIcon(icon)
  {
  }

  void Draw(IGraphics& g) override
  {
    // Header actions are plain glyphs: no button body, border or hover fill.
    const IColor iconColor = IsDisabled() ? kPresetSecondaryTextColor
                             : mPressed  ? kPresetSecondaryTextColor
                                         : kPresetPrimaryTextColor;
    DrawIcon(g, mIcon, mRECT, iconColor);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressed = mod.L && !IsDisabled() && mRECT.Contains(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressed)
      return;

    mPressed = false;

    if (!mRECT.Contains(x, y) || IsDisabled())
    {
      SetDirty(false);
      return;
    }

    SetDirty(true);
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressed = false;
  }

  static const char* IconGlyph(PresetIcon icon)
  {
    switch (icon)
    {
      case PresetIcon::Save: return ICON_RI_SAVE_3_LINE;
      case PresetIcon::Copy: return ICON_RI_FILE_COPY_LINE;
      case PresetIcon::Trash: return ICON_RI_DELETE_BIN_LINE;
      case PresetIcon::Settings: return ICON_RI_SETTINGS_3_LINE;
      case PresetIcon::Rename: return ICON_RI_PENCIL_LINE;
      case PresetIcon::NewPreset: return ICON_RI_FILE_ADD_LINE;
      case PresetIcon::Reset: return ICON_RI_ARROW_GO_BACK_LINE;
      case PresetIcon::AddFolder: return ICON_RI_FOLDER_ADD_LINE;
      default: return nullptr;
    }
  }

  static void DrawIcon(IGraphics& g,
                       PresetIcon icon,
                       const IRECT& rect,
                       const IColor& color,
                       const IBlend* pBlend = nullptr)
  {
    if (const char* glyph = IconGlyph(icon))
    {
      const IText iconText(UiFont::kIcon, color, "RemixIcon", EAlign::Center, EVAlign::Middle);
      g.DrawText(iconText, glyph, rect, pBlend);
      return;
    }

    const float cx = rect.MW();
    const float cy = rect.MH();
    const float s = std::min(rect.W(), rect.H());

    switch (icon)
    {
      case PresetIcon::Plus:
      {
        g.DrawLine(color, cx - s * 0.30f, cy, cx + s * 0.30f, cy, pBlend, 1.8f);
        g.DrawLine(color, cx, cy - s * 0.30f, cx, cy + s * 0.30f, pBlend, 1.8f);
        break;
      }
      case PresetIcon::Folder:
      {
        g.DrawLine(color, cx - s * 0.34f, cy - s * 0.24f, cx - s * 0.06f, cy - s * 0.24f, pBlend, 1.4f);
        g.DrawLine(color, cx - s * 0.06f, cy - s * 0.24f, cx + s * 0.02f, cy - s * 0.12f, pBlend, 1.4f);
        g.DrawRect(color, IRECT(cx - s * 0.34f, cy - s * 0.12f, cx + s * 0.34f, cy + s * 0.32f), pBlend, 1.4f);
        break;
      }
      case PresetIcon::Close:
      {
        g.DrawLine(color, cx - s * 0.24f, cy - s * 0.24f, cx + s * 0.24f, cy + s * 0.24f, pBlend, 1.6f);
        g.DrawLine(color, cx + s * 0.24f, cy - s * 0.24f, cx - s * 0.24f, cy + s * 0.24f, pBlend, 1.6f);
        break;
      }
      default: break;
    }
  }

private:
  PresetIcon mIcon;
  bool mPressed = false;
};
class PresetNavControl final : public IControl
{
public:
  static constexpr float kArrowWidth = 22.f;

  PresetNavControl(const IRECT& bounds, IActionFunction onPrev, IActionFunction onBrowse, IActionFunction onNext,
                   const IText& nameText, const IText& arrowText)
  : IControl(bounds)
  , mOnPrev(std::move(onPrev))
  , mOnBrowse(std::move(onBrowse))
  , mOnNext(std::move(onNext))
  , mNameText(nameText)
  , mArrowText(arrowText)
  {
    mNameText.mAlign = EAlign::Center;
    mNameText.mVAlign = EVAlign::Middle;
    mArrowText.mAlign = EAlign::Center;
    mArrowText.mVAlign = EVAlign::Middle;
  }

  /** No folder line: the browse popup is where folders are chosen. */
  void SetInfo(const char* name, bool dirty)
  {
    mLoaded = name != nullptr && name[0] != '\0';

    // The caller supplies the "New Preset" fallback. Keep the stored name's
    // original case; uppercasing UTF-8 bytes was locale-dependent.
    std::string display(dirty ? "* " : "");

    if (mLoaded)
      display += name;

    mName.Set(display.c_str());
    SetDirty(false);
  }

  void SetArrowsEnabled(bool enabled)
  {
    if (!enabled && (mPressed == Segment::Prev || mPressed == Segment::Next))
      mPressed = Segment::None;

    mArrowsEnabled = enabled;
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    constexpr float kRadius = 4.f;
    IBlend dimArrow = mBlend;
    dimArrow.mWeight = GRAYED_ALPHA;
    const IBlend* pArrowBlend = mArrowsEnabled ? nullptr : &dimArrow;
    const IText arrowText = mArrowsEnabled ? mArrowText
                                           : mArrowText.WithFGColor(IColor(255, 118, 126, 138));

    const IColor prevFill = ArrowFill(Segment::Prev);
    const IColor nextFill = ArrowFill(Segment::Next);
    const IColor nameFill = mLoaded ? kPresetSelectedFillColor : kPresetButtonOffColor;

    // Only the outside corners are rounded. The two inner joins stay square,
    // with the same short separator lines used by the other split controls.
    g.FillRoundRect(prevFill, PrevRect(), kRadius, 0.f, kRadius, 0.f, pArrowBlend);
    g.FillRect(nameFill, NameRect());
    g.FillRoundRect(nextFill, NextRect(), 0.f, kRadius, 0.f, kRadius, pArrowBlend);
    g.DrawRoundRect(kPresetPanelBorderColor, FramedButtonRect(mRECT), kRadius, nullptr, 1.f);
    g.DrawLine(kPresetPanelBorderColor, PrevRect().R, mRECT.T + 3.f, PrevRect().R, mRECT.B - 3.f, nullptr, 1.f);
    g.DrawLine(kPresetPanelBorderColor, NameRect().R, mRECT.T + 3.f, NameRect().R, mRECT.B - 3.f, nullptr, 1.f);

    g.DrawText(arrowText, ICON_FAU_CARET_LEFT, PrevRect(), pArrowBlend);

    const IRECT textRect(NameRect().GetPadded(-11.f, 0.f, -11.f, 0.f));
    g.DrawText(mNameText, FitPresetText(g, mName.Get(), mNameText, textRect.W()).Get(), textRect);

    g.DrawText(arrowText, ICON_FAU_CARET_RIGHT, NextRect(), pArrowBlend);
  }

  void OnMouseOver(float x, float y, const IMouseMod& mod) override
  {
    IControl::OnMouseOver(x, y, mod);

    const Segment next = SegmentAt(x, y);

    if (next != mHovered)
    {
      mHovered = next;
      SetDirty(false);
    }
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mHovered = Segment::None;
    mPressed = Segment::None;
    SetDirty(false);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    if (!mod.L)
    {
      mPressed = Segment::None;
      return;
    }

    Segment segment = SegmentAt(x, y);

    if (!mArrowsEnabled && (segment == Segment::Prev || segment == Segment::Next))
      segment = Segment::None;

    mPressed = segment;
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    const Segment released = mPressed;
    mPressed = Segment::None;

    if (released != Segment::None && mRECT.Contains(x, y) && released == SegmentAt(x, y))
    {
      if (released == Segment::Prev && mOnPrev)
        mOnPrev(this);
      else if (released == Segment::Name && mOnBrowse)
        mOnBrowse(this);
      else if (released == Segment::Next && mOnNext)
        mOnNext(this);
    }

    SetDirty(false);
  }

private:
  enum class Segment
  {
    None,
    Prev,
    Name,
    Next
  };

  IRECT PrevRect() const { return IRECT(mRECT.L, mRECT.T, mRECT.L + kArrowWidth, mRECT.B); }
  IRECT NextRect() const { return IRECT(mRECT.R - kArrowWidth, mRECT.T, mRECT.R, mRECT.B); }
  IRECT NameRect() const { return IRECT(PrevRect().R, mRECT.T, NextRect().L, mRECT.B); }

  Segment SegmentAt(float x, float y) const
  {
    if (!mRECT.Contains(x, y))
      return Segment::None;
    if (x < PrevRect().R)
      return Segment::Prev;
    if (x < NameRect().R)
      return Segment::Name;
    return Segment::Next;
  }

  IColor ArrowFill(Segment segment) const
  {
    if (!mArrowsEnabled)
      return kPresetButtonOffColor;
    if (mPressed == segment)
      return kPresetSelectedFillColor.WithContrast(0.2f);
    if (mHovered == segment)
      return kPresetSelectedFillColor.WithContrast(0.12f);
    return kPresetSelectedFillColor;
  }

  IActionFunction mOnPrev;
  IActionFunction mOnBrowse;
  IActionFunction mOnNext;
  IText mNameText;
  IText mArrowText;
  WDL_String mName;
  Segment mHovered = Segment::None;
  Segment mPressed = Segment::None;
  bool mLoaded = false;
  bool mArrowsEnabled = false;
};
class PresetTextEntryControl final : public IControl
{
public:
  using CommitFunc = std::function<void(const char*)>;

  PresetTextEntryControl(const IRECT& bounds,
                         const char* initial,
                         const char* placeholder,
                         const IText& text,
                         CommitFunc commit)
  : IControl(bounds)
  , mText(text)
  , mPlaceholder(placeholder)
  , mCommit(std::move(commit))
  {
    mValue.Set(initial != nullptr ? initial : "");
    SetTextEntryLength(static_cast<int>(PresetManager::kMaxNameLength));
  }

  void SetText(const char* value)
  {
    mValue.Set(value != nullptr ? value : "");
    SetDirty(false);
  }

  void SetPlaceholder(const char* value)
  {
    mPlaceholder.Set(value != nullptr ? value : "");
    SetDirty(false);
  }

  const char* GetText() const { return mValue.Get(); }

  void Draw(IGraphics& g) override
  {
    g.FillRoundRect(kPresetButtonOffColor, mRECT, 4.f);
    g.DrawRoundRect(kPresetPanelBorderColor, mRECT, 4.f, nullptr, 1.f);

    // Positive GetPadded expands, so negative values inset the editor text.
    const IRECT textRect = TextEntryRect();

    if (mValue.GetLength() > 0)
      g.DrawText(mText, mValue.Get(), textRect);
    else
      g.DrawText(mText.WithFGColor(kPresetSecondaryTextColor), mPlaceholder.Get(), textRect);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressed = mod.L && !IsDisabled() && mRECT.Contains(x, y);
    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    if (!mPressed)
      return;

    mPressed = false;

    if (!mRECT.Contains(x, y) || IsDisabled())
      return;

    if (IGraphics* pGraphics = GetUI())
    {
      const IText entryText =
        WithTextEntryColors(mText, kPresetButtonOffColor, kPresetPrimaryTextColor).WithVAlign(EVAlign::Middle);
      pGraphics->CreateTextEntry(*this, entryText, TextEntryRect(), mValue.Get());
    }
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mPressed = false;
  }

  void OnTextEntryCompletion(const char* str, int valIdx) override
  {
    mValue.Set(str != nullptr ? str : "");
    SetDirty(false);

    if (mCommit)
      mCommit(mValue.Get());
  }

private:
  /** Same inset for the drawn value and its text entry. */
  IRECT TextEntryRect() const { return InsetTextEntryRect(mRECT, 12.f, 5.f); }

  IText mText;
  WDL_String mValue;
  WDL_String mPlaceholder;
  CommitFunc mCommit;
  bool mPressed = false;
};
