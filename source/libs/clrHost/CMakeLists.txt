project(ECS3DClrHost)

add_library(${PROJECT_NAME}
  ManagedHost.cpp
  ManagedHost.h
)

target_include_directories(${PROJECT_NAME} PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
)

# Native CLR hosting (nethost/hostfxr). Linked PUBLIC so ECS3DNet and ECS3DScripting
# inherit it transitively and never call find_package(Dotnet) themselves.
include(cmake/loadCS.cmake)

# A library of its own so the test suite links the runtime help text without nethost.
add_library(ECS3DClrHelp STATIC
  DotnetRuntimeHelp.cpp
  DotnetRuntimeHelp.h
)

target_include_directories(ECS3DClrHelp PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_definitions(ECS3DClrHelp PRIVATE ECS3D_DOTNET_MAJOR=${ECS3D_DOTNET_MAJOR})

target_link_libraries(${PROJECT_NAME} PUBLIC
  ECS3DClrHelp
  ECS3DLog
)
