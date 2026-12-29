#ifndef SERVERUSAGE_H
#define SERVERUSAGE_H

#include <string_view>

// What --help prints. Add a line here with every flag the server gains.
inline constexpr std::string_view serverUsage =
  "Usage: ECS3DServer [options]\n"
  "  --help                   Print this text and exit.\n"
  "  --project <path>         Run a project folder, its project.ecs3d or a legacy .json file.\n"
  "  --check-project <path>   List what is wrong with a project file and exit (1 with problems, 2 unreadable).\n"
  "  --port <port>            Listen on this port (0-65535, default 3000; 0 lets the OS pick).\n"
  "  --bind <address>         Listen on this IP address only (default: every interface).\n"
  "  --port-file <path>       Write the bound port to this file once listening.\n"
  "  --edit                   Allow editor connections.\n"
  "  --open-edit              Allow editors without a token (development only).\n"
  "  --token <token>          The token an editor must present (generated for --edit if omitted).\n"
  "  --ephemeral              Exit when the last connection drops.\n"
  "  --simulate-when-empty    Keep the scene ticking with no one connected.\n"
  "  --debug-scripts          Compile scripts without optimization, for a debugger.\n"
  "  --player-max-message <KiB>\n"
  "                           Largest message a player may send (1-65536, default 64).\n"
  "  --player-rate <KiB/s>    Fastest a player may send (0-1048576, default 2048; 0 is no limit).\n"
  "  --player-queue <KiB>     Most a player may have waiting on the server (1-524288, default 4096).\n"
  "  --client-timeout <sec>   Drop a client silent this long (10-3600, default 20; 0 never drops).\n"
  "  --control-stdin          Take the edit token and stop request from the parent process over stdin.\n"
  "  --max-connections <n>    Most connections at once (1-10000, default 100).\n"
  "  --max-connections-per-address <n>\n"
  "                           Most connections from one address (1-10000, default 32).\n"
  "  --stats-interval <sec>   Seconds between stats log lines (0-3600, default 10; 0 disables).\n"
  "  --log-file <path>        Write the log file here instead of the default.\n"
  "  --no-log-file            Write no log file.\n";

#endif //SERVERUSAGE_H
