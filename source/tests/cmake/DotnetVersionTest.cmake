# Runs FindDotnet.cmake against a fake dotnet and checks which SDK versions it accepts.
# Run as: cmake -D MODULE_DIR=... -D WORK_DIR=... -P DotnetVersionTest.cmake

cmake_minimum_required(VERSION 3.29)

foreach (_required MODULE_DIR WORK_DIR)
  if (NOT DEFINED ${_required})
    message(FATAL_ERROR "${_required} is not set")
  endif()
endforeach()

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

# The fake answers every command with its version. The "--" below keeps cmake from reading the dotnet arguments.
file(WRITE "${WORK_DIR}/fake_dotnet.cmake"
  "execute_process(COMMAND \"\${CMAKE_COMMAND}\" -E echo \"\${FAKE_VERSION}\")\n")

set(_failures "")

# Configures with FindDotnet.cmake from moduleDir and expects `expected` in its output. A script-mode run has no
# system name, so an accepted SDK still stops later, at the platform check.
function(expect_output moduleDir version expected)
  set(script "${WORK_DIR}/find.cmake")
  file(WRITE "${script}"
    "cmake_minimum_required(VERSION 3.29)\n"
    "set(DOTNET_EXE \"\${CMAKE_COMMAND}\" \"-DFAKE_VERSION=${version}\" -P \"${WORK_DIR}/fake_dotnet.cmake\" --)\n"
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
  expect_output("${moduleDir}" "8.0.100" ".NET SDK 8.0.100 found, but ${required}")
  expect_output("${moduleDir}" "${previous}.0.300" ".NET SDK ${previous}.0.300 found, but ${required}")
  expect_output("${moduleDir}" "${major}.0.100" "Found .NET SDK ${major}.0.100")
  expect_output("${moduleDir}" "${major}.0.100-preview.1" "Found .NET SDK ${major}.0.100-preview.1")
  expect_output("${moduleDir}" "unknown" "Could not read a .NET SDK version from 'unknown'")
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
