#include <gtest/gtest.h>

#include "ServerProcess.h"

#include <chrono>
#include <thread>

TEST(ServerProcess, NeverLaunchedHasNotExited)
{
  const net::ServerProcess process;

  EXPECT_FALSE(process.hasExited());
}

TEST(ServerProcess, ALaunchedChildThatFinishesHasExited)
{
  using namespace std::chrono_literals;

  net::ServerProcess process;
  ASSERT_TRUE(process.launch("ECS3DTests", "--gtest_list_tests", false));

  const auto deadline = std::chrono::steady_clock::now() + 30s;
  while (!process.hasExited() && std::chrono::steady_clock::now() < deadline)
  {
    std::this_thread::sleep_for(20ms);
  }

  EXPECT_TRUE(process.hasExited());
}
