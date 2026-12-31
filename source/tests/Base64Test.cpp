#include <gtest/gtest.h>

#include "Base64.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace {
  std::vector<uint8_t> bytesOf(const std::string& text)
  {
    return { text.begin(), text.end() };
  }
}

TEST(Base64, EncodesAndDecodesTheStandardVectors)
{
  const std::vector<std::pair<std::string, std::string>> vectors{
    { "", "" }, { "f", "Zg==" }, { "fo", "Zm8=" }, { "foo", "Zm9v" }, { "foob", "Zm9vYg==" },
    { "fooba", "Zm9vYmE=" }, { "foobar", "Zm9vYmFy" }
  };

  for (const auto& [plain, text] : vectors)
  {
    EXPECT_EQ(base64Encode(bytesOf(plain)), text);
    EXPECT_EQ(base64Decode(text), bytesOf(plain)) << text;
    EXPECT_EQ(base64Length(plain.size()), text.size());
  }
}

TEST(Base64, RoundTripsEveryByteValueAtEveryLength)
{
  std::vector<uint8_t> bytes;
  for (int i = 0; i < 260; ++i)
  {
    bytes.push_back(static_cast<uint8_t>(i * 7));
    ASSERT_EQ(base64Decode(base64Encode(bytes)), bytes) << bytes.size();
  }
}

TEST(Base64, RefusesTextThatIsNotAnExactEncoding)
{
  ASSERT_TRUE(base64Decode("Zm8=").has_value());

  for (const auto* text : { "Zm8", "Zm9v Zm9v", "Zm 9", "Zm9*", "Z===", "====", "Zg==Zm9v", "Zm=v", "Zh==", "Zm9=" })
  {
    EXPECT_FALSE(base64Decode(text).has_value()) << text;
  }
}
