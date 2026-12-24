#include "DotnetRuntimeHelp.h"
#include <cstdint>

namespace {
  // hostfxr's FrameworkMissingFailure: a runtime is installed, but not the version the assemblies need.
  constexpr std::uint32_t frameworkMissingFailure = 0x80008096u;

  std::string processArchitecture()
  {
#if defined(_M_ARM64) || defined(__aarch64__)
    return "Arm64";
#elif defined(_M_X64) || defined(__x86_64__)
    return "x64";
#elif defined(_M_IX86) || defined(__i386__)
    return "x86";
#else
    return "the same architecture as this program";
#endif
  }
}

std::string dotnetRuntimeHelp()
{
  return "Make sure the .NET " + std::to_string(ECS3D_DOTNET_MAJOR) + " Runtime (" + processArchitecture()
    + ") is installed: https://dotnet.microsoft.com/download";
}

std::string runtimeInitFailureMessage(const int resultCode)
{
  std::string message = "[ManagedHost] hostfxr_initialize_for_runtime_config() failed (code "
    + std::to_string(resultCode) + ")";

  if (static_cast<std::uint32_t>(resultCode) == frameworkMissingFailure)
  {
    message += ".\n" + dotnetRuntimeHelp();
  }

  return message;
}
