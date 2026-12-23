#ifndef CONTENTHASH_H
#define CONTENTHASH_H

#include <cstdint>
#include <span>
#include <string>

// 128-bit FNV-1a, as 32 lowercase hex digits. It tells cache entries apart; it does not resist an attacker.
[[nodiscard]] inline std::string contentHash(const std::span<const std::uint8_t> bytes)
{
  // The prime is 2^88 + 0x13B, so the multiply is a small multiply plus a shift of the low half.
  constexpr std::uint64_t primeLow = 0x13B;
  std::uint64_t high = 0x6c62272e07bb0142ULL;
  std::uint64_t low = 0x62b821756295c58dULL;
  for (const std::uint8_t byte : bytes)
  {
    low ^= byte;
    const std::uint64_t first = (low & 0xffffffffULL) * primeLow;
    const std::uint64_t second = (low >> 32) * primeLow + (first >> 32);
    high = high * primeLow + (second >> 32) + (low << 24);
    low = (second << 32) | (first & 0xffffffffULL);
  }

  std::string text(32, '0');
  for (int i = 0; i < 16; ++i)
  {
    text[15 - i] = "0123456789abcdef"[(high >> (i * 4)) & 0xf];
    text[31 - i] = "0123456789abcdef"[(low >> (i * 4)) & 0xf];
  }

  return text;
}

#endif //CONTENTHASH_H
