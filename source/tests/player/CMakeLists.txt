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
