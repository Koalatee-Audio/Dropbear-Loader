#pragma once

// Library browser/manager popup: filters, search, item list and file actions.

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "IconsFontRemix.h"
#include "PresetList.h"
#include "UiButtons.h"
#include "UiModal.h"
#include "UiPresetControls.h"
#include "UiStyle.h"

class LibraryBrowserPopupControl final : public ModalPopupControl
{
public:
  struct Item
  {
    std::string hash;
    std::string name;
    std::string detail;
    std::string instrument;
    std::string modelType;
    std::string gearType;
    std::string toneType;
    bool favourite = false;
    bool isModel = false;
    bool isReverbIr = false;
  };

  struct Actions
  {
    std::function<void(bool reverbIr)> onImportFiles;
    std::function<void(bool reverbIr)> onImportFolder;
    std::function<void()> onRescan;
    std::function<void()> onCancelImport;
    std::function<void()> onChooseRoot;
    std::function<void(const std::string& hash, const std::string& name)> onRename;
    std::function<void(const std::string& hash)> onFavourite;
    std::function<void(const std::string& hash)> onReveal;
    std::function<void(const std::string& hash)> onDelete;
    std::function<void(const std::string& hash)> onCycleInstrument;
    std::function<void(const std::string& hash)> onCycleModelType;
    std::function<void(const std::string& hash)> onCycleGear;
    std::function<void(const std::string& hash)> onCycleTone;
    std::function<void(const std::string& hash)> onCycleIrRole;
  };

  LibraryBrowserPopupControl(const IRECT& bounds, const IRECT& panelBounds, Actions actions)
  : ModalPopupControl(bounds, panelBounds)
  , mActions(std::move(actions))
  {
    SetIgnoreMouse(false);
    BuildFilterRows();
    mAttachFunc = [this, panelBounds](IContainerBase*, const IRECT&) { Build(panelBounds); };
  }

  void SetItems(std::vector<Item> items)
  {
    mItems = std::move(items);
    RebuildVisible();
  }

  void SetProgress(bool busy, std::size_t done, std::size_t total, const std::string& status)
  {
    mBusy = busy;
    mProgressDone = done;
    mProgressTotal = total;
    mStatus = status;
    UpdateButtonState();
    SetDirty(false);
  }

  void Open()
  {
    Hide(false);
    mFirst = 0;
    UpdateButtonState();
    SetDirty(false);
  }

  /** Manage mode: import/rename/tag/delete/rescan. */
  void SetManageMode()
  {
    mMode = Mode::Manage;
    mTitle = "LIBRARY";
    mAllowModels = true;
    mAllowIRs = true;
    mIrRoleFiltered = false;
    mReverbIRsOnly = false;
    mPickHandler = nullptr;
    mBrowseHandler = nullptr;
    UpdateMode();
  }

  /** Pick mode: single click returns the chosen hash through onPick. */
  void SetPickMode(bool allowModels,
                   bool allowIRs,
                   bool reverbIRsOnly,
                   const char* title,
                   std::function<void(const std::string&)> onPick,
                   std::function<void()> onBrowse)
  {
    mMode = Mode::Pick;
    mAllowModels = allowModels;
    mAllowIRs = allowIRs;
    mIrRoleFiltered = allowIRs;
    mReverbIRsOnly = reverbIRsOnly;
    mTitle = title != nullptr ? title : "SELECT FILE";
    mPickHandler = std::move(onPick);
    mBrowseHandler = std::move(onBrowse);
    mSearch.clear();
    mFirst = 0;
    UpdateMode();
  }

  void Draw(IGraphics& g) override
  {
    DrawChrome(g);

    const IText title(UiFont::kPopupTitle, EAlign::Center, COLOR_WHITE);
    g.DrawText(title, mTitle.c_str(),
               IRECT(mPanelBounds.L + 8.f, mPanelBounds.T + 10.f, mPanelBounds.R - 44.f, mPanelBounds.T + 38.f));

    DrawFilterColumn(g, mFilterListA, mFilterRowsA);
    DrawFilterColumn(g, mFilterListB, mFilterRowsB);
    DrawItemList(g);

    const IText statusText(UiFont::kSmallLabel, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    g.DrawText(statusText, mStatus.c_str(), mStatusRect);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mRowPress.Clear();
    mPressOutside = false;
    mScrollDrag.Clear();

    if (!mod.L || !mRECT.Contains(x, y))
      return;

    if (!mPanelBounds.Contains(x, y))
    {
      mPressOutside = true;
      return;
    }

    if (PresetScrollbarRect(mList).Contains(x, y))
    {
      mScrollDrag.Begin(PresetScrollDragTarget::Presets, y, mList, mFirst, kRows, mVisible.size());

      if (!PresetScrollbarThumbRect(mList, mFirst, kRows, mVisible.size()).Contains(x, y))
        mFirst = FirstForScrollbarY(y, mList, kRows, mVisible.size());

      SetDirty(false);
      return;
    }

    int row = FilterRowAt(x, y, mFilterListA);

    if (row >= 0)
    {
      mRowPress.action = RowAction::FilterA;
      mRowPress.row = row;
      SetDirty(false);
      return;
    }

    row = FilterRowAt(x, y, mFilterListB);

    if (row >= 0)
    {
      mRowPress.action = RowAction::FilterB;
      mRowPress.row = row;
      SetDirty(false);
      return;
    }

    row = ItemRowAt(x, y);

    if (row >= 0)
    {
      mRowPress.action = RowAction::Item;
      mRowPress.row = row;
    }

    SetDirty(false);
  }

  void OnMouseDblClick(float, float, const IMouseMod&) override {}

  void OnMouseDrag(float x, float y, float, float, const IMouseMod&) override
  {
    if (mScrollDrag.Apply(y, mFirst, mList, kRows, mVisible.size()))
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

      SetDirty(false);
      return;
    }

    if (!mRECT.Contains(x, y) || !mPanelBounds.Contains(x, y))
    {
      SetDirty(false);
      return;
    }

    if (press.action == RowAction::FilterA || press.action == RowAction::FilterB)
    {
      const IRECT& list = press.action == RowAction::FilterA ? mFilterListA : mFilterListB;
      const auto& rows = press.action == RowAction::FilterA ? mFilterRowsA : mFilterRowsB;
      const int row = FilterRowAt(x, y, list);

      if (row == press.row && row >= 0 && row < static_cast<int>(rows.size()) && !rows[static_cast<size_t>(row)].header)
      {
        ApplyFilter(rows[static_cast<size_t>(row)]);
        mFirst = 0;
        RebuildVisible();
      }
    }
    else if (press.action == RowAction::Item)
    {
      const int row = ItemRowAt(x, y);

      if (row == press.row)
      {
        const int index = PresetList::ItemIndex(mFirst, row);

        if (index >= 0 && index < static_cast<int>(mVisible.size()))
        {
          mSelectedHash = mVisible[static_cast<std::size_t>(index)]->hash;

          if (mMode == Mode::Pick)
          {
            Hide(true);

            if (mPickHandler)
              mPickHandler(mSelectedHash);
          }
        }

        UpdateButtonState();
      }
    }

    SetDirty(false);
  }

  void OnMouseOut() override
  {
    IContainerBase::OnMouseOut();
    mRowPress.Clear();
    mScrollDrag.Clear();
    mPressOutside = false;
  }

  void OnMouseWheel(float x, float y, const IMouseMod&, float d) override
  {
    if (!mList.Contains(x, y))
      return;

    mFirst = PresetList::ClampFirst(mFirst + PresetList::RowsForWheel(d, mWheelAccumulator), kRows,
                                   mVisible.size());
    SetDirty(false);
  }

  /** Commits the inline rename started by BeginRename(). */
  void OnTextEntryCompletion(const char* str, int valIdx) override
  {
    if (valIdx != kRenameEntryIndex || mSelectedHash.empty())
      return;

    const std::string name = str != nullptr ? str : "";

    if (name.empty())
      return;

    if (mActions.onRename)
      mActions.onRename(mSelectedHash, name);
  }

private:
  enum class Mode
  {
    Manage,
    Pick
  };

  enum class FilterGroup
  {
    Kind,
    Instrument,
    ModelType,
    Gear,
    Tone
  };

  struct FilterRow
  {
    bool header = false;
    std::string label;
    FilterGroup group = FilterGroup::Kind;
    std::string value;
  };

  enum class RowAction
  {
    None,
    FilterA,
    FilterB,
    Item
  };

  struct RowPress
  {
    RowAction action = RowAction::None;
    int row = -1;

    void Clear()
    {
      action = RowAction::None;
      row = -1;
    }
  };

  static constexpr int kRows = 26;
  static constexpr float kRowHeight = 22.f;
  static constexpr int kRenameEntryIndex = 1;

  static bool ContainsCaseInsensitive(const std::string& text, const std::string& query)
  {
    if (query.empty())
      return true;

    const auto lower = [](std::string value) {
      std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
      });
      return value;
    };

    return lower(text).find(lower(query)) != std::string::npos;
  }

  void BuildFilterRows()
  {
    mFilterRowsA = {
      {true, "BROWSE"},
      {false, "All", FilterGroup::Kind, "0"},
      {false, "Models", FilterGroup::Kind, "1"},
      {false, "IRs", FilterGroup::Kind, "2"},
      {false, "Favourites", FilterGroup::Kind, "3"},
      {true, "INSTRUMENT"},
      {false, "All", FilterGroup::Instrument, ""},
      {false, "Guitar", FilterGroup::Instrument, "Guitar"},
      {false, "Bass", FilterGroup::Instrument, "Bass"},
      {false, "Other", FilterGroup::Instrument, "Other"},
      {true, "MODEL TYPE"},
      {false, "All", FilterGroup::ModelType, ""},
      {false, "Head", FilterGroup::ModelType, "Head"},
      {false, "Full Rig", FilterGroup::ModelType, "Full Rig"},
    };

    mFilterRowsB = {
      {true, "GEAR TYPE"},
      {false, "All", FilterGroup::Gear, ""},
      {false, "Amp", FilterGroup::Gear, "amp"},
      {false, "Pedal", FilterGroup::Gear, "pedal"},
      {false, "Pedal + Amp", FilterGroup::Gear, "pedal_amp"},
      {false, "Amp + Cab", FilterGroup::Gear, "amp_cab"},
      {false, "Amp + Pedal + Cab", FilterGroup::Gear, "amp_pedal_cab"},
      {false, "Preamp", FilterGroup::Gear, "preamp"},
      {false, "Studio", FilterGroup::Gear, "studio"},
      {true, "TONE TYPE"},
      {false, "All", FilterGroup::Tone, ""},
      {false, "Clean", FilterGroup::Tone, "clean"},
      {false, "Overdrive", FilterGroup::Tone, "overdrive"},
      {false, "Crunch", FilterGroup::Tone, "crunch"},
      {false, "Hi Gain", FilterGroup::Tone, "hi_gain"},
      {false, "Fuzz", FilterGroup::Tone, "fuzz"},
    };
  }

  bool IsActive(const FilterRow& row) const
  {
    switch (row.group)
    {
      case FilterGroup::Kind: return std::to_string(mKindFilter) == row.value;
      case FilterGroup::Instrument: return mInstrumentFilter == row.value;
      case FilterGroup::ModelType: return mModelTypeFilter == row.value;
      case FilterGroup::Gear: return mGearFilter == row.value;
      case FilterGroup::Tone: return mToneFilter == row.value;
    }

    return false;
  }

  void ApplyFilter(const FilterRow& row)
  {
    switch (row.group)
    {
      case FilterGroup::Kind: mKindFilter = std::atoi(row.value.c_str()); break;
      case FilterGroup::Instrument: mInstrumentFilter = row.value; break;
      case FilterGroup::ModelType: mModelTypeFilter = row.value; break;
      case FilterGroup::Gear: mGearFilter = row.value; break;
      case FilterGroup::Tone: mToneFilter = row.value; break;
    }
  }

  bool Matches(const Item& item) const
  {
    if (mKindFilter == 1 && !item.isModel)
      return false;

    if (mKindFilter == 2 && item.isModel)
      return false;

    if (mKindFilter == 3 && !item.favourite)
      return false;

    if (!item.isModel && mIrRoleFiltered && item.isReverbIr != mReverbIRsOnly)
      return false;

    if (!mInstrumentFilter.empty() && item.instrument != mInstrumentFilter)
      return false;

    if (!mModelTypeFilter.empty() && item.modelType != mModelTypeFilter)
      return false;

    if (!mGearFilter.empty() && item.gearType != mGearFilter)
      return false;

    if (!mToneFilter.empty() && item.toneType != mToneFilter)
      return false;

    return ContainsCaseInsensitive(item.name, mSearch);
  }

  void RebuildVisible()
  {
    mVisible.clear();

    for (const auto& item : mItems)
    {
      if (Matches(item))
        mVisible.push_back(&item);
    }

    const bool selectionVisible = std::any_of(mVisible.begin(), mVisible.end(), [this](const Item* item) {
      return item->hash == mSelectedHash;
    });

    if (!selectionVisible)
      mSelectedHash.clear();

    mFirst = PresetList::ClampFirst(mFirst, kRows, mVisible.size());
    UpdateButtonState();
    SetDirty(false);
  }

  const Item* SelectedItem() const
  {
    for (const Item* item : mVisible)
    {
      if (item->hash == mSelectedHash)
        return item;
    }

    return nullptr;
  }

  void UpdateMode()
  {
    for (ActionButtonControl* button : mSelectionButtons)
      if (button != nullptr)
        button->Hide(mMode != Mode::Manage);

    for (ActionButtonControl* button : mPickButtons)
      if (button != nullptr)
        button->Hide(mMode != Mode::Pick);

    for (ActionButtonControl* button : mTagButtons)
      if (button != nullptr)
        button->Hide(mMode != Mode::Manage);

    RebuildVisible();
    SetDirty(false);
  }

  void UpdateButtonState()
  {
    const Item* selected = SelectedItem();
    const bool hasSelection = selected != nullptr;
    const bool canStartJob = !mBusy;

    for (ActionButtonControl* button : mSelectionButtons)
      if (button != nullptr)
        button->SetDisabled(!hasSelection);

    for (ActionButtonControl* button : mImportButtons)
      if (button != nullptr)
        button->SetDisabled(!canStartJob);

    if (mRescanButton != nullptr)
    {
      // Stays enabled during a job: it turns into CANCEL.
      mRescanButton->SetDisabled(false);
      mRescanButton->SetLabel(mBusy ? "CANCEL" : "RESCAN");
    }

    const auto value = [](const std::string& text) { return text.empty() ? std::string("-") : text; };

    if (mInstrumentButton != nullptr)
      mInstrumentButton->SetLabel(("INST: " + (selected ? value(selected->instrument) : "-")).c_str());

    if (mModelTypeButton != nullptr)
      mModelTypeButton->SetLabel(("TYPE: " + (selected ? value(selected->modelType) : "-")).c_str());

    if (mGearButton != nullptr)
      mGearButton->SetLabel(("GEAR: " + (selected ? value(selected->gearType) : "-")).c_str());

    if (mToneButton != nullptr)
      mToneButton->SetLabel(("TONE: " + (selected ? value(selected->toneType) : "-")).c_str());

    if (mRoleButton != nullptr)
    {
      mRoleButton->SetDisabled(selected == nullptr || selected->isModel);
      mRoleButton->SetLabel(
        ("ROLE: " + (selected == nullptr ? std::string("-")
                                         : (selected->isModel ? std::string("n/a")
                                                              : std::string(selected->isReverbIr ? "Reverb" : "Cab"))))
          .c_str());
    }
  }

  void BeginRename()
  {
    const Item* item = SelectedItem();
    IGraphics* pGraphics = GetUI();

    if (item == nullptr || pGraphics == nullptr)
      return;

    int row = -1;

    for (int i = 0; i < kRows; i++)
    {
      const int index = PresetList::ItemIndex(mFirst, i);

      if (index >= 0 && index < static_cast<int>(mVisible.size()) &&
          mVisible[static_cast<std::size_t>(index)]->hash == item->hash)
      {
        row = i;
        break;
      }
    }

    if (row < 0)
      return;

    const IText entryText(UiFont::kValue, kTextEntryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    pGraphics->CreateTextEntry(*this, entryText, ItemRowRect(row), item->name.c_str(), kRenameEntryIndex);
  }

  void Build(const IRECT& panel)
  {
    const float left = panel.L + 18.f;
    const float right = panel.R - 18.f;
    const float gap = 12.f;
    const float filterWidth = 190.f;
    const float columnBLeft = left + filterWidth + gap;
    const float listLeft = columnBLeft + filterWidth + gap;

    const float headerTop = panel.T + 48.f;
    mSearchRect = IRECT(listLeft, headerTop, right, headerTop + 22.f);
    const float listTop = headerTop + 28.f;
    const float listBottom = listTop + kRows * kRowHeight;

    mFilterListA = IRECT(left, listTop, left + filterWidth, listBottom);
    mFilterListB = IRECT(columnBLeft, listTop, columnBLeft + filterWidth, listBottom);
    mList = IRECT(listLeft, listTop, right, listBottom);

    const IRECT importRow(listLeft, listBottom + 8.f, right, listBottom + 32.f);
    const IRECT itemRow(listLeft, listBottom + 38.f, right, listBottom + 62.f);
    const IRECT tagRow(listLeft, listBottom + 68.f, right, listBottom + 92.f);
    mStatusRect = IRECT(left, tagRow.B + 4.f, right, tagRow.B + 20.f);

    const IText buttonText(UiFont::kFlag, kPresetPrimaryTextColor, nullptr, EAlign::Center);
    const IText tagText(UiFont::kSmallLabel, kPresetPrimaryTextColor, nullptr, EAlign::Center);

    auto addButton = [this](const IRECT& bounds, const char* label, const IText& text, IActionFunction action,
                            std::vector<ActionButtonControl*>* group) {
      auto* button = new ActionButtonControl(bounds, std::move(action), label, kPresetButtonOffColor, text);
      AddChildControl(button);

      if (group != nullptr)
        group->push_back(button);

      return button;
    };

    float x = importRow.L;
    addButton(IRECT(x, importRow.T, x + 130.f, importRow.B), "IMPORT FILES", buttonText,
              [this](IControl*) {
                if (mActions.onImportFiles)
                  mActions.onImportFiles(mMode == Mode::Pick && mIrRoleFiltered && mReverbIRsOnly);
              },
              &mImportButtons);
    x += 138.f;
    addButton(IRECT(x, importRow.T, x + 140.f, importRow.B), "IMPORT FOLDER", buttonText,
              [this](IControl*) {
                if (mActions.onImportFolder)
                  mActions.onImportFolder(mMode == Mode::Pick && mIrRoleFiltered && mReverbIRsOnly);
              },
              &mImportButtons);
    x += 148.f;
    mRescanButton = addButton(IRECT(x, importRow.T, x + 100.f, importRow.B), "RESCAN", buttonText,
                              [this](IControl*) {
                                if (mBusy)
                                {
                                  if (mActions.onCancelImport)
                                    mActions.onCancelImport();
                                }
                                else if (mActions.onRescan)
                                {
                                  mActions.onRescan();
                                }
                              },
                              nullptr);

    x = itemRow.L;
    addButton(IRECT(x, itemRow.T, x + 80.f, itemRow.B), "RENAME", buttonText,
              [this](IControl*) { BeginRename(); }, &mSelectionButtons);
    x += 88.f;
    addButton(IRECT(x, itemRow.T, x + 64.f, itemRow.B), "FAV", buttonText,
              [this](IControl*) {
                if (!mSelectedHash.empty() && mActions.onFavourite)
                  mActions.onFavourite(mSelectedHash);
              },
              &mSelectionButtons);
    x += 72.f;
    addButton(IRECT(x, itemRow.T, x + 80.f, itemRow.B), "REVEAL", buttonText,
              [this](IControl*) {
                if (!mSelectedHash.empty() && mActions.onReveal)
                  mActions.onReveal(mSelectedHash);
              },
              &mSelectionButtons);
    x += 88.f;
    addButton(IRECT(x, itemRow.T, x + 80.f, itemRow.B), "DELETE", buttonText,
              [this](IControl*) {
                if (!mSelectedHash.empty() && mActions.onDelete)
                  mActions.onDelete(mSelectedHash);
              },
              &mSelectionButtons);

    x = itemRow.L;
    addButton(IRECT(x, itemRow.T, x + 160.f, itemRow.B), "BROWSE FILES...", buttonText,
              [this](IControl*) {
                if (mBrowseHandler)
                  mBrowseHandler();
              },
              &mPickButtons);
    x += 168.f;
    addButton(IRECT(x, itemRow.T, x + 90.f, itemRow.B), "CANCEL", buttonText,
              [this](IControl*) { Hide(true); }, &mPickButtons);

    x = tagRow.L;
    mInstrumentButton = addButton(IRECT(x, tagRow.T, x + 100.f, tagRow.B), "INST: -", tagText,
                                  [this](IControl*) {
                                    if (!mSelectedHash.empty() && mActions.onCycleInstrument)
                                      mActions.onCycleInstrument(mSelectedHash);
                                  },
                                  &mTagButtons);
    x += 106.f;
    mModelTypeButton = addButton(IRECT(x, tagRow.T, x + 110.f, tagRow.B), "TYPE: -", tagText,
                                 [this](IControl*) {
                                   if (!mSelectedHash.empty() && mActions.onCycleModelType)
                                     mActions.onCycleModelType(mSelectedHash);
                                 },
                                 &mTagButtons);
    x += 116.f;
    mGearButton = addButton(IRECT(x, tagRow.T, x + 110.f, tagRow.B), "GEAR: -", tagText,
                            [this](IControl*) {
                              if (!mSelectedHash.empty() && mActions.onCycleGear)
                                mActions.onCycleGear(mSelectedHash);
                            },
                            &mTagButtons);
    x += 116.f;
    mToneButton = addButton(IRECT(x, tagRow.T, x + 110.f, tagRow.B), "TONE: -", tagText,
                            [this](IControl*) {
                              if (!mSelectedHash.empty() && mActions.onCycleTone)
                                mActions.onCycleTone(mSelectedHash);
                            },
                            &mTagButtons);
    x += 116.f;
    mRoleButton = addButton(IRECT(x, tagRow.T, x + 100.f, tagRow.B), "ROLE: -", tagText,
                            [this](IControl*) {
                              if (!mSelectedHash.empty() && mActions.onCycleIrRole)
                                mActions.onCycleIrRole(mSelectedHash);
                            },
                            &mTagButtons);

    // Root configuration lives here until the app has a general settings UI.
    addButton(IRECT(left, mFilterListB.B + 8.f, left + filterWidth, mFilterListB.B + 32.f), "SET FOLDER",
              buttonText,
              [this](IControl*) {
                if (mActions.onChooseRoot)
                  mActions.onChooseRoot();
              },
              &mImportButtons);

    AddChildControl(new PresetTextEntryControl(
      mSearchRect, "", "Search name...",
      IText(UiFont::kValue, kPresetPrimaryTextColor, nullptr, EAlign::Near),
      [this](const char* text) {
        mSearch = text != nullptr ? text : "";
        mFirst = 0;
        RebuildVisible();
      }));

    AddChildControl(new ActionButtonControl(CloseButtonRect(), [this](IControl*) { Hide(true); },
                                            ICON_RI_CLOSE_FILL, kPresetButtonOffColor, kPresetCloseIconText,
                                            false));

    UpdateMode();
  }

  IRECT FilterRowRect(const IRECT& list, int row) const
  {
    return IRECT(list.L, list.T + row * kRowHeight, list.R, list.T + (row + 1) * kRowHeight);
  }

  IRECT ItemRowRect(int row) const
  {
    return IRECT(mList.L, mList.T + row * kRowHeight, mList.R, mList.T + (row + 1) * kRowHeight);
  }

  int FilterRowAt(float x, float y, const IRECT& list) const
  {
    if (!list.Contains(x, y))
      return -1;

    return static_cast<int>((y - list.T) / kRowHeight);
  }

  int ItemRowAt(float x, float y) const
  {
    if (PresetScrollbarRect(mList).Contains(x, y) || !mList.Contains(x, y))
      return -1;

    const int row = static_cast<int>((y - mList.T) / kRowHeight);
    return row >= 0 && row < kRows ? row : -1;
  }

  void DrawFilterColumn(IGraphics& g, const IRECT& list, const std::vector<FilterRow>& rows) const
  {
    const IText optionText(UiFont::kValue, kPresetPrimaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    const IText headerText(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);

    for (std::size_t i = 0; i < rows.size(); i++)
    {
      const FilterRow& row = rows[i];
      const IRECT cell = FilterRowRect(list, static_cast<int>(i));

      if (row.header)
      {
        g.DrawText(headerText, row.label.c_str(),
                   IRECT(cell.L + 8.f, cell.T + 4.f, cell.R - 4.f, cell.B));
        continue;
      }

      if (IsActive(row))
        g.FillRoundRect(kPresetSelectedFillColor, IRECT(cell.L, cell.T + 1.f, cell.R - 2.f, cell.B - 1.f), 3.f);

      const IRECT text(cell.L + 18.f, cell.T, cell.R - 6.f, cell.B);
      g.DrawText(optionText, FitPresetText(g, row.label.c_str(), optionText, text.W()).Get(), text);
    }
  }

  void DrawItemList(IGraphics& g) const
  {
    const IText rowText(UiFont::kValue, kPresetPrimaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    const IText detailText(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Far, EVAlign::Middle);

    if (mVisible.empty())
    {
      const IText hint(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Center, EVAlign::Middle);
      g.DrawText(hint, "No files match - import files or clear a filter", mList);
    }
    else
    {
      for (int row = 0; row < kRows; row++)
      {
        const int index = PresetList::ItemIndex(mFirst, row);

        if (index < 0 || index >= static_cast<int>(mVisible.size()))
          continue;

        const Item& item = *mVisible[static_cast<std::size_t>(index)];
        const IRECT cell = ItemRowRect(row);
        const bool selected = item.hash == mSelectedHash;
        // Reserve the scrollbar gutter so rows never draw under the thumb.
        const float contentRight = cell.R - 16.f;

        if (selected)
          g.FillRoundRect(kPresetSelectedFillColor, IRECT(cell.L, cell.T + 1.f, contentRight, cell.B - 1.f), 3.f);

        float nameLeft = cell.L + 10.f;

        if (item.favourite)
        {
          g.FillCircle(kPrimaryAccentColor, cell.L + 5.f, cell.MH(), 2.5f);
          nameLeft += 4.f;
        }

        const IRECT detail(contentRight - 260.f, cell.T, contentRight - 4.f, cell.B);
        const IRECT name(nameLeft, cell.T, detail.L - 6.f, cell.B);
        g.DrawText(rowText, FitPresetText(g, item.name.c_str(), rowText, name.W()).Get(), name);
        g.DrawText(detailText, FitPresetText(g, item.detail.c_str(), detailText, detail.W()).Get(), detail);
      }
    }

    DrawPresetScrollbar(g, mList, mFirst, kRows, mVisible.size());
  }

  IRECT mSearchRect;
  IRECT mFilterListA;
  IRECT mFilterListB;
  IRECT mList;
  IRECT mStatusRect;
  Actions mActions;
  std::vector<Item> mItems;
  std::vector<const Item*> mVisible;
  std::vector<FilterRow> mFilterRowsA;
  std::vector<FilterRow> mFilterRowsB;
  std::vector<ActionButtonControl*> mImportButtons;
  std::vector<ActionButtonControl*> mSelectionButtons;
  std::vector<ActionButtonControl*> mPickButtons;
  std::vector<ActionButtonControl*> mTagButtons;
  std::function<void(const std::string&)> mPickHandler;
  std::function<void()> mBrowseHandler;
  ActionButtonControl* mRescanButton = nullptr;
  ActionButtonControl* mInstrumentButton = nullptr;
  ActionButtonControl* mModelTypeButton = nullptr;
  ActionButtonControl* mGearButton = nullptr;
  ActionButtonControl* mToneButton = nullptr;
  ActionButtonControl* mRoleButton = nullptr;
  PresetScrollDragState mScrollDrag;
  RowPress mRowPress;
  Mode mMode = Mode::Manage;
  std::string mTitle = "LIBRARY";
  std::string mSearch;
  std::string mSelectedHash;
  std::string mStatus;
  std::string mInstrumentFilter;
  std::string mModelTypeFilter;
  std::string mGearFilter;
  std::string mToneFilter;
  std::size_t mProgressDone = 0;
  std::size_t mProgressTotal = 0;
  int mKindFilter = 0;
  bool mAllowModels = true;
  bool mAllowIRs = true;
  bool mIrRoleFiltered = false;
  bool mReverbIRsOnly = false;
  bool mBusy = false;
  bool mPressOutside = false;
  float mWheelAccumulator = 0.f;
  int mFirst = 0;
};
