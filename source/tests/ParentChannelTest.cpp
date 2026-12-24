#include <gtest/gtest.h>

#include <ParentChannel.h>
#include <ShutdownSignal.h>

#include <chrono>
#include <cstddef>
#include <future>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
  // Hands out one chunk per call, then reports the end of the input.
  [[nodiscard]] ParentInput chunkedInput(std::vector<std::string> chunks)
  {
    return [chunks = std::move(chunks), next = std::size_t{ 0 }](char* buffer,
                                                                 const std::size_t capacity) mutable -> std::size_t
    {
      if (next == chunks.size())
      {
        return 0;
      }

      const std::size_t count = chunks[next].copy(buffer, capacity);
      chunks[next].erase(0, count);
      if (chunks[next].empty())
      {
        ++next;
      }

      return count;
    };
  }
}

TEST(ParentChannel, JoinsALineSplitAcrossReads)
{
  const TokenLine line = readTokenLine(chunkedInput({ "ab", "c1", "23\nignored" }));

  EXPECT_EQ(line.status, TokenLineStatus::complete);
  EXPECT_EQ(line.token, "abc123");
}

TEST(ParentChannel, DropsTheCarriageReturnOfAWindowsLineEnd)
{
  const TokenLine line = readTokenLine(chunkedInput({ "secret\r", "\n" }));

  EXPECT_EQ(line.status, TokenLineStatus::complete);
  EXPECT_EQ(line.token, "secret");
}

TEST(ParentChannel, AcceptsAnEmptyToken)
{
  const TokenLine line = readTokenLine(chunkedInput({ "\n" }));

  EXPECT_EQ(line.status, TokenLineStatus::complete);
  EXPECT_EQ(line.token, "");
}

TEST(ParentChannel, InputThatEndsBeforeANewlineIsAParentThatIsGone)
{
  EXPECT_EQ(readTokenLine(chunkedInput({})).status, TokenLineStatus::ended);
  EXPECT_EQ(readTokenLine(chunkedInput({ "half a tok" })).status, TokenLineStatus::ended);
}

TEST(ParentChannel, CapsTheLine)
{
  const std::string longest(maxParentTokenLine, 'a');

  const TokenLine atTheCap = readTokenLine(chunkedInput({ longest + "\n" }));
  EXPECT_EQ(atTheCap.status, TokenLineStatus::complete);
  EXPECT_EQ(atTheCap.token, longest);

  EXPECT_EQ(readTokenLine(chunkedInput({ longest + "a\n" })).status, TokenLineStatus::tooLong);
  EXPECT_EQ(readTokenLine(chunkedInput({ longest + "a" })).status, TokenLineStatus::tooLong);
}

TEST(ParentChannel, RequestsShutdownOnlyOnceTheInputEnds)
{
  using namespace std::chrono_literals;
  clearShutdownRequest();

  std::promise<void> end;
  const auto ended = end.get_future().share();
  shutDownWhenInputEnds([ended](char*, std::size_t) -> std::size_t
  {
    ended.wait();
    return 0;
  });

  std::this_thread::sleep_for(50ms);
  EXPECT_FALSE(shutdownRequested());

  end.set_value();
  const auto deadline = std::chrono::steady_clock::now() + 10s;
  while (!shutdownRequested() && std::chrono::steady_clock::now() < deadline)
  {
    std::this_thread::sleep_for(5ms);
  }

  EXPECT_TRUE(shutdownRequested());
  clearShutdownRequest();
}
