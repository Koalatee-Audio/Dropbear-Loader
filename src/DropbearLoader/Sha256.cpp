#include "Sha256.h"

#include <algorithm>
#include <cassert>
#include <cstring>

namespace
{
constexpr std::uint32_t kRoundConstants[64] = {
  0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
  0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
  0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
  0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
  0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
  0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
  0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
  0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

std::uint32_t RotateRight(std::uint32_t value, int bits)
{
  return (value >> bits) | (value << (32 - bits));
}
} // namespace

Sha256::Sha256()
{
  Reset();
}

void Sha256::Reset()
{
  mState = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
            0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
  mBitCount = 0;
  mBuffer.fill(0);
  mBufferSize = 0;
  mDigest.fill(0);
  mFinalized = false;
}

void Sha256::Transform(const std::uint8_t* block)
{
  std::uint32_t schedule[64];

  for (int i = 0; i < 16; i++)
  {
    const int j = i * 4;
    schedule[i] = (static_cast<std::uint32_t>(block[j]) << 24) |
                  (static_cast<std::uint32_t>(block[j + 1]) << 16) |
                  (static_cast<std::uint32_t>(block[j + 2]) << 8) |
                  static_cast<std::uint32_t>(block[j + 3]);
  }

  for (int i = 16; i < 64; i++)
  {
    const std::uint32_t s0 = RotateRight(schedule[i - 15], 7) ^ RotateRight(schedule[i - 15], 18) ^
                             (schedule[i - 15] >> 3);
    const std::uint32_t s1 = RotateRight(schedule[i - 2], 17) ^ RotateRight(schedule[i - 2], 19) ^
                            (schedule[i - 2] >> 10);
    schedule[i] = schedule[i - 16] + s0 + schedule[i - 7] + s1;
  }

  std::uint32_t a = mState[0];
  std::uint32_t b = mState[1];
  std::uint32_t c = mState[2];
  std::uint32_t d = mState[3];
  std::uint32_t e = mState[4];
  std::uint32_t f = mState[5];
  std::uint32_t g = mState[6];
  std::uint32_t h = mState[7];

  for (int i = 0; i < 64; i++)
  {
    const std::uint32_t sum1 = RotateRight(e, 6) ^ RotateRight(e, 11) ^ RotateRight(e, 25);
    const std::uint32_t choose = (e & f) ^ (~e & g);
    const std::uint32_t temp1 = h + sum1 + choose + kRoundConstants[i] + schedule[i];
    const std::uint32_t sum0 = RotateRight(a, 2) ^ RotateRight(a, 13) ^ RotateRight(a, 22);
    const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
    const std::uint32_t temp2 = sum0 + majority;

    h = g;
    g = f;
    f = e;
    e = d + temp1;
    d = c;
    c = b;
    b = a;
    a = temp1 + temp2;
  }

  mState[0] += a;
  mState[1] += b;
  mState[2] += c;
  mState[3] += d;
  mState[4] += e;
  mState[5] += f;
  mState[6] += g;
  mState[7] += h;
}

void Sha256::Update(const void* data, std::size_t size)
{
  assert(!mFinalized);

  if (mFinalized || data == nullptr || size == 0)
    return;

  const auto* bytes = static_cast<const std::uint8_t*>(data);
  mBitCount += static_cast<std::uint64_t>(size) * 8u;

  if (mBufferSize > 0)
  {
    const std::size_t take = std::min(size, mBuffer.size() - mBufferSize);
    std::memcpy(mBuffer.data() + mBufferSize, bytes, take);
    mBufferSize += take;
    bytes += take;
    size -= take;

    if (mBufferSize == mBuffer.size())
    {
      Transform(mBuffer.data());
      mBufferSize = 0;
    }
  }

  while (size >= mBuffer.size())
  {
    Transform(bytes);
    bytes += mBuffer.size();
    size -= mBuffer.size();
  }

  if (size > 0)
  {
    std::memcpy(mBuffer.data(), bytes, size);
    mBufferSize = size;
  }
}

Sha256::Digest Sha256::Final()
{
  if (mFinalized)
    return mDigest;

  const std::uint64_t bitCount = mBitCount;

  mBuffer[mBufferSize++] = 0x80u;

  if (mBufferSize > 56)
  {
    std::memset(mBuffer.data() + mBufferSize, 0, mBuffer.size() - mBufferSize);
    Transform(mBuffer.data());
    mBufferSize = 0;
  }

  std::memset(mBuffer.data() + mBufferSize, 0, 56 - mBufferSize);

  for (int i = 0; i < 8; i++)
    mBuffer[56 + i] = static_cast<std::uint8_t>(bitCount >> (56 - 8 * i));

  Transform(mBuffer.data());

  for (int i = 0; i < 8; i++)
  {
    mDigest[static_cast<std::size_t>(i * 4)] = static_cast<std::uint8_t>(mState[i] >> 24);
    mDigest[static_cast<std::size_t>(i * 4 + 1)] = static_cast<std::uint8_t>(mState[i] >> 16);
    mDigest[static_cast<std::size_t>(i * 4 + 2)] = static_cast<std::uint8_t>(mState[i] >> 8);
    mDigest[static_cast<std::size_t>(i * 4 + 3)] = static_cast<std::uint8_t>(mState[i]);
  }

  mFinalized = true;
  return mDigest;
}

Sha256::Digest Sha256::Hash(const void* data, std::size_t size)
{
  Sha256 hasher;
  hasher.Update(data, size);
  return hasher.Final();
}

std::string Sha256::ToHex(const Digest& digest)
{
  static constexpr char kHex[] = "0123456789abcdef";
  std::string result;
  result.reserve(digest.size() * 2);

  for (const std::uint8_t byte : digest)
  {
    result.push_back(kHex[byte >> 4]);
    result.push_back(kHex[byte & 0x0Fu]);
  }

  return result;
}

bool Sha256::FromHex(const std::string& hex, Digest& digest)
{
  if (hex.size() != digest.size() * 2)
    return false;

  const auto nibble = [](char c) -> int {
    if (c >= '0' && c <= '9')
      return c - '0';
    if (c >= 'a' && c <= 'f')
      return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
      return c - 'A' + 10;
    return -1;
  };

  for (std::size_t i = 0; i < digest.size(); i++)
  {
    const int high = nibble(hex[i * 2]);
    const int low = nibble(hex[i * 2 + 1]);

    if (high < 0 || low < 0)
      return false;

    digest[i] = static_cast<std::uint8_t>((high << 4) | low);
  }

  return true;
}
