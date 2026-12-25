project("ECS3DClient")

add_executable(${PROJECT_NAME}
  main.cpp
  ClientApp.cpp
  ClientApp.h
)

# The client is a lightweight view: it renders and sends input. It does NOT link ECS3DSim or
# ECS3DScripting (the server does the crunching).
target_link_libraries(${PROJECT_NAME} PRIVATE
  ECS3DAudio
  ECS3DData
  ECS3DLog
  ECS3DProfile
  ECS3DRender
  ECS3DSettings
  ECS3DNet
  ECS3DClrHost
  ECS3DLog
)

# The client has its own window, so hide the console by default; --console opens one on demand.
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
ecs3d_add_version_info(${PROJECT_NAME} "ECS3D Client")

# Window, taskbar and Explorer icon (Windows); override with -DECS3D_CLIENT_ICON=<file.ico>.
ecs3d_add_app_icon(${PROJECT_NAME} "${ECS3D_CLIENT_ICON}")

# The client spawns ECS3DServer as a separate process at runtime, so force it to be built whenever
# the client is built. (Requires server to be added before this dir; see ../CMakeLists.txt.)
add_dependencies(${PROJECT_NAME} ECS3DServer)
