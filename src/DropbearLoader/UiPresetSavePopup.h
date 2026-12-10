#pragma once

// Save As / save-copy popup: name field and destination folder list.

#include "IconsFontRemix.h"
#include "PresetManager.h"
#include "UiButtons.h"
#include "UiModal.h"
#include "UiPresetControls.h"
#include "UiStyle.h"

class PresetSaveCopyPopupControl final : public ModalPopupControl
{
public:
  struct Actions
  {
    /** folder then name; the caller saves and switches to the result. */
    std::function<void(const std::string&, const std::string&)> onSave;
    std::function<void()> onCancel;
  };

  PresetSaveCopyPopupControl(const IRECT& bounds, const IRECT& panelBounds, Actions actions)
  : ModalPopupControl(bounds, panelBounds)
  , mActions(std::move(actions))
  {
    mTitle.Set("SAVE AS");
    mSaveLabel.Set("SAVE");
    SetIgnoreMouse(false);
    mAttachFunc = [this, panelBounds](IContainerBase*, const IRECT&) { Build(panelBounds); };
  }

  void SetFolders(const std::vector<std::string>& folders, const std::string& selectedFolder)
  {
    std::vector<std::string> nextFolders;
    nextFolders.push_back("");
    nextFolders.insert(nextFolders.end(), folders.begin(), folders.end());

    mFolders = std::move(nextFolders);
    mSelectedFolder = selectedFolder;
    mFolderFirst = PresetList::ClampFirst(mFolderFirst, kRows, mFolders.size());
    ShowSelection(mFolders, mSelectedFolder, mFolderFirst);

    SetDirty(false);
  }

  void SetName(const char* name)
  {
    if (mNameEntry)
      mNameEntry->SetText(name != nullptr ? name : "");

    UpdateSaveAvailability();
    SetDirty(false);
  }

  /** true starts with an empty name for New Preset; false is Save As. */
  void SetNewPreset(bool newPreset)
  {
    mNewPreset = newPreset;
    mTitle.Set(newPreset ? "SAVE NEW PRESET" : "SAVE AS");
    mSaveLabel.Set("SAVE");

    if (mSaveButton)
      mSaveButton->SetLabel(mSaveLabel.Get());

    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    DrawChrome(g);

    const IText title(UiFont::kPopupTitle, EAlign::Center, COLOR_WHITE);
    g.DrawText(title, mTitle.Get(), IRECT(mPanelBounds.L + 8.f, mPanelBounds.T + 10.f, mPanelBounds.R - 44.f,
                                          mPanelBounds.T + 36.f));

    const IText hint(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    const bool hasError = mError.GetLength() > 0;

    if (hasError && mFolderError)
      g.DrawText(hint.WithFGColor(IColor(255, 235, 120, 90)), FitPresetText(g, mError.Get(), hint, mFolderLabel.W()).Get(),
                 mFolderLabel);
    else
      g.DrawText(hint, "Folder", mFolderLabel);

    if (hasError && !mFolderError)
      g.DrawText(hint.WithFGColor(IColor(255, 235, 120, 90)), FitPresetText(g, mError.Get(), hint, mNameLabel.W()).Get(),
                 mNameLabel);
    else
      g.DrawText(hint, "Preset name", mNameLabel);

    DrawFolderList(g);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressedFolderRow = -1;
    mPressOutside = false;

    if (!mod.L || !mRECT.Contains(x, y))
      return;

    if (!mPanelBounds.Contains(x, y))
    {
      mPressOutside = true;
      return;
    }

    if (PresetScrollbarRect(mFolderList).Contains(x, y))
    {
      // Capture the grab offset before changing first, or the thumb jumps.
      mScrollDrag.Begin(PresetScrollDragTarget::Folders, y, mFolderList, mFolderFirst, kRows, mFolders.size());

      if (!PresetScrollbarThumbRect(mFolderList, mFolderFirst, kRows, mFolders.size()).Contains(x, y))
        mFolderFirst = FirstForScrollbarY(y, mFolderList, kRows, mFolders.size());

      SetDirty(false);
      return;
    }

    mPressedFolderRow = RowAt(x, y, mFolderList, mFolderFirst, mFolders.size());
    SetDirty(false);
  }

  void OnMouseDrag(float x, float y, float dX, float dY, const IMouseMod& mod) override
  {
    if (mScrollDrag.Apply(y, mFolderFirst, mFolderList, kRows, mFolders.size()))
      SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    mScrollDrag.Clear();

    const bool pressedOutside = mPressOutside;
    mPressOutside = false;

    if (pressedOutside && mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y))
    {
      Cancel();
      return;
    }

    const int pressed = mPressedFolderRow;
    mPressedFolderRow = -1;

    if (pressed < 0 || !mRECT.Contains(x, y) || !mPanelBounds.Contains(x, y))
      return;

    if (RowAt(x, y, mFolderList, mFolderFirst, mFolders.size()) != pressed)
      return;

    const int index = PresetList::ItemIndex(mFolderFirst, pressed);

    if (index >= 0 && index < static_cast<int>(mFolders.size()))
    {
      mSelectedFolder = mFolders[static_cast<size_t>(index)];
      SetDirty(false);
    }
  }

  void OnMouseOut() override
  {
    IContainerBase::OnMouseOut();
    mPressedFolderRow = -1;
    mPressOutside = false;
    mScrollDrag.Clear();
  }

  void OnMouseWheel(float x, float y, const IMouseMod& mod, float d) override
  {
    if (!mFolderList.Contains(x, y))
      return;

    // Pass the raw delta through; PresetList accumulates fractional notches.
    mFolderFirst =
      PresetList::ClampFirst(mFolderFirst + PresetList::RowsForWheel(d, mWheelAccumulator), kRows, mFolders.size());
    SetDirty(false);
  }

private:
  static constexpr int kRows = 6;
  static constexpr float kRowHeight = 20.f;

  void Build(const IRECT& panel)
  {
    const float left = panel.L + 18.f;
    const float right = panel.R - 18.f;
    const IText fieldText = FieldText();

    mNameLabel = IRECT(left + 8.f, panel.T + 40.f, right - 8.f, panel.T + 54.f);
    mNameEntry = new PresetTextEntryControl(IRECT(left, panel.T + 56.f, right, panel.T + 80.f), "", "Preset name",
                                            fieldText, [this](const char*) { UpdateSaveAvailability(); });
    AddChildControl(mNameEntry);

    // With no folder field, the label sits just above the selection list.
    mFolderLabel = IRECT(left + 8.f, panel.T + 116.f, right - 8.f, panel.T + 130.f);
    mFolderList = IRECT(left, panel.T + 140.f, right, panel.T + 140.f + kRows * kRowHeight);

    const float buttonTop = panel.B - 38.f;
    const float buttonBottom = panel.B - 12.f;
    const float buttonWidth = (right - left - 8.f) * 0.5f;
    const IText buttonText(UiFont::kFlag, kPresetPrimaryTextColor, nullptr, EAlign::Center, EVAlign::Middle);

    mSaveButton = new ActionButtonControl(IRECT(left, buttonTop, left + buttonWidth, buttonBottom),
                                          [this](IControl*) { Save(); }, mSaveLabel.Get(), kPresetSelectedFillColor,
                                          buttonText);
    AddChildControl(mSaveButton);
    AddChildControl(new ActionButtonControl(
      IRECT(left + buttonWidth + 8.f, buttonTop, right, buttonBottom), [this](IControl*) { Cancel(); }, "CANCEL",
      kPresetButtonOffColor, buttonText));

    AddChildControl(new ActionButtonControl(
      CloseButtonRect(), [this](IControl*) { Cancel(); },
      ICON_RI_CLOSE_FILL, kPresetButtonOffColor, kPresetCloseIconText, false));

    SetEscapeAction([this]() { Cancel(); });
    SetDefaultAction([this]() {
      if (mSaveButton && !mSaveButton->IsDisabled())
        Save();
    });

    UpdateSaveAvailability();
  }

  void Save()
  {
    const std::string folder = mSelectedFolder;
    const std::string name = mNameEntry ? mNameEntry->GetText() : "";

    if (!PresetManager::IsValidName(name))
    {
      SetError("Invalid preset name", false);
      return;
    }

    if (!folder.empty() && !PresetManager::IsValidFolder(folder))
    {
      SetError("Invalid folder name", true);
      return;
    }

    mError.Set("");
    mFolderError = false;

    if (mActions.onSave)
      mActions.onSave(folder, name);

    Hide(true);
  }

  void Cancel()
  {
    Hide(true);

    if (mActions.onCancel)
      mActions.onCancel();
  }

  void UpdateSaveAvailability()
  {
    // Any edit clears the last validation error; the next Save revalidates.
    mError.Set("");
    mFolderError = false;

    if (mSaveButton)
      mSaveButton->SetDisabled(mNameEntry == nullptr || mNameEntry->GetText()[0] == '\0');
  }

  void SetError(const char* message, bool folderError)
  {
    mError.Set(message != nullptr ? message : "");
    mFolderError = folderError;
    SetDirty(false);
  }

  /** Root is the browser's "All Presets" row, so use that label here too. */
  static const char* FolderLabel(const std::string& folder)
  {
    return folder.empty() ? "All Presets" : folder.c_str();
  }

  static IText FieldText()
  {
    return IText(UiFont::kValue, IColor(255, 225, 228, 234), nullptr, EAlign::Near, EVAlign::Middle);
  }

  void DrawFolderList(IGraphics& g) const
  {
    const IText rowText = FieldText();

    for (int row = 0; row < kRows; row++)
    {
      const int index = PresetList::ItemIndex(mFolderFirst, row);
      const IRECT cell(mFolderList.L, mFolderList.T + row * kRowHeight, mFolderList.R,
                       mFolderList.T + (row + 1) * kRowHeight);

      if (index >= static_cast<int>(mFolders.size()))
        continue;

      const std::string& folder = mFolders[static_cast<size_t>(index)];
      const bool selected = folder == mSelectedFolder;

      if (selected)
        g.FillRoundRect(kPresetSelectedFillColor, IRECT(cell.L, cell.T + 1.f, cell.R - 14.f, cell.B - 1.f), 3.f);

      const IRECT text(cell.L + 10.f, cell.T, cell.R - 16.f, cell.B);
      const WDL_String label = FitPresetText(g, FolderLabel(folder), rowText, text.W());
      g.DrawText(rowText.WithFGColor(selected ? kPresetPrimaryTextColor : rowText.mFGColor), label.Get(), text);
    }

    DrawPresetScrollbar(g, mFolderList, mFolderFirst, kRows, mFolders.size());
  }

  static void ShowSelection(const std::vector<std::string>& items, const std::string& selected, int& first)
  {
    first = PresetList::ClampFirst(first, kRows, items.size());

    for (size_t i = 0; i < items.size(); i++)
    {
      if (items[i] == selected)
      {
        first = PresetList::FirstForItem(static_cast<int>(i), kRows, items.size());
        return;
      }
    }
  }

  /** Returns the row within the visible window, or -1. Callers add first. */
  static int RowAt(float x, float y, const IRECT& list, int first, size_t count)
  {
    if (!list.Contains(x, y))
      return -1;

    return PresetList::RowForY(y, list.T, kRowHeight, first, kRows, count);
  }

  IRECT mNameLabel;
  IRECT mFolderLabel;
  IRECT mFolderList;
  Actions mActions;
  std::vector<std::string> mFolders;
  std::string mSelectedFolder;
  PresetTextEntryControl* mNameEntry = nullptr;
  ActionButtonControl* mSaveButton = nullptr;
  WDL_String mTitle;
  WDL_String mSaveLabel;
  WDL_String mError;
  PresetScrollDragState mScrollDrag;
  float mWheelAccumulator = 0.f;
  int mFolderFirst = 0;
  int mPressedFolderRow = -1;
  bool mNewPreset = false;
  bool mPressOutside = false;
  bool mFolderError = false;
};
