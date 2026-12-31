#include "PlayerSession.h"
#include "TestScript.h"
#include <ConsoleSink.h>
#include <FileSink.h>
#include <Log.h>
#include <ManagedClientTransport.h>
#include <ManagedHost.h>
#include <NetClient.h>
#include <ProjectPaths.h>
#include <ServerArguments.h>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace
{
  constexpr const char* usage =
    "Usage: ECS3DTestPlayer [--host <address>] --port <port> --script <file> [--log-file <file>] [--role editor]\n"
    "Run it from the directory that holds the engine's executables.\n";

  struct Options {
    std::string host = "127.0.0.1";
    int port = 0;
    std::string script;
    std::string logFile;
    bool editor = false;
  };

  // False for a flag or value the player does not know.
  [[nodiscard]] bool readOption(Options& options, const std::string& flag, const std::string& value)
  {
    if (flag == "--host")
    {
      options.host = value;
    }
    else if (flag == "--port")
    {
      options.port = net::parsePortArgument(value).value_or(0);
    }
    else if (flag == "--script")
    {
      options.script = value;
    }
    else if (flag == "--log-file")
    {
      options.logFile = value;
    }
    else if (flag == "--role" && (value == "editor" || value == "player"))
    {
      options.editor = value == "editor";
    }
    else
    {
      return false;
    }

    return true;
  }

  [[nodiscard]] std::optional<Options> parseOptions(const int argc, char** argv)
  {
    Options options;
    for (int i = 1; i + 1 < argc; i += 2)
    {
      if (!readOption(options, argv[i], argv[i + 1]))
      {
        return std::nullopt;
      }
    }

    const bool complete = argc % 2 == 1 && options.port > 0 && !options.script.empty();
    return complete ? std::optional(std::move(options)) : std::nullopt;
  }

  [[nodiscard]] bool play(const Options& options)
  {
    std::ifstream file(pathFromUtf8(options.script.c_str()), std::ios::binary);
    if (!file)
    {
      Log::error(LogCategory::client, "Cannot read the script " + options.script + ".");
      return false;
    }

    const std::string source { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
    auto script = testplayer::parseScript(source);
    if (!script.error.empty())
    {
      Log::error(LogCategory::client, options.script + ", " + script.error);
      return false;
    }

    const auto host = std::make_shared<ManagedHost>();
    host->init("net/Transport");
    const auto client = std::make_shared<net::NetClient>(std::make_shared<net::ManagedClientTransport>(host));

    testplayer::PlayerSession session(client, options.editor);
    return session.play(options.host, options.port, std::move(script.commands));
  }
}

int main(const int argc, char** argv)
{
  const auto options = parseOptions(argc, argv);
  if (!options)
  {
    std::cerr << usage;
    return EXIT_FAILURE;
  }

  try
  {
    Log::addSink(std::make_shared<ConsoleSink>());
    if (!options->logFile.empty())
    {
      Log::addSink(std::make_shared<FileSink>(pathFromUtf8(options->logFile.c_str())));
    }

    return play(*options) ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::client, e.what());
    return EXIT_FAILURE;
  }
}
