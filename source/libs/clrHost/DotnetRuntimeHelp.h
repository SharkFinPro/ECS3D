#ifndef DOTNETRUNTIMEHELP_H
#define DOTNETRUNTIMEHELP_H

#include <string>

// Which .NET runtime this process needs and where to get it. Free of hosting headers so tests can call it.
[[nodiscard]] std::string dotnetRuntimeHelp();

// The error for a failed hostfxr_initialize_for_runtime_config, with the help above when the framework is missing.
[[nodiscard]] std::string runtimeInitFailureMessage(int resultCode);

#endif //DOTNETRUNTIMEHELP_H
