#include "Base64.h"
#include <algorithm>
#include <array>

namespace {
  constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  constexpr uint8_t notInAlphabet = 64;

  constexpr std::array<uint8_t, 256> values = []
  {
    std::array<uint8_t, 256> table{};
    table.fill(notInAlphabet);

    for (std::size_t i = 0; i < alphabet.size(); ++i)
    {
      table[static_cast<uint8_t>(alphabet[i])] = static_cast<uint8_t>(i);
    }

    return table;
  }();

  // Appends the bytes of one group of four, of which the last `padding` characters are '='.
  [[nodiscard]] bool decodeGroup(const std::string_view group, const std::size_t padding,
                                 std::vector<uint8_t>& bytes)
  {
    uint32_t bits = 0;

    for (std::size_t i = 0; i < 4; ++i)
    {
      const uint8_t value = i < 4 - padding ? values[static_cast<uint8_t>(group[i])] : uint8_t{ 0 };
      if (value == notInAlphabet)
      {
        return false;
      }

      bits = bits << 6 | value;
    }

    for (std::size_t i = 0; i < 3 - padding; ++i)
    {
      bytes.push_back(static_cast<uint8_t>(bits >> (16 - 8 * i)));
    }

    return (bits & ((1u << (8 * padding)) - 1u)) == 0u;
  }

  [[nodiscard]] std::size_t paddingOf(const std::string_view text)
  {
    if (!text.ends_with('='))
    {
      return 0;
    }

    return text.ends_with("==") ? 2 : 1;
  }
}

std::string base64Encode(const std::span<const uint8_t> bytes)
{
  std::string text(base64Length(bytes.size()), '=');
  std::size_t out = 0;

  for (std::size_t i = 0; i < bytes.size(); i += 3)
  {
    const std::size_t count = std::min<std::size_t>(3, bytes.size() - i);
    uint32_t bits = 0;

    for (std::size_t j = 0; j < 3; ++j)
    {
      bits = bits << 8 | (j < count ? bytes[i + j] : uint8_t{ 0 });
    }

    for (std::size_t j = 0; j <= count; ++j)
    {
      text[out + j] = alphabet[bits >> (18 - 6 * j) & 63u];
    }

    out += 4;
  }

  return text;
}

std::optional<std::vector<uint8_t>> base64Decode(const std::string_view text)
{
  if (text.size() % 4 != 0)
  {
    return std::nullopt;
  }

  std::vector<uint8_t> bytes;
  bytes.reserve(text.size() / 4 * 3);

  const std::size_t padding = paddingOf(text);

  for (std::size_t i = 0; i < text.size(); i += 4)
  {
    if (!decodeGroup(text.substr(i, 4), i + 4 == text.size() ? padding : 0, bytes))
    {
      return std::nullopt;
    }
  }

  return bytes;
}
