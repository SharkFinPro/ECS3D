project(ECS3DSettings)

add_library(${PROJECT_NAME}
  SettingsStore.cpp
  SettingsStore.h
  TemporaryFile.cpp
  TemporaryFile.h
  RecentProjects.cpp
  RecentProjects.h
  Keybinds.cpp
  Keybinds.h
  EditorCameraSettings.cpp
  EditorCameraSettings.h
  EditorGizmoSettings.cpp
  EditorGizmoSettings.h
  EditorScriptSettings.cpp
  EditorScriptSettings.h
  EditorTerrainSettings.cpp
  EditorTerrainSettings.h
  EditorLayoutSettings.cpp
  EditorLayoutSettings.h
  EditorViewportSettings.cpp
  EditorViewportSettings.h
  ClientDisplaySettings.cpp
  ClientDisplaySettings.h
  FramePacingSettings.cpp
  FramePacingSettings.h
  GraphicsQualitySettings.cpp
  GraphicsQualitySettings.h
  InterpolationSettings.cpp
  InterpolationSettings.h
  PostProcessingSettings.cpp
  PostProcessingSettings.h
  RenderingSettings.cpp
  RenderingSettings.h
  RenderQualitySettings.cpp
  RenderQualitySettings.h
  AudioSettings.cpp
  AudioSettings.h
)

target_include_directories(${PROJECT_NAME} PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(${PROJECT_NAME} PUBLIC
  nlohmann_json::nlohmann_json
  ECS3DData   # the post processing ranges a scene's component shares
  ECS3DLog
)
