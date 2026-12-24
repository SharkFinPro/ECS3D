#ifndef NETSERVER_H
#define NETSERVER_H

#include "EditorConnections.h"
#include "MessageQueue.h"
#include "PlayerLimits.h"
#include "ServerTransport.h"
#include "TrafficCounters.h"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace net {

class NetServer {
public:
  explicit NetServer(const std::shared_ptr<ServerTransport>& transport);

  ~NetServer();

  // Takes effect at the next start().
  void setPlayerLimits(const PlayerLimits& limits) { m_playerLimits = limits; }

  // How long a connection may send nothing before it is dropped, 0 never dropping one; call before start.
  void setClientTimeout(int32_t seconds) const;

  // Sets the connection caps for the connections accepted afterward; call before start.
  void setConnectionCaps(const ConnectionCaps& caps) const;

  // editMode enables granting Role::editor at the handshake; authToken (if non-empty) is the token an
  // editor must then present to be authorized. bindAddress is the IP literal to listen on; empty means every
  // interface. Throws std::runtime_error, leaving the server stopped, when the transport cannot listen
  // (port taken or out of range, address not this machine's, or any other failure).
  void start(int port, const std::string& bindAddress, bool editMode, const std::string& authToken);

  void stop();

  // The port the transport is listening on - the OS-chosen one when start() was given 0; 0 before start().
  [[nodiscard]] int port() const;

  void broadcast(const Message& message) const;

  // Sends to every connection currently authorized as Role::editor, and no one else - for data a play
  // client should never see, like the server's own log (MessageType::serverLog). A no-op if there are
  // none. One call into the transport for the whole fan-out (sendToConnections), which queues the message per
  // connection, so a stalled editor cannot block the authoritative tick thread.
  void sendToEditors(const Message& message) const;

  // Sends to exactly these connections with one call into the transport, for data that only some connections
  // asked for, like serverStats. A no-op for an empty list.
  void sendToConnections(const std::vector<int32_t>& connIds, const Message& message) const;

  // Sends to one connection only - for a reply nobody else should see, like the snapshot a join asks for.
  // A no-op if that connection has disconnected.
  void sendTo(int32_t connId, const Message& message) const;

  // Drops one connection. It is reported through takeDisconnected() like any other.
  void disconnect(int32_t connId) const;

  // The number of clients currently connected to the transport. Used by an ephemeral (editor/client-
  // spawned) server to detect when its last connection drops; returns 0 before start().
  [[nodiscard]] int connectionCount() const;

  // senderId is set to the stable connection id of the message's origin, so the app can route input to
  // the right per-connection slot.
  [[nodiscard]] bool poll(Message& message, int32_t& senderId);

  // Called from the C# socket thread (via the registered native callback) to hand an inbound message
  // to the tick thread; the inbox is mutex-protected so the threads never collide. connId is the stable
  // per-connection id the transport assigns each client. False when the connection has too much waiting
  // already, so the message is not queued and the transport should drop the connection.
  [[nodiscard]] bool enqueue(int32_t connId, uint8_t type, const uint8_t* data, int32_t len);

  // Called from the C# socket thread when a connection drops; the connId is buffered for the tick thread
  // to drain via takeDisconnected() so it can release the player slot bound to that connection. A
  // connection's messages are always enqueued before its disconnect, so the tick thread takes the
  // disconnects before it drains the inbox and handles them after, never ahead of a message.
  void enqueueDisconnect(int32_t connId);

  // Drain the connection ids that have dropped since the last call (clears the buffer). Does not revoke
  // editor status; the caller calls revokeEditor() once the connection's messages are handled.
  [[nodiscard]] std::vector<int32_t> takeDisconnected();

  // Revokes a dropped connection's editor authorization. A no-op for one that is not an editor.
  void revokeEditor(int32_t connId);

  // Called from the C# socket thread (via the registered native callback), once, right after the
  // transport's TryAuthorizeHandshake() grants a connection its role at the handshake. Records connId as an editor
  // when role is Role::editor; any other role is a no-op (a connection is never anything else first).
  void authorize(int32_t connId, uint8_t role);

  // Whether connectionId was authorized as Role::editor at the handshake. False for a connection that
  // authorized as a player, one still mid-handshake, and one that has since disconnected.
  [[nodiscard]] bool isEditor(int32_t connectionId) const;

  // How many connections are currently authorized as Role::editor.
  [[nodiscard]] int editorCount() const;

  [[nodiscard]] const TrafficCounters& traffic() const { return m_traffic; }

private:
  std::shared_ptr<ServerTransport> m_transport;

  MessageQueue m_inbox;

  mutable TrafficCounters m_traffic;

  // Editor authorizations and dropped connection ids, shared between the socket and tick threads.
  EditorConnections m_connections;

  PlayerLimits m_playerLimits;
  bool m_editMode = false;
  bool m_started = false;
  int m_port = 0;
};

}



#endif //NETSERVER_H
