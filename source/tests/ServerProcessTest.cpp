#include <gtest/gtest.h>

#include "ServerProcess.h"

#include <ParentChannel.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <signal.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <crt_externs.h>
#endif
#endif

namespace {
  using namespace std::chrono_literals;

  // Each names the file a child of this test executable writes; a child test does nothing without its variable.
  constexpr const char* holdVariable = "ECS3D_TEST_HOLD_CHILD";
  constexpr const char* reportVariable = "ECS3D_TEST_REPORT_CHILD";

  void setVariable(const char* name, const std::string& value)
  {
#if defined(_WIN32)
    _putenv_s(name, value.c_str());
#else
    if (value.empty())
    {
      unsetenv(name);
    }
    else
    {
      setenv(name, value.c_str(), 1);
    }
#endif
  }

  [[nodiscard]] std::filesystem::path uniqueFile(const std::string& name)
  {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    return std::filesystem::temp_directory_path() / ("ecs3d-" + name + "-" + std::to_string(stamp) + ".txt");
  }

  // Renamed into place, so a reader never sees half of it.
  void publish(const std::filesystem::path& file, const std::string& text)
  {
    auto partial = file;
    partial += ".partial";
    std::ofstream(partial, std::ios::binary) << text;
    std::filesystem::rename(partial, file);
  }

  [[nodiscard]] std::string contentsOf(const std::filesystem::path& file)
  {
    std::ifstream stream(file, std::ios::binary);
    return { std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>() };
  }

  [[nodiscard]] bool appears(const std::filesystem::path& file)
  {
    const auto deadline = std::chrono::steady_clock::now() + 30s;
    while (!std::filesystem::exists(file) && std::chrono::steady_clock::now() < deadline)
    {
      std::this_thread::sleep_for(20ms);
    }

    return std::filesystem::exists(file);
  }

  // Windows shows a renamed file a moment before it lets another process read it.
  [[nodiscard]] std::string contentsOnceReadable(const std::filesystem::path& file)
  {
    const auto deadline = std::chrono::steady_clock::now() + 30s;
    std::string text = contentsOf(file);
    while (text.empty() && std::chrono::steady_clock::now() < deadline)
    {
      std::this_thread::sleep_for(20ms);
      text = contentsOf(file);
    }

    return text;
  }

  void removeFile(const std::filesystem::path& file)
  {
    std::error_code ignored;
    std::filesystem::remove(file, ignored);
  }

  [[nodiscard]] std::string ownCommandLine()
  {
#if defined(_WIN32)
    return GetCommandLineA();
#elif defined(__APPLE__)
    std::string line;
    for (int i = 0; i < *_NSGetArgc(); ++i)
    {
      line += std::string((*_NSGetArgv())[i]) + ' ';
    }
    return line;
#else
    return contentsOf("/proc/self/cmdline");
#endif
  }

  [[nodiscard]] unsigned long ownProcessId()
  {
#if defined(_WIN32)
    return GetCurrentProcessId();
#else
    return static_cast<unsigned long>(getpid());
#endif
  }

  [[nodiscard]] bool launchChild(net::ServerProcess& process, const std::string& test, const std::string& token = "")
  {
    return process.launch("ECS3DTests", { .arguments = "--gtest_filter=ServerProcessChild." + test,
                                          .token = token,
                                          .showConsole = false });
  }
}

TEST(ServerProcessChild, HoldsWhenAsked)
{
  const char* file = std::getenv(holdVariable);
  if (file && *file)
  {
    publish(file, std::to_string(ownProcessId()));
    std::this_thread::sleep_for(60s);
  }
}

// Reads its stdin the way the server does, and reports once it has ended.
TEST(ServerProcessChild, ReportsWhenItsInputEnds)
{
  const char* file = std::getenv(reportVariable);
  if (!file || !*file)
  {
    return;
  }

  const ParentInput input = takeParentInput();
  const TokenLine line = readTokenLine(input);
  char buffer[64];
  while (input(buffer, sizeof(buffer)) > 0)
  {
  }

  publish(file, line.token + "\n" + ownCommandLine());
}

TEST(ServerProcess, NeverLaunchedHasNotExited)
{
  const net::ServerProcess process;

  EXPECT_FALSE(process.hasExited());
}

TEST(ServerProcess, RunningChildHasNotExited)
{
  const auto held = uniqueFile("held");
  setVariable(holdVariable, held.string());
  {
    net::ServerProcess process;
    ASSERT_TRUE(launchChild(process, "HoldsWhenAsked"));
    setVariable(holdVariable, "");
    ASSERT_TRUE(appears(held));

    EXPECT_FALSE(process.hasExited());
    process.stop(0ms);
  }
  removeFile(held);
}

TEST(ServerProcess, StopLetsAChildFinishOnceItsInputEnds)
{
  const auto report = uniqueFile("report");
  setVariable(reportVariable, report.string());
  net::ServerProcess process;
  ASSERT_TRUE(launchChild(process, "ReportsWhenItsInputEnds", "s3cret-token"));
  setVariable(reportVariable, "");
  EXPECT_FALSE(std::filesystem::exists(report));

  process.stop(30s);

  ASSERT_TRUE(std::filesystem::exists(report));
  const std::string text = contentsOnceReadable(report);
  const auto newline = text.find('\n');
  EXPECT_EQ(text.substr(0, newline), "s3cret-token");
  const std::string commandLine = text.substr(newline + 1);
  EXPECT_NE(commandLine.find("--control-stdin"), std::string::npos);
  EXPECT_EQ(commandLine.find("s3cret-token"), std::string::npos);
  removeFile(report);
}

// A later child that inherited the first one's pipe would keep it from ever seeing the end.
TEST(ServerProcess, ALaterChildDoesNotHoldAnEarlierChildsInputOpen)
{
  const auto report = uniqueFile("report");
  const auto held = uniqueFile("held");
  net::ServerProcess first;
  setVariable(reportVariable, report.string());
  ASSERT_TRUE(launchChild(first, "ReportsWhenItsInputEnds"));
  setVariable(reportVariable, "");

  net::ServerProcess second;
  setVariable(holdVariable, held.string());
  ASSERT_TRUE(launchChild(second, "HoldsWhenAsked"));
  setVariable(holdVariable, "");
  ASSERT_TRUE(appears(held));

  first.stop(30s);

  EXPECT_TRUE(std::filesystem::exists(report));
  second.stop(0ms);
  removeFile(report);
  removeFile(held);
}

TEST(ServerProcess, StopEndsAChildThatIgnoresTheEndOfItsInput)
{
  const auto held = uniqueFile("held");
  setVariable(holdVariable, held.string());
  net::ServerProcess process;
  ASSERT_TRUE(launchChild(process, "HoldsWhenAsked"));
  setVariable(holdVariable, "");
  const std::string heldBy = contentsOnceReadable(held);
  ASSERT_FALSE(heldBy.empty());
  const auto pid = std::stoul(heldBy);
#if defined(_WIN32)
  const HANDLE child = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
  ASSERT_NE(child, nullptr);
#endif

  const auto start = std::chrono::steady_clock::now();
  process.stop(200ms);
  const auto elapsed = std::chrono::steady_clock::now() - start;

  EXPECT_GE(elapsed, 150ms);
  EXPECT_LT(elapsed, 30s);
#if defined(_WIN32)
  EXPECT_EQ(WaitForSingleObject(child, 5000), WAIT_OBJECT_0);
  CloseHandle(child);
#else
  // Reaped as well as ended, so the process no longer exists.
  const int probe = kill(static_cast<pid_t>(pid), 0);
  const int probeError = errno;
  EXPECT_EQ(probe, -1);
  EXPECT_EQ(probeError, ESRCH);
#endif
  process.stop(200ms);
  removeFile(held);
}

TEST(ServerProcess, ALaunchedChildThatFinishesHasExited)
{
  net::ServerProcess process;
  // Lists no test: printing thousands of names can take the child longer than the deadline on a busy machine.
  ASSERT_TRUE(process.launch("ECS3DTests", { .arguments = "--gtest_list_tests --gtest_filter=-*",
                                             .showConsole = false }));

  const auto deadline = std::chrono::steady_clock::now() + 30s;
  while (!process.hasExited() && std::chrono::steady_clock::now() < deadline)
  {
    std::this_thread::sleep_for(20ms);
  }

  EXPECT_TRUE(process.hasExited());
}
