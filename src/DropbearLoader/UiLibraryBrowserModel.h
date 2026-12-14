#pragma once

// Pure data and filtering helpers for the library browser popup. No drawing
// and no controls: the popup owns UI state and calls into these.

#include <algorithm>
#include <cctype>
#include <set>
#include <string>
#include <vector>

namespace LibraryBrowser
{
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

enum class FilterGroup
{
  Kind,
  Instrument,
  ModelType,
  Gear,
  Tone
};

constexpr int kFilterGroupCount = 5;

inline bool ContainsCaseInsensitive(const std::string& text, const std::string& query)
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

inline std::string PrettyTag(std::string value)
{
  std::replace(value.begin(), value.end(), '_', ' ');
  return value;
}

inline std::string KindLabel(const std::string& value)
{
  if (value == "nam")
    return "NAM Models";
  if (value == "cab")
    return "Cab IRs";
  if (value == "reverb")
    return "Reverb IRs";
  if (value == "fav")
    return "Favorites";
  return "All";
}

inline std::string FilterValueLabel(FilterGroup group, const std::string& value)
{
  if (value.empty())
    return "All";

  if (group == FilterGroup::Kind)
    return KindLabel(value);

  return PrettyTag(value);
}

inline const char* GroupPrefix(FilterGroup group)
{
  switch (group)
  {
    case FilterGroup::Kind: return "KIND";
    case FilterGroup::Instrument: return "INST";
    case FilterGroup::ModelType: return "TYPE";
    case FilterGroup::Gear: return "GEAR";
    case FilterGroup::Tone: return "TONE";
  }

  return "";
}

/** Whether the picker mode allows this item at all. */
inline bool ItemAllowedByPicker(const Item& item, bool allowModels, bool allowIRs, bool irRoleFiltered,
                                bool reverbIRsOnly)
{
  if (item.isModel && !allowModels)
    return false;

  if (!item.isModel && !allowIRs)
    return false;

  if (!item.isModel && irRoleFiltered && item.isReverbIr != reverbIRsOnly)
    return false;

  return true;
}

/** One filter chip's selection against one item. */
inline bool MatchesGroup(FilterGroup group, const std::set<std::string>& selected, const Item& item)
{
  if (selected.empty())
    return true;

  switch (group)
  {
    case FilterGroup::Kind:
      for (const auto& value : selected)
      {
        if ((value == "nam" && item.isModel) ||
            (value == "cab" && !item.isModel && !item.isReverbIr) ||
            (value == "reverb" && !item.isModel && item.isReverbIr) ||
            (value == "fav" && item.favourite))
          return true;
      }
      return false;
    case FilterGroup::Instrument: return selected.count(item.instrument) > 0;
    case FilterGroup::ModelType: return selected.count(item.modelType) > 0;
    case FilterGroup::Gear: return selected.count(item.gearType) > 0;
    case FilterGroup::Tone: return selected.count(item.toneType) > 0;
  }

  return true;
}
} // namespace LibraryBrowser
