#ifndef EDITORAPP_H
#define EDITORAPP_H

#include <VulkanEngine/components/window/Window.h>
#include <CursorLock.h>
#include <Lane.h>
#include <ProfilerServerLane.h>
#include <RendererTimings.h>
#include <RemoteStats.h>
#include <Protocol.h>
#include <TrafficRates.h>
#include <ObjectIds.h>
#include <TransformInterpolator.h>
#include <Replication.h>
#include <ScriptFaultView.h>
#include <edits/EditHistory.h>
#include <edits/HistoryScope.h>
#include <edits/PlaySessionHistory.h>
#include <edits/RigEdits.h>
#include <edits/TerrainRestore.h>
#include <UndoRequestGate.h>
#include <ProjectIdentityCheck.h>
#include <ProjectLoadTracker.h>
#include <PreviewView.h>
#include <ParticleBridge.h>
#include <ParticlePreviewControls.h>
#include <AnimationAssetDetails.h>
#include <AnimatorPreview.h>
#include <ScenePreviewBoxLayout.h>
#include <ScenePreviewControl.h>
#include <PlayControls.h>
#include <SceneControlRequest.h>
#include <Selection.h>
#include <TerrainCreateFlow.h>
#include <DefaultDockLayout.h>
#include <DriftDetector.h>
#include <DockLayoutFit.h>
#include <EditorTitleBarLayout.h>
#include <EditorConnectionState.h>
#include <TerrainBrushSession.h>
#include <TerrainMaterialPrompts.h>
#include <TerrainPaletteEditor.h>
#include <TerrainPalettePending.h>
#include <TerrainToolState.h>
#include <TerrainUndoState.h>
#include <scenes/SceneManager.h>
#include <terrain/TerrainBinding.h>
#include <terrain/TerrainUpload.h>
#include <terrain/TerrainViewSync.h>
#include <uuid.h>
#include <nlohmann/json_fwd.hpp>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vke {
  class Texture2D;
  class View;
  struct ViewRect;
  class VulkanEngine;
}

class AudioPlayback;
class ManagedHost;
struct TitleBarFrame;
struct ImDrawList;
struct ImGuiDockNode;
struct ImVec2;
class Component;
class Terrain;
class ComponentRegistry;
class AssetRegistry;
class SceneManager;
namespace terrain {
  class TerrainStore;
}
class SceneAsset;
class ObjectManager;
class ProjectSerializer;
class ProjectPacker;
class RenderSystem;
class GpuAssetCache;
class ComponentEditor;
class ObjectGUIManager;
class InspectorPanel;
class ModelPreview;
class EditorThumbnails;
class AssetBrowserPanel;
enum class AssetType;
class SaveUI;
class FileDropDialog;
class EditorSelection;
class SettingsStore;
class SettingsPanel;
class ConsolePanel;
class ProfilerPanel;
class SceneScriptsPanel;
class RingBufferSink;
class KeybindTable;
class KeybindDispatcher;
class ViewportGizmo;

namespace graphicsQualitySettings {
  struct GraphicsQuality;
}

namespace input {
  struct InputSnapshot;
  class CursorGrab;
  class KeyEventRecorder;
}

namespace gizmo {
  struct View;
}

namespace net {
  class NetClient;
  class ServerProcess;
  class ServerConnector;
  class Message;
}

// The dock nodes found in one frame: the visible side nodes and their sizes, the content-sized toolbar nodes, and
// every node of the tree (a closed panel's node is in it, one that is gone is not).
struct DockTreeSides
{
  std::vector<ImGuiDockNode*> nodes;
  std::vector<DockSideSize> sides;
  std::vector<ImGuiDockNode*> contentSized;
  std::vector<ImGuiDockNode*> all;
  std::vector<std::uint32_t> existing;
};

// The editor is a client + tooling: it renders the replicated scene (Snapshot/StateDelta, same as the
// client) and adds the ImGui editing panels. The authoritative scene lives on the spawned --edit
// server, so edits become commands sent back rather than local mutations.
class EditorApp {
public:
  struct LaunchOptions {
    std::string host = "127.0.0.1";
    int port = net::defaultPort;
    // Whether --port was given. A spawned local server otherwise takes an OS-assigned port and reports it back.
    bool explicitPort = false;
    bool launchLocalServer = true;  // the editor edits a local project, so it spawns its own server
    bool showServerConsole = false;  // whether the spawned local server gets its own console window
    std::string project;
    // The edit token presented at the handshake when attaching to an existing edit server (--host). A
    // spawned local server instead gets a fresh token generated at connect time.
    std::string authToken;
  };

  explicit EditorApp(LaunchOptions options);

  ~EditorApp();

  [[nodiscard]] bool isActive() const;

  void run();

  void logMessage(const std::string& level, const std::string& message);

  // Sends the reverse of the top of the relevant stack through the normal send path (editComponent/
  // sceneEdit/asset messages, matching the command's payloadForm()) and logs a refusal instead when there
  // is nothing to send: an empty stack, a target that no longer matches what the command recorded, or a
  // non-reversible command kind (left on the stack rather than dropped - see
  // EditHistory::nextUndoIsReversible()). Called through requestUndo()/requestRedo() (see
  // EditorAppUndoMenu.cpp), which is what the Ctrl+Z/Ctrl+Shift+Z keybinds and the Edit menu actually
  // invoke - they add the in-flight gate documented there.
  void undo();

  void redo();

private:
  LaunchOptions m_options;

  // The script mode the spawned server was launched with; empty when attached to a server with --host.
  std::optional<bool> m_sessionDebugScripts;

  std::shared_ptr<ManagedHost> m_host;
  std::unique_ptr<net::ServerProcess> m_serverProcess;
  std::shared_ptr<net::NetClient> m_netClient;
  // Declared after the process and client its thread reaches, so it is destroyed first.
  std::unique_ptr<net::ServerConnector> m_connector;
  // Set once the server is connected and joined; nothing is received or sent for it before that.
  bool m_joined = false;
  // Why connecting failed, shown until the user closes it.
  std::string m_connectFailure;

  // The token presented at the handshake to be authorized as Role::editor: generated per launch for a
  // spawned local server (and passed to it on its stdin), or taken from the launch options for --host.
  std::string m_authToken;
  // The file the spawned server writes its bound port to; empty when it listens on m_options.port.
  std::filesystem::path m_portFile;
  // Set when the server could not be launched, so connecting does not wait for a port it will never report.
  bool m_serverLaunchFailed = false;

  std::shared_ptr<ComponentRegistry> m_componentRegistry;
  std::shared_ptr<AssetRegistry> m_assetRegistry;
  std::shared_ptr<terrain::TerrainStore> m_terrainStore;
  std::shared_ptr<terrain::TerrainBinder> m_terrainBinder;
  terrain::TerrainViewSync m_terrainSync;
  // The server resets its terrain on loadProject; the opened project's chunks reach it through this.
  terrain::TerrainUpload m_terrainUpload;
  size_t m_terrainUploadSent = 0;
  // Terrains created here, with when: a snapshot older than the server's reply does not list them yet.
  std::map<uuids::uuid, std::chrono::steady_clock::time_point> m_createdTerrains;
  std::optional<uuids::uuid> m_placedTerrainObject;
  struct SelectionSnapshot
  {
    EditorSelection::Kind kind = EditorSelection::Kind::None;
    std::vector<uuids::uuid> items;
  } m_selectionWhenPlaced;
  std::chrono::steady_clock::time_point m_placedTerrainDeadline;
  std::chrono::steady_clock::time_point m_lastTerrainUploadPump;
  std::filesystem::path m_projectRoot;
  std::shared_ptr<SceneManager> m_sceneManager;
  std::shared_ptr<ProjectSerializer> m_projectSerializer;
  std::shared_ptr<ProjectPacker> m_projectPacker;

  std::shared_ptr<vke::VulkanEngine> m_renderer;
  std::unique_ptr<input::KeyEventRecorder> m_keyEventRecorder;
  // After the renderer: destroying it releases the cursor through the window.
  std::unique_ptr<input::CursorGrab> m_cursorGrab;
  input::CursorLock m_cursorLock;
  // What the server last said a script wants.
  bool m_cursorWanted = false;
  std::shared_ptr<vke::Texture2D> m_titleBarMark;

  // Index of the title bar menu whose popup was open at the end of the last frame, or -1. ImGui closes a popup at
  // the end of the frame a press lands outside it, so this is what tells a press on the open menu's own button
  // from a press on a closed one.
  int m_titleMenuOpenLastFrame = -1;
  TitleMenuState m_titleMenuState;

  // The main viewport's position and size last frame, to notice the window system moving or resizing the window.
  std::array<float, 4> m_titleBarViewportRect {};
  std::shared_ptr<GpuAssetCache> m_assetCache;
  std::shared_ptr<RenderSystem> m_renderSystem;
  std::unique_ptr<AudioPlayback> m_audio;
  vke::EventListener<vke::WindowStateEvent> m_windowStateListener;

  profile::Lane m_profileLane{"editor", 4096};
  RendererTimings m_rendererTimings{4096};

  // The editor-wide selection slot (object vs. asset vs. nothing), shared into the panels that read or
  // write it - the object tree, inspector, and asset browser. A viewport pick's callback writes it directly.
  std::shared_ptr<EditorSelection> m_selection;

  std::shared_ptr<ComponentEditor> m_componentEditor;
  std::shared_ptr<ObjectGUIManager> m_objectGUIManager;
  std::shared_ptr<InspectorPanel> m_inspectorPanel;
  std::shared_ptr<ModelPreview> m_modelPreview;
  animationAssetDetails::PreviewedModel m_previewedModel;
  std::shared_ptr<AssetBrowserPanel> m_assetBrowser;
  std::unique_ptr<EditorThumbnails> m_thumbnails;
  std::shared_ptr<SaveUI> m_saveUI;
  std::shared_ptr<FileDropDialog> m_fileDrop;

  // Drives the viewport translate/rotate/scale gizmo for the current object selection, drawn each frame
  // through the VulkanEngine scene overlay hook registered in the ctor (see createRenderer/the ctor body).
  std::unique_ptr<ViewportGizmo> m_viewportGizmo;

  // User preferences: per-user and per-machine, never project data, so this is read and written locally
  // rather than through the server. Built before the renderer, since the stored theme has to be on the
  // tokens before the first applyStyle().
  std::unique_ptr<SettingsStore> m_settings;
  bool m_layoutRestored = false;
  DockLayoutState m_dockLayout;
  TabBarHideGate m_sceneTabBarGate;
  TabBarHideGate m_toolbarTabBarGate;
  TabBarHideGate m_inspectorNodeGate;
  std::uint32_t m_dockGeneration = 0;
  int m_dockSettleFrames = 0;
  std::array<float, 3> m_dockFloorKey{};
  float m_sceneStatusFloor = 0.0f;
  float m_sceneStatusAppliedFloor = 0.0f;
  std::unique_ptr<SettingsPanel> m_settingsPanel;

  // Feeds the Console panel: registered with Log so the panel can show script errors and server output
  // that would otherwise only reach stdout. Only the editor has a panel for it, so only the editor adds it.
  std::shared_ptr<RingBufferSink> m_consoleSink;
  std::unique_ptr<ConsolePanel> m_consolePanel;
  std::unique_ptr<ProfilerPanel> m_profilerPanel;
  std::unique_ptr<SceneScriptsPanel> m_sceneScriptsPanel;

  // Named editor actions mapped to key chords, dispatched independently of who handles them (SaveUI,
  // this class, or nothing yet - see setupKeybinds). Shared with SettingsPanel, which reads/rebinds them.
  std::shared_ptr<KeybindTable> m_keybindTable;
  std::shared_ptr<KeybindDispatcher> m_keybindDispatcher;

  // Every mutation this editor sends, recorded as it goes; undo()/redo() read it back and send the
  // reverse edit through the normal send path (see those methods). Ctrl+Z/Ctrl+Shift+Z and the Edit menu
  // call them through requestUndo()/requestRedo() (see EditorAppUndoMenu.cpp). Cleared wherever the
  // authored scene the recorded commands refer to is replaced: load project, scene switch, (re)connect,
  // and a snapshot whose active scene differs from m_historyScope (another editor replaced it).
  // Pressing Start sets the authored history aside and runs the play session on a fresh one; pressing
  // Stop restores it (see PlaySessionHistory).
  edits::PlaySessionHistory m_playHistory;
  edits::HistoryScope m_historyScope;

  ProjectLoadTracker m_projectLoads;

  ProjectIdentityCheck m_projectIdentity;

  // See requestUndo()/requestRedo() in EditorAppUndoMenu.cpp: while the gate is blocked, a further
  // undo/redo request is ignored (and the Edit menu's items disabled) until the server's rebroadcast of
  // the one already sent lands (cleared in handleSnapshot, handleSceneEdit, handleEditComponent or
  // handleAssetChange) or its timeout passes.
  UndoRequestGate m_undoRedoGate{defaultUndoRedoPendingTimeout};
  std::size_t m_historyReplies = 1; // rebroadcasts the last sent undo/redo is answered with

  // The terrain a pending terrain undo/redo changed: a terrain edit is answered with a terrainChunks message about it
  // rather than a snapshot, so that message is what releases the gate.
  TerrainUndoState m_terrainUndo;

  std::vector<std::string> m_errorMessages;
  ScriptFaultView m_scriptFaults;
  std::shared_ptr<vke::View> m_sceneView;
  std::string m_sceneViewName;
  bool m_shouldDisplayGui = true;

  // Whether the connected server accepts edits (from its editStatus message). False = read-only: the
  // editor still renders the scene for viewing but disables its editing UI and shows a cue. Defaults
  // true so the common case (the editor's own spawned --edit server) is unaffected if the message lags.
  bool m_serverEditable = true;

  // Why the editor is or is not editable; m_serverEditable stays the gate.
  EditorConnectionTracker m_connectionTracker;

  SceneStatus m_sceneStatus = initialEditorSceneStatus;

  // Draws the replicated transforms slightly in the past; settled to the newest values wherever they are read
  // for an edit. mutable: fed from the const message-apply path.
  mutable TransformInterpolator m_interpolator{steadyClockSeconds};
  // The ids stateDelta names objects by; forgotten with the connection.
  ViewObjectIds m_objectIds;

  // The object whose Camera component the viewport looks through ("View" combo in Scene Status), letting
  // the editor see what a client sees. nullopt = the editor's own free-fly camera. Purely local: it's a
  // view choice, never replicated. Cleared when the chosen object leaves the scene or loses its Camera.
  std::optional<uuids::uuid> m_viewCameraObject;

  // Only resend input when it changes (see ClientApp): keeps an unfocused editor from clobbering a
  // focused client's keys on the shared server-side InputState.
  std::vector<int> m_lastInputKeys;
  bool m_lastInputFocused = false;
  uint8_t m_lastButtons = 0;
  float m_lastMouseX = 0.0f;
  float m_lastMouseY = 0.0f;
  replication::InputView m_lastView;
  bool m_inputSent = false;

  // A per-connection random tag sent in join; the server echoes it in a playerSlot message so this editor
  // can pick out its own slot from the broadcast.
  uint64_t m_joinNonce = 0;

  // Asks for a snapshot when the server's project checksums stop matching this view's.
  DriftDetector m_driftDetector;

  // The server's statistics for the Profiler panel, subscribed to only while the panel is open.
  net::RemoteStats m_remoteStats;
  ServerLaneInput m_serverLane;
  net::TrafficRateMeter m_sentRates;
  net::TrafficRateMeter m_receivedRates;
  bool m_statsSubscribed = false;
  bool m_statsReadoutOn = false;
  ScenePreviewControl m_scenePreview;
  // Where the stats readout was drawn this frame, for the preview box to stay clear of.
  std::optional<scenePreviewBox::StatsReadout> m_statsReadoutBox;
  ParticlePreviewControls m_particlePreview;
  SceneStatus m_particlePreviewSeenStatus = initialEditorSceneStatus;
  AnimatorPreview m_animatorPreview;

  // The Particle Preview panel: a second view that shows one effect alone. It exists only while the panel is open,
  // and the scene is masked out of it while it does. The state is the editor's own and is never sent anywhere.
  PreviewView m_particlePanelView;
  bool m_particlePreviewPanelOpen = false;
  ParticlePreviewControls m_particlePanelControls;
  uint32_t m_serverNodesEpoch = 0;

  // The player slot the server bound this connection's input to (-1 until it says). Changes only when the
  // server confirms - a possessSlot request does not move it by itself.
  int32_t m_playerSlot = -1;

  // The slot a possessSlot request asked for, until the server's playerSlot answers it. While set, the
  // reply is a switch to follow (camera included) rather than the join reply.
  std::optional<int32_t> m_requestedPlayerSlot;
  std::chrono::steady_clock::time_point m_requestedPlayerSlotSince;

  // The playerSlot reply is a broadcast the transport may drop for a slow peer, so a request that goes
  // unanswered this long is abandoned instead of leaving the Player combo disabled.
  static constexpr std::chrono::seconds playerSlotRequestTimeout{3};

  // Edge-detect the mouse so viewport picking only requests on a fresh click.
  bool m_mouseWasPressed = false;

  // Terrain mode: the viewport brush for the one selected terrain object, and the stroke it is drawing. The
  // brush's volume is the editor's own store volume, edited ahead of the server's echo.
  TerrainToolState m_terrainTool;
  MaterialNameField m_terrainMaterialName;
  MaterialColorField m_terrainMaterialColor;
  TextureModeRows m_terrainTextureModes;
  // The widget the color picker last changed under, so only it holds a color edit open.
  uint32_t m_terrainColorWidget = 0;
  MaterialNote m_terrainPaletteNote;
  TerrainPalettePending m_terrainPalettePending;
  MaterialRemovePrompt m_terrainRemovePrompt;
  TerrainBrushSession m_terrainBrush;
  bool m_terrainPointerWasDown = false;

  // The groups drawn through drawGroup in displaySceneStatus; the readout is placed separately.
  static constexpr std::size_t sceneStatusGroupCount = 5;

  // Each control group's width as drawn last frame, which is what decides this frame's wrapping. Zero until
  // measured, so the first frame draws on one row.
  std::array<float, sceneStatusGroupCount> m_sceneStatusGroupWidths{};

  void createRenderer();

  void launchServer();
  void connectToServer();
  // Joins once the connector has connected, or reports why it did not.
  void pollConnector();
  void joinServer();
  // Stops the spawned server and removes its port file. The connector must be gone first.
  void stopSpawnedServer();
  // The modal shown while connecting and after a failure.
  void displayConnectDialog();
  void displayConnectProgress() const;
  void displayConnectFailure();

  void registerEditors();

  void setupKeybinds();

  void setupObjectGUIManager();

  void setupInspectorPanel();
  void setupSceneScriptsPanel();
  void setupScenePreviewControls();

  // Turns the preview off when the scene, the script or the connection no longer allows one.
  void updateScenePreview();
  void handleScenePreview(const net::Message& message);
  // Sends the outcome's request and applies its overlay change, with changes being the answer's.
  void applyScenePreview(const ScenePreviewControl::Outcome& outcome,
                         const std::vector<ScenePreviewChange>& changes = {});
  // Drops the preview and what it drew without telling the server.
  void resetScenePreview();
  void drawScenePreviewBox(const vke::ViewRect& rect);
  void drawScenePreviewBoxContents(const std::string& text);

  void setupAssetBrowser();

  void setupSaveUI();

  void setupFileDrop();

  void setupViewportGizmo();

  void setupSceneOverlay();

  void onAddAsset(const nlohmann::json& asset);

  // Applies the asset locally and sends it. With requireApplied, a local refusal sends and records nothing and the
  // result is false; without it the asset is always sent, as every other asset path does. Without recordHistory the
  // caller records the edit itself.
  bool addAsset(const nlohmann::json& asset, bool requireApplied, bool recordHistory = true);

  // Announces a generated terrain, queues its chunks for upload and places an object for it in the scene. Throws
  // std::runtime_error, with nothing sent, when there is no active scene, the description is unusable, or the
  // editor refuses the asset. Once the asset is sent, later failures are logged and it does not throw.
  void onCreateTerrain(GeneratedTerrain&& generated);

  // Restores the generated chunks into the store's new volume and queues them for upload; logs a failure, never throws.
  void queueCreatedTerrainUpload(const GeneratedTerrain& generated);

  // Queues the chunks of a terrain the server expects an upload for, and notes it as recently created so an older
  // snapshot does not drop the upload.
  void queueTerrainUpload(const uuids::uuid& terrain, std::shared_ptr<const terrain::TerrainVolume> volume);

  // Brings back a terrain an undo or redo re-adds: the editor's registry and store, then send (the addAsset), then the
  // chunk upload, rolled back as edits::restoreTerrainAndSend does.
  edits::TerrainRestoreResult restoreTerrain(const edits::TerrainRestore& restore, const std::function<void()>& send);

  // Selects the object a terrain create placed once the server's rebroadcast has brought it into the scene.
  void selectPlacedTerrain();

  void onRenameAsset(const uuids::uuid& assetUUID, const std::string& displayName);

  void onRemoveAsset(const uuids::uuid& assetUUID);

  // Applies, sends and records asset changes as one undo step.
  void onAssetOps(const std::vector<edits::AssetOp>& ops);

  void onEditComponent(const uuids::uuid& objectUUID, const std::shared_ptr<Component>& component) const;

  void onSceneEdit(const nlohmann::json& edit);

  void onSceneScriptFieldEdit(const nlohmann::json& edit) const;

  void onSceneScriptFieldsCommitted(const uuids::uuid& sceneUUID, const std::string& className,
                                    const nlohmann::json& before, const nlohmann::json& after);

  void noteRecordedEdit() const;
  void onEditCommitted(const uuids::uuid& objectUUID, const nlohmann::json& before, const nlohmann::json& after);

  // One Inspector change to a multi-selection, recorded as a single history entry.
  void onMultiEditCommitted(std::vector<edits::EditCommand> commands);

  void onLoadScene(const uuids::uuid& sceneUUID);

  // Switches the local view ahead of the server's snapshot.
  void showLoadedScene(const uuids::uuid& sceneUUID);

  // Makes the scene image (a screen rect) a drop target for scene assets; called from the scene overlay.
  void acceptSceneDrop(float x, float y, float width, float height);

  void onUpdatePrefabBody(const uuids::uuid& assetUUID, const std::string& name, const std::string& body);

  // A physics material or a ragdoll, which has no preview.
  void onUpdateAssetBody(AssetType type, const uuids::uuid& assetUUID, const std::string& name,
                         const std::string& body);

  void onPreviewParticleEffect(const uuids::uuid& assetUUID, const std::string& name, const std::string& body);

  void onCommitParticleEffect(const uuids::uuid& assetUUID, const std::string& name, const std::string& before,
                              const std::string& after);

  void onLoadProject();

  void sendOpenedProject(const uuids::uuid& loadId);

  void applyMessage(const net::Message& message);

  // Not const: clears the undo/redo in-flight gate (see UndoRequestGate.h) as the rebroadcast a request
  // was waiting on.
  void handleSnapshot(const net::Message& message);

  void handleTerrainChunks(const net::Message& message);

  // Sends one frame's share of the opened project's terrain to the server.
  void pumpTerrainUpload();

  void dropStaleTerrainUploads();

  void handleStateDelta(const net::Message& message) const;

  void handleEditComponent(const net::Message& message);

  void handleSceneEdit(const net::Message& message);

  void handleAssetChange(const net::Message& message);

  void handleObjectSpawned(const net::Message& message) const;

  void handleObjectDestroyed(const net::Message& message) const;

  void handleObjectComponentsChanged(const net::Message& message) const;

  void handleEditStatus(const net::Message& message);

  void handleSceneStatus(const net::Message& message);

  void handleProjectChecksum(const net::Message& message);

  // A batch of the server's own log entries (its own log, plus script output - both already reach the
  // server's Log). Writes them straight into m_consoleSink (rather than through Log::write) so each entry
  // keeps the timestamp it carried on the wire instead of being stamped with its arrival time.
  void handleServerLog(const net::Message& message) const;

  void handlePlayerSlot(const net::Message& message);

  // The server refused an undo or redo step: removes it from the history.
  void handleHistoryRefused(const net::Message& message);

  // The status, checksum and asset messages, split out of applyMessage().
  void applyStatusMessage(const net::Message& message);
  void applyOtherMessage(const net::Message& message);

  // Drops the save target when the snapshot shows the server holds a project other than this editor's.
  void checkSnapshotProject();

  void logSnapshotApplied(const net::Message& message, const std::shared_ptr<SceneAsset>& scene) const;

  void sendJoin();

  void requestPlayerSlot(int32_t slot);

  void expirePlayerSlotRequest();

  void handlePicking();

  // Tells the interpolator which objects a gizmo drag or an Inspector Transform gesture holds, so that settling and
  // drawing leave their ConstantMotion alone.
  void holdEditedObjects();

  // The terrain component of the selection when exactly one object is selected and its terrain has a volume.
  [[nodiscard]] std::shared_ptr<Terrain> selectedTerrain() const;

  [[nodiscard]] TerrainModeContext terrainModeContext() const;

  void loadTerrainTool();

  // Leaves terrain mode when the selection or the server's editability no longer allows it, ending the stroke.
  void refreshTerrainMode();

  void toggleTerrainMode();

  void setTerrainTool(TerrainTool tool);

  void scaleTerrainBrushRadius(float factor);

  void growTerrainBrush();

  void shrinkTerrainBrush();

  void sendTerrainEdit(const net::Message& message) const;

  // Logs why an undo or redo must wait for the terrain brush and returns true when it must.
  [[nodiscard]] bool refuseForTerrainStroke(bool isUndo);

  // Sends the release redistance and makes the Terrain component's bounds follow; a stroke whose volume was
  // replaced is dropped instead.
  void endTerrainStroke();

  // Every end of an active stroke goes through here: it releases the dirty hold a stroke took when it began and, for a
  // stroke that finished with its prediction, records it as one undo step against the volume it edited. A stroke that
  // sent brushes (sentBrushes) but recorded no step marks the project edited instead, since the server changed and the
  // history cannot reverse it.
  void finishTerrainStroke(const uuids::uuid& terrainUuid, const std::optional<TerrainStroke::Finished>& finished,
                           const std::shared_ptr<terrain::TerrainVolume>& volume, bool sentBrushes);

  // Drops an active stroke and the wait for a released one without sending anything, for a lost connection.
  void cancelTerrainStroke();

  // The Sculpt toggle and the tool strip, drawn inside the Terrain inspector section.
  void drawTerrainSculpt(const std::shared_ptr<Terrain>& component);

  void drawTerrainSculptToggle();

  void drawTerrainToolStrip();

  // The brush sliders and, when the terrain's voxel size caps the radius, the note saying so.
  void drawTerrainBrushControls(const std::shared_ptr<Terrain>& component);
  void drawTerrainMaterialSelector(const uuids::uuid& terrainUuid);
  // A material's swatch button of side x side: its texture's thumbnail when it has one loaded, else its color, with
  // the accent outline when active and the tooltip on hover. Returns whether it was clicked.
  bool drawTerrainMaterialSwatch(const MaterialSwatch& swatch, float side, bool active, const std::string& tooltip);

  // The Materials block of the Terrain section: a collapsible list of the palette's entries, Add material, and the
  // selected entry's details with its name, surface, textures, move and remove.
  void drawTerrainMaterials(const std::shared_ptr<Terrain>& component);
  void drawTerrainMaterialList(const std::vector<terrain::TerrainMaterial>& palette);

  // A palette intent's result for the details panel to run; at most one runs per frame.
  using TerrainPaletteRun = std::function<void(TerrainPaletteEditor::Result, const TextureModeRows::Change&)>;

  void drawTerrainMaterialDetails(const uuids::uuid& terrainUuid, size_t index,
                                  const std::vector<terrain::TerrainMaterial>& palette,
                                  const std::optional<std::string>& editRefusal);
  // Returns whether the add applied.
  bool drawTerrainAddMaterial(const uuids::uuid& terrainUuid, size_t paletteSize,
                              const std::optional<std::string>& refusal);
  void drawTerrainMaterialOrder(const uuids::uuid& terrainUuid, size_t index, size_t paletteSize,
                                const TerrainPaletteRun& run);
  // The Color or Texture choice with its color picker or albedo slot, and the specular slot.
  void drawTerrainMaterialSurface(const uuids::uuid& terrainUuid, size_t index,
                                  const terrain::TerrainMaterial& material, bool canEdit, const TerrainPaletteRun& run);
  void drawTerrainMaterialColor(const uuids::uuid& terrainUuid, size_t index, const terrain::TerrainMaterial& material,
                                bool canEdit, const TerrainPaletteRun& run);

  // Remove on the details panel: an entry the ground paints opens the prompt for what it becomes; any other removes
  // now, with the remap that shifts later painted entries down when there is one.
  void requestTerrainMaterialRemove(const uuids::uuid& terrainUuid, size_t index, const TerrainPaletteRun& run);
  void confirmTerrainMaterialRemove(const uuids::uuid& terrainUuid);
  // The modal that asks what a removed material's painted ground becomes.
  void drawTerrainRemovePrompt(const uuids::uuid& terrainUuid);
  void drawTerrainRemovePromptBody(const uuids::uuid& terrainUuid,
                                   const std::vector<terrain::TerrainMaterial>& palette);
  void drawTerrainRemoveChoices(const std::vector<terrain::TerrainMaterial>& palette);
  // Predicts a removal's or move's remap and palette here, sends them as one edit and records one undo entry.
  [[nodiscard]] std::optional<std::string> sendTerrainRemap(const uuids::uuid& terrainUuid,
                                                            const TerrainPaletteEditor::Result& result);
  // The palette the store holds for a terrain, taken before a local palette change.
  [[nodiscard]] std::vector<terrain::TerrainMaterial> heldTerrainPalette(const uuids::uuid& terrainUuid) const;
  // Tracks a palette edit that was just sent as unanswered until the server answers it. Called only once the message
  // is on its way, and for every path that sends one, so the queue lines up with the server's answers.
  void trackTerrainPaletteEdit(const terrain::PaletteAnswer& sent, const std::vector<terrain::TerrainMaterial>& before);
  // Applies the server's answer to a palette edit; a refusal gives the server's palette back and raises a note.
  void handleTerrainPaletteAnswer(const net::Message& message);

  // Commits a material name typed in a block that is no longer drawn.
  void flushTerrainMaterialName();

  // Applies a new palette to the terrain here, sends it and records it for undo; the refusal when it cannot.
  [[nodiscard]] std::optional<std::string> applyTerrainPalette(const uuids::uuid& terrainUuid,
                                                               std::vector<terrain::TerrainMaterial> palette);

  // Runs a palette intent's result: applies it and keeps the selection on its material, or raises the refusal on
  // noteIndex, the material the edit was about. True when it applied.
  bool finishTerrainPaletteEdit(const uuids::uuid& terrainUuid, size_t noteIndex, TerrainPaletteEditor::Result result,
                                const TextureModeRows::Change& change = {});

  [[nodiscard]] TerrainPaletteEditor::Context terrainPaletteContext(const uuids::uuid& terrainUuid);

  // Feeds one frame's pointer to the stroke and makes the terrain's bounds follow what it changed.
  void driveTerrainBrush(const uuids::uuid& terrainUuid, const std::shared_ptr<terrain::TerrainVolume>& volume,
                         const TerrainPointer& pointer, const std::optional<terrain::RayHit>& hit);

  // The per-frame viewport work of terrain mode, run from the scene overlay: the cursor raycast and ring, and the
  // stroke's begin, move and end.
  void updateTerrainMode(const gizmo::View& view, bool sceneHovered);

  void applyPick(const std::optional<uuids::uuid>& picked, bool toggle) const;

  // The input this view would report, with the keyboard and mouse gated as the editor UI requires.
  [[nodiscard]] input::InputSnapshot captureGatedInput();

  // Whether the snapshot differs from what was last sent (or nothing was sent yet).
  [[nodiscard]] bool hasInputChanged(const input::InputSnapshot& snapshot) const;

  void updateCursorLock();

  void sendInput();

  // Every scene control goes through here. sceneUUID is the scene to load, for loadScene only.
  void sendSceneControl(net::SceneControlOp op, const std::optional<uuids::uuid>& sceneUUID = std::nullopt);

  // Shared tail of undo()/redo(): sends whichever payload the outcome carries through the normal send
  // path, or logs why nothing was sent. isUndo only picks the wording ("undo" vs. "redo") for the log.
  void reportHistoryOutcome(const edits::HistoryOutcome& outcome, bool isUndo);
  // Its messagePayload and terrainPayload branches; false when the history had to be cleared.
  bool sendHistoryMessage(const edits::HistoryOutcome& outcome, const std::string& action);
  bool sendHistoryTerrainStep(const edits::TerrainSetChunks& payload, std::uint64_t entryId,
                              const std::string& action);

  // What the Ctrl+Z/Ctrl+Shift+Z keybinds and the Edit menu actually call (EditorAppUndoMenu.cpp): a
  // no-op while undoRedoRequestBlocked(), otherwise calls undo()/redo() and starts the in-flight gate if
  // it actually sent something - see UndoRequestGate.h. Returns false only when undo()/redo() ran and
  // sent nothing; true when it sent or was skipped for the gate, so a held chord keeps repeating.
  [[nodiscard]] bool requestUndo();

  [[nodiscard]] bool requestRedo();

  // True while a previously sent undo/redo request is still awaiting its rebroadcast and the gate's
  // timeout has not yet elapsed; clears the gate itself as a side effect once the timeout has elapsed, so
  // a caller need not poll it separately.
  [[nodiscard]] bool undoRedoRequestBlocked();

  void beginUndoRedoPending();

  // Called from handleSnapshot, handleSceneEdit, handleEditComponent and handleAssetChange (the rebroadcast this
  // gate is waiting on) and
  // wherever the history is dropped or swapped (clearEditHistory, play start/stop) - there is nothing left
  // in flight to wait on once the history it was waiting on is gone.
  void clearUndoRedoPending();

  // Drops the history and any stashed authored one, for the sites that replace the authored scene.
  void clearEditHistory();

  void updateGui();

  // Subscribes to or unsubscribes from the server's statistics while the Profiler panel is open or the corner
  // readout is on, then hands the panel this frame's figures.
  void updateServerStats();

  // Draws the stats readout at the top-right of the scene view's rectangle when its setting is on.
  void drawStatsReadout(ImDrawList* drawList, float sceneX, float sceneY, float sceneWidth);

  // Points the preview controls at the primary selection when it is a particle emitter, and clears them when the
  // scene status changed since the last frame.
  void retargetParticlePreview(const ObjectManager& objectManager);

  // Follows the selected object's Animator and gives the render system what its preview shows.
  void updateAnimatorPreview(const ObjectManager& objectManager);

  // Draws the local playback controls at the bottom-left of the scene view while a particle emitter is selected.
  void drawParticlePreviewOverlay(const vke::ViewRect& rect);

  // The bottom-left box both preview overlays draw, titled by id; it leaves the view alone when it does not fit.
  void drawParticlePreviewBox(const char* id, const vke::ViewRect& rect, ParticlePreviewControls& controls,
                              const std::optional<ParticlePreviewStatus>& status);

  // The widgets inside the box.
  void drawParticlePreviewControls(ParticlePreviewControls& controls,
                                   const std::optional<ParticlePreviewStatus>& status);

  // Creates or destroys the Particle Preview view to match the panel.
  void syncParticlePreviewView();

  // Opens and closes the preview views, then masks the scene out of all that are live. Runs before the frame's first
  // render submission.
  void syncPreviewViews();

  // The effect the panel shows: the selected effect asset, else the effect of the selected object's emitter.
  [[nodiscard]] std::optional<uuids::uuid> particlePreviewEffect(const ObjectManager* objectManager) const;

  // Points the panel's camera and draws its effect, or releases the effect while the panel is closed.
  void drawParticlePreviewPanel(const ObjectManager* objectManager);

  // The panel view's overlay: orbit and zoom input, and the controls box.
  void drawParticlePreviewPanelOverlay(const vke::ViewRect& rect);

  void fillServerLane();

  // The window's custom title bar: brand, menus, untitled-project label, read-only badge and window buttons. Not
  // const: unlike the rest of the menus, Edit's items call requestUndo()/requestRedo(), which mutate the in-flight
  // gate above.
  void displayTitleBar();

  // The parts of displayTitleBar, called inside the side bar window.
  [[nodiscard]] std::vector<TitleBarBox> drawTitleBar(const vke::Window& window, const EditorTitleBarGeometry& geometry,
                                                      float scale, float width, bool dismissMenus);
  [[nodiscard]] float drawTitleBarBrand(const TitleBarFrame& frame) const;
  [[nodiscard]] std::vector<TitleBarBox> displayTitleBarMenus(const TitleBarFrame& frame, float brandRight);
  void displayTitleBarMenuPopup(const TitleBarFrame& frame, const TitleBarBox& button, int index, int next);
  void displayTitleBarMenuItems(int index);
  void drawTitleBarStatus(const TitleBarFrame& frame, float menusRight);
  [[nodiscard]] float drawTitleBarBadge(const TitleBarFrame& frame, float rightLimit, float leftLimit) const;
  [[nodiscard]] bool nativeChromeActive(const vke::Window& window);

  // Leaves m_titleBarMark null when the image is missing or fails to load, so the bar just draws without it.
  void loadTitleBarMark();

  // The File menu's items.
  void displayFileMenuItems();

  // The Edit menu's items, between File and Window: "Undo <label>"/"Redo <label>" naming the next action (see
  // EditCommand::describeForMenu), disabled with nothing to act on, a read-only server, or a request
  // already in flight.
  void displayEditMenuItems();

  void displayClipboardMenuItems(const ObjectManager* objectManager);

  // The current scene's objects, or null without a scene.
  [[nodiscard]] const ObjectManager* currentObjects() const;

  // One "Undo <label>"/"Redo <label>" menu item, split out of displayEditMenuItems() to keep that function's
  // branching down: isUndo picks the verb, the EditorAction the shortcut comes from, and which of
  // requestUndo()/requestRedo() a click invokes.
  void displayUndoRedoMenuItem(bool isUndo, const std::optional<std::string>& label, bool enabled);

  void displayWindowMenuItems();

  void displaySceneStatus();

  void displayPlayControls();

  // The readout's width, so it can be placed before it is drawn.
  [[nodiscard]] float sceneReadoutWidth(bool withSceneName) const;

  // continuesRow: whether it shares the previous group's row (after a gap) or starts its own.
  void displaySceneReadout(float width, bool continuesRow, float gap, bool withSceneName) const;

  // The "View" combo: the editor's free-fly camera, or any Camera in the scene (a client's player camera
  // is labelled with its slot).
  void displayCameraSelector();

  // The "Player" combo: picks which player slot this editor's input drives. A request, not a change - the
  // slot (and the camera) only move once the server's reply confirms it.
  void displayPlayerSelector();

  // The "..." button and its popup, which holds the controls that do not earn a place on a short toolbar row.
  void displaySceneStatusOverflow();

  // Move/Rotate/Scale mode buttons, disabled on a read-only server.
  void displayGizmoModeControls() const;

  // The World/Local toggle and the Snap checkbox, disabled on a read-only server.
  void displayGizmoOptions() const;

  // Raises the Scene Status dock's height floor to fit the wrapped rows.
  void updateSceneStatusMinimumSize(int rows);

  void restoreLayout();
  void saveLayoutIfRequested();
  void saveLayout();

  void updateDockSpace();

  // Keeps the side and bottom dock nodes at the same share of the dock space when the window is resized.
  void fitDockToViewport();

  // Re-applies the panel floors when the viewport size or the content scale changed since the last time.
  void updateDockMinimumSizesForViewport();

  void sizeSceneStatusNodes(const std::vector<ImGuiDockNode*>& nodes);

  // The scene view and the Scene Status toolbar are single windows, so their tab bars only cost height; the
  // corner triangle still brings one back and drags the window out.
  void hideDockTabBars(const DockTreeSides& tree);

  void applyDockLocations() const;
  void applyDockMinimumSizes() const;
  void applyDockPanelMinimumSizes() const;

  // False while the viewport has no usable size yet, so the caller retries on a later frame.
  [[nodiscard]] bool applyDockPercents() const;

  void displayMessageLog();

  // Who a stopped script belongs to, for the problem list.
  [[nodiscard]] scriptFaultText::Owner scriptFaultOwner(const uuids::uuid& owner) const;

  // The Inspector's error line for a Script component of the current scene, or for its class on every selected
  // object when there are several; empty when it is running.
  [[nodiscard]] std::string scriptFaultLine(const Component& component,
                                            const std::vector<uuids::uuid>& selected) const;

  void variableUpdate();

  // Plays the scene's sounds as of the frame about to render.
  void updateAudio();

  void applyViewSettings(const graphicsQualitySettings::GraphicsQuality& quality) const;
  void applyScenePostProcessing(const ObjectManager* objectManager,
                                const graphicsQualitySettings::GraphicsQuality& quality) const;

  // Gives the renderer, the views and the render system what the preferences cap, changing only what differs.
  void applyGraphicsQuality(const graphicsQualitySettings::GraphicsQuality& quality) const;

  void dropStaleViewCamera(const ObjectManager* objectManager);

  void applyViewCamera(const ObjectManager* objectManager);

  // The editor spawns a child ECS3DServer (ServerProcess) in edit mode and connects over localhost as
  // Role::editor, authorized by the token it shares with that server at the handshake; edits then
  // become commands the server applies.

  static void setupImGuiStyle();
};



#endif //EDITORAPP_H
