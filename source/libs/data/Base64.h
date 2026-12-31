#ifndef BASE64_H
#define BASE64_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Standard alphabet with padding (RFC 4648), for binary data held in a JSON string.
[[nodiscard]] constexpr std::size_t base64Length(const std::size_t bytes)
{
  return (bytes + 2) / 3 * 4;
}

[[nodiscard]] std::string base64Encode(std::span<const uint8_t> bytes);

// Empty when the text is not the exact encoding of any bytes: bad length, character, padding or unused bits.
[[nodiscard]] std::optional<std::vector<uint8_t>> base64Decode(std::string_view text);

#endif //BASE64_H
