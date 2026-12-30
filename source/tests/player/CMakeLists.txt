# The script language of a player that runs without a window: parsing and evaluating, with no network.
add_library(ECS3DTestPlayerCore
  ScriptRunner.cpp
  ScriptRunner.h
  TestScript.cpp
  TestScript.h
)

target_include_directories(ECS3DTestPlayerCore PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(ECS3DTestPlayerCore PUBLIC
  ECS3DData
  ECS3DLog
)

# The player itself: joins a server and plays a script. A test tool that does not ship, so it is built beside the
# tests and run from the bin/ directory, where the managed assemblies are. Left out of sanitize and coverage builds:
# CoreCLR under AddressSanitizer reports the runtime's own allocations, and `check` there builds no apps.
if(NOT ECS3D_SANITIZE AND NOT ECS3D_COVERAGE)
  add_executable(ECS3DTestPlayer
    main.cpp
    PlayerSession.cpp
    PlayerSession.h
  )

  target_link_libraries(ECS3DTestPlayer PRIVATE
    ECS3DTestPlayerCore
    ECS3DData
    ECS3DNet
    ECS3DClrHost
    ECS3DLog
  )

  set_target_properties(ECS3DTestPlayer PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests
    RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/tests
    RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/tests
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${CMAKE_BINARY_DIR}/tests
  )

  ecs3d_deploy_clr_runtime(ECS3DTestPlayer)
  ecs3d_add_utf8_manifest(ECS3DTestPlayer)
endif()
