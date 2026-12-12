include(FetchContent)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/clrHost/cmake")

# Under the vcpkg toolchain each package is looked up first and fetched only when that finds nothing. Without it
# nothing is looked up, so a system or Homebrew copy is never picked up. nfd is looked up only where the manifest
# lists it (Windows and macOS): on Linux the vcpkg port would use the xdg portal through dbus where the fetched build
# uses GTK, and a system libnfd must not stand in.
# The versions in vcpkg.json must match the tags below; the ECS3DVcpkgManifest test enforces it.
if (VCPKG_TOOLCHAIN)
  set(ECS3D_FIND_JSON FIND_PACKAGE_ARGS NAMES nlohmann_json CONFIG GLOBAL)
  set(ECS3D_FIND_GLM FIND_PACKAGE_ARGS CONFIG GLOBAL)
  set(ECS3D_FIND_UUID FIND_PACKAGE_ARGS NAMES stduuid CONFIG GLOBAL)
  if (CMAKE_SYSTEM_NAME STREQUAL "Windows" OR CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    set(ECS3D_FIND_NFD FIND_PACKAGE_ARGS CONFIG GLOBAL)
  endif()
endif()

# Shared, render-free dependencies. Declared here so every library below can link them
# directly instead of going through ECS3DCore. Re-declaring the same names in core is a no-op.
FetchContent_Declare(
  nlohmann_json
  GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG v3.12.0
  GIT_SHALLOW TRUE
  ${ECS3D_FIND_JSON}
)

# glm is header-only (no Vulkan), so ECS3DData can hold vector/matrix fields without depending on
# the renderer. We declare it ourselves (rather than reuse VulkanEngine's) so the render-free libs
# don't transitively pull in the renderer just to use glm. This tag, and the glm version pinned in
# vcpkg.json, MUST stay in sync with the glm version VulkanEngine uses (currently 1.0.3, in its
# source/cmake/External.cmake and vcpkg.json): FetchContent is first-wins and we declare first, so this
# copy becomes the single glm target both sides resolve to. If they diverge, bump both to match
# VulkanEngine's.
FetchContent_Declare(
  glm
  GIT_REPOSITORY https://github.com/g-truc/glm.git
  GIT_TAG 1.0.3
  GIT_SHALLOW TRUE
  ${ECS3D_FIND_GLM}
)

# stduuid: Object/ObjectManager key objects by uuid.
FetchContent_Declare(
  uuid
  GIT_REPOSITORY https://github.com/mariusbancila/stduuid.git
  GIT_TAG v1.2.3
  GIT_SHALLOW TRUE
  ${ECS3D_FIND_UUID}
)

# nfd (native file dialogs): the editor's SaveUI (and, later, AssetBrowserPanel import) opens OS
# open/save dialogs. Editor-only, but declared here with the other shared deps.
FetchContent_Declare(
  nfd
  GIT_REPOSITORY https://github.com/btzy/nativefiledialog-extended.git
  GIT_TAG v1.3.0
  GIT_SHALLOW TRUE
  ${ECS3D_FIND_NFD}
)

# Optional crash and error reporting (Sentry). Off by default: no dependency is fetched and the reporting calls compile
# to nothing. Even when built in, nothing is sent unless ECS3D_SENTRY_DSN names a project at run time.
option(ECS3D_SENTRY "Build with Sentry crash reporting" OFF)
if (ECS3D_SENTRY)
  FetchContent_Declare(
    sentry
    GIT_REPOSITORY https://github.com/getsentry/sentry-native.git
    GIT_TAG 0.17.8
    GIT_SHALLOW TRUE
  )
  set(SENTRY_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  set(SENTRY_BACKEND native CACHE STRING "" FORCE)
  FetchContent_MakeAvailable(sentry)
endif()

# VulkanEngine: the renderer ECS3DRender (and, transitively, ECS3DEditorLib) builds against. It also
# pulls glm, but glm is declared above first, so the first-wins FetchContent uses our pinned copy. The tag is a commit of
# the renderer's main: a build is reproducible, and a new commit reaches a build directory by changing this hash (the
# next configure refetches) instead of by deleting _deps. Bump it together with vcpkg.json.
FetchContent_Declare(
  VulkanEngine
  GIT_REPOSITORY https://github.com/SharkFinPro/VulkanRenderer.git
  GIT_TAG 360d3ddb904f9a7085891a5ce2d162a63468b64e
  # Not GIT_SHALLOW: a shallow clone holds only the tip of the renderer's main, so a pinned commit that is no longer
  # the tip fails to check out ("unable to read tree").
)

# glm (1.0.3) and stduuid (v1.2.3) each carry their own cmake_minimum_required() below 3.10, which
# trips CMake's "Compatibility with CMake < 3.10 will be removed" deprecation warning (added in
# CMake 3.31: https://cmake.org/cmake/help/latest/command/cmake_minimum_required.html). It does not
# yet risk the hard error CMake 4.0 added, since that only fires below 3.5
# (https://cmake.org/cmake/help/latest/command/cmake_minimum_required.html#cmake-4-0), but a future
# CMake raising that floor to 3.10 would break the configure. CMAKE_POLICY_VERSION_MINIMUM
# (https://cmake.org/cmake/help/latest/variable/CMAKE_POLICY_VERSION_MINIMUM.html) raises the policy
# version FetchContent hands them without touching their own files, heading that off; it is a no-op
# on CMake < 4.0, where the variable does not exist yet, so the deprecation switch also covers today's
# warning on those versions. CMAKE_WARN_DEPRECATED only reliably takes effect as a cache entry (a
# normal variable is not enough), so it is forced into the cache here and the caller's prior cache
# value, if any, is restored afterward rather than just unset. VulkanEngine is fetched separately,
# after restoring both variables: its own floor (3.27) is already above 3.10, and its deprecation
# warnings are the developer's own and should stay visible, not get masked by this guard. glm is
# still made available first, inside the guard, so our pinned copy keeps winning FetchContent's
# first-wins resolution before VulkanEngine's declare below runs.
# CMake 4.4 warns when CMAKE_WARN_DEPRECATED is accessed or modified while CMP0218 is unset
# (https://cmake.org/cmake/help/latest/policy/CMP0218.html). Setting it to NEW here and ignoring the
# CMD_DEPRECATED diagnostic (cmake_diagnostic) avoids that; the dependencies reset policies, so they
# should still read the cache entry. Both are popped before VulkanEngine.
if(POLICY CMP0218 AND COMMAND cmake_diagnostic)
  cmake_policy(PUSH)
  cmake_policy(SET CMP0218 NEW)
  cmake_diagnostic(PUSH)
  cmake_diagnostic(SET CMD_DEPRECATED IGNORE)
endif()

if(DEFINED CACHE{CMAKE_WARN_DEPRECATED})
  set(_ecs3d_saved_warn_deprecated "$CACHE{CMAKE_WARN_DEPRECATED}")
endif()
set(CMAKE_WARN_DEPRECATED OFF CACHE BOOL "" FORCE)
set(CMAKE_POLICY_VERSION_MINIMUM 3.10)

FetchContent_MakeAvailable(
  nlohmann_json
  glm
  uuid
  nfd
)

# A package that was fetched has a source directory; one found with find_package does not.
function(ecs3d_report_dependency name)
  FetchContent_GetProperties(${name} SOURCE_DIR sourceDir)
  if (sourceDir)
    message(STATUS "${name}: fetched with FetchContent")
  else()
    message(STATUS "${name}: found with find_package")
  endif()
endfunction()

foreach (_name nlohmann_json glm uuid nfd)
  ecs3d_report_dependency(${_name})
endforeach()

if(DEFINED _ecs3d_saved_warn_deprecated)
  set(CMAKE_WARN_DEPRECATED "${_ecs3d_saved_warn_deprecated}" CACHE BOOL "" FORCE)
  unset(_ecs3d_saved_warn_deprecated)
else()
  unset(CMAKE_WARN_DEPRECATED CACHE)
endif()
unset(CMAKE_POLICY_VERSION_MINIMUM)

if(POLICY CMP0218 AND COMMAND cmake_diagnostic)
  cmake_diagnostic(POP)
  cmake_policy(POP)
endif()

FetchContent_MakeAvailable(VulkanEngine)

# Captured to cache so the render/editor subdirectories (configured after this) can add the include
# path the <VulkanEngine/...> headers need.
set(ECS3D_VULKANENGINE_INCLUDE "${VulkanEngine_SOURCE_DIR}/include" CACHE INTERNAL "VulkanEngine include dir")

add_subdirectory(log)
add_subdirectory(profile)
add_subdirectory(protocol)
add_subdirectory(settings)
add_subdirectory(data)
add_subdirectory(clrHost)
add_subdirectory(net)
add_subdirectory(sim)
add_subdirectory(scripting)
add_subdirectory(render)
add_subdirectory(editor)
