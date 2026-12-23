#include "ParentChannel.h"
#include "ShutdownSignal.h"
#include <algorithm>
#include <thread>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <share.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

TokenLine readTokenLine(const ParentInput& input)
{
  std::string received;
  char buffer[256];

  for (;;)
  {
    const std::size_t count = input(buffer, sizeof(buffer));
    if (count == 0)
    {
      return { TokenLineStatus::ended, {} };
    }

    received.append(buffer, count);

    const std::size_t newline = received.find('\n');
    if (std::min(newline, received.size()) > maxParentTokenLine)
    {
      return { TokenLineStatus::tooLong, {} };
    }

    if (newline != std::string::npos)
    {
      received.resize(newline);
      if (!received.empty() && received.back() == '\r')
      {
        received.pop_back();
      }

      return { TokenLineStatus::complete, received };
    }
  }
}

#if defined(_WIN32)

ParentInput takeParentInput()
{
  HANDLE pipe = nullptr;
  if (!DuplicateHandle(GetCurrentProcess(), GetStdHandle(STD_INPUT_HANDLE), GetCurrentProcess(), &pipe, 0, FALSE,
                       DUPLICATE_SAME_ACCESS))
  {
    pipe = nullptr;
  }

  int nullDevice = -1;
  // Descriptor 0 itself means there was no stdin, and the null device has already taken its place.
  if (_sopen_s(&nullDevice, "NUL", _O_RDONLY, _SH_DENYNO, 0) == 0 && nullDevice > 0)
  {
    _dup2(nullDevice, 0);
    _close(nullDevice);
    SetStdHandle(STD_INPUT_HANDLE, reinterpret_cast<HANDLE>(_get_osfhandle(0)));
  }

  return [pipe](char* buffer, const std::size_t capacity) -> std::size_t
  {
    DWORD count = 0;
    if (!pipe || !ReadFile(pipe, buffer, static_cast<DWORD>(capacity), &count, nullptr))
    {
      return 0;
    }

    return count;
  };
}

#else

ParentInput takeParentInput()
{
  const int pipeEnd = fcntl(STDIN_FILENO, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);

  const int nullDevice = open("/dev/null", O_RDONLY);
  if (nullDevice > STDIN_FILENO)
  {
    dup2(nullDevice, STDIN_FILENO);
    close(nullDevice);
  }

  return [pipeEnd](char* buffer, const std::size_t capacity) -> std::size_t
  {
    ssize_t count = 0;
    do
    {
      count = ::read(pipeEnd, buffer, capacity);  // Flawfinder: ignore (bounded by capacity)
    }
    while (count < 0 && errno == EINTR);

    return count > 0 ? static_cast<std::size_t>(count) : 0;
  };
}

#endif

void shutDownWhenInputEnds(ParentInput input)
{
  std::thread([input = std::move(input)]
  {
    char buffer[256];
    while (input(buffer, sizeof(buffer)) > 0)
    {
    }

    requestShutdown();
  }).detach();
}
