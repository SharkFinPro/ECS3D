project("ECS3DServer")

# The sources that need only data, sim and log, so the test suite links them without the server app.
add_library(ECS3DServerCore
  DefaultProject.cpp
  DefaultProject.h
  DefaultParticleEffects.cpp
  DefaultParticleLayers.cpp
  DefaultParticles.cpp
  DefaultProjectParts.h
  DefaultScenes.cpp
  DefaultShapes.cpp
  DefaultShapes.h
  DefaultTerrain.cpp
  DefaultTerrain.h
  DefaultTerrainCaves.cpp
  DefaultTerrainCaves.h
  DefaultTerrainNoise.h
  DefaultTerrainPaint.cpp
  DefaultTerrainPaint.h
  DefaultTerrainTiles.cpp
  DefaultTerrainTiles.h
  DefaultWelcome.cpp
  DefaultWelcome.h
  ParentChannel.cpp
  ParentChannel.h
  ProjectCheckCommand.cpp
  ProjectCheckCommand.h
  RestPose.cpp
  RestPose.h
  ShutdownSignal.cpp
  ShutdownSignal.h
)

target_include_directories(ECS3DServerCore PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(ECS3DServerCore PUBLIC
  ECS3DData
  ECS3DSim
  ECS3DLog
)

add_executable(${PROJECT_NAME}
  main.cpp
  BadMessageLimiter.h
  CollisionEventFeed.h
  ServerApp.cpp
  ServerAppBroadcast.cpp
  ServerAppEdits.cpp
  ServerAppMessages.cpp
  ServerAppPreview.cpp
  ServerAppProject.cpp
  ServerAppScenes.cpp
  ServerApp.h
  ResyncThrottle.h
  ScenePreviewRequests.h
  ScriptFaultFeed.h
  ServerPolicy.h
  ServerStatsFeed.h
  ServerUsage.h
  StatsSummary.h
)

# The server does all the number crunching. It is headless: it must NOT link ECS3DRender or
# ECS3DEditorLib.
target_link_libraries(${PROJECT_NAME} PRIVATE
  ECS3DServerCore
  ECS3DData
  ECS3DSim
  ECS3DScripting
  ECS3DNet
  ECS3DClrHost
  ECS3DLog
  ECS3DProfile
)

# Copy nethost.dll next to the executable so it can boot the CLR (the C# transport + ScriptBridge).
ecs3d_deploy_clr_runtime(${PROJECT_NAME})

# UTF-8 process code page (Windows), so a non-Latin --project path survives argv.
ecs3d_add_utf8_manifest(${PROJECT_NAME})

# Company, product and version resource (Windows).
ecs3d_add_version_info(${PROJECT_NAME} "ECS3D Server")

# The sample project is generated in code (DefaultProject) rather than shipped as a file, so there's no
# project to deploy next to the executable. Its models/textures (defaultAssets) DO need to ship next to
# the executable, though: the renderer (editor/client, which share this bin) resolves the project's
# asset paths against the working directory. Deployed at configure time so it doesn't depend on build
# order, and unconditionally (the apps need it whether or not the tests are built).
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/defaultAssets/" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/assets/")

# Templates and samples ship next to the executable too (the launcher and editor read them from
# <exe dir>/templates), copied at configure time like defaultAssets.
# CONFIGURE_DEPENDS re-runs configure, and so the copy, when a template file is added or removed.
file(GLOB_RECURSE ECS3D_TEMPLATE_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../../templates/*")
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/../../templates/" DESTINATION "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/templates/")
