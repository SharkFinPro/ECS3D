#ifndef SERVERTRANSPORT_H
#define SERVERTRANSPORT_H

#include <cstdint>
#include <span>
#include <string>

namespace net {

// Matches ECS3DNetTransport.ServerStartError (Transport.cs): what a transport's start returns on failure.
enum class ServerStartError : int32_t
{
  addressInUse = -1,
  invalidPort = -2,
  failed = -3,
  invalidAddress = -4,
};

struct ServerCallbacks
{
  // Returns 0 to have the transport drop the connection, 1 to keep it.
  uint8_t (*receive)(int32_t connId, uint8_t type, const uint8_t* data, int32_t len) = nullptr;
  void (*disconnect)(int32_t connId) = nullptr;
  void (*authorized)(int32_t connId, uint8_t role) = nullptr;
};

// The most connections a server holds at once.
struct ConnectionCaps
{
  int32_t maxConnections = 100;
  int32_t maxConnectionsPerAddress = 32;
};

class ServerTransport {
public:
  virtual ~ServerTransport() = default;

  // How long a connection may send nothing before it is dropped, 0 never dropping one; call before start.
  virtual void setClientTimeout(int32_t seconds) = 0;

  // Applies to the connections accepted afterward; call before start.
  virtual void setConnectionCaps(const ConnectionCaps& caps) = 0;

  // Registers the callbacks, then starts listening on bindAddress (an IP literal; empty means every interface).
  // Returns the bound port, or a negative ServerStartError.
  virtual int32_t start(int32_t port, const std::string& bindAddress, bool editMode, const std::string& authToken,
                        const ServerCallbacks& callbacks) = 0;

  virtual void stop() = 0;

  // The largest message and the byte rate (0 = unlimited) a player connection is held to. Called before start().
  virtual void setPlayerLimits(int32_t maxMessageBytes, int32_t bytesPerSecond) = 0;

  virtual void broadcast(uint8_t type, std::span<const uint8_t> payload) const = 0;

  virtual void sendToMany(std::span<const int32_t> connIds, uint8_t type,
                          std::span<const uint8_t> payload) const = 0;

  // Drops one connection; its disconnect callback follows as for any other drop. A no-op for one already gone.
  virtual void disconnect(int32_t connId) const = 0;

  [[nodiscard]] virtual int32_t connectionCount() const = 0;
};

}

#endif //SERVERTRANSPORT_H
