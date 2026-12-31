#ifndef CLIENTAPP_H
#define CLIENTAPP_H

#include <GraphicsQualitySettings.h>
#include <VulkanEngine/components/window/Window.h>
#include <CursorLock.h>
#include <HiddenSceneWalks.h>
#include <DriftDetector.h>
#include <Lane.h>
#include <Protocol.h>
#include <RendererTimings.h>
#include <Replication.h>
#include <SceneLoading.h>
#include <ScriptFaultView.h>
#include <StatsOverlay.h>
#include <TrafficRates.h>
#include <ObjectIds.h>
#include <TransformInterpolator.h>
#include <scenes/SceneManager.h>
#include <terrain/TerrainBinding.h>
#include <terrain/TerrainViewSync.h>
#include <cstdint>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <uuid.h>

namespace vke {
  class View;
  class VulkanEngine;
}

class AudioPlayback;
class ManagedHost;
class ComponentRegistry;
class AssetRegistry;
class SceneManager;
namespace terrain {
  class TerrainStore;
}
class ProjectPacker;
class GpuAssetCache;
class RenderSystem;
class SettingsStore;

namespace input {
  class CursorGrab;
  class KeyEventRecorder;
}

namespace net {
  class NetClient;
  class ServerProcess;
  class ServerConnector;
  class Message;
}

// The lightweight view. It renders + sends input; it never links ECS3DSim/ECS3DScripting. It holds a
// replicated scene it applies Snapshot/StateDelta into.
class ClientApp {
public:
  struct ConnectOptions {
    std::string host = "127.0.0.1";
    int port = net::defaultPort;
    // Whether --port was given. A spawned local server otherwise takes an OS-assigned port and reports it back.
    bool explicitPort = false;
    bool launchLocalServer = false;
    bool showServerConsole = false;  // whether the spawned local server gets its own console window
    std::string project;
    bool showStats = false;  // start with the F3 stats overlay in its compact mode
    bool windowed = false;  // start windowed whatever the remembered fullscreen preference says
    std::optional<bool> vsync;  // overrides the remembered vsync preference for this launch only
    std::optional<int> maxFps;  // overrides the remembered frame rate cap for this launch only; 0 = unlimited
  };

  explicit ClientApp(ConnectOptions options);

  ~ClientApp();

  [[nodiscard]] bool isActive() const;

  void run();

private:
  ConnectOptions m_options;

  std::shared_ptr<ManagedHost> m_host;
  std::unique_ptr<net::ServerProcess> m_serverProcess;
  std::shared_ptr<net::NetClient> m_netClient;
  // Declared after the process and client its thread reaches, so it is destroyed first.
  std::unique_ptr<net::ServerConnector> m_connector;
  // The file the spawned server writes its bound port to; empty when it listens on m_options.port.
  std::filesystem::path m_portFile;
  // Set once the server is connected and joined; nothing is received or sent for it before that.
  bool m_joined = false;

  std::shared_ptr<ComponentRegistry> m_componentRegistry;
  std::shared_ptr<AssetRegistry> m_assetRegistry;
  std::shared_ptr<terrain::TerrainStore> m_terrainStore;
  std::shared_ptr<terrain::TerrainBinder> m_terrainBinder;
  terrain::TerrainViewSync m_terrainSync;
  std::shared_ptr<SceneManager> m_sceneManager;
  std::shared_ptr<ProjectPacker> m_projectPacker;

  std::unique_ptr<SettingsStore> m_settings;
  // The editor's graphics quality preferences, as of this start.
  graphicsQualitySettings::GraphicsQuality m_graphicsQuality;

  std::shared_ptr<vke::VulkanEngine> m_renderer;
  std::unique_ptr<input::KeyEventRecorder> m_keyEventRecorder;
  // After the renderer: destroying it releases the cursor through the window.
  std::unique_ptr<input::CursorGrab> m_cursorGrab;
  input::CursorLock m_cursorLock;
  // What the server last said a script wants.
  bool m_cursorWanted = false;
  std::shared_ptr<vke::View> m_sceneView;
  std::shared_ptr<GpuAssetCache> m_assetCache;
  std::shared_ptr<RenderSystem> m_renderSystem;
  std::unique_ptr<AudioPlayback> m_audio;
  vke::EventListener<vke::WindowStateEvent> m_windowStateListener;

  profile::Lane m_profileLane{"client", 4096};
  RendererTimings m_rendererTimings{4096};

  // F2 shows and hides the volume sliders.
  bool m_showSoundControls = false;

  StatsOverlayMode m_statsMode = StatsOverlayMode::off;
  statsOverlay::StateUpdateGap m_stateUpdateGap;
  uint8_t m_stateIntervalCounter = 0;
  net::TrafficRateMeter m_inboundRates;
  // Draws the replicated transforms slightly in the past. mutable: fed from the const message-apply path.
  mutable TransformInterpolator m_interpolator{steadyClockSeconds};
  // The ids stateDelta names objects by; forgotten with the connection.
  ViewObjectIds m_objectIds;
  std::size_t m_lastSnapshotBytes = 0;

  // Only resend input when it changes, so a second view (e.g. the editor) that isn't focused doesn't
  // clobber this one's keys on the shared server-side InputState every frame.
  std::vector<int> m_lastInputKeys;
  bool m_lastInputFocused = false;
  uint8_t m_lastButtons = 0;
  float m_lastMouseX = 0.0f;
  float m_lastMouseY = 0.0f;
  replication::InputView m_lastView;
  bool m_inputSent = false;

  // A per-session random tag sent in join; the server echoes it back in a playerSlot message so this
  // client can pick out its own slot assignment from the broadcast.
  uint64_t m_joinNonce = 0;
  // The player slot the server bound this client to (-1 until the playerSlot message arrives). Drives
  // which object's Camera the client renders through. mutable: set from the const message-apply path.
  mutable int32_t m_playerSlot = -1;

  // Asks for a snapshot when the server's project checksums stop matching this view's.
  DriftDetector m_driftDetector;

  // The server's play state, which decides whether particle effects draw.
  SceneStatus m_sceneStatus = SceneStatus::stopped;

  ScriptFaultView m_scriptFaults;

  // Covers the scene from a join or a new project until the ground around the player shows.
  LoadingGate m_loading{steadyClockSeconds};
  HiddenSceneWalks m_hiddenWalks;

  // Sound stops with the connection, while the last view stays on screen.
  bool m_connectionLost = false;

  // Set once a connection problem needs the user's attention (lost connection, failed to connect, a
  // malformed message) and shown on screen until the user closes it. Empty means nothing to show.
  std::string m_connectionNotice;

  void createRenderer();

  void logFramePacing(bool vsyncRequested) const;

  void toggleFullscreen();

  // False when there is no server to connect to; m_connectionNotice says why.
  [[nodiscard]] bool launchServer();
  void connectToServer();
  // Joins once the connector has connected, or reports why it did not.
  void pollConnector();
  void joinServer();
  // Stops the spawned server and removes its port file. The connector must be gone first.
  void stopSpawnedServer();

  void displayConnecting();

  void updateCursorLock();

  void sendInput();

  void displayConnectionNotice();

  void displaySoundControls();

  // A line at the bottom left while a script is stopped by an error.
  void displayScriptFaults() const;

  void displayStatsOverlay();

  // The Detailed mode's chart, renderer timings, state-update interval, inbound types and last snapshot size.
  void displayDetailedStats();

  void variableUpdate();
  void applyScenePostProcessing() const;

  // Covers the view and lets go of whatever input the server still holds for it.
  void beginLoading();

  void releaseInput();

  // Lifts the loading screen once the frame's submission shows the scene, and draws it until then.
  void updateLoading();

  void displayLoading(const AssetLoadStatus& assets) const;

  // Plays the scene's sounds as of the frame about to render.
  void updateAudio() const;

  void applyMessage(const net::Message& message);

  // The sceneEdit, asset and script-driven object messages, split out of applyMessage().
  void applyStructureMessage(const net::Message& message);

  void handleSnapshot(const net::Message& message);

  void handleTerrainChunks(const net::Message& message);

  void handleStateDelta(const net::Message& message) const;

  void handleEditComponent(const net::Message& message) const;

  void handleSceneEdit(const net::Message& message) const;

  void handleAssetChange(const net::Message& message) const;

  void handleObjectSpawned(const net::Message& message) const;

  void handleObjectDestroyed(const net::Message& message) const;

  void handleObjectComponentsChanged(const net::Message& message) const;

  void handlePlayerSlot(const net::Message& message) const;

  void handleSceneStatus(const net::Message& message);

  void handleProjectChecksum(const net::Message& message);

  // The object this client should render through: the one carrying a PlayerController for this client's
  // player slot and a Camera. nullopt when the slot is still unknown or no such camera exists - the
  // caller then falls back to the scene's first active camera / free-fly (RenderSystem::updateCamera).
  [[nodiscard]] std::optional<uuids::uuid> resolvePlayerCamera() const;
};



#endif //CLIENTAPP_H
