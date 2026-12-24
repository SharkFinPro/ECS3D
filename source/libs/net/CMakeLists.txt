project(ECS3DNet)

add_library(${PROJECT_NAME}
  ClientConnectionState.cpp
  ClientConnectionState.h
  ClientTransport.h
  CommandLineSplit.cpp
  CommandLineSplit.h
  ConnectResult.h
  EditorConnections.cpp
  EditorConnections.h
  ManagedClientTransport.cpp
  ManagedClientTransport.h
  ManagedServerTransport.cpp
  ManagedServerTransport.h
  MessageQueue.cpp
  MessageQueue.h
  PlayerLimits.h
  NetServer.cpp
  NetServer.h
  NetClient.cpp
  NetClient.h
  PortFile.cpp
  PortFile.h
  EditToken.h
  RemoteStats.cpp
  RemoteStats.h
  RemoteStatsSummary.h
  ServerLog.cpp
  ServerStats.cpp
  ServerStats.h
  SnapshotLog.h
  ServerConnector.cpp
  ServerConnector.h
  StatsSubscriptions.cpp
  StatsSubscriptions.h
  TrafficCounters.cpp
  TrafficCounters.h
  TrafficRates.h
  ServerLog.h
  ServerTransport.h
  ServerArguments.h
  ChildProcess.cpp
  ChildProcess.h
  ServerProcess.cpp
  ServerProcess.h
  TransportLog.cpp
  TransportLog.h
)

target_include_directories(${PROJECT_NAME} PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(${PROJECT_NAME} PUBLIC
  ECS3DData
  ECS3DLog
  ECS3DClrHost
  ECS3DNetProtocol
  ECS3DProfile
  ECS3DLog
)

# The C# TCP transport assembly. The C++ side owns the protocol (opaque serialize() payloads); C#
# owns the socket. Published to <exe>/net/Transport; NetServer/NetClient load it through ManagedHost.
ecs3d_add_managed_assembly(${PROJECT_NAME}
  "${CMAKE_CURRENT_SOURCE_DIR}/Transport"
  "net/Transport"
  "ECS3DNetTransport"
)
