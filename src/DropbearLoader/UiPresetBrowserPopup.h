#pragma once

// Preset browser popup: folder list, preset list and row actions.

#include "IconsFontRemix.h"
#include "PresetManager.h"
#include "UiButtons.h"
#include "UiModal.h"
#include "UiPresetControls.h"
#include "UiStyle.h"

class PresetManagerPopupControl final : public ModalPopupControl
{
public:
  struct Actions
  {
    std::function<void(const std::string&)> onFolderSelected;
    /** folder then name, so an All Presets row can load from the right folder. */
    std::function<void(const std::string&, const std::string&)> onPresetSelected;
    /** No argument: the last folder-list row opens the create dialog. */
    std::function<void()> onNewFolder;
    std::function<void(const std::string&)> onRenameFolder;
    std::function<void(const std::string&)> onDeleteFolder;
    /** folder then old name; the rename dialog supplies the new name. */
    std::function<void(const std::string&, const std::string&)> onRenamePreset;
    /** folder then name, so All Presets rows delete from the right folder. */
    std::function<void(const std::string&, const std::string&)> onDeletePreset;
  };

  PresetManagerPopupControl(const IRECT& bounds, const IRECT& panelBounds, Actions actions)
  : ModalPopupControl(bounds, panelBounds)
  , mActions(std::move(actions))
  {
    SetIgnoreMouse(false);
    mAttachFunc = [this, panelBounds](IContainerBase*, const IRECT&) { Build(panelBounds); };
  }

  void SetLists(const std::vector<std::string>& folders,
                const std::string& browserFolder,
                const std::vector<PresetItem>& presets,
                const std::string& currentFolder,
                const std::string& currentPreset,
                bool dirty)
  {
    std::vector<std::string> nextFolders;
    nextFolders.push_back(""); // All Presets is the first item in the same scrolling list.
    nextFolders.insert(nextFolders.end(), folders.begin(), folders.end());
    nextFolders.push_back(kNewFolderMarker); // New folder is always the last item.

    const bool foldersChanged = nextFolders != mFolders;
    const bool presetsChanged = !SamePresets(mPresets, presets);

    mFolders = std::move(nextFolders);
    mPresets = presets;
    mBrowserFolder = browserFolder;
    mCurrentFolder = currentFolder;
    mCurrentPreset = currentPreset;
    mCurrentDirty = dirty;

    // Refreshing the same lists must not move the scroll position or abandon an
    // in-progress thumb drag.
    mFolderFirst = PresetList::ClampFirst(mFolderFirst, kRows, mFolders.size());
    mPresetFirst = PresetList::ClampFirst(mPresetFirst, kRows, mPresets.size());

    if (foldersChanged)
      ShowFolderSelection(mFolders, browserFolder, mFolderFirst);

    if (presetsChanged)
      ShowPresetSelection(mPresets, currentPreset.empty() ? "" : PresetList::Key({currentFolder, currentPreset}),
                          mPresetFirst);

    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    DrawChrome(g);

    // Same title treatment as SettingsPopupControl: centred, 18 px, white.
    const IText title(UiFont::kPopupTitle, EAlign::Center, COLOR_WHITE);
    g.DrawText(title, "PRESETS", IRECT(mPanelBounds.L + 8.f, mPanelBounds.T + 10.f, mPanelBounds.R - 44.f,
                                       mPanelBounds.T + 38.f));

    const IText headerText(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    g.DrawText(headerText, "Folders", mFolderHeader);
    g.DrawText(headerText, "Presets", mPresetHeader);

    DrawFolderList(g);
    DrawPresetList(g);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mRowPress.Clear();
    mPressOutside = false;

    if (!mod.L || !mRECT.Contains(x, y))
      return;

    if (!mPanelBounds.Contains(x, y))
    {
      mPressOutside = true;
      return;
    }

    // The scrollbars are inside the list bounds, so handle them before rows.
    if (PresetScrollbarRect(mFolderList).Contains(x, y))
    {
      // Capture the grab offset before changing first, or the thumb jumps.
      mScrollDrag.Begin(PresetScrollDragTarget::Folders, y, mFolderList, mFolderFirst, kRows, mFolders.size());

      if (!PresetScrollbarThumbRect(mFolderList, mFolderFirst, kRows, mFolders.size()).Contains(x, y))
        mFolderFirst = FirstForScrollbarY(y, mFolderList, kRows, mFolders.size());

      SetDirty(false);
      return;
    }

    if (PresetScrollbarRect(mPresetList).Contains(x, y))
    {
      mScrollDrag.Begin(PresetScrollDragTarget::Presets, y, mPresetList, mPresetFirst, kRows, mPresets.size());

      if (!PresetScrollbarThumbRect(mPresetList, mPresetFirst, kRows, mPresets.size()).Contains(x, y))
        mPresetFirst = FirstForScrollbarY(y, mPresetList, kRows, mPresets.size());

      SetDirty(false);
      return;
    }

    mRowPress = RowHitAt(x, y);
    SetDirty(false);
  }

  // A single click already loads and closes; suppress IControl's default
  // double-click behaviour (SetValueToDefault) on every row.
  void OnMouseDblClick(float, float, const IMouseMod&) override {}

  void OnMouseDrag(float x, float y, float dX, float dY, const IMouseMod& mod) override
  {
    bool changed = false;

    if (mScrollDrag.target == PresetScrollDragTarget::Folders)
      changed = mScrollDrag.Apply(y, mFolderFirst, mFolderList, kRows, mFolders.size());
    else if (mScrollDrag.target == PresetScrollDragTarget::Presets)
      changed = mScrollDrag.Apply(y, mPresetFirst, mPresetList, kRows, mPresets.size());

    if (changed)
      SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    mScrollDrag.Clear();

    const RowPress press = mRowPress;
    mRowPress.Clear();

    const bool pressedOutside = mPressOutside;
    mPressOutside = false;

    if (press.action == RowAction::None)
    {
      if (pressedOutside && mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y))
        Hide(true);

      return;
    }

    // Only a release on the same row/segment that was pressed may act.
    if (!mRECT.Contains(x, y) || !mPanelBounds.Contains(x, y))
      return;

    const RowPress released = RowHitAt(x, y);

    if (released.action != press.action || released.row != press.row)
      return;

    switch (press.action)
    {
      case RowAction::NewFolder:
        if (mActions.onNewFolder)
          mActions.onNewFolder();
        break;
      case RowAction::FolderRename:
        if (mActions.onRenameFolder)
          mActions.onRenameFolder(press.folder);
        break;
      case RowAction::FolderDelete:
        if (mActions.onDeleteFolder)
          mActions.onDeleteFolder(press.folder);
        break;
      case RowAction::FolderSelected:
        if (mActions.onFolderSelected)
          mActions.onFolderSelected(press.folder);
        break;
      case RowAction::PresetRename:
        if (mActions.onRenamePreset)
          mActions.onRenamePreset(press.folder, press.name);
        break;
      case RowAction::PresetDelete:
        if (mActions.onDeletePreset)
          mActions.onDeletePreset(press.folder, press.name);
        break;
      case RowAction::PresetLoad:
        // One click selects the preset and dismisses the browser. Hide first so
        // a "discard changes?" confirmation is shown over the editor rather
        // than over the browser's dim backdrop.
        Hide(true);
        if (mActions.onPresetSelected)
          mActions.onPresetSelected(press.folder, press.name);
        break;
      default:
        break;
    }
  }

  void OnMouseOut() override
  {
    IContainerBase::OnMouseOut();
    mRowPress.Clear();
    mScrollDrag.Clear();
    mPressOutside = false;
  }

  void OnMouseWheel(float x, float y, const IMouseMod& mod, float d) override
  {
    // Pass the raw delta through; PresetList accumulates fractional notches.
    if (mFolderList.Contains(x, y))
      mFolderFirst = PresetList::ClampFirst(mFolderFirst + PresetList::RowsForWheel(d, mFolderWheelAccumulator), kRows,
                                            mFolders.size());
    else if (mPresetList.Contains(x, y))
      mPresetFirst = PresetList::ClampFirst(mPresetFirst + PresetList::RowsForWheel(d, mPresetWheelAccumulator), kRows,
                                            mPresets.size());
    else
      return;

    SetDirty(false);
  }

private:
  static constexpr int kRows = 9;
  static constexpr float kRowHeight = 22.f;
  // SanitizeName() removes control characters, so this cannot collide with a
  // real folder. It is the fixed last item of the folder list.
  static constexpr const char* kNewFolderMarker = "\x01";

  enum class RowAction
  {
    None,
    NewFolder,
    FolderSelected,
    FolderRename,
    FolderDelete,
    PresetLoad,
    PresetRename,
    PresetDelete
  };

  struct RowPress
  {
    RowAction action = RowAction::None;
    int row = -1;
    std::string folder;
    std::string name;

    void Clear()
    {
      action = RowAction::None;
      row = -1;
      folder.clear();
      name.clear();
    }
  };

  static bool SamePresets(const std::vector<PresetItem>& a, const std::vector<PresetItem>& b)
  {
    if (a.size() != b.size())
      return false;

    for (size_t i = 0; i < a.size(); i++)
    {
      if (a[i].folder != b[i].folder || a[i].name != b[i].name)
        return false;
    }

    return true;
  }

  /** Resolves a point to a row action without changing any click state. */
  RowPress RowHitAt(float x, float y) const
  {
    RowPress press;

    if (!mPanelBounds.Contains(x, y))
      return press;

    const int folderRow = FolderRowAt(x, y);

    if (folderRow >= 0)
    {
      const int index = PresetList::ItemIndex(mFolderFirst, folderRow);

      if (index < 0 || index >= static_cast<int>(mFolders.size()))
        return press;

      const std::string& folder = mFolders[static_cast<size_t>(index)];
      press.row = folderRow;

      if (folder == kNewFolderMarker)
        press.action = RowAction::NewFolder;
      else if (!folder.empty() && FolderRenameRect(mFolderList, folderRow).Contains(x, y))
      {
        press.action = RowAction::FolderRename;
        press.folder = folder;
      }
      else if (!folder.empty() && FolderTrashRect(mFolderList, folderRow).Contains(x, y))
      {
        press.action = RowAction::FolderDelete;
        press.folder = folder;
      }
      else
      {
        press.action = RowAction::FolderSelected;
        press.folder = folder;
      }

      return press;
    }

    const int presetRow = PresetRowAt(x, y);

    if (presetRow >= 0)
    {
      const int index = PresetList::ItemIndex(mPresetFirst, presetRow);

      if (index < 0 || index >= static_cast<int>(mPresets.size()))
        return press;

      const PresetItem& item = mPresets[static_cast<size_t>(index)];
      press.row = presetRow;
      press.folder = item.folder;
      press.name = item.name;

      // Rename/trash are row actions, not loads: handle them before the
      // click-to-load bookkeeping so the icons cannot change the loaded preset.
      if (PresetRenameRect(mPresetList, presetRow).Contains(x, y))
        press.action = RowAction::PresetRename;
      else if (PresetTrashRect(mPresetList, presetRow).Contains(x, y))
        press.action = RowAction::PresetDelete;
      else
        press.action = RowAction::PresetLoad;
    }

    return press;
  }

  void Build(const IRECT& panel)
  {
    const float left = panel.L + 18.f;
    const float right = panel.R - 18.f;
    const float gap = 16.f;
    const float folderWidth = (right - left - gap) * 0.40f;
    const float presetLeft = left + folderWidth + gap;

    const float headerTop = panel.T + 48.f;
    const float listTop = headerTop + 18.f;
    const float listBottom = listTop + kRows * kRowHeight;

    mFolderHeader = IRECT(left + 8.f, headerTop, left + folderWidth - 16.f, headerTop + 16.f);
    mPresetHeader = IRECT(presetLeft + 8.f, headerTop, right - 16.f, headerTop + 16.f);
    mFolderList = IRECT(left, listTop, left + folderWidth, listBottom);
    mPresetList = IRECT(presetLeft, listTop, right, listBottom);

    // Same close control as the gate/NAM/comp popups.
    AddChildControl(new ActionButtonControl(
      CloseButtonRect(), [this](IControl*) { Hide(true); },
      ICON_RI_CLOSE_FILL, kPresetButtonOffColor, kPresetCloseIconText, false));
  }

  static IRECT FolderRenameRect(const IRECT& list, int row)
  {
    const IRECT cell(list.L, list.T + row * kRowHeight, list.R, list.T + (row + 1) * kRowHeight);
    return IRECT(cell.R - 54.f, cell.T + 3.f, cell.R - 36.f, cell.B - 3.f);
  }

  static IRECT FolderTrashRect(const IRECT& list, int row)
  {
    const IRECT cell(list.L, list.T + row * kRowHeight, list.R, list.T + (row + 1) * kRowHeight);
    return IRECT(cell.R - 34.f, cell.T + 3.f, cell.R - 16.f, cell.B - 3.f);
  }

  static IRECT PresetRenameRect(const IRECT& list, int row)
  {
    const IRECT cell(list.L, list.T + row * kRowHeight, list.R, list.T + (row + 1) * kRowHeight);
    return IRECT(cell.R - 54.f, cell.T + 3.f, cell.R - 36.f, cell.B - 3.f);
  }

  static IRECT PresetTrashRect(const IRECT& list, int row)
  {
    const IRECT cell(list.L, list.T + row * kRowHeight, list.R, list.T + (row + 1) * kRowHeight);
    return IRECT(cell.R - 34.f, cell.T + 3.f, cell.R - 16.f, cell.B - 3.f);
  }

  int FolderRowAt(float x, float y) const
  {
    if (PresetScrollbarRect(mFolderList).Contains(x, y))
      return -1;

    return RowAt(x, y, mFolderList, mFolderFirst, kRows, mFolders.size());
  }

  void DrawFolderList(IGraphics& g) const
  {
    const IText rowText(UiFont::kValue, IColor(255, 225, 228, 234), nullptr, EAlign::Near, EVAlign::Middle);

    for (int row = 0; row < kRows; row++)
    {
      const int index = PresetList::ItemIndex(mFolderFirst, row);
      const IRECT cell(mFolderList.L, mFolderList.T + row * kRowHeight, mFolderList.R,
                       mFolderList.T + (row + 1) * kRowHeight);

      if (index < 0 || index >= static_cast<int>(mFolders.size()))
        continue;

      const std::string& folder = mFolders[static_cast<size_t>(index)];

      if (folder == kNewFolderMarker)
      {
        const IRECT row(cell.L, cell.T + 1.f, cell.R - 14.f, cell.B - 1.f);
        g.FillRoundRect(kPresetQuietRowFillColor, row, 3.f);
        PresetIconButtonControl::DrawIcon(g, PresetIcon::AddFolder, row, kPresetPrimaryTextColor);
        continue;
      }

      const bool selected = folder == mBrowserFolder;
      const IColor textColor = selected ? kPresetPrimaryTextColor : rowText.mFGColor;

      if (folder.empty() || selected)
      {
        const IColor fill = selected ? kPresetSelectedFillColor : kPresetQuietRowFillColor;
        g.FillRoundRect(fill, IRECT(cell.L, cell.T + 1.f, cell.R - 14.f, cell.B - 1.f), 3.f);
      }

      const IRECT text(cell.L + 10.f, cell.T, folder.empty() ? cell.R - 16.f : cell.R - 62.f, cell.B);
      const WDL_String label = FitPresetText(g, folder.empty() ? "All Presets" : folder.c_str(), rowText, text.W());
      g.DrawText(rowText.WithFGColor(textColor), label.Get(), text);

      if (!folder.empty())
      {
        const IColor iconColor = selected ? kPresetPrimaryTextColor : kPresetSecondaryTextColor;
        PresetIconButtonControl::DrawIcon(g, PresetIcon::Rename, FolderRenameRect(mFolderList, row), iconColor);
        PresetIconButtonControl::DrawIcon(g, PresetIcon::Trash, FolderTrashRect(mFolderList, row), iconColor);
      }
    }

    DrawPresetScrollbar(g, mFolderList, mFolderFirst, kRows, mFolders.size());
  }

  void DrawPresetList(IGraphics& g) const
  {
    const std::string currentKey =
      mCurrentPreset.empty() ? "" : PresetList::Key({mCurrentFolder, mCurrentPreset});

    for (int row = 0; row < kRows; row++)
    {
      const int index = PresetList::ItemIndex(mPresetFirst, row);
      const IRECT cell(mPresetList.L, mPresetList.T + row * kRowHeight, mPresetList.R,
                       mPresetList.T + (row + 1) * kRowHeight);

      if (index >= static_cast<int>(mPresets.size()))
        continue;

      const PresetItem& item = mPresets[static_cast<size_t>(index)];
      const bool current = !currentKey.empty() && PresetList::Key(item) == currentKey;
      const IColor textColor = current ? kPresetPrimaryTextColor : IColor(255, 225, 228, 234);

      if (current)
        g.FillRoundRect(kPresetSelectedFillColor, IRECT(cell.L, cell.T + 1.f, cell.R - 14.f, cell.B - 1.f), 3.f);

      const IRECT text(cell.L + 10.f, cell.T, cell.R - 62.f, cell.B);

      WDL_String raw;
      raw.Set(current && mCurrentDirty ? "* " : "");
      raw.Append(item.Label().c_str());

      const IText rowText(UiFont::kValue, textColor, nullptr, EAlign::Near, EVAlign::Middle);
      const WDL_String label = FitPresetText(g, raw.Get(), rowText, text.W());
      g.DrawText(rowText, label.Get(), text);

      const IColor iconColor = current ? kPresetPrimaryTextColor : kPresetSecondaryTextColor;
      PresetIconButtonControl::DrawIcon(g, PresetIcon::Rename, PresetRenameRect(mPresetList, row), iconColor);
      PresetIconButtonControl::DrawIcon(g, PresetIcon::Trash, PresetTrashRect(mPresetList, row), iconColor);
    }

    DrawPresetScrollbar(g, mPresetList, mPresetFirst, kRows, mPresets.size());
  }

  static void ShowFolderSelection(const std::vector<std::string>& items, const std::string& selected, int& first)
  {
    // Keep the current scroll position when the selection disappeared; if it is
    // present, scroll it into view instead of relying on fixed pages.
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

  static void ShowPresetSelection(const std::vector<PresetItem>& items, const std::string& selectedKey, int& first)
  {
    first = PresetList::ClampFirst(first, kRows, items.size());

    if (selectedKey.empty())
      return;

    for (size_t i = 0; i < items.size(); i++)
    {
      if (PresetList::Key(items[i]) == selectedKey)
      {
        first = PresetList::FirstForItem(static_cast<int>(i), kRows, items.size());
        return;
      }
    }
  }

  /** Returns the row within the visible window, or -1. Callers add first. */
  static int RowAt(float x, float y, const IRECT& list, int first, int rows, size_t count)
  {
    if (!list.Contains(x, y))
      return -1;

    return PresetList::RowForY(y, list.T, kRowHeight, first, rows, count);
  }

  int PresetRowAt(float x, float y) const
  {
    if (PresetScrollbarRect(mPresetList).Contains(x, y))
      return -1;

    return RowAt(x, y, mPresetList, mPresetFirst, kRows, mPresets.size());
  }

  IRECT mFolderHeader;
  IRECT mPresetHeader;
  IRECT mFolderList;
  IRECT mPresetList;
  Actions mActions;
  std::vector<std::string> mFolders;
  std::vector<PresetItem> mPresets;
  std::string mBrowserFolder;
  std::string mCurrentFolder;
  std::string mCurrentPreset;
  PresetScrollDragState mScrollDrag;
  RowPress mRowPress;
  bool mCurrentDirty = false;
  bool mPressOutside = false;
  float mFolderWheelAccumulator = 0.f;
  float mPresetWheelAccumulator = 0.f;
  int mFolderFirst = 0;
  int mPresetFirst = 0;
};
