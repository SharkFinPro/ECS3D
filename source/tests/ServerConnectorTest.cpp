#include <gtest/gtest.h>

#include "PortFile.h"
#include "ServerConnector.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

namespace {
  using namespace std::chrono_literals;
  using State = net::ServerConnector::State;
  using Failure = net::ServerConnector::Failure;

  bool waitUntil(const std::function<bool()>& condition)
  {
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (!condition())
    {
      if (std::chrono::steady_clock::now() > deadline)
      {
        return false;
      }

      std::this_thread::sleep_for(1ms);
    }

    return true;
  }

  bool waitForFinish(const net::ServerConnector& connector)
  {
    return waitUntil([&connector] { return connector.finished(); });
  }

  net::ServerConnector::Target target()
  {
    return { .host = "example", .port = 1234, .timeout = 10s, .retryInterval = 1ms };
  }

  // An attempt that stays inside the transport until the test lets it return connected.
  struct HeldAttempt {
    std::promise<void> entered;
    std::promise<void> release;
    std::shared_future<void> released = release.get_future().share();
    std::atomic<bool> returned = false;
    std::atomic<int> closes = 0;

    net::ServerConnector::Hooks hooks()
    {
      return {
        .attempt = [this](const int) {
          entered.set_value();
          released.wait();
          returned = true;
          return net::ConnectResult::accepted;
        },
        .close = [this] { ++closes; }
      };
    }
  };
}

TEST(ServerConnectorTest, ConnectsAfterRefusedAttempts)
{
  std::atomic<int> attempts = 0;
  std::atomic<int> closes = 0;
  net::ServerConnector connector(target(), {
    .attempt = [&attempts](const int port) {
      return port == 1234 && ++attempts == 3 ? net::ConnectResult::accepted : net::ConnectResult::refused;
    },
    .close = [&closes] { ++closes; }
  });

  ASSERT_TRUE(waitForFinish(connector));

  EXPECT_EQ(connector.state(), State::connected);
  EXPECT_EQ(connector.failure(), Failure::none);
  EXPECT_EQ(attempts, 3);

  connector.cancel();
  EXPECT_EQ(connector.state(), State::connected);
  EXPECT_EQ(closes, 0);
}

TEST(ServerConnectorTest, ConnectsToThePortTheFileNamesAndRemovesIt)
{
  auto settings = target();
  settings.portFile = net::uniquePortFilePath();
  std::atomic<int> attemptedPort = 0;
  net::ServerConnector connector(settings, {
    .attempt = [&attemptedPort](const int port) {
      attemptedPort = port;
      return net::ConnectResult::accepted;
    }
  });

  EXPECT_EQ(connector.state(), State::waitingForServer);
  EXPECT_EQ(connector.progressText(), "Starting the local server...");
  ASSERT_TRUE(net::writePortFile(settings.portFile, 4567));
  ASSERT_TRUE(waitForFinish(connector));

  EXPECT_EQ(connector.state(), State::connected);
  EXPECT_EQ(connector.port(), 4567);
  EXPECT_EQ(attemptedPort, 4567);
  EXPECT_FALSE(std::filesystem::exists(settings.portFile));
}

TEST(ServerConnectorTest, GivesUpAtTheDeadlineWithTheLastReason)
{
  auto settings = target();
  settings.timeout = 30ms;
  std::atomic<int> attempts = 0;
  net::ServerConnector connector(settings, {
    .attempt = [&attempts](const int) {
      ++attempts;
      return net::ConnectResult::timedOut;
    }
  });

  ASSERT_TRUE(waitForFinish(connector));

  EXPECT_EQ(connector.state(), State::failed);
  EXPECT_EQ(connector.failure(), Failure::couldNotConnect);
  EXPECT_GE(attempts, 1);
  EXPECT_EQ(connector.failureText("server.log"),
            "Could not connect to example:1234: the server did not answer in time. "
            "The server may be a different version of the engine.");
}

TEST(ServerConnectorTest, ARefusalThatCannotChangeEndsTheRetries)
{
  std::atomic<int> attempts = 0;
  net::ServerConnector connector(target(), {
    .attempt = [&attempts](const int) {
      ++attempts;
      return net::ConnectResult::wrongToken;
    }
  });

  ASSERT_TRUE(waitForFinish(connector));

  EXPECT_EQ(attempts, 1);
  EXPECT_EQ(connector.result(), net::ConnectResult::wrongToken);
  EXPECT_EQ(connector.failureText("server.log"),
            "Could not connect to example:1234: the server rejected the edit token.");
}

TEST(ServerConnectorTest, AThrowingAttemptFailsWithItsMessage)
{
  net::ServerConnector connector(target(), {
    .attempt = [](const int) -> net::ConnectResult { throw std::runtime_error("no transport"); }
  });

  ASSERT_TRUE(waitForFinish(connector));

  EXPECT_EQ(connector.state(), State::failed);
  EXPECT_EQ(connector.failureText("server.log"), "Could not connect to example:1234: no transport.");
}

TEST(ServerConnectorTest, AnExitedChildFailsWithoutAnAttempt)
{
  std::atomic<int> attempts = 0;
  net::ServerConnector connector(target(), {
    .attempt = [&attempts](const int) {
      ++attempts;
      return net::ConnectResult::failed;
    },
    .childExited = [] { return true; }
  });

  ASSERT_TRUE(waitForFinish(connector));

  EXPECT_EQ(connector.failure(), Failure::serverExited);
  EXPECT_EQ(attempts, 0);
  EXPECT_EQ(connector.failureText("server.log"),
            "The local server exited before it started listening. See server.log.");
}

TEST(ServerConnectorTest, APortThatNeverAppearsFails)
{
  auto settings = target();
  settings.portFile = net::uniquePortFilePath();
  settings.timeout = 30ms;
  net::ServerConnector connector(settings, {
    .attempt = [](const int) { return net::ConnectResult::accepted; }
  });

  ASSERT_TRUE(waitForFinish(connector));

  EXPECT_EQ(connector.failure(), Failure::noPortReported);
  EXPECT_EQ(connector.failureText("server.log"),
            "The local server did not report a listening port in time. See server.log.");
}

TEST(ServerConnectorTest, CancelWhileWaitingForThePortFileStopsTheWait)
{
  auto settings = target();
  settings.portFile = net::uniquePortFilePath();
  settings.timeout = 60s;
  std::atomic<int> attempts = 0;
  net::ServerConnector connector(settings, {
    .attempt = [&attempts](const int) {
      ++attempts;
      return net::ConnectResult::accepted;
    }
  });
  EXPECT_EQ(connector.state(), State::waitingForServer);

  connector.cancel();

  EXPECT_EQ(connector.state(), State::cancelled);
  ASSERT_TRUE(waitForFinish(connector));
  EXPECT_EQ(connector.state(), State::cancelled);
  EXPECT_EQ(attempts, 0);
}

TEST(ServerConnectorTest, CancelBetweenAttemptsDoesNotWaitOutTheRetryInterval)
{
  auto settings = target();
  settings.timeout = 60s;
  settings.retryInterval = 60s;
  std::atomic<int> attempts = 0;
  net::ServerConnector connector(settings, {
    .attempt = [&attempts](const int) {
      ++attempts;
      return net::ConnectResult::failed;
    }
  });
  ASSERT_TRUE(waitUntil([&attempts] { return attempts == 1; }));
  EXPECT_EQ(connector.progressText(), "Connecting to example:1234");

  connector.cancel();

  ASSERT_TRUE(waitForFinish(connector));
  EXPECT_EQ(connector.state(), State::cancelled);
  EXPECT_EQ(connector.failure(), Failure::none);
  EXPECT_EQ(attempts, 1);
}

TEST(ServerConnectorTest, AConnectionCompletedAfterCancelIsClosed)
{
  HeldAttempt held;
  net::ServerConnector connector(target(), held.hooks());
  held.entered.get_future().wait();

  connector.cancel();

  EXPECT_EQ(connector.state(), State::cancelled);
  EXPECT_FALSE(connector.finished());
  held.release.set_value();
  ASSERT_TRUE(waitForFinish(connector));
  EXPECT_EQ(connector.state(), State::cancelled);
  EXPECT_EQ(held.closes, 1);
}

TEST(ServerConnectorTest, DestructionCancelsAndJoinsTheAttemptInProgress)
{
  HeldAttempt held;
  auto connector = std::make_unique<net::ServerConnector>(target(), held.hooks());
  held.entered.get_future().wait();
  // Released only once the destructor has canceled. The connector outlives this read: its join needs the release.
  bool sawCancel = false;
  std::thread releaser([&held, &sawCancel, raw = connector.get()] {
    sawCancel = waitUntil([raw] { return raw->state() == State::cancelled; });
    held.release.set_value();
  });

  connector.reset();

  EXPECT_TRUE(held.returned);
  EXPECT_EQ(held.closes, 1);
  releaser.join();
  EXPECT_TRUE(sawCancel);
}
