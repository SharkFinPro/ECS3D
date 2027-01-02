project("ECS3DEditor")

add_executable(${PROJECT_NAME}
  main.cpp
  EditorApp.cpp
  EditorAppAnimatorPreview.cpp
  EditorAppConnect.cpp
  EditorAppDockTabs.cpp
  EditorAppGraphics.cpp
  EditorAppGui.cpp
  EditorAppHandlers.cpp
  EditorAppHistory.cpp
  EditorAppInput.cpp
  EditorAppMessages.cpp
  EditorAppPanels.cpp
  EditorAppParticlePreview.cpp
  EditorAppPhysicsMaterial.cpp
  EditorAppProfiler.cpp
  EditorAppScenePreview.cpp
  EditorAppTitleBar.cpp
  EditorAppTerrain.cpp
  EditorAppTerrainMaterialRemove.cpp
  EditorAppTerrainPalette.cpp
  EditorAppUndoMenu.cpp
  EditorApp.h
  DarkTitleBar.cpp
  DarkTitleBar.h
)

# The editor is a client + tooling. Like the client it renders and connects over the network; it
# adds ECS3DEditorLib. It does NOT link ECS3DSim or ECS3DScripting (the spawned --edit server does).
target_link_libraries(${PROJECT_NAME} PRIVATE
  ECS3DAudio
  ECS3DData
  ECS3DLog
  ECS3DProfile
  ECS3DRender
  ECS3DEditorLib
  ECS3DNet
  ECS3DClrHost
  ECS3DLog
)

# Recorded in saved Profiler captures.
target_compile_definitions(${PROJECT_NAME} PRIVATE ECS3D_ENGINE_VERSION="${ECS3D_VERSION}")

# DarkTitleBar.cpp uses DwmSetWindowAttribute to match the native title bar to the editor's theme.
if(WIN32)
  target_link_libraries(${PROJECT_NAME} PRIVATE dwmapi)
endif()

# The editor has its own window, so hide the console by default; --console opens one on demand.
# MSVC-only: clang-cl/MinGW would get a GUI subsystem with no WinMain and fail to link.
if(MSVC)
  set_target_properties(${PROJECT_NAME} PROPERTIES WIN32_EXECUTABLE TRUE)
  target_link_options(${PROJECT_NAME} PRIVATE /ENTRY:mainCRTStartup)
endif()

# Copy nethost.dll next to the executable so it can boot the CLR (the C# transport).
ecs3d_deploy_clr_runtime(${PROJECT_NAME})

# UTF-8 process code page (Windows), so a non-Latin --project path survives argv.
ecs3d_add_utf8_manifest(${PROJECT_NAME})

# Company, product and version resource (Windows).
ecs3d_add_version_info(${PROJECT_NAME} "ECS3D Editor")

# Window, taskbar and Explorer icon (Windows); override with -DECS3D_EDITOR_ICON=<file.ico>.
ecs3d_add_app_icon(${PROJECT_NAME} "${ECS3D_EDITOR_ICON}")

# The title bar's mark ships next to the executable, copied at configure time like the server's defaultAssets.
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/assets/" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/assets/editor/")

# The editor spawns ECS3DServer as a separate process at runtime, so force it to be built whenever
# the editor is built. (Requires server to be added before this dir; see ../CMakeLists.txt.)
add_dependencies(${PROJECT_NAME} ECS3DServer)
