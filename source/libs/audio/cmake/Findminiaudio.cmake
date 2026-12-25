# The vcpkg port installs miniaudio.h alone, with no CMake config.
find_path(miniaudio_INCLUDE_DIR NAMES miniaudio.h)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(miniaudio REQUIRED_VARS miniaudio_INCLUDE_DIR)

if (miniaudio_FOUND AND NOT TARGET miniaudio::miniaudio)
  add_library(miniaudio::miniaudio INTERFACE IMPORTED GLOBAL)
  set_target_properties(miniaudio::miniaudio PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${miniaudio_INCLUDE_DIR}")
endif()
