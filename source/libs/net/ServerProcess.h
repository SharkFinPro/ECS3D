#ifndef SERVERPROCESS_H
#define SERVERPROCESS_H

#include <chrono>
#include <string>

namespace net {

struct ServerLaunchOptions {
  // Appended to the command line, which other processes can read, so no secrets.
  std::string arguments {};
  // Sent as the first line of the child's stdin.
  std::string token {};
  // Whether the child gets its own console window (Windows) / inherits stdout+stderr (POSIX).
  bool showConsole = true;
};

// Launches a child ECS3DServer process for singleplayer / local-MP (the editor/client spawn a local
// server and connect over loopback - the same netcode path as remote). RAII: the child is stopped
// when this object is destroyed, so the local server doesn't outlive its window.
class ServerProcess {
public:
  ServerProcess() = default;
  ServerProcess(const ServerProcess&) = delete;
  ServerProcess& operator=(const ServerProcess&) = delete;

  ~ServerProcess();

  // Launch <directory of the current executable>/<exeBaseName>, with its working directory set to that
  // same directory so it resolves net/Transport / scripts / assets the way the headless server does.
  // The child also gets --control-stdin and a pipe as its stdin that this object holds open, so the child
  // sees end of file when this object stops it or this process dies. Returns true if the process started.
  bool launch(const std::string& exeBaseName, const ServerLaunchOptions& options = {});

  static constexpr std::chrono::milliseconds defaultStopGrace { 5000 };

  // Closes the child's stdin and waits up to grace for it to exit, then ends it. Does nothing without a child.
  void stop(std::chrono::milliseconds grace = defaultStopGrace);

  // True once a launched child has exited. False before launch() and while the child runs.
  [[nodiscard]] bool hasExited() const;

private:
  void* m_handle = nullptr;
  // The write end of the child's stdin pipe.
#if defined(_WIN32)
  void* m_input = nullptr;
#else
  int m_input = -1;
#endif

  void closeInput();
};

}



#endif //SERVERPROCESS_H
