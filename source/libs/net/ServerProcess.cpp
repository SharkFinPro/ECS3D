#include "ServerProcess.h"
#include "CommandLineSplit.h"
#include "ChildProcess.h"
#include <cstddef>
#include <filesystem>
#include <string>
#include <utility>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <vector>
#else
#include <chrono>
#include <cerrno>
#include <climits>
#include <csignal>
#include <cstdint>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <thread>
#include <time.h>
#include <vector>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#endif

#if defined(_WIN32)
namespace {
  // The arguments carry UTF-8: the spawned server's --project and --log-file paths come from path::string(),
  // which is UTF-8 under the apps' manifest. Widening byte by byte would mangle any multi-byte character.
  std::wstring widen(const std::string& text)
  {
    if (text.empty())
    {
      return {};
    }

    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                           nullptr, 0);
    if (length <= 0)
    {
      return {};
    }

    std::wstring wide;
    wide.resize(static_cast<size_t>(length));
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);

    return wide;
  }

  std::filesystem::path executableDirectory()
  {
    wchar_t modulePath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, modulePath, MAX_PATH);

    return std::filesystem::path(modulePath).parent_path();
  }

  struct SpawnedChild {
    HANDLE process = nullptr;
    HANDLE input = nullptr;
  };

  // Inherits exactly input, so no other handle of this process, the pipe's write end included, reaches the child.
  bool createWithInput(const std::wstring& application, std::wstring commandLine, const std::wstring& workingDir,
                       HANDLE input, const DWORD consoleFlag, PROCESS_INFORMATION& processInfo)
  {
    SIZE_T listSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &listSize);
    std::vector<std::byte> listStorage(listSize);
    const auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(listStorage.data());
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &listSize))
    {
      return false;
    }

    STARTUPINFOEXW startupInfo {};
    startupInfo.StartupInfo.cb = sizeof(startupInfo);
    startupInfo.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startupInfo.StartupInfo.hStdInput = input;
    startupInfo.lpAttributeList = attributes;

    const bool created =
      UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &input, sizeof(input), nullptr,
                                nullptr) &&
      CreateProcessW(application.c_str(), commandLine.data(), nullptr, nullptr, TRUE,
                     consoleFlag | EXTENDED_STARTUPINFO_PRESENT, nullptr, workingDir.c_str(),
                     &startupInfo.StartupInfo, &processInfo);
    DeleteProcThreadAttributeList(attributes);

    return created;
  }

  bool spawnChild(const std::filesystem::path& executable, const std::string& arguments, const bool showConsole,
                  SpawnedChild& child)
  {
    HANDLE readEnd = nullptr;
    HANDLE writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, nullptr, 0))
    {
      return false;
    }

    const std::wstring application = executable.wstring();
    const std::wstring commandLine = L"\"" + application + L"\" " + widen(arguments);

    // CREATE_NEW_CONSOLE so the local server's log (heartbeat, snapshot, script output) is visible in its
    // own window during singleplayer rather than being swallowed; CREATE_NO_WINDOW instead hides it entirely.
    PROCESS_INFORMATION processInfo {};
    const bool created =
      SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT) &&
      createWithInput(application, commandLine, executable.parent_path().wstring(), readEnd,
                      showConsole ? CREATE_NEW_CONSOLE : CREATE_NO_WINDOW, processInfo);
    CloseHandle(readEnd);

    if (!created)
    {
      CloseHandle(writeEnd);
      return false;
    }

    CloseHandle(processInfo.hThread);
    child = { processInfo.hProcess, writeEnd };

    return true;
  }

  // A child that already exited makes the write fail; hasExited reports that.
  void writeInput(HANDLE input, const std::string& text)
  {
    DWORD written = 0;
    WriteFile(input, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
  }
}
#else
namespace {
  std::filesystem::path executableDirectory()
  {
    char modulePath[PATH_MAX] = {};
#if defined(__APPLE__)
    uint32_t modulePathSize = sizeof(modulePath);
    if (_NSGetExecutablePath(modulePath, &modulePathSize) != 0)
    {
      return {};
    }
#else
    const ssize_t modulePathLen = readlink("/proc/self/exe", modulePath, sizeof(modulePath) - 1);
    if (modulePathLen <= 0)
    {
      return {};
    }
    modulePath[modulePathLen] = '\0';
#endif

    return std::filesystem::path(modulePath).parent_path();
  }

  struct SpawnedChild {
    pid_t process = -1;
    int input = -1;
  };

  // Both ends close on exec, so neither reaches a later child of this process.
  bool openInputPipe(int (&ends)[2])
  {
#if defined(__linux__)
    return pipe2(ends, O_CLOEXEC) == 0;
#else
    if (pipe(ends) != 0)
    {
      return false;
    }

    fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    fcntl(ends[1], F_SETFD, FD_CLOEXEC);
    return true;
#endif
  }

  // Runs in the forked child, so only async-signal-safe calls. execv only returns on failure.
  [[noreturn]] void execChild(const char* executable, const char* workingDir, char* const* argv, const int input,
                              const bool showConsole)
  {
    // dup2 onto itself would leave the close-on-exec flag set.
    if (input == STDIN_FILENO)
    {
      fcntl(STDIN_FILENO, F_SETFD, 0);
    }
    else
    {
      dup2(input, STDIN_FILENO);
    }

    if (!showConsole)
    {
      const int devNull = open("/dev/null", O_WRONLY);
      if (devNull >= 0)
      {
        dup2(devNull, STDOUT_FILENO);
        dup2(devNull, STDERR_FILENO);
        if (devNull > STDERR_FILENO)
        {
          close(devNull);
        }
      }
    }

    if (chdir(workingDir) == 0)
    {
      execv(executable, argv);
    }
    _exit(127);
  }

  bool spawnChild(const std::filesystem::path& executable, const std::string& arguments, const bool showConsole,
                  SpawnedChild& child)
  {
    const std::string executablePath = executable.string();
    const std::string workingDir = executable.parent_path().string();

    // execv wants a null-terminated array of writable C strings, so argStorage keeps them alive.
    std::vector<std::string> argStorage { executablePath };
    for (auto& token : net::splitArguments(arguments))
    {
      argStorage.push_back(std::move(token));
    }

    std::vector<char*> argv;
    argv.reserve(argStorage.size() + 1);
    for (std::string& arg : argStorage)
    {
      argv.push_back(arg.data());
    }
    argv.push_back(nullptr);

    int ends[2];
    if (!openInputPipe(ends))
    {
      return false;
    }

    const pid_t pid = fork();
    if (pid == 0)
    {
      execChild(executablePath.c_str(), workingDir.c_str(), argv.data(), ends[0], showConsole);
    }

    close(ends[0]);
    if (pid < 0)
    {
      close(ends[1]);
      return false;
    }

    child = { pid, ends[1] };
    return true;
  }

  void writeAll(const int input, const std::string& text)
  {
    std::size_t sent = 0;
    while (sent < text.size())
    {
      const ssize_t count = write(input, text.data() + sent, text.size() - sent);
      if (count < 0 && errno != EINTR)
      {
        return;
      }

      sent += count > 0 ? static_cast<std::size_t>(count) : 0;
    }
  }

  // A child that already exited must not raise SIGPIPE here; hasExited reports the exit.
  void writeInput(const int input, const std::string& text)
  {
#if defined(__APPLE__)
    fcntl(input, F_SETNOSIGPIPE, 1);
    writeAll(input, text);
#else
    sigset_t pipeSignal;
    sigset_t previous;
    sigemptyset(&pipeSignal);
    sigaddset(&pipeSignal, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipeSignal, &previous);

    writeAll(input, text);

    // Takes the signal the write left pending, if any, before unblocking it.
    const timespec noWait {};
    sigtimedwait(&pipeSignal, nullptr, &noWait);
    pthread_sigmask(SIG_SETMASK, &previous, nullptr);
#endif
  }
}
#endif

namespace net {

ServerProcess::~ServerProcess()
{
  stop();
}

void ServerProcess::closeInput()
{
#if defined(_WIN32)
  if (m_input)
  {
    CloseHandle(static_cast<HANDLE>(m_input));
    m_input = nullptr;
  }
#else
  if (m_input >= 0)
  {
    close(m_input);
    m_input = -1;
  }
#endif
}

void ServerProcess::stop(const std::chrono::milliseconds grace)
{
  closeInput();

  if (!m_handle)
  {
    return;
  }

#if defined(_WIN32)
  const auto process = static_cast<HANDLE>(m_handle);
  if (WaitForSingleObject(process, static_cast<DWORD>(grace.count())) != WAIT_OBJECT_0)
  {
    TerminateProcess(process, 0);
  }
  CloseHandle(process);
#else
  const auto deadline = std::chrono::steady_clock::now() + grace;
  while (!hasExited() && std::chrono::steady_clock::now() < deadline)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }

  // Reaps a child that exited. The child stops its scripts on SIGTERM, so a stuck one is killed after a
  // further grace rather than waited on.
  const pid_t pid = static_cast<pid_t>(reinterpret_cast<intptr_t>(m_handle));
  terminateChildProcess(pid, std::chrono::seconds(3));
#endif

  m_handle = nullptr;
}

bool ServerProcess::hasExited() const
{
  if (!m_handle)
  {
    return false;
  }

#if defined(_WIN32)
  return WaitForSingleObject(static_cast<HANDLE>(m_handle), 0) == WAIT_OBJECT_0;
#else
  const pid_t pid = static_cast<pid_t>(reinterpret_cast<intptr_t>(m_handle));
  // WNOWAIT leaves the child unreaped, so stop() still collects it.
  siginfo_t info {};
  int result = 0;
  do
  {
    result = waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOHANG | WNOWAIT);
  }
  while (result != 0 && errno == EINTR);

  if (result != 0)
  {
    return errno == ECHILD;
  }

  return info.si_pid != 0;
#endif
}

bool ServerProcess::launch(const std::string& exeBaseName, const ServerLaunchOptions& options)
{
  if (m_handle)
  {
    return true;
  }

  // Resolve the server next to the running executable so it works regardless of the working directory.
  const auto exeDir = executableDirectory();
  if (exeDir.empty())
  {
    return false;
  }

#if defined(_WIN32)
  const auto serverExe = exeDir / (exeBaseName + ".exe");
#else
  const auto serverExe = exeDir / exeBaseName;
#endif

  SpawnedChild child;
  if (!std::filesystem::exists(serverExe) ||
      !spawnChild(serverExe, options.arguments + " --control-stdin", options.showConsole, child))
  {
    return false;
  }

#if defined(_WIN32)
  m_handle = child.process;
#else
  m_handle = reinterpret_cast<void*>(static_cast<intptr_t>(child.process));
#endif
  m_input = child.input;
  writeInput(child.input, options.token + "\n");

  return true;
}

}
