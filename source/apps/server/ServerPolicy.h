#ifndef SERVERPOLICY_H
#define SERVERPOLICY_H

#include "BadMessageLimiter.h"
#include <RefusalLog.h>
#include <Protocol.h>
#include <Replication.h>
#include <RemoteLogSink.h>
#include <ServerLog.h>
#include <scenes/SceneAsset.h>
#include <scenes/SceneManager.h>
#include <terrain/TerrainEditApply.h>
#include <terrain/TerrainEditEcho.h>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>

// ServerApp cannot be built into the headless test suite (its constructor boots the CLR), so the pure
// decisions it makes live here.

// A mutation passes only on an edit-mode server and only from a connection the transport authorized as an
// editor; anything else is always allowed through.
[[nodiscard]] constexpr bool isMutationAuthorized(const net::MessageType type, const bool editMode,
                                                  const bool connectionIsEditor) noexcept
{
  return !net::isMutationMessage(type) || (editMode && connectionIsEditor);
}

// Only an edit server sends the checksums a view asks after, and an answer costs a whole project pack.
[[nodiscard]] constexpr bool isSnapshotRequestAllowed(const bool editMode, const bool joined) noexcept
{
  return editMode && joined;
}

// The root an editor sent with a loaded project, when it differs from the one scripts compile from now; an
// absent root (an editor attached with --host, which cannot share its folder) changes nothing.
[[nodiscard]] inline std::optional<std::filesystem::path> scriptRootChange(
  const std::filesystem::path& current, const std::optional<std::filesystem::path>& requested)
{
  if (requested && *requested != current)
  {
    return requested;
  }

  return std::nullopt;
}

// Only a server the app spawned (--ephemeral) may take a script root from a client, and only an absolute one: a
// server reached any other way would compile whatever folder of its own disk an editor names.
[[nodiscard]] inline bool acceptsProjectScriptRoot(const bool spawnedByApp, const std::filesystem::path& root)
{
  return spawnedByApp && (root.empty() || root.is_absolute());
}

// A rebuild drops the live script instances, so a running or paused scene keeps its scripts until it stops.
[[nodiscard]] constexpr bool appliesScriptRootNow(const bool hasScene, const SceneStatus status) noexcept
{
  return !hasScene || status == SceneStatus::stopped;
}

// What to do with a script root: apply one now, and which one to keep waiting for the scene to stop.
struct ScriptRootPlan
{
  std::optional<std::filesystem::path> applyNow;
  std::optional<std::filesystem::path> pending;

  [[nodiscard]] bool operator==(const ScriptRootPlan&) const = default;
};

// An accepted root arrived from the editor. One equal to the current root cancels a waiting one; an absent root
// changes nothing; a different one applies now or replaces the waiting root.
[[nodiscard]] inline ScriptRootPlan planRequestedScriptRoot(
  const std::filesystem::path& current, const std::optional<std::filesystem::path>& pending,
  const std::optional<std::filesystem::path>& requested, const bool appliesNow)
{
  if (!requested)
  {
    return {std::nullopt, pending};
  }

  const auto change = scriptRootChange(current, requested);
  if (!change)
  {
    return {};
  }

  return appliesNow ? ScriptRootPlan{change, std::nullopt} : ScriptRootPlan{std::nullopt, change};
}

// The waiting root once the scene may take it: applied if it still differs from the current one, cleared either way.
[[nodiscard]] inline ScriptRootPlan planPendingScriptRoot(
  const std::filesystem::path& current, const std::optional<std::filesystem::path>& pending, const bool appliesNow)
{
  if (!pending || !appliesNow)
  {
    return {std::nullopt, pending};
  }

  return {scriptRootChange(current, pending), std::nullopt};
}

// A play server admits an editor connection without a token, so forwarding its log there would hand the log
// to anyone who claims the role. Only an edit-mode server, where the token check applies, forwards it.
[[nodiscard]] constexpr bool forwardsLogToEditors(const bool editMode) noexcept
{
  return editMode;
}

// A preview runs a script, so it takes what possessing a slot takes, and a joined view to show it on.
[[nodiscard]] constexpr bool mayPreviewSceneScript(const bool editMode, const bool connectionIsEditor,
                                                   const bool joined) noexcept
{
  return editMode && connectionIsEditor && joined;
}

// Statistics carry no project content, so any authorized editor may watch them, on a play server too; a player may not.
[[nodiscard]] constexpr bool mayReceiveServerStats(const bool connectionIsEditor) noexcept
{
  return connectionIsEditor;
}

// Exception text is as sensitive as the server log, which a play server withholds since it admits an editor without
// a token.
[[nodiscard]] constexpr bool mayReadScriptFaultText(const bool editMode, const bool connectionIsEditor) noexcept
{
  return editMode && connectionIsEditor;
}

// The least time between two serverStats sends.
inline constexpr auto serverStatsPeriod = std::chrono::milliseconds(250);

// Terrain edit echoes go out at most once per terrain::terrainEchoInterval, and only when something is recorded.
[[nodiscard]] constexpr bool terrainEchoDue(const bool pending,
                                            const std::chrono::steady_clock::duration sinceLastFlush) noexcept
{
  return pending && sinceLastFlush >= terrain::terrainEchoInterval;
}

// A refused remap was already predicted by the sender, chunks and palette alike, and no echo will describe what the
// server kept, so the sender is sent the terrain again, whatever the refusal: the palette snapshot that follows
// would otherwise sit under chunks remapped for another palette. A refused brush is not: a stroke sends many, and the
// sender's request for the final chunks at release repairs its prediction.
[[nodiscard]] constexpr bool terrainEditRefusalNeedsResync(const terrain::TerrainEditKind kind,
                                                           const terrain::TerrainEditRefusal refusal) noexcept
{
  return kind == terrain::TerrainEditKind::remapMaterials && refusal != terrain::TerrainEditRefusal::none;
}

// Hot reload is polled only where fixedUpdate never runs: an edit-mode server whose scene is stopped. A play
// server auto-starts, and a paused scene keeps its started instances.
[[nodiscard]] constexpr bool shouldPollScriptsWhileStopped(const bool editMode, const bool hasScene,
                                                           const SceneStatus status) noexcept
{
  return editMode && hasScene && status == SceneStatus::stopped;
}

// Nobody can see or affect a scene while no one is connected, so by default the server stops ticking it rather
// than burning CPU on a simulation no one observes. --simulate-when-empty keeps a dedicated server's world running.
[[nodiscard]] constexpr bool shouldSimulate(const int connectionCount, const bool simulateWhenEmpty) noexcept
{
  return simulateWhenEmpty || connectionCount > 0;
}

// A loop iteration that ran a step closes its profiling sample; one that did not leaves it open so idle spins fold
// into the next, until the sample is a whole fixed step old.
[[nodiscard]] constexpr bool shouldCloseServerSample(const bool ticked, const double openSeconds,
                                                     const double fixedDt) noexcept
{
  return ticked || openSeconds >= fixedDt;
}

// Whole fixed steps in the time FixedTimestep::advance discarded.
[[nodiscard]] inline int droppedStepCount(const float droppedSeconds, const float fixedDt)
{
  return droppedSeconds >= fixedDt ? static_cast<int>(std::floor(droppedSeconds / fixedDt)) : 0;
}

// The fixed steps of time one loop iteration passed: those it runs and those it dropped, so the stateDelta tick
// keeps pace with real time. carry holds the dropped time short of a whole step.
[[nodiscard]] inline uint64_t clockStepCount(const int steps, const float droppedSeconds, const float fixedDt,
                                             float& carry)
{
  carry += droppedSeconds;
  const int dropped = droppedStepCount(carry, fixedDt);
  carry -= static_cast<float>(dropped) * fixedDt;

  return static_cast<uint64_t>(steps) + static_cast<uint64_t>(dropped);
}

// A dedicated server runs until a shutdown is requested. An exitWhenEmpty (editor/client-spawned) server also
// stops once its last connection drops, but only after the first connect, so it survives the launch -> connect
// window when the count is still 0.
[[nodiscard]] constexpr bool shouldKeepRunning(const bool shutdownRequested, const bool exitWhenEmpty,
                                               const bool hasConnected, const int connectionCount) noexcept
{
  if (shutdownRequested)
  {
    return false;
  }

  return !exitWhenEmpty || !hasConnected || connectionCount > 0;
}

// A half-written component has no delta stream to correct it for most types, so the only way back
// to agreement is a fresh snapshot.
[[nodiscard]] constexpr bool componentEditRefusalNeedsResync(const replication::ComponentEditResult result) noexcept
{
  return result == replication::ComponentEditResult::partiallyApplied;
}

// A refusal the sender could have predicted needs no snapshot: rejected means the authority and the sender agree
// about the scene and the op simply changes nothing, and a malformed edit is a payload problem that resending the
// scene would not fix - and is the one a client can send on demand. The exception is a creating op refused for
// the uuid it chose: the sender gets neither the object nor an error, so it has to notice the missing object
// itself rather than being resynced here.
//
// Everything else means the sender's view disagrees with the authority: an object or component it believes exists
// and does not, a prefab it cannot resolve, an edit that threw part way through. Those are exactly the cases a
// snapshot repairs, and there is no client-initiated resync to fall back on - a structural edit was the only thing
// that rebuilt a drifted view.
[[nodiscard]] constexpr bool sceneEditRefusalNeedsResync(const replication::SceneEditResult result) noexcept
{
  switch (result)
  {
    case replication::SceneEditResult::rejected:
    case replication::SceneEditResult::malformedEdit:
      return false;

    case replication::SceneEditResult::applied:
    case replication::SceneEditResult::unknownObject:
    case replication::SceneEditResult::unknownComponent:
    case replication::SceneEditResult::unknownAsset:
    case replication::SceneEditResult::failed:
      return true;
  }

  return true;
}

// What to report for a refused addAsset: the library's own reasons, or the asset type when it gave none.
[[nodiscard]] inline std::string addAssetRefusalReason(const std::string& type, const RefusalLog& refusals)
{
  return refusals.empty() ? "Refused to add an asset (" + printableText(type) + ")." : refusals.combined();
}

// A missing field is the sender's own fault; every other refusal can come from racing another edit.
[[nodiscard]] constexpr BadMessageSeverity sceneEditRefusalSeverity(const replication::SceneEditResult result) noexcept
{
  return result == replication::SceneEditResult::malformedEdit ? BadMessageSeverity::offense
                                                               : BadMessageSeverity::refusal;
}

[[nodiscard]] constexpr BadMessageSeverity componentEditRefusalSeverity(
  const replication::ComponentEditResult result) noexcept
{
  return result == replication::ComponentEditResult::malformedPayload ? BadMessageSeverity::offense
                                                                      : BadMessageSeverity::refusal;
}

// Only a payload that could not be read is the sender's fault; anything else that throws while a message is handled
// may be the server's own, such as a snapshot it failed to build.
[[nodiscard]] inline BadMessageSeverity exceptionSeverity(const std::exception& exception)
{
  return dynamic_cast<const net::MessageError*>(&exception) ? BadMessageSeverity::offense : BadMessageSeverity::refusal;
}

// Bounds the info lines one connection can cause by repeating a valid request.
class ConnectionLineBudget {
public:
  static constexpr int linesPerConnection = 5;

  [[nodiscard]] bool take(const int32_t connId)
  {
    auto& used = m_used[connId];
    if (used >= linesPerConnection)
    {
      return false;
    }

    ++used;
    return true;
  }

  void forget(const int32_t connId) { m_used.erase(connId); }

private:
  std::unordered_map<int32_t, int> m_used;
};

// Caps what one forward can hand to the network, so a log storm costs bounded work per loop iteration instead of
// one send sized by however much piled up; anything past either cap is picked up on the next iteration (or evicted
// by RemoteLogSink's own capacity first, and counted in the batch's dropped count). The byte cap stays well under
// TransportBackend::MaxMessageBytes (64 MiB) - RemoteLogSink::drain's estimate is rough, and a batch that actually
// hit that ceiling would be refused and lost outright rather than sent short.
inline constexpr std::size_t maxLogEntriesPerBatch = 200;
inline constexpr std::size_t maxLogBatchBytes = 256 * 1024;

// Drains one capped batch and hands it to send as a packed serverLog message; sends nothing when the drain has no
// entries and no evictions to report.
template <typename Send>
void forwardDrainedLog(RemoteLogSink& sink, Send&& send)
{
  const auto drained = sink.drain(maxLogEntriesPerBatch, maxLogBatchBytes);
  if (drained.entries.empty() && drained.dropped == 0)
  {
    return;
  }

  send(net::packServerLog(drained.entries, drained.dropped));
}

// What a scene-control op does. The order the steps run in lives in ServerApp::applySceneControl.
struct SceneControlPlan
{
  bool startScene = false;
  bool pauseScene = false;
  bool resetScene = false;
  bool startScripts = false;
  bool stopScripts = false;
  bool resetCollisions = false;
  // Start from stopped keeps the terrain chunk maps; a reset puts back what play changed.
  bool captureTerrain = false;
  bool restoreTerrain = false;

  [[nodiscard]] constexpr bool operator==(const SceneControlPlan&) const noexcept = default;
};

// Scripts and contact history are only touched on a real transition: a resume from pause keeps the live
// instances, and pausing or stopping a stopped scene does nothing. loadScene is handled before this is consulted.
[[nodiscard]] constexpr SceneControlPlan planSceneControl(const net::SceneControlOp op, const bool wasStopped) noexcept
{
  SceneControlPlan plan;

  switch (op)
  {
    case net::SceneControlOp::start:
      plan.startScene = true;
      plan.startScripts = wasStopped;
      plan.resetCollisions = wasStopped;
      plan.captureTerrain = wasStopped;
      break;

    case net::SceneControlOp::pause:
      plan.pauseScene = !wasStopped;
      break;

    case net::SceneControlOp::stop:
      plan.stopScripts = !wasStopped;
      plan.resetScene = !wasStopped;
      plan.resetCollisions = !wasStopped;
      plan.restoreTerrain = !wasStopped;
      break;

    case net::SceneControlOp::loadScene:
      break;
  }

  return plan;
}

// Switching scenes resets the outgoing scene the way Stop does, unless it was already stopped.
[[nodiscard]] constexpr bool restoreTerrainOnSceneSwitch(const bool wasStopped) noexcept
{
  return !wasStopped;
}

// The tick scripts see. Event handlers run while paused, and the time paused must not count as played.
[[nodiscard]] constexpr uint64_t scriptTickFor(const SceneStatus status, const std::optional<uint64_t> pausedAt,
                                               const uint64_t tick) noexcept
{
  return status == SceneStatus::paused ? pausedAt.value_or(tick) : tick;
}

// The scene Stop goes back to: the one Play was pressed in, when a script has since left it and it still exists.
[[nodiscard]] inline std::shared_ptr<SceneAsset> sceneToReturnTo(const SceneManager& scenes,
                                                                 const std::optional<uuids::uuid>& played)
{
  const auto current = scenes.getCurrentScene();
  if (!played || (current && current->getUUID() == *played))
  {
    return nullptr;
  }

  return scenes.getScene(*played);
}

// What the server does with a join. A connection joins once; answering a repeat would rebuild and resend the
// whole project on the tick thread, so a repeat is dropped and logged once per connection.
struct JoinPlan
{
  bool answer = false;
  bool warnRepeat = false;

  [[nodiscard]] constexpr bool operator==(const JoinPlan&) const noexcept = default;
};

[[nodiscard]] constexpr JoinPlan planJoin(const bool alreadyJoined, const bool repeatWarned) noexcept
{
  if (!alreadyJoined)
  {
    return {true, false};
  }

  return {false, !repeatWarned};
}

// An edit server with no token would authorize any connection that claims the editor role, so one without a
// token gets a generated one, unless it was explicitly launched open for development.
[[nodiscard]] inline bool needsGeneratedEditToken(const bool editMode, const bool openEdit, const std::string& token)
{
  return editMode && !openEdit && token.empty();
}

// An open edit server is only actually open when no token was given with it.
[[nodiscard]] inline bool needsOpenEditWarning(const bool openEdit, const std::string& token)
{
  return openEdit && token.empty();
}

// --control-stdin reads the token from the parent, so a --token beside it would be silently replaced.
[[nodiscard]] inline bool hasTwoTokenSources(const bool controlStdin, const std::string& token)
{
  return controlStdin && !token.empty();
}

// Script classes are timed only while something reads the times: the stats line or a subscribed editor.
[[nodiscard]] inline bool shouldTimeScripts(const int statsIntervalSeconds, const bool hasStatsSubscribers)
{
  return statsIntervalSeconds > 0 || hasStatsSubscribers;
}

// A port for a message; 0 means the OS picks one, which is reported once the server is listening.
[[nodiscard]] inline std::string describePort(const int port)
{
  return port == 0 ? "chosen by the OS and logged at startup" : std::to_string(port);
}

// Contains the secret, so it is for the console only and never for Log.
[[nodiscard]] inline std::string generatedTokenAnnouncement(const std::string& token, const int port)
{
  return "Generated edit token " + token + ". Attach an editor with --host <host> --port <" + describePort(port) +
         "> --token " + token + ".";
}

// One tick's network drain. The dropped connections are taken before the inbox is drained and handled after it, so
// every message a connection sent before its disconnect was queued is handled while that connection still exists;
// a disconnect queued during the drain waits for the next tick, after that tick's drain. Handling it first would
// let a late join or input bind a player slot to a connection id that is already gone and never freed.
template <typename Message, typename TakeDisconnected, typename Poll, typename OnMessage, typename OnDisconnect>
void drainInboxThenDisconnects(TakeDisconnected&& takeDisconnected, Poll&& poll, OnMessage&& onMessage,
                               OnDisconnect&& onDisconnect)
{
  const auto disconnected = takeDisconnected();

  Message message;
  int32_t senderId = 0;
  while (poll(message, senderId))
  {
    onMessage(message, senderId);
  }

  for (const auto connId : disconnected)
  {
    onDisconnect(connId);
  }
}

#endif //SERVERPOLICY_H
