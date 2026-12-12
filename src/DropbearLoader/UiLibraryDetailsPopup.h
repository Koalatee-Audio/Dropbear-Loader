#pragma once

// Item details / import tags popup: field list on the left, options on the right.

#include <algorithm>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "UiButtons.h"
#include "UiModal.h"
#include "UiStyle.h"

class LibraryDetailsPopupControl final : public ModalPopupControl
{
public:
  enum class Field
  {
    Instrument,
    ModelType,
    Gear,
    Tone,
    Role
  };

  struct Values
  {
    std::string instrument;
    std::string modelType;
    std::string gear;
    std::string tone;
    std::string role;
  };

  struct Actions
  {
    /** Edit mode: apply the edited values to an existing item. */
    std::function<void(const std::string& hash, const Values& values)> onSave;
    /** Import mode: the user confirmed the defaults for the pending files. */
    std::function<void(const Values& values, bool reverbIr)> onImport;
  };

  LibraryDetailsPopupControl(const IRECT& bounds, const IRECT& panelBounds, Actions actions)
  : ModalPopupControl(bounds, panelBounds)
  , mActions(std::move(actions))
  {
    SetIgnoreMouse(false);
    mAttachFunc = [this, panelBounds](IContainerBase*, const IRECT&) { Build(panelBounds); };
  }

  void OpenForItem(const std::string& hash, bool isModel, bool isIr, const Values& values)
  {
    mMode = Mode::Edit;
    mHash = hash;
    mValues = values;
    mIsModel = isModel;
    mIsIr = isIr;
    mTitle = "ITEM DETAILS";
    BuildFields();
    UpdateFooter();
    Hide(false);
    SetDirty(false);
  }

  void OpenForImport(const Values& defaults, bool hasModels, bool hasIrs)
  {
    mMode = Mode::Import;
    mHash.clear();
    mValues = defaults;
    mImportHasModels = hasModels;
    mImportHasIrs = hasIrs;
    mIsModel = hasModels;
    mIsIr = hasIrs;
    mTitle = "IMPORT TAGS";
    BuildFields();
    UpdateFooter();
    Hide(false);
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    DrawChrome(g);

    const IText title(UiFont::kPopupTitle, EAlign::Center, COLOR_WHITE);
    g.DrawText(title, mTitle.c_str(),
               IRECT(mPanelBounds.L + 8.f, mPanelBounds.T + 10.f, mPanelBounds.R - 44.f, mPanelBounds.T + 38.f));

    const IText hint(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    g.DrawText(hint, mMode == Mode::Import ? "Defaults for the files being imported"
                                          : "Click a field, then an option. Save applies the changes.",
               IRECT(mFieldList.L, mFieldList.T - 20.f, mFieldList.R, mFieldList.T));

    DrawFields(g);
    DrawOptions(g);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressedField = -1;
    mPressedOption = -1;
    mPressOutside = false;

    if (!mod.L || !mRECT.Contains(x, y))
      return;

    if (!mPanelBounds.Contains(x, y))
    {
      mPressOutside = true;
      return;
    }

    mPressedField = FieldRowAt(x, y);

    if (mPressedField < 0)
      mPressedOption = OptionRowAt(x, y);

    SetDirty(false);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    const int field = mPressedField;
    const int option = mPressedOption;
    mPressedField = -1;
    mPressedOption = -1;
    const bool outside = mPressOutside;
    mPressOutside = false;

    if (field < 0 && option < 0)
    {
      if (outside && mRECT.Contains(x, y) && !mPanelBounds.Contains(x, y))
        Hide(true);
      return;
    }

    if (!mRECT.Contains(x, y) || !mPanelBounds.Contains(x, y))
      return;

    if (field >= 0 && FieldRowAt(x, y) == field)
    {
      mSelectedField = field;
      SetDirty(false);
      return;
    }

    if (option >= 0 && OptionRowAt(x, y) == option)
    {
      const auto& options = OptionsFor(SelectedField());

      if (option >= static_cast<int>(options.size()))
        return;

      const std::string value = options[static_cast<std::size_t>(option)].second;
      std::string& target = *mFields[static_cast<std::size_t>(mSelectedField)].value;
      target = value;

      if (SelectedField() == Field::Role && mMode == Mode::Edit)
      {
        // Cab vs reverb changes which fields apply; keep the selected row.
        const int keep = mSelectedField;
        BuildFields();
        mSelectedField = std::min(keep, static_cast<int>(mFields.size()) - 1);
      }

      SetDirty(false);
    }
  }

  void OnMouseOut() override
  {
    IContainerBase::OnMouseOut();
    mPressedField = -1;
    mPressedOption = -1;
    mPressOutside = false;
  }

private:
  enum class Mode
  {
    Edit,
    Import
  };

  struct FieldRow
  {
    Field field = Field::Instrument;
    const char* label = "";
    std::string* value = nullptr;
  };

  static constexpr float kRowHeight = 24.f;

  using Options = std::vector<std::pair<std::string, std::string>>;

  static const Options& OptionsFor(Field field)
  {
    static const Options kInstrument = {
      {"(none)", ""}, {"Guitar", "Guitar"}, {"Bass", "Bass"}, {"Both", "Both"}, {"Other", "Other"}};
    static const Options kModelType = {{"(none)", ""}, {"Head", "Head"}, {"Full Rig", "Full Rig"}};
    static const Options kGear = {{"(none)", ""},           {"Amp", "amp"},       {"Pedal", "pedal"},
                                  {"Pedal + Amp", "pedal_amp"}, {"Amp + Cab", "amp_cab"},
                                  {"Amp + Pedal + Cab", "amp_pedal_cab"}, {"Preamp", "preamp"},
                                  {"Studio", "studio"}};
    static const Options kTone = {{"(none)", ""},      {"Clean", "clean"}, {"Overdrive", "overdrive"},
                                  {"Crunch", "crunch"}, {"Hi Gain", "hi_gain"}, {"Fuzz", "fuzz"}};
    static const Options kRole = {{"Cab IR", "Cab"}, {"Reverb IR", "Reverb"}};
    static const Options kEmpty;

    switch (field)
    {
      case Field::Instrument: return kInstrument;
      case Field::ModelType: return kModelType;
      case Field::Gear: return kGear;
      case Field::Tone: return kTone;
      case Field::Role: return kRole;
    }

    return kEmpty;
  }

  static const char* FieldLabel(Field field)
  {
    switch (field)
    {
      case Field::Instrument: return "Instrument";
      case Field::ModelType: return "Model type";
      case Field::Gear: return "Gear type";
      case Field::Tone: return "Tone type";
      case Field::Role: return "IR role";
    }

    return "";
  }

  void BuildFields()
  {
    mFields.clear();

    const bool import = mMode == Mode::Import;
    const bool showModelFields = import ? mImportHasModels : mIsModel;
    const bool showIrFields = import ? mImportHasIrs : mIsIr;
    const bool reverbOnly = mIsIr && !mIsModel && mValues.role == "Reverb" && !import;

    if (showModelFields)
    {
      mFields.push_back({Field::Instrument, FieldLabel(Field::Instrument), &mValues.instrument});
      mFields.push_back({Field::ModelType, FieldLabel(Field::ModelType), &mValues.modelType});
      mFields.push_back({Field::Gear, FieldLabel(Field::Gear), &mValues.gear});
      mFields.push_back({Field::Tone, FieldLabel(Field::Tone), &mValues.tone});
    }
    else if (showIrFields && !reverbOnly)
    {
      mFields.push_back({Field::Instrument, FieldLabel(Field::Instrument), &mValues.instrument});
    }

    if (showIrFields)
      mFields.push_back({Field::Role, FieldLabel(Field::Role), &mValues.role});

    mSelectedField = mFields.empty() ? -1 : 0;
  }

  Field SelectedField() const
  {
    if (mSelectedField < 0 || mSelectedField >= static_cast<int>(mFields.size()))
      return Field::Instrument;

    return mFields[static_cast<std::size_t>(mSelectedField)].field;
  }

  void UpdateFooter()
  {
    if (mPrimaryButton != nullptr)
    {
      mPrimaryButton->SetLabel(mMode == Mode::Import ? "IMPORT" : "SAVE");
      mPrimaryButton->Hide(false);
    }

    if (mCancelButton != nullptr)
      mCancelButton->Hide(false);

    SetDirty(false);
  }

  void Build(const IRECT& panel)
  {
    const float left = panel.L + 18.f;
    const float right = panel.R - 18.f;
    const float headerTop = panel.T + 52.f;

    mFieldList = IRECT(left, headerTop + 24.f, left + 240.f, headerTop + 24.f + 5.f * kRowHeight);
    mOptionList = IRECT(left + 260.f, headerTop + 24.f, right, headerTop + 24.f + 8.f * kRowHeight);

    const IRECT footer(left, panel.B - 46.f, right, panel.B - 18.f);
    const IText buttonText(UiFont::kFlag, kPresetPrimaryTextColor, nullptr, EAlign::Center);

    mPrimaryButton = new ActionButtonControl(
      IRECT(footer.R - 100.f, footer.T, footer.R, footer.B),
      [this](IControl*) {
        if (mMode == Mode::Edit)
        {
          if (mActions.onSave)
            mActions.onSave(mHash, mValues);
        }
        else if (mActions.onImport)
        {
          mActions.onImport(mValues, mValues.role == "Reverb");
        }

        Hide(true);
      },
      "SAVE", kPrimaryAccentColor, buttonText);
    AddChildControl(mPrimaryButton);

    mCancelButton = new ActionButtonControl(
      IRECT(footer.R - 208.f, footer.T, footer.R - 108.f, footer.B), [this](IControl*) { Hide(true); },
      "CANCEL", kPresetButtonOffColor, buttonText);
    AddChildControl(mCancelButton);

    AddChildControl(new ActionButtonControl(CloseButtonRect(), [this](IControl*) { Hide(true); },
                                            ICON_RI_CLOSE_FILL, kPresetButtonOffColor, kPresetCloseIconText,
                                            false));
  }

  IRECT FieldRect(int row) const
  {
    return IRECT(mFieldList.L, mFieldList.T + row * kRowHeight, mFieldList.R,
                 mFieldList.T + (row + 1) * kRowHeight);
  }

  IRECT OptionRect(int row) const
  {
    return IRECT(mOptionList.L, mOptionList.T + row * kRowHeight, mOptionList.R,
                 mOptionList.T + (row + 1) * kRowHeight);
  }

  int FieldRowAt(float x, float y) const
  {
    if (!mFieldList.Contains(x, y))
      return -1;

    const int row = static_cast<int>((y - mFieldList.T) / kRowHeight);
    return row >= 0 && row < static_cast<int>(mFields.size()) ? row : -1;
  }

  int OptionRowAt(float x, float y) const
  {
    if (!mOptionList.Contains(x, y) || mSelectedField < 0)
      return -1;

    const int row = static_cast<int>((y - mOptionList.T) / kRowHeight);
    const int count = static_cast<int>(OptionsFor(SelectedField()).size());
    return row >= 0 && row < count ? row : -1;
  }

  void DrawFields(IGraphics& g) const
  {
    const IText labelText(UiFont::kValue, kPresetPrimaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    const IText valueText(UiFont::kFlag, kPresetSecondaryTextColor, nullptr, EAlign::Far, EVAlign::Middle);

    for (int i = 0; i < static_cast<int>(mFields.size()); i++)
    {
      const IRECT cell = FieldRect(i);

      if (i == mSelectedField)
        g.FillRoundRect(kPresetSelectedFillColor, IRECT(cell.L, cell.T + 1.f, cell.R, cell.B - 1.f), 3.f);

      g.DrawText(labelText, mFields[static_cast<std::size_t>(i)].label,
                 IRECT(cell.L + 10.f, cell.T, cell.MW(), cell.B));
      const std::string value =
        mFields[static_cast<std::size_t>(i)].value->empty() ? "(none)" : *mFields[static_cast<std::size_t>(i)].value;
      g.DrawText(valueText, value.c_str(), IRECT(cell.MW(), cell.T, cell.R - 10.f, cell.B));
    }
  }

  void DrawOptions(IGraphics& g) const
  {
    if (mSelectedField < 0)
      return;

    const IText optionText(UiFont::kValue, kPresetPrimaryTextColor, nullptr, EAlign::Near, EVAlign::Middle);
    const auto& options = OptionsFor(SelectedField());
    const std::string& current = *mFields[static_cast<std::size_t>(mSelectedField)].value;

    for (int i = 0; i < static_cast<int>(options.size()); i++)
    {
      const IRECT cell = OptionRect(i);

      if (options[static_cast<std::size_t>(i)].second == current)
        g.FillRoundRect(kPresetSelectedFillColor, IRECT(cell.L, cell.T + 1.f, cell.R, cell.B - 1.f), 3.f);

      g.DrawText(optionText, options[static_cast<std::size_t>(i)].first.c_str(),
                 IRECT(cell.L + 12.f, cell.T, cell.R - 6.f, cell.B));
    }
  }

  IRECT mFieldList;
  IRECT mOptionList;
  Actions mActions;
  std::vector<FieldRow> mFields;
  Values mValues;
  ActionButtonControl* mPrimaryButton = nullptr;
  ActionButtonControl* mCancelButton = nullptr;
  Mode mMode = Mode::Edit;
  std::string mHash;
  std::string mTitle = "ITEM DETAILS";
  int mSelectedField = -1;
  int mPressedField = -1;
  int mPressedOption = -1;
  bool mIsModel = false;
  bool mIsIr = false;
  bool mImportHasModels = false;
  bool mImportHasIrs = false;
  bool mPressOutside = false;
};
