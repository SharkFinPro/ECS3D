project(ECS3DNet)

# The sources that make no CLR call, so the test suite links them without a runtime. The CLR calls stay in
# ManagedServerTransport and ManagedClientTransport, behind ServerTransport/ClientTransport.
add_library(ECS3DNetCore STATIC
  ChildProcess.cpp
  ChildProcess.h
  ClientConnectionState.cpp
  ClientConnectionState.h
  ClientTransport.h
  CommandLineSplit.cpp
  CommandLineSplit.h
  ConnectResult.h
  EditToken.h
  EditorConnections.cpp
  EditorConnections.h
  MessageQueue.cpp
  MessageQueue.h
  NetClient.cpp
  NetClient.h
  NetServer.cpp
  NetServer.h
  PlayerLimits.h
  PortFile.cpp
  PortFile.h
  RemoteStats.cpp
  RemoteStats.h
  RemoteStatsSummary.h
  ServerArguments.h
  ServerConnector.cpp
  ServerConnector.h
  ServerLog.cpp
  ServerLog.h
  ServerProcess.cpp
  ServerProcess.h
  ServerStats.cpp
  ServerStats.h
  ServerTransport.h
  SnapshotLog.h
  StatsSubscriptions.cpp
  StatsSubscriptions.h
  TrafficCounters.cpp
  TrafficCounters.h
  TrafficRates.h
  TransportLog.cpp
  TransportLog.h
)

target_include_directories(ECS3DNetCore PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(ECS3DNetCore PUBLIC
  ECS3DData
  ECS3DLog
  ECS3DNetProtocol
  ECS3DProfile
)

add_library(${PROJECT_NAME}
  ManagedClientTransport.cpp
  ManagedClientTransport.h
  ManagedServerTransport.cpp
  ManagedServerTransport.h
)

target_link_libraries(${PROJECT_NAME} PUBLIC
  ECS3DNetCore
  ECS3DClrHost
)

# The C# TCP transport assembly. The C++ side owns the protocol (opaque serialize() payloads); C#
# owns the socket. Published to <exe>/net/Transport; NetServer/NetClient load it through ManagedHost.
ecs3d_add_managed_assembly(${PROJECT_NAME}
  "${CMAKE_CURRENT_SOURCE_DIR}/Transport"
  "net/Transport"
  "ECS3DNetTransport"
)
