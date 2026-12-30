# Multiplayer

This guide hosts a game and joins it from other machines, using the Coin Rush sample. It assumes ECS3D is built
and you have read [Getting started](getting-started.md).

## How it works

A server owns the simulation: it runs the scripts and physics and decides what happens. Each client draws the
world the server sends it and sends back its keyboard and mouse input. Playing alone uses the same design, with
the client starting a server on your machine as a child process. Hosting a game means running that server
yourself and having other clients connect to it.

## Host Coin Rush

Coin Rush is a 1-4 player arena. Each player spawns at a corner, and walking through a coin scores a point.
Pushers, rolling boulders and the edge of the floor make knocking rivals off a strategy. A round lasts 90
seconds, the highest score wins, and the next round starts after a short break. The engine has no on-screen
text, so each score is a pillar in the player's color beside their spawn point, and the scores are also written
to the log.

From the launcher, open the Library page and click Host on the Coin Rush row. The launcher starts
`ECS3DServer` on the sample's folder and opens the hosting panel. It opens no game window. (Host appears only on
samples for more than one player. Open a copy makes your own editable project from a sample, and a project's card
menu has Host a game... for any project you have created.) If a game is already being hosted, the launcher asks
whether to stop it first.

The hosting panel shows how long the server has been running and the addresses to share, each with a Copy button.
To play on this machine, click Open a game window, once for each player. Hide closes the panel, and the green
"Hosting Coin Rush" pill in the sidebar reopens it. Stop server ends the game for everyone in it. Quitting the
launcher while a game is hosted asks whether to stop the server or keep hosting, in which case the launcher
minimizes instead of closing.
If the launcher is killed or crashes, the hosted server ends too, so the port is free again.

The game window shows a loading screen until the ground around your player is there. It gives up waiting 15
seconds after the scene arrives.

Each player who joins gets a body at a spawn point. The controls are the same as in
[Getting started](getting-started.md): W, A, S, D, Space, and the right mouse button to look.

The server has no window of its own, and the launcher hides it. Its log is `server-<project>-<port>.log` (see
Troubleshooting).

### The command line

The launcher runs the same programs you can start yourself. From `bin/`, start the server on the sample folder:

```
ECS3DServer --project templates/coin-rush --port 3000
```

Port 3000 is the default, so `--port` can be left out. The server prints its log in the terminal that started it.
Press Ctrl+C in that terminal to stop the server; a second Ctrl+C forces it closed.
To edit a running game from an editor, start the server with `--edit --token <a secret you choose>` and attach with
`ECS3DEditor --host <address> --port 3000 --token <the same secret>`. Other users of a machine can see a program's
command line, so on a shared one leave `--token` off the server: it then generates a token and prints it in the
terminal, without writing it to its log. The editor's `--token` is on its command line either way.

Then open your own window as a client of that server:

```
ECS3DClient --host 127.0.0.1 --port 3000
```

A server you start yourself, and one the launcher hosts, listens on every network interface. `--bind <address>`
narrows it to one of this machine's IP addresses, for example `--bind 192.168.1.20` for your local network only;
players, including one on the same machine, then connect to that address. `ECS3DServer --help` lists every flag.
The server that the editor or a singleplayer client starts for you is local only, so nobody can join it from another
machine.

## Share your address

Other players need your machine's address on your local network, and the port. The hosting panel lists the
addresses it found under "Addresses to share" as `address : port`; Copy puts `address:port` on the clipboard.
Adapters with a default gateway, such as your Wi-Fi or Ethernet connection, are listed first; virtual adapters from
VirtualBox, Hyper-V or WSL have none, are listed last, and other computers on your network cannot reach them.
Players on the same network can reach it. If the panel finds no network address, it says so, and only players on
your own computer can join at 127.0.0.1.

The port starts at 3000. Change it with "Port for hosting" on the Settings page; it applies the next time you host.

Without the launcher, find your address yourself:

- Windows: run `ipconfig` and read the "IPv4 Address" of your active adapter.
- Linux: run `ip addr` and read the `inet` address of your active interface.
- macOS: open System Settings, then Network, and read the IP address of your active connection.

Share it as `address:port`, for example `192.168.1.20:3000`.

## Join a game

In the launcher, click Join a game in the sidebar. Enter the "Host address" and the Port, or paste the host's
`address:port` into the address field and both fields fill in. Click Join. The launcher remembers your last join
and fills it in next time.

The command-line equivalent runs a client with the host's address and port:

```
ECS3DClient --host 192.168.1.20 --port 3000
```

## Firewall

The server accepts connections over TCP. The first time you host, your operating system may ask whether to let
ECS3DServer accept network connections. Allow it on private networks. If friends cannot connect, check that your
firewall allows incoming TCP on the port you chose. Playing alone and editing do not need this, since those servers
listen on `127.0.0.1` only.

## Limits

The server disconnects a player who sends far more than the game needs: a message over 64 KiB, more than 2 MiB a
second (each message counts 64 bytes more than its size), or more than 4 MiB waiting to be handled. The server's log
names the connection and the limit. An editor connected to a server started with `--edit` is not held to these. If
your game needs other figures, start the server
with `--player-max-message`, `--player-rate` (`0` for no rate limit) or `--player-queue`, each in KiB.

## Troubleshooting

- **The port is in use.** Another program, or an earlier server, already holds the port. The launcher says
  "Port 3000 is already in use; choose another port in Settings." Pick another port there. Started by hand, the
  server logs that the port is already in use and exits with an error; pick another with `--port`. Give the same number to every client.
- **A client cannot connect.** Check the address and port, that the server is still running (the launcher toasts
  the exit code and the server's log if it stopped), and that the firewall allows it.
- **Use the same build.** Run the server and every client from the same build of ECS3D. The server compares the
  protocol version and turns away a client that speaks another, which the client reports as a different version.
  That report needs both ends to have this check. With an older server or client, the connection only fails.
- **The server is full.** A server holds 100 connections, 32 of them from one address, and turns away any past that,
  which a client reports as a full server or too many connections from its address. Raise the limits with
  `--max-connections` and `--max-connections-per-address`.
- **Logs.** Each program writes a log file in `ECS3D/logs` under your user data folder: `server.log`,
  `client.log` and `editor.log`. That folder is `%APPDATA%` on Windows, `~/Library/Application Support` on
  macOS, and `$XDG_CONFIG_HOME` (or `~/.config` when it is unset) on Linux. Add `--console` to a client or editor
  to see its log in a console window as well.
  - A server that a client or editor starts for you logs to `client-server.log` or `editor-server.log` instead.
  - A second copy of the same program running at once writes `editor-2.log`, `client-2.log` and so on, and the
    server it starts gets the matching `editor-server-2.log`.
  - A server that the launcher hosts writes `server-<project>-<port>.log`, named after the project folder and the
    port, so servers hosted at once keep separate logs.
  - Each name's plain file belongs to the newest run using that name. The next run renames it after the time it
    started, in UTC (`server.2026-12-23T01-02-03Z.log`, with `-2` added for a second run in the same second), so
    after a crash and a restart the crash is in the newest of those. The five newest earlier runs are kept.
  - A file that passes 5 MiB continues in a new one, and the lines before it go to
    `server.<start time>.part.log`, replaced each time, so one name takes about 60 MiB at most.
  - Errors are written at once. A program that crashes hard or is killed can lose about the last 20 ms of the
    other lines, as can, on Windows, the server a client or editor stops when it closes.
- **A player was dropped.** The server drops a client it has heard nothing from for 20 seconds (a connected client
  signals every 5 seconds by itself), which frees the player's place. Change the wait with
  `--client-timeout <seconds>` (10-3600, or 0 to never drop). The local server behind the editor or singleplayer
  never drops.
- **Frame and network figures.** Press F3 in a client to cycle a statistics overlay through off, compact and
  detailed; start a client with `--stats` to open it in compact mode.
- **Fullscreen.** Press F11 in a client to switch between windowed and fullscreen. The client remembers the choice
  for the next launch. Start a client with `--windowed` to open it windowed this once without changing the
  remembered choice.
- **Sound volume.** Press F2 in a client to show or hide the Master, Music, Effects, Ambience and Voice
  sliders. The client remembers them, apart from the editor's, under `client.audio.master`, `client.audio.music`,
  `client.audio.effects`, `client.audio.ambience` and `client.audio.voice` (0 to 1) in `client-settings.json`.
- **Post effects.** The client has no menu for them either. Set `client.display.taa`, `client.display.bloom` and
  `client.display.autoExposure` (`true` or `false`), `client.display.toneMap` (`clamp`, `reinhard`, `acesFitted` or
  `khronosPbrNeutral`), `client.display.taaCurrentWeight` (0.02 to 0.5), `client.display.exposureEv` (-10 to 10),
  `client.display.bloomIntensity` (0 to 1) and `client.display.bloomThreshold` (0 to 10) in `client-settings.json`.
  They are read at startup. By default `taa` is on and the other effects are off.
- **Rendering type.** Set `client.display.renderingType` to `deferred` (the default), `forward` or `rayTraced` in
  `client-settings.json`. It is read at startup, and `rayTraced` falls back to deferred on a device that cannot.
- **Frame rate.** Start a client with `--no-vsync` to stop waiting for the display's refresh (`--vsync` turns it
  back on; the last one given wins) and with `--fps-limit <n>` to cap the frame rate, where `0` means unlimited and
  other values are held between 10 and 1000. These apply to that launch only. The client has no menu for them, so
  the remembered defaults (vsync on, no cap) are used otherwise; they live under `client.display.vsync` and
  `client.display.maxFps` in `client-settings.json` in your user data folder, are used by nothing else, and change
  only if you edit that file. The client log records the result at startup, and F3 shows the live frame rate. If
  your display cannot turn vsync off, the log warns and names the mode used instead. A bad `--fps-limit` value stops
  the client with the reason in the client log, which is visible on screen only with `--console`.

Graphics quality, including model and texture detail, follows the editor's choice (Settings, Display, Graphics
quality). The client reads it at startup from `settings.json` in your user data folder, not from
`client-settings.json`, and logs what it read. Without the editor, set it there. The preset is worked out from the
values, so there is no key for it: `display.resolutionMode` (`scale` or `target`), `display.renderScale` (50 to 100),
`display.targetHeight` (720, 900, 1080 or 1440), `display.multisampling` (`automatic`, `off`, `x2`, `x4` or `x8`),
`display.shadows` (`off`, `directional` or `all`), `display.shadowMapSize` (512, 1024 or 2048),
`display.shadowCascades` (1 to 4), `display.maxShadowDistance` and `display.particleDistance` (0 for no limit, else 10
to 1000), `display.maxShadowedLights` (0 to 16), `display.shadowSamples` (1, 4 or 16), `display.smallShadows`,
`display.specular`, `display.bloom`, `display.allowTemporalAntiAliasing` and `display.sortParticles` (true or false),
`display.fog` (`off`, `low` or `full`), `display.particleAmount` (0, 25, 50 or 100), `display.levelOfDetail` (true or false), `display.levelOfDetailPixelError` (0.5 to 8),
`display.finestModelLevel` (0 to 3), `display.maxTextureSize` (0 for no limit, 4096, 2048 or 1024) and
`display.compressTextures` (true or false). Level of detail and compression are on by default.

## Smooth motion

A client and the editor draw the server's objects a little in the past (60 ms by default) and blend between its
updates, so motion stays smooth when an update is late. A jump of more than 2 meters in one server step is shown
as a jump, and slower updates raise that distance. While a scene is stopped, changes show at once.

A longer delay rides out a worse connection and shows everything later. The editor has it under Settings, Display. For
a client, set `client.network.interpolationDelayMs` (0 to 250) in `client-settings.json` before you start it; 0 shows
updates as they arrive. The client's F3 overlay shows the delay in use.

## Test two players on one machine

Start one server, then two clients against it, each from its own terminal:

```
ECS3DServer --project templates/coin-rush
ECS3DClient --host 127.0.0.1
ECS3DClient --host 127.0.0.1
```

If you switched clients to fullscreen with F11, add `--windowed` to each one so they open side by side.

Each client is its own player, with its own body.
