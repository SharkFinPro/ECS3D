# Runs FindDotnet.cmake against a fake dotnet and checks which SDK and runtime versions it accepts.
# Run as: cmake -D MODULE_DIR=... -D WORK_DIR=... -P DotnetVersionTest.cmake

cmake_minimum_required(VERSION 3.29)

foreach (_required MODULE_DIR WORK_DIR)
  if (NOT DEFINED ${_required})
    message(FATAL_ERROR "${_required} is not set")
  endif()
endforeach()

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

# The fake lists FAKE_RUNTIMES for --list-runtimes and answers everything else with FAKE_VERSION. The "--" below
# keeps cmake from reading the dotnet arguments.
file(WRITE "${WORK_DIR}/fake_dotnet.cmake" [=[
math(EXPR last "${CMAKE_ARGC} - 1")
if ("${CMAKE_ARGV${last}}" STREQUAL "--list-runtimes")
  execute_process(COMMAND "${CMAKE_COMMAND}" -E cat "${FAKE_RUNTIMES}")
else()
  execute_process(COMMAND "${CMAKE_COMMAND}" -E echo "${FAKE_VERSION}")
endif()
]=])

set(_failures "")

# Runs FindDotnet.cmake from moduleDir against an SDK of `version` with the `runtimes` installed, and expects
# `expected` in its output. A script-mode run has no system name, so it is given one. The nethost paths are preset,
# which skips the host pack search and its NuGet restore.
function(expect_output moduleDir version runtimes expected)
  set(listing "")
  foreach (runtime IN LISTS runtimes)
    string(APPEND listing "Microsoft.NETCore.App ${runtime} [/dotnet/shared/Microsoft.NETCore.App]\n")
  endforeach()
  file(WRITE "${WORK_DIR}/runtimes.txt" "${listing}")

  set(script "${WORK_DIR}/find.cmake")
  file(WRITE "${script}"
    "cmake_minimum_required(VERSION 3.29)\n"
    "set(CMAKE_SYSTEM_NAME Linux)\n"
    "set(CMAKE_SYSTEM_PROCESSOR x86_64)\n"
    "set(NETHOST_INCLUDE unused)\n"
    "set(NETHOST_LIB unused)\n"
    "set(DOTNET_EXE \"\${CMAKE_COMMAND}\" \"-DFAKE_VERSION=${version}\"\n"
    "  \"-DFAKE_RUNTIMES=${WORK_DIR}/runtimes.txt\" -P \"${WORK_DIR}/fake_dotnet.cmake\" --)\n"
    "include(\"${moduleDir}/FindDotnet.cmake\")\n")
  execute_process(COMMAND "${CMAKE_COMMAND}" -P "${script}" OUTPUT_VARIABLE out ERROR_VARIABLE err)
  # message() wraps long errors, so compare with the whitespace collapsed.
  string(REGEX REPLACE "[ \t\r\n]+" " " text "${out} ${err}")
  string(FIND "${text}" "${expected}" found)
  if (found EQUAL -1)
    set(_failures "${_failures}\n  SDK '${version}': expected '${expected}' in: ${text}" PARENT_SCOPE)
  endif()
endfunction()

function(expect_cases moduleDir major)
  math(EXPR previous "${major} - 1")
  set(required ">= ${major}.0 is required. Install the .NET SDK (>= ${major})")
  set(current "8.0.5;${previous}.0.3;${major}.0.1")
  expect_output("${moduleDir}" "8.0.100" "${current}" ".NET SDK 8.0.100 found, but ${required}")
  expect_output("${moduleDir}" "${previous}.0.300" "${current}" ".NET SDK ${previous}.0.300 found, but ${required}")
  expect_output("${moduleDir}" "${previous}.0.300" "${current}" "pass -DDOTNET_EXE=<path to dotnet>")
  expect_output("${moduleDir}" "${previous}.0.300" "${current}" "fake_dotnet.cmake")
  expect_output("${moduleDir}" "${major}.0.100" "${current}" "Found .NET SDK ${major}.0.100")
  expect_output("${moduleDir}" "${major}.0.100-preview.1" "${current}" "Found .NET SDK ${major}.0.100-preview.1")
  expect_output("${moduleDir}" "unknown" "${current}" "Could not read a .NET SDK version from 'unknown'")
  expect_output("${moduleDir}" "${major}.0.100" "${current}" "Runtime version: ${major}.0.1")
  expect_output("${moduleDir}" "${major}.0.100" "8.0.5;${previous}.0.3"
    "No Microsoft.NETCore.App runtime >= ${major} found")
  set(_failures "${_failures}" PARENT_SCOPE)
endfunction()

include("${MODULE_DIR}/DotnetVersion.cmake")
set(_major ${ECS3D_DOTNET_MAJOR})
expect_cases("${MODULE_DIR}" ${_major})

# The one value drives the check and every message.
math(EXPR _next "${_major} + 2")
file(COPY "${MODULE_DIR}/FindDotnet.cmake" DESTINATION "${WORK_DIR}/raised")
file(READ "${MODULE_DIR}/DotnetVersion.cmake" _text)
string(REPLACE "ECS3D_DOTNET_MAJOR ${_major} CACHE" "ECS3D_DOTNET_MAJOR ${_next} CACHE" _raised "${_text}")
if (_raised STREQUAL _text)
  message(FATAL_ERROR "DotnetVersion.cmake no longer sets ECS3D_DOTNET_MAJOR as this test expects")
endif()
file(WRITE "${WORK_DIR}/raised/DotnetVersion.cmake" "${_raised}")
expect_cases("${WORK_DIR}/raised" ${_next})

# The message for a missing CLI, which a configure on a machine with dotnet installed cannot reach.
set(ECS3D_DOTNET_MAJOR ${_next})
ecs3d_dotnet_install_hint(_hint)
if (NOT _hint MATCHES "\\.NET SDK \\(>= ${_next}\\)")
  set(_failures "${_failures}\n  install hint does not name ${_next}: ${_hint}")
endif()

if (_failures)
  message(FATAL_ERROR "FindDotnet.cmake version check:${_failures}")
endif()
