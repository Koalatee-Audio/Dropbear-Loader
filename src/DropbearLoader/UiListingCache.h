#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <string>
#include <utility>
#include <vector>

/**
 * Tiny TTL cache for directory listings.
 *
 * The UI re-lists the same folders several times per event (label refresh,
 * prev/next buttons, preset browser). A short time-to-live turns those into
 * one filesystem scan while keeping a renamed or newly saved file visible
 * almost immediately. UI-thread only; values are returned by copy so a later
 * refresh can never invalidate a caller's reference.
 */
template <typename T>
class ListingCache
{
public:
  using Loader = std::function<std::vector<T>(const std::string& key)>;

  std::vector<T> Get(const std::string& key, const Loader& load,
                     std::chrono::milliseconds maxAge = std::chrono::milliseconds(250))
  {
    const auto now = std::chrono::steady_clock::now();

    for (auto& entry : mEntries)
    {
      if (entry.key != key)
        continue;

      if (now - entry.stamp >= maxAge)
      {
        entry.value = load(key);
        entry.stamp = now;
      }

      return entry.value;
    }

    if (mEntries.size() >= kMaxEntries)
      mEntries.erase(mEntries.begin());

    Entry entry;
    entry.key = key;
    entry.stamp = now;
    entry.value = load(key);
    mEntries.push_back(std::move(entry));
    return mEntries.back().value;
  }

  void Invalidate() { mEntries.clear(); }

private:
  struct Entry
  {
    std::string key;
    std::vector<T> value;
    std::chrono::steady_clock::time_point stamp;
  };

  static constexpr std::size_t kMaxEntries = 32;
  std::vector<Entry> mEntries;
};
