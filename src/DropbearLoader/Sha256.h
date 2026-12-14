#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

/**
 * Streaming SHA-256.
 *
 * Used for content identity in the library and in presets. The hasher is
 * incremental so file imports can hash while copying instead of loading a
 * whole NAM model into memory.
 *
 * Final() may be called once; a second call returns the same digest. Call
 * Reset() to hash another input with the same object.
 */
class Sha256
{
public:
  static constexpr std::size_t kDigestSize = 32;
  using Digest = std::array<std::uint8_t, kDigestSize>;

  Sha256();

  void Reset();
  void Update(const void* data, std::size_t size);
  void Update(const std::string& text) { Update(text.data(), text.size()); }

  /** Finishes the hash and returns the digest. */
  Digest Final();

  static Digest Hash(const void* data, std::size_t size);
  static std::string ToHex(const Digest& digest);
  /** Parses 64 lowercase/uppercase hex characters. */
  static bool FromHex(const std::string& hex, Digest& digest);

private:
  void Transform(const std::uint8_t* block);

  std::array<std::uint32_t, 8> mState{};
  std::uint64_t mBitCount = 0;
  std::array<std::uint8_t, 64> mBuffer{};
  std::size_t mBufferSize = 0;
  Digest mDigest{};
  bool mFinalized = false;
};
