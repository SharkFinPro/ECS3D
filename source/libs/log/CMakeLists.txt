project(ECS3DLog)

find_package(Threads REQUIRED)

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
  LogFileArchive.cpp
  LogFileArchive.h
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
  PrintableText.h
  RefusalLog.h
)

target_link_libraries(${PROJECT_NAME} PUBLIC Threads::Threads)

target_include_directories(${PROJECT_NAME} PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
)
