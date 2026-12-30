# Checks that the versions vcpkg.json pins match the tags FetchContent fetches, so a build resolves the same
# dependency versions either way. Run as: cmake -D MANIFEST=... -D LIBS_CMAKE=... -D TESTS_CMAKE=...
# -D RENDERER_EXTERNAL_CMAKE=... -D RENDERER_MANIFEST=... -P VcpkgManifestTest.cmake

# cmake -P starts with no policies set, and older CMake versions then reject if(... IN_LIST ...).
cmake_minimum_required(VERSION 3.29)

foreach (_required MANIFEST LIBS_CMAKE TESTS_CMAKE RENDERER_EXTERNAL_CMAKE RENDERER_MANIFEST)
  if (NOT EXISTS "${${_required}}")
    message(FATAL_ERROR "${_required} does not name an existing file: '${${_required}}'")
  endif()
endforeach()

set(_failures "")

function(add_failure text)
  set(_failures "${_failures}\n  ${text}" PARENT_SCOPE)
endfunction()

# Reads every FetchContent_Declare block of a file into <prefix>_<name> = GIT_TAG. Line based, so a
# parenthesis inside a block cannot end it early.
function(read_tags file prefix)
  file(STRINGS "${file}" lines)
  set(state "")
  set(name "")
  foreach (line IN LISTS lines)
    string(STRIP "${line}" line)
    if (state STREQUAL "")
      if (line MATCHES "^FetchContent_Declare\\(([A-Za-z0-9_]*)$")
        set(name "${CMAKE_MATCH_1}")
        set(state "block")
        if (NOT name STREQUAL "")
          set(state "body")
        endif()
      endif()
    elseif (state STREQUAL "block")
      if (NOT line STREQUAL "" AND NOT line MATCHES "^#")
        set(name "${line}")
        set(state "body")
      endif()
    else()
      if (line MATCHES "^GIT_TAG[ \t]+([^ \t]+)$")
        set(${prefix}_${name} "${CMAKE_MATCH_1}" PARENT_SCOPE)
      elseif (line MATCHES "_FIND_")
        set(${prefix}_lookedUp_${name} TRUE PARENT_SCOPE)
      elseif (line STREQUAL ")")
        set(state "")
      endif()
    endif()
  endforeach()
endfunction()

read_tags("${LIBS_CMAKE}" libs)
read_tags("${TESTS_CMAKE}" tests)
read_tags("${RENDERER_EXTERNAL_CMAKE}" renderer)

# vcpkg package -> FetchContent name and the file that declares it. glm is also declared by the renderer, and the
# two must agree, so it is listed twice.
set(_mapping
  "nlohmann-json|libs|nlohmann_json"
  "glm|libs|glm"
  "glm|renderer|glm"
  "stduuid|libs|uuid"
  "nativefiledialog-extended|libs|nfd"
  "miniaudio|libs|miniaudio"
  "gtest|tests|googletest"
  "glfw3|renderer|glfw"
  "assimp|renderer|assimp"
  "freetype|renderer|freetype"
  "meshoptimizer|renderer|meshoptimizer"
  "imgui|renderer|imgui"
  "imgui|renderer|imgui_backends"
)

# Overrides that pin a port's own dependency rather than a library FetchContent fetches. None now.
set(_transitiveOverrides "")

# Ports the renderer finds with a find module of its own (find_package(Stb)) instead of FIND_PACKAGE_ARGS, and which
# vcpkg versions by date. ECS3D declares no FetchContent tag for them: the renderer's pin and the renderer-manifest
# comparison below cover them. They stay in the manifest for the binary cache, which spares CI a full clone.
set(_findModules stb)

function(normalize_tag tag out)
  string(REGEX REPLACE "^(v|VER-)" "" tag "${tag}")
  string(REGEX REPLACE "-docking$" "" tag "${tag}")
  string(REPLACE "-" "." tag "${tag}")
  set(${out} "${tag}" PARENT_SCOPE)
endfunction()

file(READ "${MANIFEST}" manifest)

string(JSON overrideCount LENGTH "${manifest}" overrides)
set(overrideVersion_names "")
if (overrideCount GREATER 0)
  math(EXPR lastOverride "${overrideCount} - 1")
  foreach (i RANGE ${lastOverride})
    string(JSON overrideName GET "${manifest}" overrides ${i} name)
    string(JSON overrideValue ERROR_VARIABLE noVersion GET "${manifest}" overrides ${i} version)
    if (noVersion)
      string(JSON overrideValue GET "${manifest}" overrides ${i} version-date)
    endif()
    set(overrideVersion_${overrideName} "${overrideValue}")
    list(APPEND overrideVersion_names "${overrideName}")
  endforeach()
endif()

string(JSON dependencyCount LENGTH "${manifest}" dependencies)
set(dependencyNames "")
if (dependencyCount GREATER 0)
  math(EXPR lastDependency "${dependencyCount} - 1")
  foreach (i RANGE ${lastDependency})
    string(JSON dependencyType TYPE "${manifest}" dependencies ${i})
    if (dependencyType STREQUAL "STRING")
      string(JSON dependencyName GET "${manifest}" dependencies ${i})
    else()
      string(JSON dependencyName GET "${manifest}" dependencies ${i} name)
    endif()
    list(APPEND dependencyNames "${dependencyName}")

    if (NOT dependencyName IN_LIST overrideVersion_names)
      add_failure("dependency '${dependencyName}' has no entry in overrides")
    endif()
  endforeach()
endif()

foreach (transitiveName IN LISTS _transitiveOverrides)
  if (NOT transitiveName IN_LIST overrideVersion_names)
    add_failure("transitive override '${transitiveName}' is not in the vcpkg.json overrides")
  endif()
endforeach()

# A declare that is looked up with find_package (its find arguments variable) and a manifest dependency must go
# together: otherwise vcpkg installs a package nothing looks for, or find_package looks for one vcpkg never installed
# and may pick up a system copy.
set(_lookedUpPackages "")
foreach (entry IN LISTS _mapping)
  string(REPLACE "|" ";" parts "${entry}")
  list(GET parts 0 package)
  list(GET parts 1 source)
  list(GET parts 2 fetchName)

  if (${source}_lookedUp_${fetchName})
    list(APPEND _lookedUpPackages "${package}")
    if (NOT package IN_LIST dependencyNames)
      add_failure("'${fetchName}' (${source}) is looked up with find_package but '${package}' is not a vcpkg.json dependency")
    endif()
  endif()
endforeach()

foreach (dependencyName IN LISTS dependencyNames)
  if (NOT dependencyName IN_LIST _lookedUpPackages AND NOT dependencyName IN_LIST _findModules)
    add_failure("dependency '${dependencyName}' has no FetchContent_Declare with find arguments")
  endif()
endforeach()

foreach (entry IN LISTS _mapping)
  string(REPLACE "|" ";" parts "${entry}")
  list(GET parts 0 package)
  list(GET parts 1 source)
  list(GET parts 2 fetchName)

  if (NOT package IN_LIST dependencyNames)
    add_failure("'${package}' is mapped to a FetchContent tag but is not a dependency in vcpkg.json")
    continue()
  endif()
  if (NOT DEFINED overrideVersion_${package})
    continue()
  endif()
  if (NOT DEFINED ${source}_${fetchName})
    add_failure("no FetchContent_Declare of '${fetchName}' with a GIT_TAG was found for '${package}' (${source})")
    continue()
  endif()

  normalize_tag("${${source}_${fetchName}}" tagVersion)
  set(pinned "${overrideVersion_${package}}")

  if (NOT pinned STREQUAL tagVersion)
    add_failure("'${package}' is pinned to ${pinned} in vcpkg.json but ${source} fetches ${tagVersion}")
  endif()
endforeach()

# Only the version field is compared: port-version selects a port revision and has no FetchContent counterpart.
foreach (overrideName IN LISTS overrideVersion_names)
  set(mapped FALSE)
  foreach (entry IN LISTS _mapping)
    if (entry MATCHES "^${overrideName}\\|")
      set(mapped TRUE)
    endif()
  endforeach()
  if (NOT mapped AND NOT overrideName IN_LIST _transitiveOverrides AND NOT overrideName IN_LIST _findModules)
    add_failure("override '${overrideName}' has no FetchContent mapping and is not a listed transitive override")
  endif()
endforeach()

foreach (dependencyName IN LISTS dependencyNames)
  set(mapped FALSE)
  foreach (entry IN LISTS _mapping)
    if (entry MATCHES "^${dependencyName}\\|")
      set(mapped TRUE)
    endif()
  endforeach()
  if (NOT mapped AND NOT dependencyName IN_LIST _findModules)
    add_failure("dependency '${dependencyName}' has no FetchContent mapping in VcpkgManifestTest.cmake")
  endif()
endforeach()

# vcpkg reads only the top-level manifest, so this one must carry everything VulkanEngine's own manifest asks for, at
# the same baseline, platforms, features, versions and port revisions. Reads <prefix>_baseline, <prefix>_deps,
# <prefix>_platform_<port>, <prefix>_defaultFeatures_<port>, <prefix>_features_<port> (sorted names),
# <prefix>_overrides, <prefix>_version_<port> and <prefix>_port_<port>.
function(read_manifest file prefix)
  file(READ "${file}" json)
  string(JSON baseline ERROR_VARIABLE error GET "${json}" builtin-baseline)
  if (error)
    set(baseline "")
  endif()
  set(${prefix}_baseline "${baseline}" PARENT_SCOPE)

  set(deps "")
  string(JSON count LENGTH "${json}" dependencies)
  if (count GREATER 0)
    math(EXPR last "${count} - 1")
    foreach (i RANGE ${last})
      string(JSON type TYPE "${json}" dependencies ${i})
      set(platform "")
      set(defaultFeatures ON)
      set(featureNames "")
      if (type STREQUAL "STRING")
        string(JSON port GET "${json}" dependencies ${i})
      else()
        string(JSON port GET "${json}" dependencies ${i} name)
        string(JSON platform ERROR_VARIABLE error GET "${json}" dependencies ${i} platform)
        if (error)
          set(platform "")
        endif()
        string(JSON defaultFeatures ERROR_VARIABLE error GET "${json}" dependencies ${i} default-features)
        if (error)
          set(defaultFeatures ON)
        endif()
        string(JSON featureCount ERROR_VARIABLE error LENGTH "${json}" dependencies ${i} features)
        if (NOT error AND featureCount GREATER 0)
          math(EXPR lastFeature "${featureCount} - 1")
          foreach (j RANGE ${lastFeature})
            string(JSON featureType TYPE "${json}" dependencies ${i} features ${j})
            if (featureType STREQUAL "STRING")
              string(JSON featureName GET "${json}" dependencies ${i} features ${j})
            else()
              string(JSON featureName GET "${json}" dependencies ${i} features ${j} name)
            endif()
            list(APPEND featureNames "${featureName}")
          endforeach()
          list(SORT featureNames)
        endif()
      endif()
      list(APPEND deps "${port}")
      set(${prefix}_platform_${port} "${platform}" PARENT_SCOPE)
      set(${prefix}_defaultFeatures_${port} "${defaultFeatures}" PARENT_SCOPE)
      set(${prefix}_features_${port} "${featureNames}" PARENT_SCOPE)
    endforeach()
  endif()
  set(${prefix}_deps "${deps}" PARENT_SCOPE)

  set(overrides "")
  string(JSON count LENGTH "${json}" overrides)
  if (count GREATER 0)
    math(EXPR last "${count} - 1")
    foreach (i RANGE ${last})
      string(JSON port GET "${json}" overrides ${i} name)
      string(JSON version ERROR_VARIABLE noVersion GET "${json}" overrides ${i} version)
      if (noVersion)
        string(JSON version GET "${json}" overrides ${i} version-date)
      endif()
      string(JSON portVersion ERROR_VARIABLE error GET "${json}" overrides ${i} port-version)
      if (error)
        set(portVersion 0)
      endif()
      list(APPEND overrides "${port}")
      set(${prefix}_version_${port} "${version}" PARENT_SCOPE)
      set(${prefix}_port_${port} "${portVersion}" PARENT_SCOPE)
    endforeach()
  endif()
  set(${prefix}_overrides "${overrides}" PARENT_SCOPE)
endfunction()

read_manifest("${MANIFEST}" ours)
read_manifest("${RENDERER_MANIFEST}" renderer)

if (NOT "${ours_baseline}" STREQUAL "${renderer_baseline}")
  add_failure("builtin-baseline is '${ours_baseline}' in vcpkg.json but "
    "'${renderer_baseline}' in the renderer's manifest")
endif()

foreach (port IN LISTS renderer_deps)
  if (NOT port IN_LIST ours_deps)
    add_failure("renderer dependency '${port}' is missing from vcpkg.json")
  elseif (NOT "${ours_platform_${port}}" STREQUAL "${renderer_platform_${port}}")
    add_failure("'${port}' has platform '${ours_platform_${port}}' in vcpkg.json but "
      "'${renderer_platform_${port}}' in the renderer's manifest")
  endif()
  if (port IN_LIST ours_deps)
    if (NOT "${ours_defaultFeatures_${port}}" STREQUAL "${renderer_defaultFeatures_${port}}")
      add_failure("'${port}' has default-features ${ours_defaultFeatures_${port}} in vcpkg.json but "
        "${renderer_defaultFeatures_${port}} in the renderer's manifest")
    endif()
    if (NOT "${ours_features_${port}}" STREQUAL "${renderer_features_${port}}")
      add_failure("'${port}' has features '${ours_features_${port}}' in vcpkg.json but "
        "'${renderer_features_${port}}' in the renderer's manifest")
    endif()
  endif()
endforeach()

foreach (port IN LISTS renderer_overrides)
  if (NOT port IN_LIST ours_overrides)
    add_failure("the renderer's override of '${port}' is missing from vcpkg.json")
  elseif (NOT "${ours_version_${port}}" STREQUAL "${renderer_version_${port}}"
      OR NOT "${ours_port_${port}}" STREQUAL "${renderer_port_${port}}")
    add_failure("'${port}' is pinned to ${ours_version_${port}}#${ours_port_${port}} in vcpkg.json but to "
      "${renderer_version_${port}}#${renderer_port_${port}} in the renderer's manifest")
  endif()
endforeach()

if (_failures)
  message(FATAL_ERROR "vcpkg.json drifted from the FetchContent tags or the renderer's manifest:${_failures}")
endif()

message(STATUS "vcpkg.json matches the FetchContent tags and the renderer's manifest")
