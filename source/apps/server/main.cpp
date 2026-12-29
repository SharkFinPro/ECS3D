#include "ServerApp.h"
#include "ParentChannel.h"
#include "ProjectCheckCommand.h"
#include "ServerPolicy.h"
#include "ServerUsage.h"
#include "ShutdownSignal.h"
#include <ProjectPaths.h>
#include <EditToken.h>
#include <ServerArguments.h>
#include <Log.h>
#include <ConsoleSink.h>
#include <ConsoleWindow.h>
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

  // The value of --check-project, empty when it is missing; nullopt without the flag.
  std::optional<std::string> checkProjectArgument(const int argc, char** argv)
  {
    for (int i = 1; i < argc; ++i)
    {
      const std::string arg = argv[i];
      if (arg == "--check-project")
      {
        return i + 1 < argc ? argv[i + 1] : "";
      }
    }

    return std::nullopt;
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

  // Consumes the value after --client-timeout at index (advancing index past it).
  int parseClientTimeoutOption(const int argc, char** argv, int& index)
  {
    if (index + 1 >= argc)
    {
      throw std::invalid_argument("--client-timeout needs a value (0, or 10-3600 seconds).");
    }

    const std::string text = argv[++index];
    const auto seconds = net::parseClientTimeoutArgument(text);
    if (!seconds)
    {
      throw std::invalid_argument("Invalid --client-timeout value '" + text + "': expected 0, or 10-3600 seconds.");
    }

    return *seconds;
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

  // The flags that take no value. Anything else is ignored.
  void applySwitch(const std::string& arg, ServerApp::LaunchOptions& options, bool& controlStdin)
  {
    if (arg == "--edit")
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
    else if (arg == "--control-stdin")
    {
      controlStdin = true;
    }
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
  // --control-stdin takes the token from the parent process instead (ParentChannel), so it excludes --token.
  ServerApp::LaunchOptions parseOptions(const int argc, char** argv, bool& controlStdin)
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
      else if (arg == "--client-timeout")
      {
        options.clientTimeoutSeconds = parseClientTimeoutOption(argc, argv, i);
      }
      else if (isValueFlag(arg, "--token", i, argc))
      {
        options.authToken = argv[++i];
      }
      else if (!parsePlayerLimitFlag(argc, argv, i, options.playerLimits))
      {
        applySwitch(arg, options, controlStdin);
        parseConnectionCapOption(arg, argc, argv, i, options.connectionCaps);
      }
    }

    if (hasTwoTokenSources(controlStdin, options.authToken))
    {
      throw std::invalid_argument("--control-stdin takes the token from stdin, so it cannot be used with --token.");
    }

    return options;
  }

  // False when the parent closed the pipe before sending the token line, so there is no one to serve.
  bool connectToParent(std::string& authToken)
  {
    ParentInput input = takeParentInput();
    TokenLine line = readTokenLine(input);
    if (line.status == TokenLineStatus::tooLong)
    {
      throw std::invalid_argument("The token line on stdin is longer than " + std::to_string(maxParentTokenLine) +
                                  " bytes.");
    }

    if (line.status == TokenLineStatus::ended)
    {
      return false;
    }

    authToken = std::move(line.token);
    shutDownWhenInputEnds(std::move(input));
    return true;
  }

  // The token goes to the console only, never through Log, which would keep the secret in a file.
  void announceGeneratedToken(const std::string& token, const int port)
  {
    std::cout << generatedTokenAnnouncement(token, port) << std::endl;
    Log::info(LogCategory::server, "No --token given; generated an edit token and printed it to the console. With no "
                                   "console to read it from, restart with --token <token>.");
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

  if (const auto project = checkProjectArgument(argc, argv))
  {
    return runProjectCheck(*project, std::cout);
  }

  try
  {
    attachMissingOutputToConsole();
    Log::addSink(std::make_shared<ConsoleSink>());

    addFileSinkFromArguments(argc, argv, "server", LogCategory::server);

    bool controlStdin = false;
    auto options = parseOptions(argc, argv, controlStdin);

    if (controlStdin && !connectToParent(options.authToken))
    {
      Log::info(LogCategory::server, "The parent closed the control channel before the server started.");
      return EXIT_SUCCESS;
    }

    installShutdownSignalHandlers();

    if (needsOpenEditWarning(options.openEdit, options.authToken))
    {
      Log::warn(LogCategory::server, "--open-edit: any editor that can reach this server's port (" +
                                       describePort(options.port) + ") may edit this server. Use it for development only.");
    }

    if (needsGeneratedEditToken(options.editMode, options.openEdit, options.authToken))
    {
      options.authToken = net::generateEditToken();
      announceGeneratedToken(options.authToken, options.port);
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
