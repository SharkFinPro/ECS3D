project(ECS3DLog)

add_library(${PROJECT_NAME}
  Log.cpp
  Log.h
  LogEntry.cpp
  LogEntry.h
  LogSink.h
  ConsoleSink.cpp
  ConsoleSink.h
  ConsoleWindow.cpp
  ConsoleWindow.h
  FileSink.cpp
  FileSink.h
  RemoteLogSink.cpp
  RemoteLogSink.h
  RingBufferSink.cpp
  RingBufferSink.h
  LogFilter.cpp
  LogFilter.h
  UserDataDirectory.cpp
  UserDataDirectory.h
  LogSetup.cpp
  LogSetup.h
  LogSlot.cpp
  LogSlot.h
  CrashReporting.cpp
  CrashReporting.h
)

target_include_directories(${PROJECT_NAME} PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
)

if (ECS3D_SENTRY)
  target_link_libraries(${PROJECT_NAME} PUBLIC sentry::sentry)
  target_compile_definitions(${PROJECT_NAME} PUBLIC ECS3D_SENTRY=1)
endif()
