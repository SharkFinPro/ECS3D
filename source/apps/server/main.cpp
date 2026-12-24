#include "ServerApp.h"
#include "ServerPolicy.h"
#include "ServerUsage.h"
#include "ShutdownSignal.h"
#include <ProjectPaths.h>
#include <EditToken.h>
#include <ServerArguments.h>
#include <Log.h>
#include <ConsoleSink.h>
#include <LogSetup.h>
#include <cstddef>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace
{
  bool isValueFlag(const std::string& arg, const char* flag, const int index, const int argc)
  {
    return arg == flag && index + 1 < argc;
  }

  // A port for a log line; 0 means the OS picks one, which is reported once the server is listening.
  std::string describePort(const int port)
  {
    return port == 0 ? "chosen by the OS and logged at startup" : std::to_string(port);
  }

  // Consumes the value after --port at index (advancing index past it).
  int parsePortOption(const int argc, char** argv, int& index)
  {
    if (index + 1 >= argc)
    {
      throw std::invalid_argument("--port needs a value (0-65535).");
    }

    const std::string text = argv[++index];
    const auto port = net::parsePortArgument(text);
    if (!port)
    {
      throw std::invalid_argument("Invalid --port value '" + text + "': expected a number from 0 to 65535.");
    }

    return *port;
  }

  // Consumes the value after --bind at index (advancing index past it).
  std::string parseBindOption(const int argc, char** argv, int& index)
  {
    const auto address = index + 1 < argc ? net::parseBindArgument(argv[++index]) : std::nullopt;
    if (!address)
    {
      throw std::invalid_argument("--bind needs an IP address.");
    }

    return *address;
  }

  bool wantsHelp(const int argc, char** argv)
  {
    for (int i = 1; i < argc; ++i)
    {
      const std::string arg = argv[i];
      if (arg == "--help")
      {
        return true;
      }
    }

    return false;
  }

  // Consumes the value after --port-file at index (advancing index past it).
  std::string parsePortFileOption(const int argc, char** argv, int& index)
  {
    if (index + 1 >= argc)
    {
      throw std::invalid_argument("--port-file needs a file path.");
    }

    const auto path = net::parsePortFileArgument(argv[++index]);
    if (!path)
    {
      throw std::invalid_argument("--port-file needs a file path.");
    }

    return *path;
  }

  // Consumes the value after --stats-interval at index (advancing index past it).
  int parseStatsIntervalOption(const int argc, char** argv, int& index)
  {
    if (index + 1 >= argc)
    {
      throw std::invalid_argument("--stats-interval needs a value (0-3600 seconds).");
    }

    const std::string text = argv[++index];
    const auto seconds = net::parseStatsIntervalArgument(text);
    if (!seconds)
    {
      throw std::invalid_argument("Invalid --stats-interval value '" + text + "': expected a number from 0 to 3600.");
    }

    return *seconds;
  }

  // Consumes the value after flag at index (advancing index past it).
  int parseLimitOption(const int argc, char** argv, int& index, const std::string& flag,
                       std::optional<int> (*parse)(std::string_view))
  {
    if (index + 1 >= argc)
    {
      throw std::invalid_argument(flag + " needs a value.");
    }

    const std::string text = argv[++index];
    const auto value = parse(text);
    if (!value)
    {
      throw std::invalid_argument("Invalid " + flag + " value '" + text + "'.");
    }

    return *value;
  }

  // The --player-max-message, --player-rate and --player-queue flags, all in KiB. False for any other argument.
  bool parsePlayerLimitFlag(const int argc, char** argv, int& index, net::PlayerLimits& limits)
  {
    const std::string arg = argv[index];
    if (arg == "--player-max-message")
    {
      limits.maxMessageBytes = parseLimitOption(argc, argv, index, arg, net::parsePlayerMaxMessageArgument) * 1024;
    }
    else if (arg == "--player-rate")
    {
      limits.bytesPerSecond = parseLimitOption(argc, argv, index, arg, net::parsePlayerRateArgument) * 1024;
    }
    else if (arg == "--player-queue")
    {
      const int kib = parseLimitOption(argc, argv, index, arg, net::parsePlayerQueueArgument);
      limits.queueBytes = static_cast<std::size_t>(kib) * 1024;
    }
    else
    {
      return false;
    }

    return true;
  }

  // Consumes the value of a connection cap flag into caps; any other argument is left alone.
  void parseConnectionCapOption(const std::string& flag, const int argc, char** argv, int& index,
                                net::ConnectionCaps& caps)
  {
    if (flag != "--max-connections" && flag != "--max-connections-per-address")
    {
      return;
    }

    if (index + 1 >= argc)
    {
      throw std::invalid_argument(flag + " needs a value (1-10000).");
    }

    const std::string text = argv[++index];
    const auto count = net::parseConnectionCountArgument(text);
    if (!count)
    {
      throw std::invalid_argument("Invalid " + flag + " value '" + text + "': expected 1-10000.");
    }

    if (flag == "--max-connections")
    {
      caps.maxConnections = *count;
    }
    else
    {
      caps.maxConnectionsPerAddress = *count;
    }
  }

  // --edit is the launch-capability gate that allows editor connections; absent it the server is a
  // pure play server. --token, when set, is the secret an editor must present to be authorized;
  // main generates one for an --edit server given none. --open-edit implies --edit and skips that, so any
  // editor may edit (development only); an explicit --token still applies.
  // An empty project runs the built-in sample (Welcome and the demo scenes); --project loads a file.
  // --simulate-when-empty keeps the scene ticking with no one connected; by default it pauses until a join.
  // --debug-scripts compiles the scripts without optimization; by default they are optimized.
  ServerApp::LaunchOptions parseOptions(const int argc, char** argv)
  {
    ServerApp::LaunchOptions options;

    for (int i = 1; i < argc; ++i)
    {
      const std::string arg = argv[i];
      if (isValueFlag(arg, "--project", i, argc))
      {
        options.project = absoluteProjectArgument(argv[++i]);
      }
      else if (arg == "--port")
      {
        options.port = parsePortOption(argc, argv, i);
      }
      else if (arg == "--bind")
      {
        options.bindAddress = parseBindOption(argc, argv, i);
      }
      else if (arg == "--port-file")
      {
        options.portFile = parsePortFileOption(argc, argv, i);
      }
      else if (arg == "--stats-interval")
      {
        options.statsIntervalSeconds = parseStatsIntervalOption(argc, argv, i);
      }
      else if (arg == "--edit")
      {
        options.editMode = true;
      }
      else if (arg == "--ephemeral")
      {
        // An editor/client-spawned local server: exit once its last connection drops, rather than
        // running until killed like a dedicated server.
        options.exitWhenEmpty = true;
      }
      else if (arg == "--open-edit")
      {
        options.editMode = true;
        options.openEdit = true;
      }
      else if (arg == "--simulate-when-empty")
      {
        options.simulateWhenEmpty = true;
      }
      else if (arg == "--debug-scripts")
      {
        options.debugScripts = true;
      }
      else if (isValueFlag(arg, "--token", i, argc))
      {
        options.authToken = argv[++i];
      }
      else if (!parsePlayerLimitFlag(argc, argv, i, options.playerLimits))
      {
        parseConnectionCapOption(arg, argc, argv, i, options.connectionCaps);
      }
    }

    return options;
  }
}

int main(const int argc, char** argv)
{
  // Before anything boots or a log file is opened.
  if (wantsHelp(argc, argv))
  {
    std::cout << serverUsage;
    return EXIT_SUCCESS;
  }

  try
  {
    Log::addSink(std::make_shared<ConsoleSink>());

    addFileSinkFromArguments(argc, argv, "server", LogCategory::server);

    installShutdownSignalHandlers();

    auto options = parseOptions(argc, argv);

    if (needsOpenEditWarning(options.openEdit, options.authToken))
    {
      Log::warn(LogCategory::server, "--open-edit: any editor that can reach this server's port (" +
                                       describePort(options.port) + ") may edit this server. Use it for development only.");
    }

    if (needsGeneratedEditToken(options.editMode, options.openEdit, options.authToken))
    {
      options.authToken = net::generateEditToken();
      Log::info(LogCategory::server, "No --token given; generated edit token " + options.authToken +
                                       ". Attach an editor with --host <host> --port <" +
                                       describePort(options.port) + "> --token " + options.authToken + ".");
    }

    ServerApp app(std::move(options));

    app.run();
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::server, e.what());
    return EXIT_FAILURE;
  }

  return EXIT_SUCCESS;
}
