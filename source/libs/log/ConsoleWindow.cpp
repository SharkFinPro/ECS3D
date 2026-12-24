#include "ConsoleWindow.h"

#if defined(_WIN32)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <iostream>

namespace {
  bool hasHandle(const DWORD standardHandle)
  {
    const HANDLE handle = GetStdHandle(standardHandle);
    return handle != nullptr && handle != INVALID_HANDLE_VALUE;
  }

  bool reopenOnConsole(FILE* stream)
  {
    FILE* f = nullptr;
    return freopen_s(&f, "CONOUT$", "w", stream) == 0;
  }
}

bool openConsoleWindow()
{
  if (GetConsoleWindow() != nullptr)
  {
    return true;
  }

  if (!AllocConsole())
  {
    return false;
  }

  SetConsoleOutputCP(CP_UTF8);

  if (!reopenOnConsole(stdout) || !reopenOnConsole(stderr))
  {
    return false;
  }

  // std::cout/std::cerr may have set failbit while no console backed them; clear that now that
  // stdout/stderr point at one.
  std::cout.clear();
  std::cerr.clear();

  return true;
}

void attachMissingOutputToConsole()
{
  if (!hasHandle(STD_OUTPUT_HANDLE) && reopenOnConsole(stdout))
  {
    SetConsoleOutputCP(CP_UTF8);
    std::cout.clear();
  }

  if (!hasHandle(STD_ERROR_HANDLE) && reopenOnConsole(stderr))
  {
    std::cerr.clear();
  }
}

#else

bool openConsoleWindow()
{
  return true;
}

void attachMissingOutputToConsole()
{
}

#endif
