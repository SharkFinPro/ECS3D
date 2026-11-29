#include <gtest/gtest.h>

#include "ServerProcess.h"

#include <chrono>
#include <cstdlib>
#include <thread>

namespace {
  using namespace std::chrono_literals;

  constexpr const char* holdVariable = "ECS3D_TEST_HOLD_CHILD";

  void setHold(const bool hold)
  {
#if defined(_WIN32)
    _putenv_s(holdVariable, hold ? "1" : "");
#else
    if (hold)
    {
      setenv(holdVariable, "1", 1);
    }
    else
    {
      unsetenv(holdVariable);
    }
#endif
  }
}

// Launched as a child by ServerProcess.RunningChildHasNotExited; a no-op in a normal run.
TEST(ServerProcessChild, HoldsWhenAsked)
{
  const char* hold = std::getenv(holdVariable);
  if (hold && *hold)
  {
    std::this_thread::sleep_for(60s);
  }
}

TEST(ServerProcess, NeverLaunchedHasNotExited)
{
  const net::ServerProcess process;

  EXPECT_FALSE(process.hasExited());
}

TEST(ServerProcess, RunningChildHasNotExited)
{
  setHold(true);
  {
    net::ServerProcess process;
    ASSERT_TRUE(process.launch("ECS3DTests", "--gtest_filter=ServerProcessChild.HoldsWhenAsked", false));
    setHold(false);

    std::this_thread::sleep_for(500ms);

    EXPECT_FALSE(process.hasExited());
  }
  setHold(false);
}

TEST(ServerProcess, ALaunchedChildThatFinishesHasExited)
{
  net::ServerProcess process;
  ASSERT_TRUE(process.launch("ECS3DTests", "--gtest_list_tests", false));

  const auto deadline = std::chrono::steady_clock::now() + 30s;
  while (!process.hasExited() && std::chrono::steady_clock::now() < deadline)
  {
    std::this_thread::sleep_for(20ms);
  }

  EXPECT_TRUE(process.hasExited());
}
