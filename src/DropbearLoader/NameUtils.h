#pragma once

// Shared rules for user-visible names (presets and library display names).

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>

namespace NameUtils
{
// Windows counts UTF-16 units, not code points: a supplementary code point
// takes two. 255 units is the historical component cap.
constexpr size_t kMaxNameLength = 255; // UTF-16 units

inline bool DecodeUtf8CodePoint(const std::string& input, size_t pos, char32_t& codePoint, size_t& length)
{
  const unsigned char lead = static_cast<unsigned char>(input[pos]);

  if (lead < 0x80)
  {
    codePoint = lead;
    length = 1;
    return true;
  }

  if (lead >= 0xC2 && lead <= 0xDF && pos + 1 < input.size())
  {
    const unsigned char b1 = static_cast<unsigned char>(input[pos + 1]);
    if ((b1 & 0xC0) == 0x80)
    {
      codePoint = (static_cast<char32_t>(lead & 0x1Fu) << 6) | static_cast<char32_t>(b1 & 0x3Fu);
      length = 2;
      return true;
    }
  }
  else if (lead >= 0xE0 && lead <= 0xEF && pos + 2 < input.size())
  {
    const unsigned char b1 = static_cast<unsigned char>(input[pos + 1]);
    const unsigned char b2 = static_cast<unsigned char>(input[pos + 2]);
    const bool validContinuation = (b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80;
    const bool validRange = (lead != 0xE0 || b1 >= 0xA0) && (lead != 0xED || b1 <= 0x9F);

    if (validContinuation && validRange)
    {
      codePoint = (static_cast<char32_t>(lead & 0x0Fu) << 12) |
                  (static_cast<char32_t>(b1 & 0x3Fu) << 6) |
                  static_cast<char32_t>(b2 & 0x3Fu);
      length = 3;
      return true;
    }
  }
  else if (lead >= 0xF0 && lead <= 0xF4 && pos + 3 < input.size())
  {
    const unsigned char b1 = static_cast<unsigned char>(input[pos + 1]);
    const unsigned char b2 = static_cast<unsigned char>(input[pos + 2]);
    const unsigned char b3 = static_cast<unsigned char>(input[pos + 3]);
    const bool validContinuation = (b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80 && (b3 & 0xC0) == 0x80;
    const bool validRange = (lead != 0xF0 || b1 >= 0x90) && (lead != 0xF4 || b1 <= 0x8F);

    if (validContinuation && validRange)
    {
      codePoint = (static_cast<char32_t>(lead & 0x07u) << 18) |
                  (static_cast<char32_t>(b1 & 0x3Fu) << 12) |
                  (static_cast<char32_t>(b2 & 0x3Fu) << 6) |
                  static_cast<char32_t>(b3 & 0x3Fu);
      length = 4;
      return true;
    }
  }

  codePoint = 0xFFFDu;
  length = 1;
  return false;
}

inline bool IsValidUtf8(const std::string& input)
{
  for (size_t i = 0; i < input.size();)
  {
    char32_t codePoint = 0;
    size_t length = 0;

    if (!DecodeUtf8CodePoint(input, i, codePoint, length))
      return false;

    i += length;
  }

  return true;
}

inline bool IsAsciiSpace(char32_t c)
{
  return c == U' ' || c == U'\t' || c == U'\n' || c == U'\r' || c == U'\f' || c == U'\v';
}

inline bool IsReservedNameChar(char32_t c)
{
  return c == U'<' || c == U'>' || c == U':' || c == U'"' || c == U'/' || c == U'\\' || c == U'|' || c == U'?' ||
         c == U'*';
}

inline void AppendUtf8(std::string& out, char32_t codePoint)
{
  if (codePoint <= 0x7Fu)
  {
    out.push_back(static_cast<char>(codePoint));
  }
  else if (codePoint <= 0x7FFu)
  {
    out.push_back(static_cast<char>(0xC0u | ((codePoint >> 6) & 0x1Fu)));
    out.push_back(static_cast<char>(0x80u | (codePoint & 0x3Fu)));
  }
  else if (codePoint <= 0xFFFFu)
  {
    out.push_back(static_cast<char>(0xE0u | ((codePoint >> 12) & 0x0Fu)));
    out.push_back(static_cast<char>(0x80u | ((codePoint >> 6) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (codePoint & 0x3Fu)));
  }
  else
  {
    out.push_back(static_cast<char>(0xF0u | ((codePoint >> 18) & 0x07u)));
    out.push_back(static_cast<char>(0x80u | ((codePoint >> 12) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | ((codePoint >> 6) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (codePoint & 0x3Fu)));
  }
}

inline bool IsWindowsDeviceName(const std::string& name)
{
  std::string upper;
  upper.reserve(name.size());

  for (size_t i = 0; i < name.size();)
  {
    char32_t codePoint = 0;
    size_t length = 0;
    DecodeUtf8CodePoint(name, i, codePoint, length);

    if (codePoint < 128)
      upper.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(codePoint))));
    else
      upper.append(name, i, length);

    i += length;
  }

  const size_t dot = upper.find('.');
  const std::string base = dot == std::string::npos ? upper : upper.substr(0, dot);

  if (base == "CON" || base == "PRN" || base == "AUX" || base == "NUL" || base == "CLOCK$")
    return true;

  if (base.size() == 4 && (base.compare(0, 3, "COM") == 0 || base.compare(0, 3, "LPT") == 0) &&
      base[3] >= '1' && base[3] <= '9')
    return true;

  return false;
}

/** Collapses whitespace and removes characters that cannot be used in a name. */
inline std::string SanitizeName(const std::string& input)
{
  std::string result;
  bool pendingSpace = false;
  size_t units = 0; // UTF-16 units emitted

  for (size_t i = 0; i < input.size();)
  {
    char32_t codePoint = 0;
    size_t length = 0;
    const bool valid = DecodeUtf8CodePoint(input, i, codePoint, length);
    i += length;

    if (!valid)
      continue;

    if (codePoint < 0x20u || codePoint == 0x7Fu)
      continue;

    if (IsAsciiSpace(codePoint))
    {
      pendingSpace = !result.empty();
      continue;
    }

    // Windows path separators and reserved filename characters.
    if (IsReservedNameChar(codePoint))
      continue;

    const size_t codePointUnits = codePoint >= 0x10000u ? 2u : 1u;

    if (pendingSpace && units + 1 <= kMaxNameLength)
    {
      AppendUtf8(result, U' ');
      ++units;
    }

    pendingSpace = false;

    if (units + codePointUnits > kMaxNameLength)
      continue;

    AppendUtf8(result, codePoint);
    units += codePointUnits;
  }

  while (!result.empty() && static_cast<unsigned char>(result.front()) == '.')
    result.erase(result.begin());

  // Windows cannot create names ending in a dot or space.
  while (!result.empty())
  {
    const char c = result.back();
    if (c == '.' || c == ' ')
      result.pop_back();
    else
      break;
  }

  if (result.empty())
    return {};

  if (IsWindowsDeviceName(result))
    return {};

  return result;
}

inline bool IsValidName(const std::string& input)
{
  if (input.empty() || !IsValidUtf8(input))
    return false;

  // Count UTF-16 units, matching what the Windows filesystem enforces.
  if (std::filesystem::u8path(input).wstring().size() > kMaxNameLength)
    return false;

  return SanitizeName(input) == input;
}
} // namespace NameUtils
