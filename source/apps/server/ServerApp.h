#ifndef SERVERAPP_H
#define SERVERAPP_H

#include <Protocol.h>
#include <ChecksumSchedule.h>
#include <CursorLockReplication.h>
#include <ServerTransport.h>
#include <PlayerSlots.h>
#include <edits/HistoryWire.h>
#include <Lane.h>
#include <PhysicsSystem.h>
#include <AnimationSystem.h>
#include <PlayerLimits.h>
#include <SnapshotLog.h>
#include <StateDeltaStream.h>
#include <objects/ConstantMotionRunner.h>
#include "BadMessageLimiter.h"
#include "ServerPolicy.h"
#include "ResyncThrottle.h"
#include "ScenePreviewRequests.h"
#include "ScriptFaultFeed.h"
#include "ServerStatsFeed.h"
#include "StatsSummary.h"
#include <StatsSubscriptions.h>
#include <terrain/TerrainBinding.h>
#include <terrain/TerrainEditEcho.h>
#include <terrain/TerrainPaletteAnswer.h>
#include <terrain/TerrainPlaySnapshot.h>
#include <terrain/TerrainStreamer.h>
#include <terrain/TerrainUploadOwners.h>
#include <nlohmann/json_fwd.hpp>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <uuid.h>

class ManagedHost;
class RefusalLog;
class ComponentRegistry;
class AssetRegistry;
class SceneManager;
namespace terrain {
  class TerrainStore;
  struct TerrainChunksPayload;
  struct TerrainEditPayload;
}
class ProjectSerializer;
class ProjectPacker;
class CollisionSystem;
class PhysicsMaterialTable;
class ParticleLifetimeSystem;
class ScriptSystem;
class ScriptTimes;
class ObjectManager;
class SceneAsset;
class RemoteLogSink;

namespace replication {
  struct PlannedEdit;
}

namespace net {
  class NetServer;
  class Message;
}

// The authoritative server. It owns the simulation and is the only thing that links ECS3DSim + ECS3DScripting.
class ServerApp final {
public:
  struct LaunchOptions {
    std::string project;
    int port = net::defaultPort;
    // The IP literal to listen on; empty means every interface.
    std::string bindAddress;
    // When set, the bound port is written here once the server is listening, for a parent that launched it with --port 0.
    std::string portFile;
    bool editMode = false;
    // When set (an editor/client-spawned local server), the server exits once its last connection drops
    // instead of running until killed like a dedicated server.
    bool exitWhenEmpty = false;
    std::string authToken;
    // Development only: an --edit server that admits any editor without a token.
    bool openEdit = false;
    // Keep ticking the scene with no one connected, instead of pausing until the next join.
    bool simulateWhenEmpty = false;
    // Seconds between stats lines in the log; 0 turns them off.
    int statsIntervalSeconds = 10;
    net::PlayerLimits playerLimits;
    // Seconds a client may send nothing before it is dropped; 0 never drops one.
    int clientTimeoutSeconds = 20;
    net::ConnectionCaps connectionCaps;
    // Compile the scripts without optimization, for a debugger.
    bool debugScripts = false;
  };

  explicit ServerApp(LaunchOptions options);

  ~ServerApp();

  [[nodiscard]] bool isActive() const;

  void run();

  // The folder that owns the project's assets and scripts; empty for a legacy file or the built-in sample.
  [[nodiscard]] const std::filesystem::path& projectRoot() const { return m_projectRoot; }

private:
  // Builds m_scriptSystem from the built-in scripts and the scripts folder of m_projectRoot.
  void buildScriptSystem();

  LaunchOptions m_options;

  std::filesystem::path m_projectRoot;

  std::shared_ptr<ManagedHost> m_host;
  std::shared_ptr<net::NetServer> m_netServer;

  std::shared_ptr<ComponentRegistry> m_componentRegistry;
  std::shared_ptr<AssetRegistry> m_assetRegistry;
  std::shared_ptr<terrain::TerrainStore> m_terrainStore;
  std::shared_ptr<terrain::TerrainBinder> m_terrainBinder;

  // The terrain chunks each joined connection is still being sent, pumped once per run() iteration.
  terrain::TerrainStreamer m_terrainStreamer;
  // The chunks terrain edits changed since the last flush, and the full chunks views asked for.
  terrain::TerrainEditEcho m_terrainEcho;
  // The chunk maps from when the scene last started, so Stop can put back what play changed.
  terrain::TerrainPlaySnapshot m_terrainPlaySnapshot;
  std::shared_ptr<SceneManager> m_sceneManager;
  std::shared_ptr<ProjectSerializer> m_projectSerializer;
  std::shared_ptr<ProjectPacker> m_projectPacker;

  std::shared_ptr<CollisionSystem> m_collisionSystem;
  std::shared_ptr<PhysicsMaterialTable> m_physicsMaterials;
  std::shared_ptr<ParticleLifetimeSystem> m_particleLifetimeSystem;
  std::shared_ptr<ScriptSystem> m_scriptSystem;
  // Held here so the totals the stats cursors track survive a rebuilt script system.
  std::shared_ptr<ScriptTimes> m_scriptTimes;

  // Registered with Log so the server's own log (including script output, which already reaches Log via
  // LogBindings) can be forwarded to editor connections - the local console window some launches show is
  // separate from this and keeps working either way. Null on a non-edit server. See forwardLogToEditors.
  std::shared_ptr<RemoteLogSink> m_remoteLogSink;

  StateDeltaStream m_stateDeltaStream;
  // Written by the const fixed step.
  mutable ConstantMotionRunner m_constantMotion;
  mutable AnimationSystem m_animationSystem;
  uint64_t m_simulationTick = 0;
  float m_clockCarry = 0.0f;

  profile::Lane m_lane;
  StatsCounters m_counters;
  StatsCursor m_statsCursor;
  mutable net::SnapshotLog m_snapshotLog;
  std::chrono::steady_clock::time_point m_sampleOpenedAt;
  std::chrono::steady_clock::time_point m_lastStatsTime;
  bool m_statsIdle = false;
  net::StatsSubscriptions m_statsSubscriptions;
  ConnectionLineBudget m_infoLines;
  StatsFeedCursor m_statsFeedCursor;
  bool m_statsFeedFailing = false;
  std::chrono::steady_clock::time_point m_lastStatsFeedTime;

  std::chrono::steady_clock::time_point m_lastTerrainPumpTime;
  // A failing pump logs once, then one summary line per period, until a pump succeeds.
  bool m_terrainPumpFailing = false;
  size_t m_terrainPumpFailures = 0;
  std::string m_lastTerrainPumpError;
  std::chrono::steady_clock::time_point m_lastTerrainFailureLog;

  std::chrono::steady_clock::time_point m_lastTerrainEchoTime;
  // A failing echo flush logs at most once per period; the count is of the failures since that line.
  std::chrono::steady_clock::time_point m_lastTerrainEchoFailureLog;
  size_t m_terrainEchoFailures = 0;
  // A stale-palette brush refusal is logged once per stroke.
  std::optional<std::pair<int32_t, uint64_t>> m_lastPaletteRefusalStroke;

  std::chrono::steady_clock::time_point m_previousTime;
  const float m_fixedUpdateDt = PhysicsSystem::referenceStep;
  float m_timeAccumulator = 0.0f;

  // Whether the last run() iteration ticked the scene, so the pause and resume are each logged once.
  bool m_simulating = true;

  // For an exitWhenEmpty server: set once the first client has connected, so isActive() only starts
  // applying the "no connections left" exit check after the spawning app has actually connected (and
  // doesn't exit during the launch -> connect window when the count is still 0).
  bool m_hasConnected = false;

  // Player<->connection binding: each connection is bound to a player slot (0, 1, ...) on join, may move
  // to another free one with possessSlot, and releases it on disconnect. inputState from a connection is
  // written into its slot; a script reads its own player's input by resolving its object's
  // PlayerController.playerSlot to that slot. Touched only on the tick thread (join / possessSlot /
  // inputState / disconnect all run there), so no locking is needed.
  PlayerSlotTable m_playerSlots;

  CursorLockRoster m_cursorLocks;

  // The nonce each connection's join carried, so a slot change can be answered with a playerSlot.
  std::unordered_map<int32_t, uint64_t> m_joinNonces;

  // Connections refused a slot because every one is held, so the refusal logs once per connection rather
  // than on every input message.
  std::unordered_set<int32_t> m_slotlessConnections;

  // Connections whose join has been answered; a later join from one is ignored.
  std::unordered_set<int32_t> m_joinedConnections;

  // Connections whose repeat join has been logged, so a looping client is reported once rather than per message.
  std::unordered_set<int32_t> m_repeatJoinWarned;

  // Armed by each applied edit, which only an edit-mode server accepts, so a play server sends no checksum.
  ChecksumSchedule m_checksumSchedule;
  SnapshotRequestLimiter m_snapshotRequests;

  // Bind connId to the lowest free player slot (idempotent - returns the existing slot if already bound).
  // Empty when every slot is held.
  std::optional<int32_t> assignPlayerSlot(int32_t connId);

  void handlePossessSlot(const net::Message& message, int32_t senderId);

  void sendPlayerSlot(int32_t connId);

  BadMessageLimiter m_badMessages;
  ResyncThrottle m_resyncThrottle;

  // The only way a client message is refused in the log; disconnects a connection that keeps sending bad ones.
  void reportBadMessage(int32_t connId, const std::string& reason, BadMessageSeverity severity);

  // Reports what a library call refused while handling this connection's message, if anything.
  void reportRefusals(int32_t connId, const RefusalLog& refusals);

  static void logBadMessageLines(const std::vector<std::string>& lines);

  // The snapshot that repairs a view after a refused edit, held back while ResyncThrottle says so.
  void resyncRefusedEdit(net::SnapshotReason reason);

  // Sends the recorded terrain chunks now, then the snapshot.
  void flushEchoAndSnapshot(net::SnapshotReason reason);

  // Release a dropped connection's slot and clear its input.
  void handleDisconnect(int32_t connId);

  // Handle every queued client message and release the slots of dropped connections.
  void drainNetwork();

  // Logs the stats line (or the idle notice once per idle streak) when the interval has passed.
  void logStatsIfDue(std::chrono::steady_clock::time_point now);

  // Sends serverStats to the subscribed editors when serverStatsPeriod has passed.
  void sendServerStatsIfDue(std::chrono::steady_clock::time_point now);

  // The serverStats flags this server reports: debug build, edit mode and scene running.
  [[nodiscard]] uint8_t serverStatsFlags() const;

  void handleStatsSubscribe(const net::Message& message, int32_t senderId);

  void fixedUpdate(float dt, uint64_t tick) const;

  void updateScripts(SceneAsset& scene, float dt) const;

  // Writes this tick's constant motion and animation state, ahead of the scripts that read them.
  void stepMotion(ObjectManager& objectManager, float dt, uint64_t tick) const;

  void stepParticleLifetimes(ObjectManager& objectManager, float dt) const;

  // Queues Animator states the server rewrote, to replicate with the tick's other component edits.
  static void recordAnimators(const AnimationSystem::Changed& changed);

  // Gives the bindings their tick: the one passed, or while paused the one the pause began.
  void setScriptTick(uint64_t tick) const;

  // Starts, pauses or resumes the ConstantMotion and animation clocks with the scene.
  void controlMotion(const SceneControlPlan& plan, bool wasStopped, const ObjectManager& objectManager);

  // Feed this tick's collision enter/stay/exit pairs (from CollisionSystem) into the scripts. Bridges
  // sim and scripting at the app level so neither library depends on the other.
  void dispatchCollisionEvents(ObjectManager& objectManager) const;

  void dispatchAnimationEvents(ObjectManager& objectManager) const;

  // Runs after the loop exits: stops live scripts and flushes the log to editors before the sockets close.
  void shutDown();

  void reportBoundPort() const;
  void loadStartupProject();

  void startLoadedScene();

  // senderId is the stable connection id of the message's origin (from NetServer::poll), so per-client
  // messages like inputState land in the right slot.
  void handleClientMessage(const net::Message& message, int32_t senderId);

  // A non-edit server is read-only, and on an edit-mode server only the authorized editor connection may
  // send mutations.
  [[nodiscard]] bool isMessageAuthorized(const net::Message& message, int32_t senderId) const;

  void handleEditorMessage(const net::Message& message, int32_t senderId);

  // Handles the edit a historyStep wraps, and answers historyRefused to the sender when it is refused.
  void handleHistoryStep(const net::Message& message, int32_t senderId);

  // Of the edit being handled; only handleHistoryStep reads it.
  edits::EditVerdict m_editVerdict;

  void handleJoin(const net::Message& message, int32_t senderId);

  // A view whose checksum mismatched asks for the project again; only that connection is sent it.
  void handleSnapshotRequest(int32_t senderId);

  void noteProjectEdit();

  void sendProjectChecksumIfDue(std::chrono::steady_clock::time_point now);

  // The snapshot and the scene status, to connId alone.
  void sendSnapshotTo(int32_t connId, net::SnapshotReason reason);

  void handleEditComponent(const net::Message& message, int32_t senderId);

  void handleSceneEdit(const net::Message& message, int32_t senderId);

  // Sends every view what an applied sceneEdit did: the edit, the objects it created, or a snapshot.
  void broadcastAppliedEdit(SceneAsset& scene, const replication::PlannedEdit& plan);

  // False when the created objects cannot be sent, so the caller re-snapshots.
  [[nodiscard]] bool broadcastCreatedObjects(SceneAsset& scene, const nlohmann::json& edit) const;

  // Sends an applied edit for every view to replay, then the field values of any script it added.
  void broadcastReplayedEdit(SceneAsset& scene, const nlohmann::json& edit) const;

  // Hands a just-applied setSceneScriptFields edit to the running instance; any other edit does nothing.
  void pushSceneScriptFields(const SceneAsset& scene, const nlohmann::json& edit, RefusalLog& refusals) const;

  void handleLoadProject(const net::Message& message, int32_t senderId);

  // The editor's project root changed without a load (Save As): scripts compile from it at once when the scene is
  // stopped, else once it stops.
  void handleProjectRoot(const net::Message& message, int32_t senderId);

  // Drops a root the policy refuses, with the warnings; rootPresent says whether the message carried one at all.
  void acceptScriptRoot(std::optional<std::filesystem::path>& root, bool rootPresent, int32_t senderId);

  // Sets m_projectRoot, rebuilds the script system from it and warms it up; forWhat names the cause in a failure.
  void rebuildScriptsFromRoot(const std::filesystem::path& root, const std::string& forWhat);

  // Detaches the live scripts, rebuilds from root and snapshots so the editor sees the new classes.
  void applyScriptRoot(const std::filesystem::path& root);

  // Applies m_pendingScriptRoot once the scene is stopped.
  void applyPendingScriptRoot();

  std::optional<std::filesystem::path> m_pendingScriptRoot;

  // Empties the terrain volumes, expects the loaded project's chunk counts and restarts the streams; logs a failure.
  void resetTerrainForLoadedProject();
  // Puts back the chunks play changed and resends them to every connection; logs the count.
  void restoreTerrainAfterStop();

  // A connection that owed terrain uploads left before they arrived: nothing will fill those expectations, so they
  // are dropped rather than holding Play for every editor. Other connections' expectations stay.
  void dropTerrainUploadFrom(int32_t connId);

  // The store now holds a terrain an addAsset created: its streams start over and the sender owes the upload.
  void onTerrainCreated(const terrain::TerrainDescription& description, int32_t senderId);

  // Who owes the upload of each terrain with a pending expectation.
  terrain::TerrainUploadOwners m_terrainUploadOwners;

  // The editor's terrain chunks for a terrain a loadProject said to expect: sets them and sends them on to every view.
  // Chunks that are all hash-only are instead the editor's request for those chunks in full.
  void handleTerrainUpload(const net::Message& message, int32_t senderId);
  void handleTerrainChunkRequest(const terrain::TerrainChunksPayload& payload, int32_t senderId);

  // Applies an editor's terrain edit between ticks and records the changed chunks for the next echo flush.
  void handleTerrainEdit(const net::Message& message, int32_t senderId);

  // Sends the recorded chunks to the joined connections once terrainEchoInterval has passed since the last flush, or
  // now with force.
  void flushTerrainEcho(std::chrono::steady_clock::time_point now, bool force = false);

  // A refused edit the sender predicted (terrainEditRefusalNeedsResync): the chunks restampRefusedRemap names in full
  // to the sender, then a snapshot for the palette.
  void resyncTerrainView(const terrain::TerrainEditPayload& edit, int32_t senderId);

  // The streams' focus for a restart that has no one connection to look through: the terrain's origin.
  [[nodiscard]] static terrain::TerrainStreamer::FocusFor terrainOriginFocus();

  void finishProjectLoad();

  // Whether the current scene is running, the only state in which a fixed step does any work.
  [[nodiscard]] bool sceneRunning() const;

  // Scripts are live from the scene's start until its stop, paused included.
  [[nodiscard]] bool scriptsLive() const;

  void logSimulationChange(bool simulating);

  // Starts the scene's scripts, then tells its scene scripts about every player already bound.
  void startSceneScripts(SceneAsset& scene) const;

  // Drops what script code buffered for replication, for a stop where the objects it names are replaced. The
  // cursor-lock wishes of objects in carried stay.
  static void discardScriptBuffers(const std::unordered_set<uuids::uuid>& carried = {});

  // The streamer's focus callback for a connection: the point in a terrain's sample space its stream starts from, which
  // is its player's position in the current scene, else the world origin.
  [[nodiscard]] terrain::TerrainStreamer::FocusFor terrainFocusFor(int32_t connId) const;

  // Pumps the streams when a fixed timestep of wall time has passed since the last pump, so a connection gets its
  // budget per tick however fast the loop spins.
  void pumpTerrainStreams(std::chrono::steady_clock::time_point now);

  void notifyPlayerJoined(int32_t slot) const;

  void notifyPlayerLeft(int32_t slot) const;

  // One event per uuid to the current scene's scene scripts, spawned before destroyed. The caller flushes
  // what a handler spawned or destroyed.
  void notifyObjectEvents(const std::vector<uuids::uuid>& spawned, const std::vector<uuids::uuid>& destroyed) const;

  void startScriptsLogged(SceneAsset& scene) const;

  void stopScriptsLogged(SceneAsset& scene, const std::vector<uuids::uuid>& carriedRoots = {}) const;

  void handleAddAsset(const net::Message& message, int32_t senderId);
  // Tells the editor that sent a terrain palette edit whether it was accepted; nothing for any other edit.
  void sendPaletteAnswer(int32_t connId, const std::optional<terrain::PaletteAnswer>& answer) const;

  void handleRenameAsset(const net::Message& message, int32_t senderId);

  void handleSetModelSkeleton(const net::Message& message, int32_t senderId);

  void handleRemoveAsset(const net::Message& message, int32_t senderId);

  void handleInputState(const net::Message& message, int32_t senderId);

  void handleSceneControl(const net::Message& message, int32_t senderId);

  void applySceneControl(net::SceneControlOp op, SceneAsset& scene, bool wasStopped);

  // False when the uuid names no scene.
  [[nodiscard]] bool loadScene(const std::string& sceneUUID);

  // Makes scene the current, stopped one once the outgoing scripts have stopped.
  void switchCurrentScene(const std::shared_ptr<SceneAsset>& scene, bool wasStopped);

  // Makes the scene change a script asked for, unless the scene is not running.
  void changeSceneIfRequested();

  void changeScene(const std::shared_ptr<SceneAsset>& target, const std::vector<uuids::uuid>& carriedRoots);

  void resumeAfterFailedSceneChange();

  // After a Stop, goes back to the scene Play was pressed in.
  void returnToPlayedScene();

  std::optional<uuids::uuid> m_playedScene;

  // Drains m_remoteLogSink (capped, so one storm-sized batch cannot dominate a send) and forwards what
  // comes out to editor connections as a serverLog message. Called once per run() loop iteration rather
  // than once per fixed tick, so a log line still gets out while the scene is stopped/paused. Does nothing
  // on a non-edit server, which has no m_remoteLogSink.
  void forwardLogToEditors() const;

  void handlePreviewSceneScript(const net::Message& message, int32_t senderId);

  // Runs the previews that are due and sends each to its connection.
  void sendDuePreviews(std::chrono::steady_clock::time_point now);

  void sendPreview(int32_t connId, const ScenePreviewRequest& request);

  // Tells every connection holding a preview that it ended: on a Play, a scene switch and a project load.
  void endScenePreviews();

  ScenePreviewRequests m_previewRequests;

  ScriptFaultFeed m_scriptFaultFeed;

  // Sends the joined connections the stopped scripts when the list has changed.
  void sendScriptFaults();

  // The same to one connection that has just joined.
  void greetWithScriptFaults(int32_t connId) const;

  // Hot reload for an edit-mode scene that is stopped, where fixedUpdate never runs: compiles a new or
  // changed script so its fields reach the editor before Play, and re-snapshots when the reload replaced
  // the scripts. Paused scenes are left alone.
  void pollScriptChangesWhileStopped(float dt);

  void broadcastSnapshot(net::SnapshotReason reason);

  // Every segment views should hold, for connections whose snapshot dropped theirs. Sent with the tick that
  // snapshot's poses are of.
  void sendMotionSegments(const std::vector<int32_t>& connections);

  // Sends an applied asset edit to every view, or a snapshot when there is no message for it.
  void broadcastAssetChange(const std::optional<net::Message>& change);

  // True when reconciling the Script records with the compiled classes changed the registry.
  [[nodiscard]] bool syncScriptAssets() const;

  // Attaches the scene's scripts (detaching the removed ones) and reads their field values into the data.
  // A script bridge failure is logged, not thrown.
  void syncScripts(SceneAsset& scene) const;

  // The full project state as a snapshot message, after refreshing the script fields and script class assets
  // it carries. Reconciles the terrain store with the asset registry first and restarts the join streams of every
  // terrain whose volume that replaced.
  [[nodiscard]] net::Message buildSnapshot(uint32_t& buildMicros);

  // Answers a join: the edit status (so an editor can show a read-only cue and disable its editing UI), the
  // snapshot and the scene status, to connId alone.
  void sendJoinReply(int32_t connId);

  void broadcastSceneStatus() const;

  void broadcastStateDelta();

  // Sends the clips to preload to the given connections.
  void sendPreloads(const std::vector<uuids::uuid>& clips, const std::vector<int32_t>& connections) const;

  // Sends the sounds scripts asked for since the last call to the joined connections.
  void broadcastSounds() const;

  // Tells each joined connection whose cursor wish changed, by its script or by the slot it holds.
  void sendCursorLocks();

  // Drain the spawn/destroy a script requested this tick (buffered on BindingContext): broadcast an
  // objectSpawned/objectDestroyed per change, then actually delete the marked objects. Runs after the
  // tick's scripts, before the state delta.
  void broadcastStructuralChanges() const;
};



#endif //SERVERAPP_H
