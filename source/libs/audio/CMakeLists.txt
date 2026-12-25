project(ECS3DAudio)

find_package(Threads REQUIRED)

# The fetched path defines the same target as cmake/Findminiaudio.cmake.
if (NOT TARGET miniaudio::miniaudio)
  add_library(miniaudio::miniaudio INTERFACE IMPORTED GLOBAL)
  set_target_properties(miniaudio::miniaudio PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${miniaudio_SOURCE_DIR}")
endif()

add_library(${PROJECT_NAME}
  AudioAttenuation.h
  AudioClip.cpp
  AudioClip.h
  AudioClipCache.cpp
  AudioClipCache.h
  AudioEngine.cpp
  AudioEngine.h
  AudioListenerSelection.cpp
  AudioListenerSelection.h
  AudioPlayback.cpp
  AudioPlayback.h
  AudioSystem.cpp
  AudioSystem.h
  AudioVoice.cpp
  AudioVoice.h
  AudioVolumeApply.h
  MiniaudioImpl.cpp
  StaApartment.cpp
  StaApartment.h
  VoiceParams.cpp
  VoiceParams.h
)

target_include_directories(${PROJECT_NAME} PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(${PROJECT_NAME}
  PUBLIC
    ECS3DData
    glm::glm
  PRIVATE
    ECS3DLog
    miniaudio::miniaudio
    Threads::Threads
    ${CMAKE_DL_LIBS}
    $<$<PLATFORM_ID:Linux,Android>:m>
    $<$<PLATFORM_ID:Windows>:ole32>
)

# Struct layouts depend on some of these, so every file that includes miniaudio.h must see the same set.
# MA_NO_NULL makes a machine with no sound fail to open a device instead of opening a silent one.
target_compile_definitions(${PROJECT_NAME} PRIVATE
  MA_NO_ENCODING
  MA_NO_GENERATION
  MA_NO_NULL
  MA_NO_RESOURCE_MANAGER
)

set_source_files_properties(MiniaudioImpl.cpp PROPERTIES
  SKIP_PRECOMPILE_HEADERS ON
  SKIP_UNITY_BUILD_INCLUSION ON
  COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/W0,-w>"
)
