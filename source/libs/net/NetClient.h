#ifndef NETCLIENT_H
#define NETCLIENT_H

#include "ClientConnectionState.h"
#include "ClientTransport.h"
#include "MessageQueue.h"
#include "TrafficCounters.h"
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

namespace net {

class NetClient {
public:
  explicit NetClient(const std::shared_ptr<ClientTransport>& transport);

  ~NetClient();

  // Returns accepted once connected (also when already connected), else why the attempt failed.
  ConnectResult connect(const std::string& host, int port, Role role, const std::string& authToken);

  void disconnect();

  void send(const Message& message) const;

  // False while sends are held, whatever the link is doing.
  [[nodiscard]] bool isConnected() const { return !m_sendsHeld && m_state.isConnected(); }

  // Whether the connection is established, held or not.
  [[nodiscard]] bool isLinked() const { return m_state.isConnected(); }

  // While another thread runs connect() (or closes what it opened), the app holds sends and releases them
  // once it has seen the result, so send() never reaches a transport that is still changing.
  void holdSends() { m_sendsHeld = true; }

  void releaseSends() { m_sendsHeld = false; }

  [[nodiscard]] bool poll(Message& message);

  // Called from the C# socket thread (via the registered native callback) to hand an inbound message
  // (for example a snapshot on join or a state delta) to the render thread; the inbox is mutex-protected.
  void enqueue(uint8_t type, const uint8_t* data, int32_t len);

  // Called from the C# socket thread (via the registered native callback) when the client's receive
  // loop exits. No-ops if disconnect() requested it - only an unrequested drop is a lost connection.
  void enqueueDisconnect();

  // Returns whether the connection was lost since the last call, clearing the flag - so an app that
  // polls once a frame sees the event exactly once.
  [[nodiscard]] bool takeConnectionLost();

  [[nodiscard]] const TrafficCounters& traffic() const { return m_traffic; }

private:
  std::shared_ptr<ClientTransport> m_transport;

  MessageQueue m_inbox;

  mutable TrafficCounters m_traffic;

  ClientConnectionState m_state;

  std::atomic<bool> m_sendsHeld = false;
};

}



#endif //NETCLIENT_H
