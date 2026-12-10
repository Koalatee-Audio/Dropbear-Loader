#pragma once

#include <atomic>
#include <cstddef>
#include <deque>
#include <mutex>
#include <utility>
#include <vector>

/**
 * Fixed-capacity single-producer/single-consumer ring.
 *
 * The producer and the consumer each own one endpoint; the slots move values
 * with acquire/release ordering. No thread ever allocates, frees or blocks:
 * TryPush/TryPop only move already-constructed values.
 */
template <typename T, size_t Capacity>
class SpscRing
{
public:
  static_assert(Capacity > 0, "a ring needs room for at least one item");

  // Producer side only.
  bool HasSpace() const
  {
    const size_t head = mHead.load(std::memory_order_relaxed);
    const size_t tail = mTail.load(std::memory_order_acquire);
    return head - tail < Capacity;
  }

  // Producer side only. Moves the value only when there is room, so a failed
  // push leaves the argument intact.
  bool TryPush(T&& value)
  {
    const size_t head = mHead.load(std::memory_order_relaxed);
    const size_t tail = mTail.load(std::memory_order_acquire);

    if (head - tail >= Capacity)
      return false;

    mSlots[head % Capacity] = std::move(value);
    mHead.store(head + 1, std::memory_order_release);
    return true;
  }

  // Consumer side only. `out` must be a moved-from or otherwise disposable
  // value - it is assigned over.
  bool TryPop(T& out)
  {
    const size_t tail = mTail.load(std::memory_order_relaxed);
    const size_t head = mHead.load(std::memory_order_acquire);

    if (tail == head)
      return false;

    out = std::move(mSlots[tail % Capacity]);
    mTail.store(tail + 1, std::memory_order_release);
    return true;
  }

private:
  std::vector<T> mSlots = std::vector<T>(Capacity);
  std::atomic<size_t> mHead{0};
  std::atomic<size_t> mTail{0};
};

/**
 * Fixed-capacity handoff queue with a lock-free consumer and serialized
 * producers.
 *
 * Used for FX commands: the UI (and host state restore) are the producers and
 * the audio thread is the only consumer. Producers take a short mutex, the
 * audio thread never locks, allocates or destroys anything: it only moves
 * already-allocated values out of the ring.
 *
 * If the ring is full (the audio thread has not run for a while), producers
 * keep the value in an overflow deque. FlushOverflow() is called from a
 * producer thread (OnIdle) to move those into the ring later.
 */
template <typename T, size_t Capacity>
class StagedQueue
{
public:
  static_assert(Capacity > 0, "a staged queue needs room for at least one item");

  // Producer side. Never call from the audio thread.
  void Push(T value)
  {
    std::lock_guard<std::mutex> lock(mProducerMutex);

    if (!mRing.TryPush(std::move(value)))
      mOverflow.push_back(std::move(value));
  }

  // Producer side: moves overflow entries into the ring once the consumer has
  // made room. Keeps production order (ring first, then overflow).
  void FlushOverflow()
  {
    std::lock_guard<std::mutex> lock(mProducerMutex);

    while (!mOverflow.empty())
    {
      if (!mRing.TryPush(std::move(mOverflow.front())))
        break;

      mOverflow.pop_front();
    }
  }

  // Consumer side (audio thread): lock-free.
  bool Pop(T& out) { return mRing.TryPop(out); }

private:
  std::mutex mProducerMutex;
  SpscRing<T, Capacity> mRing;
  std::deque<T> mOverflow;
};
