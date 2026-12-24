#ifndef SERVERCONNECTOR_H
#define SERVERCONNECTOR_H

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace net {

// What one connection attempt came to.
struct ConnectAttempt {
  bool connected = false;
  // Set for a refusal that another attempt cannot change.
  bool stopRetrying = false;
  // Why, for the failure text. May be empty.
  std::string detail {};
};

// Connects to a server on its own thread, so the app's window keeps running: waits for a spawned server's port
// file, then retries until connected, refused, out of time or canceled. The app polls state().
class ServerConnector {
public:
  enum class State {
    waitingForServer,
    connecting,
    connected,
    failed,
    cancelled
  };

  enum class Failure {
    none,
    serverExited,
    noPortReported,
    couldNotConnect
  };

  struct Target {
    std::string host;
    int port = 0;
    // The file a spawned server reports its port in; empty to connect to port.
    std::filesystem::path portFile {};
    std::chrono::milliseconds timeout { 15000 };
    std::chrono::milliseconds retryInterval { 250 };
  };

  // Each runs on the connector's thread, so what they reach must outlive the connector.
  struct Hooks {
    std::function<ConnectAttempt(int port)> attempt;
    // Closes a connection that was established after cancel().
    std::function<void()> close {};
    // Whether the spawned server has exited. Empty without one.
    std::function<bool()> childExited {};
  };

  ServerConnector(Target target, Hooks hooks);

  ServerConnector(const ServerConnector&) = delete;
  ServerConnector& operator=(const ServerConnector&) = delete;

  // Cancels and joins, which waits for an attempt that is in progress.
  ~ServerConnector();

  // Returns at once. No effect after the connector has connected or failed.
  void cancel();

  [[nodiscard]] State state() const;

  [[nodiscard]] Failure failure() const;

  [[nodiscard]] int port() const;

  // Whether the thread is done with the hooks, so destroying the connector does not wait.
  [[nodiscard]] bool finished() const;

  [[nodiscard]] std::chrono::seconds elapsed() const;

  [[nodiscard]] std::string progressText() const;

  [[nodiscard]] std::string failureText(const std::filesystem::path& serverLog) const;

private:
  using Clock = std::chrono::steady_clock;

  const Target m_target;
  const Hooks m_hooks;
  const Clock::time_point m_start = Clock::now();

  mutable std::mutex m_mutex;
  std::condition_variable m_wake;
  State m_state;
  Failure m_failure = Failure::none;
  std::string m_detail;
  int m_port;
  bool m_finished = false;

  std::thread m_thread;

  void run();

  [[nodiscard]] bool awaitPort(Clock::time_point deadline);

  void connectWithRetries(Clock::time_point deadline);

  // True to try again, leaving why this attempt failed in detail.
  [[nodiscard]] bool attemptOnce(std::string& detail);

  void succeed();

  void fail(Failure failure, const std::string& detail = {});

  // Waits for the duration, or returns true as soon as the connector is canceled.
  [[nodiscard]] bool pause(std::chrono::milliseconds duration);

  [[nodiscard]] bool isCancelled() const;
};

[[nodiscard]] constexpr bool isConnecting(const ServerConnector::State state) noexcept
{
  return state == ServerConnector::State::waitingForServer || state == ServerConnector::State::connecting;
}

}

#endif //SERVERCONNECTOR_H
