#ifndef PRINTABLETEXT_H
#define PRINTABLETEXT_H

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>

// The most bytes of one piece of client text a log line quotes.
inline constexpr std::size_t maxQuotedTextLength = 80;

// Text a client can choose, made safe to log: at most maxLength bytes, never splitting a UTF-8 sequence, with
// control characters replaced so it stays on one line.
[[nodiscard]] inline std::string printableText(const std::string_view text,
                                               const std::size_t maxLength = maxQuotedTextLength)
{
  std::size_t end = std::min(text.size(), maxLength);

  // A sequence has at most 3 continuation bytes.
  for (int i = 0; i < 3 && end > 0 && end < text.size() && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80; ++i)
  {
    --end;
  }

  std::string result(text.substr(0, end));
  std::ranges::replace_if(result, [](const char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; }, '?');

  return result;
}

#endif //PRINTABLETEXT_H
