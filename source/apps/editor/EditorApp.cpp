#include "EditorApp.h"
#include "DarkTitleBar.h"
#include <ComponentRegistry.h>
#include <ComponentRegistration.h>
#include <ProjectFingerprint.h>
#include <ProjectPaths.h>
#include <ProjectSerializer.h>
#include <ProjectPacker.h>
#include <Replication.h>
#include <assets/AssetRegistry.h>
#include <scenes/SceneManager.h>
#include <scenes/SceneAsset.h>
#include <terrain/TerrainBinding.h>
#include <terrain/TerrainStore.h>
#include <objects/ObjectManager.h>
#include <objects/Object.h>
#include <AudioPlayback.h>
#include <AudioSettings.h>
#include <AudioVolumeApply.h>
#include <GpuAssetCache.h>
#include <ImGuiContextAdoption.h>
#include <LightGizmoVisibility.h>
#include <GridVisibility.h>
#include <EditorViewportSettings.h>
#include <FramePacing.h>
#include <FramePacingSettings.h>
#include <GraphicsQualityConversion.h>
#include <GraphicsQualitySettings.h>
#include <InterpolationSettings.h>
#include <PostProcessingBlend.h>
#include <PostProcessingConversion.h>
#include <PostProcessingSettings.h>
#include <RenderingSettings.h>
#include <RayTracingApply.h>
#include <RenderingTypeConversion.h>
#include <RenderSystem.h>
#include <ComponentEditor.h>
#include <ObjectGUIManager.h>
#include <InspectorPanel.h>
#include <ModelPreview.h>
#include <Selection.h>
#include <EditorTheme.h>
#include <AssetBrowserPanel.h>
#include <EditorThumbnails.h>
#include <SaveUI.h>
#include <FileDropDialog.h>
#include <TerrainSaving.h>
#include <AssetReferences.h>
#include <SettingsPanel.h>
#include <ConsolePanel.h>
#include <ProfilerPanel.h>
#include <SceneScriptsPanel.h>
#include <RingBufferSink.h>
#include <RenderQualityConversion.h>
#include <RenderQualitySettings.h>
#include <SettingsStore.h>
#include <Keybinds.h>
#include <EditorCameraSettings.h>
#include <EditorGizmoSettings.h>
#include <EditorScriptSettings.h>
#include <EditorLayoutSettings.h>
#include <CursorGrab.h>
#include <KeyEventRecorder.h>
#include <KeybindDispatcher.h>
#include <GizmoVisibility.h>
#include <ViewportGizmo.h>
#include <Gizmo.h>
#include <objects/components/Component.h>
#include <objects/components/Camera.h>
#include <objects/components/PlayerController.h>
#include <objects/components/collisions/Terrain.h>
#include <EditorTerrainSettings.h>
#include <components/TransformEditor.h>
#include <components/RigidBodyEditor.h>
#include <components/ModelRendererEditor.h>
#include <components/LightRendererEditor.h>
#include <components/ColliderEditor.h>
#include <components/ScriptEditor.h>
#include <components/PlayerControllerEditor.h>
#include <components/CameraEditor.h>
#include <components/ConstantMotionEditor.h>
#include <components/HingeJointEditor.h>
#include <components/ParticleEmitterEditor.h>
#include <components/AnimatorEditor.h>
#include <components/AudioListenerEditor.h>
#include <components/EnvironmentEditor.h>
#include <components/PostProcessingEditor.h>
#include <components/AudioSourceEditor.h>
#include <NetClient.h>
#include <ManagedClientTransport.h>
#include <ServerArguments.h>
#include <PortFile.h>
#include <ServerProcess.h>
#include <ServerConnector.h>
#include <UserDataDirectory.h>
#include <EditToken.h>
#include <ManagedHost.h>
#include <Log.h>
#include <ProfileScope.h>
#include <LogSetup.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/window/TitleBar.h>
#include <VulkanEngine/components/assets/AssetManager.h>
#include <VulkanEngine/components/camera/Camera.h>
#include <VulkanEngine/components/imGui/ImGuiInstance.h>
#include <VulkanEngine/components/profiler/Profiler.h>
#include <VulkanEngine/components/renderingManager/RenderingManager.h>
#include <VulkanEngine/components/renderingManager/View.h>
#include <VulkanEngine/components/renderingManager/ViewRules.h>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <algorithm>
#include <chrono>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <utility>

EditorApp::EditorApp(LaunchOptions options)
  : m_options(std::move(options)),
    m_host(std::make_shared<ManagedHost>()),
    m_componentRegistry(std::make_shared<ComponentRegistry>()),
    m_assetRegistry(std::make_shared<AssetRegistry>()),
    m_terrainStore(std::make_shared<terrain::TerrainStore>()),
    m_terrainBinder(std::make_shared<terrain::TerrainBinder>()),
    m_sceneManager(std::make_shared<SceneManager>())
{
  // Boot the CLR from the net transport's runtimeconfig (the editor only needs the socket assembly;
  // scripts run on the spawned --edit server).
  m_host->init("net/Transport");

  registerDataComponents(*m_componentRegistry);

  // Loaded before the server spawns, since its flags depend on a preference.
  m_settings = std::make_unique<SettingsStore>(SettingsStore::defaultFile());

  // Spawned before the window and GPU setup so the server's boot (CLR, script compile) overlaps them.
  launchServer();

  m_projectSerializer = std::make_shared<ProjectSerializer>(m_assetRegistry.get(), m_sceneManager.get(), m_componentRegistry);
  m_projectPacker = std::make_shared<ProjectPacker>(m_assetRegistry.get(), m_sceneManager.get(), m_componentRegistry,
                                                  m_terrainStore.get());

  // Before createRenderer: the renderer runs setupImGuiStyle during construction, and that reads the
  // theme tokens, so a stored override has to be on them by then or the editor repaints on first sight.
  SettingsPanel::applyStoredTheme(*m_settings);

  createRenderer();
  m_keyEventRecorder = std::make_unique<input::KeyEventRecorder>(m_renderer);
  m_cursorGrab = std::make_unique<input::CursorGrab>(m_renderer);

  setupKeybinds();

  m_settingsPanel = std::make_unique<SettingsPanel>(*m_settings, m_renderer, m_keybindTable, m_keybindDispatcher,
                                                    m_sessionDebugScripts);

  loadTerrainTool();

  // Only the editor has a panel to show it, so only the editor registers the ring buffer - the console
  // and file sinks main() already registers keep receiving everything regardless.
  m_consoleSink = std::make_shared<RingBufferSink>(2000);
  Log::addSink(m_consoleSink);
  m_consolePanel = std::make_unique<ConsolePanel>(m_consoleSink);
  m_profilerPanel = std::make_unique<ProfilerPanel>(m_profileLane, m_rendererTimings, *m_settings);

  m_assetCache = std::make_shared<GpuAssetCache>(m_renderer, m_assetRegistry.get());
  if (m_options.project.empty())
  {
    Log::info(LogCategory::editor, "No project folder is set; project assets fall back to the built-in ones.");
  }
  else
  {
    const auto location = locateProject(m_options.project);
    m_assetCache->setProjectRoot(location.root);
    m_projectIdentity.setOwnProject(fingerprintProject(location.projectFile, location.root), m_options.launchLocalServer);
  }
  m_renderSystem = std::make_shared<RenderSystem>();
  m_renderSystem->setTerrainStore(m_terrainStore);
  m_renderSystem->setView(m_sceneView);
  m_audio = std::make_unique<AudioPlayback>(*m_assetRegistry);
  m_windowStateListener = m_renderer->getWindow()->on<vke::WindowStateEvent>(
    [this](const vke::WindowStateEvent& event) {
      if (m_audio)
      {
        m_audio->windowStateChanged(event.minimized);
      }
    });
  m_audio->windowStateChanged(m_renderer->getWindow()->isMinimized());

  m_componentEditor = std::make_shared<ComponentEditor>();
  registerEditors();

  m_selection = std::make_shared<EditorSelection>();

  setupObjectGUIManager();
  setupInspectorPanel();
  setupAssetBrowser();
  setupSceneScriptsPanel();
  setupSaveUI();
  setupFileDrop();
  setupViewportGizmo();

  // Save/Save As are wired to the table once SaveUI exists; toggleGui was already wired in setupKeybinds.
  m_keybindDispatcher->on(EditorAction::saveProject, [this] { static_cast<void>(m_saveUI->save()); });
  m_keybindDispatcher->on(EditorAction::saveProjectAs, [this] { m_saveUI->saveAs(); });

  setupSceneOverlay();

  m_netClient = std::make_shared<net::NetClient>(std::make_shared<net::ManagedClientTransport>(m_host));

  connectToServer();
}

void EditorApp::sendJoin()
{
  // A fresh tag per join so the server's reply can be told apart from other connections' slots.
  std::random_device rd;
  m_joinNonce = (static_cast<uint64_t>(rd()) << 32) ^ rd();

  // Ask the server for the initial Snapshot, tagged with our nonce so the reply's slot is identifiable.
  m_netClient->send(replication::buildJoin(m_joinNonce));
}

void EditorApp::requestPlayerSlot(const int32_t slot)
{
  m_requestedPlayerSlot = slot;
  m_requestedPlayerSlotSince = std::chrono::steady_clock::now();
  m_netClient->send(replication::buildPossessSlot(slot));
}

void EditorApp::setupSceneOverlay()
{
  // Runs once per frame inside m_renderer->render(), right after the scene image is drawn - safe before
  // the first snapshot, since getCurrentScene()/objectUUID() are both null-tolerant.
  m_sceneView->setOverlay(
    [this](ImDrawList* drawList, const vke::ViewRect& rect) {
      const auto scene = m_sceneManager->getCurrentScene();
      const auto objectManager = scene ? scene->getObjectManager().get() : nullptr;

      const auto renderView = m_renderSystem->viewParams(*m_assetCache);

      gizmo::View view;
      view.view = renderView.view;
      view.fovDegrees = renderView.fovDegrees;
      view.nearPlane = renderView.nearPlane;
      view.farPlane = renderView.farPlane;
      view.viewport = { rect.x, rect.y, rect.width, rect.height };

      gizmo::Snap snap;
      snap.enabled = editorGizmoSettings::readSnapEnabled(*m_settings);
      snap.translateStep = editorGizmoSettings::readTranslateStep(*m_settings);
      snap.rotateStepDegrees = editorGizmoSettings::readRotateStepDegrees(*m_settings);
      snap.scaleStep = editorGizmoSettings::readScaleStep(*m_settings);

      const bool sceneHovered = m_sceneView->isHovered();

      // Whatever ends a drag commits the values the object has then.
      if (m_viewportGizmo->dragging())
      {
        holdEditedObjects();
        m_interpolator.settle(m_selection->items());
      }

      const auto gizmoTarget = shouldDrawTransformGizmo(m_viewCameraObject.has_value(), m_terrainTool.active())
        ? m_selection->objectUUID()
        : std::nullopt;

      m_viewportGizmo->update(objectManager, gizmoTarget, view, drawList, m_serverEditable, snap, sceneHovered);

      // A terrain stroke or a drop starts from where the server has things, not where they are drawn.
      if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
      {
        m_interpolator.settle();
      }
      else if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
      {
        m_interpolator.settle(m_selection->items());
      }

      updateTerrainMode(view, sceneHovered);

      acceptSceneDrop(rect.x, rect.y, rect.width, rect.height);

      drawStatsReadout(drawList, rect.x, rect.y, rect.width);

      drawParticlePreviewOverlay(rect);

      drawScenePreviewBox(rect);
    });
}

void EditorApp::holdEditedObjects()
{
  auto edited = m_inspectorPanel->editedObjects();
  if (const auto dragged = m_viewportGizmo->dragTarget())
  {
    edited.push_back(*dragged);
  }

  m_interpolator.setEditedObjects(std::move(edited));
}

void EditorApp::setupViewportGizmo()
{
  m_viewportGizmo = std::make_unique<ViewportGizmo>();
  m_viewportGizmo->setEditCallback([this](const uuids::uuid& objectUUID, const std::shared_ptr<Component>& component) {
    onEditComponent(objectUUID, component);
  });
  m_viewportGizmo->setEditCommittedCallback([this](const uuids::uuid& objectUUID, const nlohmann::json& before,
                                                   const nlohmann::json& after) {
    onEditCommitted(objectUUID, before, after);
  });
  m_viewportGizmo->setGestureEndedCallback([this] { m_saveUI->endUncommittedEdit(); });
  // The handle was hit where the object is drawn; the drag starts from where the server has it.
  m_viewportGizmo->setDragStartCallback([this] { m_interpolator.settle(); });
}

void EditorApp::setupObjectGUIManager()
{
  // The object tree owns the hierarchy + structural tree edits + "Save as Prefab"; the Inspector owns
  // the selected item's body. Both read/write the one selection slot.
  m_objectGUIManager = std::make_shared<ObjectGUIManager>();
  m_objectGUIManager->setSelection(m_selection);
  m_objectGUIManager->setAddAssetCallback([this](const nlohmann::json& asset) { onAddAsset(asset); });
  m_objectGUIManager->setSceneEditCallback([this](const nlohmann::json& edit) { onSceneEdit(edit); });
  m_objectGUIManager->setSettings(m_settings.get());
}

void EditorApp::setupInspectorPanel()
{
  m_inspectorPanel = std::make_shared<InspectorPanel>(m_componentEditor, m_componentRegistry, m_assetCache);
  m_inspectorPanel->setSelection(m_selection);
  m_modelPreview = std::make_shared<ModelPreview>(m_assetCache);
  m_inspectorPanel->setModelPreview(m_modelPreview);
  m_inspectorPanel->setAssetRegistry(m_assetRegistry.get());
  m_inspectorPanel->setEditCallback([this](const uuids::uuid& objectUUID, const std::shared_ptr<Component>& component) {
    onEditComponent(objectUUID, component);
  });
  m_inspectorPanel->setEditCommittedCallback([this](const uuids::uuid& objectUUID, const nlohmann::json& before,
                                                    const nlohmann::json& after) {
    onEditCommitted(objectUUID, before, after);
  });
  m_inspectorPanel->setMultiEditCommittedCallback([this](std::vector<edits::EditCommand> commands) {
    onMultiEditCommitted(std::move(commands));
  });
  m_inspectorPanel->setGestureEndedCallback([this] { m_saveUI->endUncommittedEdit(); });
  m_inspectorPanel->setEditHeldCallback([this] { m_saveUI->beginUncommittedEdit(); });
  m_inspectorPanel->setSceneEditCallback([this](const nlohmann::json& edit) { onSceneEdit(edit); });
  m_inspectorPanel->setLoadSceneCallback([this](const uuids::uuid& sceneUUID) { onLoadScene(sceneUUID); });
  m_inspectorPanel->setRenameAssetCallback([this](const uuids::uuid& assetUUID, const std::string& displayName) {
    onRenameAsset(assetUUID, displayName);
  });
  m_inspectorPanel->setRemoveAssetCallback([this](const uuids::uuid& assetUUID) { onRemoveAsset(assetUUID); });
  m_inspectorPanel->setAssetReferenceCountCallback([this](const uuids::uuid& assetUUID) {
    return countAssetReferences(*m_sceneManager, *m_assetRegistry, assetUUID, m_terrainStore.get());
  });
  m_inspectorPanel->setUpdatePrefabBodyCallback([this](const uuids::uuid& assetUUID, const std::string& name,
                                                       const std::string& body) {
    onUpdatePrefabBody(assetUUID, name, body);
  });
  m_inspectorPanel->setAssetBodyCallback([this](const AssetType type, const uuids::uuid& assetUUID,
                                                const std::string& name, const std::string& body) {
    onUpdateAssetBody(type, assetUUID, name, body);
  });
  m_inspectorPanel->setParticleEffectCallbacks(
    [this](const uuids::uuid& assetUUID, const std::string& name, const std::string& body) {
      onPreviewParticleEffect(assetUUID, name, body);
    },
    [this](const uuids::uuid& assetUUID, const std::string& name, const std::string& before,
           const std::string& after) {
      onCommitParticleEffect(assetUUID, name, before, after);
    });
}

void EditorApp::setupSceneScriptsPanel()
{
  m_sceneScriptsPanel = std::make_unique<SceneScriptsPanel>();
  m_sceneScriptsPanel->setAssetRegistry(m_assetRegistry.get());
  m_sceneScriptsPanel->setAssetCache(m_assetCache);
  m_sceneScriptsPanel->setSceneManager(m_sceneManager.get());
  m_sceneScriptsPanel->setScriptFaults(&m_scriptFaults);
  m_sceneScriptsPanel->setSceneEditCallback([this](const nlohmann::json& edit) { onSceneEdit(edit); });
  m_sceneScriptsPanel->setFieldEditCallback([this](const nlohmann::json& edit) { onSceneScriptFieldEdit(edit); });
  m_sceneScriptsPanel->setFieldGestureCallback([this](const uuids::uuid& sceneUUID, const auto& gesture) {
    onSceneScriptFieldsCommitted(sceneUUID, gesture.className, gesture.before, gesture.after);
  });
  setupScenePreviewControls();
}

void EditorApp::setupAssetBrowser()
{
  m_thumbnails = std::make_unique<EditorThumbnails>(m_assetCache, m_assetRegistry.get());
  m_assetBrowser = std::make_shared<AssetBrowserPanel>(m_assetRegistry.get(), m_assetCache);
  m_assetBrowser->setSelection(m_selection);
  m_assetBrowser->setLoadSceneCallback([this](const uuids::uuid& sceneUUID) { onLoadScene(sceneUUID); });
  m_assetBrowser->setAddAssetCallback([this](const nlohmann::json& asset) { onAddAsset(asset); });
  m_assetBrowser->setImportWarningCallback([this](const std::string& warning) { logMessage("Warning", warning); });
  m_assetBrowser->setAssetOpsCallback([this](const std::vector<edits::AssetOp>& ops) { onAssetOps(ops); });
  m_assetBrowser->setCreateTerrainCallback([this](GeneratedTerrain&& generated) { onCreateTerrain(std::move(generated)); });
  m_assetBrowser->setBlockWritesCallback([this] { return m_saveUI && m_saveUI->blockAssetWrites(); });
}

void EditorApp::setupSaveUI()
{
  m_saveUI = std::make_shared<SaveUI>(m_projectSerializer.get(), m_renderer);
  m_saveUI->setLoadProjectCallback([this] { onLoadProject(); });
  m_saveUI->setHistoryPositionProvider([this] { return m_playHistory.authoredPosition(); });
  m_saveUI->setProjectRootCallback([this](const std::filesystem::path& root, const bool reopened) {
    m_projectRoot = root;
    m_assetCache->setProjectRoot(root);
    if (reopened)
    {
      // A Save As keeps them: the project is the same, and its files were copied along.
      m_assetBrowser->cancelImports();
      m_assetCache->requestAssetReset();
    }
    else if (m_options.launchLocalServer && m_netClient)
    {
      Log::info(LogCategory::editor, "Sending projectRoot to server.");
      m_netClient->send(replication::buildProjectRoot(root));
    }
  });
  m_saveUI->setCanSaveProvider([this] { return m_joined; });
  m_saveUI->setPendingImportProvider([this] { return m_assetBrowser->hasPendingImports(); });
  m_saveUI->setContentWriter([this](const std::filesystem::path& root) {
    // Until the server answers this editor's own project load, the store still holds the previous project's terrain.
    if (m_projectLoads.awaitingOwnLoad())
    {
      Log::error(LogCategory::editor, "Not saving until the server has finished loading the project");
      return false;
    }

    return writeEditorTerrains(root, *m_assetRegistry, *m_terrainStore);
  });
  m_saveUI->setStartupProject(m_options.project);
}

void EditorApp::setupFileDrop()
{
  m_fileDrop = std::make_shared<FileDropDialog>(DropFlow::Actions{
    .openProject = [this](const std::filesystem::path& project) { m_saveUI->requestLoad(project); },
    .blockWrites = [this] { return m_saveUI->blockAssetWrites(); },
    .projectRoot = [this] { return m_assetCache->getProjectRoot(); },
    .publish = [this](const ImportedFile& file) { m_assetBrowser->publishImport(file); },
    .recorded = recordedAssetPaths(*m_assetRegistry)
  });
}

void EditorApp::launchServer()
{
  // The editor edits a local project, so (in singleplayer) it spawns its own edit-mode server gated by a
  // one-off token they share, then connects as Role::editor with that token. Attaching to an existing
  // server (--host) instead uses the token from the launch options.
  if (m_options.launchLocalServer)
  {
    // A fresh per-launch token so only this editor can edit the server it just spawned. The --edit flag
    // is the capability gate; the token additionally fends off another local process on loopback.
    m_authToken = net::generateEditToken();

    m_serverProcess = std::make_unique<net::ServerProcess>();
    // --ephemeral makes the server exit when its last connection drops, so it can't outlive the editor.
    // Its own log file rather than the server's default: an editor and a client on one machine would
    // otherwise truncate and interleave the same one. This app's --log-file/--no-log-file are not
    // forwarded - the child's log is the child's. The token goes over the child's stdin, not its command line,
    // which other processes can read.
    // --client-timeout 0: the OS reports a dead local parent at once, and a debugger pause must not end the session.
    std::string arguments = "--edit --ephemeral --client-timeout 0 " + spawnedServerLogFileArgument("editor-server");
    m_sessionDebugScripts = editorScriptSettings::readDebug(*m_settings);
    arguments += net::debugScriptsArgument(*m_sessionDebugScripts);
    if (!m_options.project.empty())
    {
      arguments += " --project " + quotedProjectArgument(m_options.project);
    }
    std::string portArguments;
    if (!m_options.explicitPort)
    {
      m_portFile = net::uniquePortFilePath();
      portArguments = net::serverPortFileArguments(m_portFile);
    }
    if (portArguments.empty())
    {
      m_portFile.clear();
      portArguments = net::serverPortArgument(m_options.port);
    }
    arguments += portArguments;
    arguments += net::spawnedServerBindArgument();
    if (!m_serverProcess->launch("ECS3DServer", { .arguments = arguments, .token = m_authToken,
                                                  .showConsole = m_options.showServerConsole }))
    {
      Log::error(LogCategory::editor, "Failed to launch local server (ECS3DServer) next to this executable.");
      net::removePortFile(m_portFile);
      m_serverLaunchFailed = !m_portFile.empty();
      m_portFile.clear();
    }
  }
  else
  {
    m_authToken = m_options.authToken;
  }
}

EditorApp::~EditorApp()
{
  // The overlay lambda captures this and reaches m_selection/m_viewportGizmo/m_settings through it, but
  // other shared_ptr holders (GpuAssetCache, SettingsPanel, SaveUI, KeybindDispatcher) can keep m_renderer
  // - and its RenderingManager - alive past those members' own destruction, so the callback is dropped
  // here rather than left to outlive what it captures.
  m_sceneView->setOverlay({});

  // Released through the asset manager so the image outlives the last submitted frame that samples it.
  if (m_titleBarMark)
  {
    m_renderer->getAssetManager()->release(std::move(m_titleBarMark));
  }

  m_particlePanelView.clearOverlay();

  saveLayout();
  m_settings->flush();

  m_audio.reset();
  m_connector.reset();

  if (m_netClient)
  {
    m_netClient->disconnect();
  }

  if (!m_joined)
  {
    stopSpawnedServer();
  }

  if (m_host)
  {
    m_host->shutdown();
  }
}

bool EditorApp::isActive() const
{
  return m_renderer->isActive();
}

void EditorApp::run()
{
  struct LaneBinding {
    explicit LaneBinding(profile::Lane& target) : lane(target) { lane.bindToThisThread(); }
    ~LaneBinding()
    {
      lane.endSample(true);
      profile::Lane::unbindThisThread();
    }
    profile::Lane& lane;
  } binding(m_profileLane);

  while (isActive())
  {
    // The previous iteration's render() falls inside its own sample.
    m_profileLane.endSample(true);
    m_profileLane.beginSample();

    {
      ECS3D_PROFILE_SCOPE("Network in");

      pollConnector();

      const auto applyPendingMessages = [this] {
        net::Message message;
        while (m_joined && m_netClient->poll(message))
        {
          m_connectionTracker.onServerMessage();

          // A malformed message costs the message, not the session. Without this the exception escapes run()
          // and main exits, losing whatever was being edited.
          try
          {
            applyMessage(message);
          }
          catch (const std::exception& e)
          {
            logMessage("Error", std::string("Failed to apply a message from the server: ") + e.what());
          }
        }
      };

      applyPendingMessages();

      if (m_joined && m_netClient->takeConnectionLost())
      {
        // Messages queued before the drop can land after the last poll above.
        applyPendingMessages();

        m_connectionTracker.onLoss(!m_options.launchLocalServer);
        logMessage("Error", editorConnectionLogMessage(m_connectionTracker.state()));
        m_serverEditable = false;
        m_cursorWanted = false;
        m_remoteStats.disconnected();
        m_scriptFaults.clear();
        m_objectIds.clear();
        m_interpolator.stopMotion();
        // The server will never answer a released stroke's final-state request now.
        cancelTerrainStroke();

        if (!m_terrainUpload.done())
        {
          m_terrainUpload.clear();
          Log::warn(LogCategory::editor, "The terrain upload stopped because the connection was lost; "
            "open the project again to upload its terrain.");
        }
      }
    }

    // The input handling and panels below read transforms to make edits, which must start from the server's
    // newest values. variableUpdate puts the delayed ones back for drawing.
    holdEditedObjects();
    m_interpolator.settle(m_selection->items());

    updateScenePreview();
    refreshTerrainMode();
    flushTerrainMaterialName();

    {
      ECS3D_PROFILE_SCOPE("Input");

      updateCursorLock();

      if (m_joined)
      {
        sendInput();
      }

      handlePicking();

      m_keybindDispatcher->update();
    }

    pumpTerrainUpload();
    selectPlacedTerrain();

    saveLayoutIfRequested();

    m_settings->update();

    {
      ECS3D_PROFILE_SCOPE("Editor UI");

      updateServerStats();

      updateGui();
    }

    variableUpdate();
  }
}

void EditorApp::createRenderer()
{
  const bool vsync = framePacingSettings::readVsync(*m_settings, framePacingSettings::editorKeys);
  const int maxFps = framePacingSettings::readMaxFps(*m_settings, framePacingSettings::editorKeys);

  // Without this the engine ray traces wherever the device can; it ignores the request elsewhere.
  const auto renderingType = renderingSettings::load(*m_settings, renderingSettings::editorKey);

  const auto quality = renderQualitySettings::load(*m_settings);
  const auto graphicsQuality = graphicsQualitySettings::load(*m_settings);

  // Unlike the client, the editor keeps the custom ImGui style.
  vke::EngineConfig engineConfig {
    .window {
      .width = 1280,
      .height = 720,
      .title = "ECS3D Editor",
      .decoration = vke::WindowDecoration::custom
    },
    .camera {
      .position = { 0, 5, -50 }
    },
    .imGui {
      .maxTextures = 100,
      .styleSetup = [this]()
      {
        setupImGuiStyle();
        restoreLayout();
      }
    },
    .rendering {
      .rayTracingEnabled = usesRayTracing(renderingType),
      .presentMode = presentModeFor(vsync),
      .frameRateLimit = static_cast<double>(maxFps),
      .levelOfDetail = toLevelOfDetail(quality)
    },
    .assets {
      .residency {
        .maxTextureDimension = toMaxTextureDimension(quality),
        .finestModelLod = toFinestModelLod(quality)
      },
      .textureCompression = toTextureCompression(quality)
    }
  };

  setGraphicsQuality(engineConfig.rendering, graphicsQuality);

  m_renderer = std::make_shared<vke::VulkanEngine>(engineConfig);

  // Overrides the engine-config default above with whatever the user last set, so a restart comes back
  // at the tuned speed rather than resetting to 1x.
  m_renderer->getCamera()->setSpeed(editorCameraSettings::readSpeed(*m_settings));

  m_sceneView = m_renderer->getRenderingManager()->createView({
    .name = "Scene View",
    .presentation = vke::ViewPresentation::imGuiWindow,
    .camera = m_renderer->getCamera(),
    .directionalShadows = drawsDirectionalShadows(graphicsQuality),
    .resolution = toRenderResolution(graphicsQuality)
  });
  m_sceneViewName = m_sceneView->getName();

  const auto rendering = m_renderer->getRenderingManager();
  Log::info(LogCategory::editor, std::string("Rendering type: ") + renderingSettings::name(
    renderingSettings::supportedType(renderingType, rendering->supportsRayTracing())));

  Log::info(LogCategory::editor, "Render quality: " + renderQualitySettings::describe(
    withActiveCompression(quality, m_renderer->getAssetManager()->getTextureCompression())));

  Log::info(LogCategory::editor, "Graphics quality: " + graphicsQualitySettings::describe(
    graphicsQualitySettings::loadQuality(*m_settings), m_renderer->getGpuCapabilities().textureCompression));

  Log::info(LogCategory::editor, "Post processing: " + postProcessingSettings::describe(
    postProcessingSettings::load(*m_settings, postProcessingSettings::editorKeys)));

  Log::info(LogCategory::editor, "Frame pacing: vsync " + std::string(vsync ? "on" : "off") + " (present mode " +
            vke::toString(rendering->getActivePresentMode()) + "), " +
            (maxFps > 0 ? std::to_string(maxFps) + " fps limit" : std::string("no frame rate limit")));

  // Where a native frame still shows (the Wayland fallback), it follows the theme by luminance of the panel
  // token, the same surface the rest of the window is drawn on.
  const float panelLuminance = 0.299f * theme::panel.x + 0.587f * theme::panel.y + 0.114f * theme::panel.z;
  applyDarkTitleBar(m_renderer->getWindow()->getWindow(), panelLuminance < 0.5f);

  loadTitleBarMark();
}

void EditorApp::registerEditors()
{
  registerTransformEditor(*m_componentEditor);
  registerRigidBodyEditor(*m_componentEditor, m_assetRegistry.get());
  registerModelRendererEditor(*m_componentEditor, m_assetCache, m_assetRegistry.get());
  registerLightRendererEditor(*m_componentEditor);
  registerColliderEditors(*m_componentEditor, m_assetCache, m_assetRegistry.get(), m_terrainStore.get(),
                          [this](const std::shared_ptr<Terrain>& component) { drawTerrainSculpt(component); },
                          [this](const std::shared_ptr<Terrain>& component) { drawTerrainMaterials(component); });
  registerScriptEditor(*m_componentEditor, m_assetRegistry.get(), m_assetCache,
                       [this](const Component& script, const MixedFields& mixed) {
                         return scriptFaultLine(script, mixed.selected());
                       });
  registerPlayerControllerEditor(*m_componentEditor);
  registerCameraEditor(*m_componentEditor);
  registerConstantMotionEditor(*m_componentEditor);
  registerHingeJointEditor(*m_componentEditor);
  registerParticleEmitterEditor(*m_componentEditor, m_assetCache, m_assetRegistry.get());
  registerAudioSourceEditor(*m_componentEditor, m_assetCache, m_assetRegistry.get());
  registerAudioListenerEditor(*m_componentEditor);
  registerAnimatorEditor(*m_componentEditor, m_assetCache, m_assetRegistry.get(), &m_animatorPreview);
  registerEnvironmentEditor(*m_componentEditor);
  registerPostProcessingEditor(*m_componentEditor);
}

void EditorApp::setupKeybinds()
{
  m_keybindTable = std::make_shared<KeybindTable>();
  m_keybindTable->load(*m_settings);

  m_keybindDispatcher = std::make_shared<KeybindDispatcher>(m_renderer, m_keybindTable);

  m_keybindDispatcher->on(EditorAction::toggleGui, [this] { m_shouldDisplayGui = !m_shouldDisplayGui; });
  m_keybindDispatcher->on(EditorAction::toggleProfiler, [this] { m_profilerPanel->toggle(); });

  // requestUndo()/requestRedo() (EditorAppUndoMenu.cpp) add the in-flight gate on top of undo()/redo() -
  // the Edit menu calls the same two methods.
  m_keybindDispatcher->on(EditorAction::undo, [this] {
    if (!requestUndo())
    {
      m_keybindDispatcher->stopRepeat();
    }
  }, defaultKeyHold(EditorAction::undo));
  m_keybindDispatcher->on(EditorAction::redo, [this] {
    if (!requestRedo())
    {
      m_keybindDispatcher->stopRepeat();
    }
  }, defaultKeyHold(EditorAction::redo));

  m_keybindDispatcher->on(EditorAction::deleteSelection, [this] { m_objectGUIManager->requestDeleteSelection(); });
  m_keybindDispatcher->on(EditorAction::duplicateSelection, [this] {
    const auto scene = m_sceneManager->getCurrentScene();
    if (!m_objectGUIManager->duplicateSelection(scene ? scene->getObjectManager().get() : nullptr))
    {
      m_keybindDispatcher->stopRepeat();
    }
  }, defaultKeyHold(EditorAction::duplicateSelection));
  m_keybindDispatcher->on(EditorAction::cutSelection, [this] { m_objectGUIManager->cutSelection(currentObjects()); });
  m_keybindDispatcher->on(EditorAction::copySelection, [this] { m_objectGUIManager->copySelection(currentObjects()); });
  m_keybindDispatcher->on(EditorAction::pasteClipboard, [this] {
    m_objectGUIManager->pasteClipboard(currentObjects());
  });

  // gizmo::State snapshots mode/space at drag start, so switching mode mid-drag is safe - it just applies
  // to the next drag.
  m_keybindDispatcher->on(EditorAction::gizmoTranslate, [this] { m_viewportGizmo->setMode(gizmo::Mode::translate); });
  m_keybindDispatcher->on(EditorAction::gizmoRotate, [this] { m_viewportGizmo->setMode(gizmo::Mode::rotate); });
  m_keybindDispatcher->on(EditorAction::gizmoScale, [this] { m_viewportGizmo->setMode(gizmo::Mode::scale); });

  // Tool and radius keys only change the brush; terrainMode is the one that turns the mode on or off.
  m_keybindDispatcher->on(EditorAction::terrainMode, [this] { toggleTerrainMode(); });
  m_keybindDispatcher->on(EditorAction::terrainAdd, [this] { setTerrainTool(TerrainTool::add); });
  m_keybindDispatcher->on(EditorAction::terrainSubtract, [this] { setTerrainTool(TerrainTool::subtract); });
  m_keybindDispatcher->on(EditorAction::terrainSmooth, [this] { setTerrainTool(TerrainTool::smooth); });
  m_keybindDispatcher->on(EditorAction::terrainFlatten, [this] { setTerrainTool(TerrainTool::flatten); });
  m_keybindDispatcher->on(EditorAction::terrainPaint, [this] { setTerrainTool(TerrainTool::paint); });
  m_keybindDispatcher->on(EditorAction::terrainRadiusUp, [this] { growTerrainBrush(); });
  m_keybindDispatcher->on(EditorAction::terrainRadiusDown, [this] { shrinkTerrainBrush(); });

  // Save/Save As are registered later, once m_saveUI exists. focus stays in the table with no handler -
  // bindable and shown in Settings, but a no-op until a later feature gives it behavior.
}

namespace
{
// The engine begins the scene view window inside render() with the global style, so zeroing the padding for that
// call lets the scene image fill its dock node. The editor's own panels begin before render() and keep theirs.
class ScopedZeroWindowPadding
{
public:
  ScopedZeroWindowPadding()
    : m_saved(ImGui::GetStyle().WindowPadding)
  {
    ImGui::GetStyle().WindowPadding = ImVec2{0.0f, 0.0f};
  }

  // A content scale change inside render() rebuilds the whole style; its padding is the current one, not ours.
  ~ScopedZeroWindowPadding()
  {
    ImVec2& padding = ImGui::GetStyle().WindowPadding;

    if (padding.x == 0.0f && padding.y == 0.0f)
    {
      padding = m_saved;
    }
  }

  ScopedZeroWindowPadding(const ScopedZeroWindowPadding&) = delete;
  ScopedZeroWindowPadding& operator=(const ScopedZeroWindowPadding&) = delete;

private:
  ImVec2 m_saved;
};
}

void EditorApp::variableUpdate()
{
  const auto scene = m_sceneManager->getCurrentScene();
  const auto objectManager = scene ? scene->getObjectManager().get() : nullptr;

  const auto quality = graphicsQualitySettings::load(*m_settings);

  syncPreviewViews();
  applyViewSettings(quality);
  applyGraphicsQuality(quality);

  {
    ECS3D_PROFILE_SCOPE("Scene prep");

    m_terrainBinder->bind(*m_terrainStore, *m_sceneManager);
    m_interpolator.setDelay(
      interpolationSettings::readDelayMs(*m_settings, interpolationSettings::editorDelayKey) / 1000.0);
    m_interpolator.update();

    if (objectManager)
    {
      holdEditedObjects();
      m_interpolator.showMotion(*objectManager);
      retargetParticlePreview(*objectManager);
      m_renderSystem->setParticleFrame({m_sceneStatus, true, editorViewportSettings::readPreviewEffects(*m_settings),
                                        m_particlePreview.takeOverride(), m_particlePreview.target()});
      m_renderSystem->setAnimationFrame({ m_sceneStatus == SceneStatus::stopped, m_interpolator.shownTick() });
      updateAnimatorPreview(*objectManager);
      m_renderSystem->variableUpdate(*objectManager, *m_assetCache, m_inspectorPanel->getHighlightUUIDs());
    }

    drawParticlePreviewPanel(objectManager);
    // After the scene's update, which applies a pending asset reset.
    m_modelPreview->submit();

    dropStaleViewCamera(objectManager);
    m_renderSystem->setShownScene(m_projectPacker->getProjectLoadId(), scene ? scene->getUUID() : uuids::uuid{});
    applyViewCamera(objectManager);
    applyScenePostProcessing(objectManager, quality);

    RenderSystem::setGridVisible(*m_assetCache, shouldShowGrid(editorViewportSettings::readShowGrid(*m_settings),
                                                               objectManager && m_viewCameraObject));

    if (objectManager && shouldDrawLightGizmos(m_sceneStatus, m_renderer->getRenderingManager()->isRayTracingEnabled()))
    {
      m_renderSystem->drawLightGizmos(*objectManager, *m_assetCache, m_inspectorPanel->getHighlightUUIDs());
    }
  }

  {
    ECS3D_PROFILE_SCOPE("Audio");

    updateAudio();
  }

  {
    ECS3D_PROFILE_SCOPE("Renderer");

    const ScopedZeroWindowPadding sceneWithoutPadding;

    m_renderer->render();

    m_rendererTimings.record(m_renderer->getRenderingManager()->getProfiler()->getFrameStatistics(),
                             std::chrono::steady_clock::now());
  }
}

void EditorApp::updateAudio()
{
  const auto scene = m_sceneManager->getCurrentScene();

  // Every frame, so that a slider in the Settings panel is heard while it is dragged.
  applyAudioVolumes(*m_audio, audioSettings::load(*m_settings, audioSettings::editorKeys));
  m_audio->setProjectRoot(m_assetCache->getProjectRoot());
  m_audio->update({
    .status = m_connectionTracker.audibleStatus(m_sceneStatus),
    .scene = { m_projectPacker->getProjectLoadId(), scene ? scene->getUUID() : uuids::uuid{} },
    .objects = scene ? scene->getObjectManager().get() : nullptr,
    .playerSlot = m_playerSlot < 0 ? std::nullopt : std::optional(m_playerSlot),
    .fallbackListener = audioListenerFromView(m_renderSystem->viewParams(*m_assetCache).view),
    .assetResetCount = m_assetCache->getResetCount()
  });
}

// Every frame, so a change in the Settings panel shows at once. applyScenePostProcessing then puts the scene's post
// processing over the Scene View only.
void EditorApp::applyViewSettings(const graphicsQualitySettings::GraphicsQuality& quality) const
{
  const auto postProcess = toPostProcessSettings(graphicsQualitySettings::limitPostProcessing(
    postProcessingSettings::load(*m_settings, postProcessingSettings::editorKeys), quality));
  const auto type = renderingSettings::load(*m_settings, renderingSettings::editorKey);
  const auto shading = toViewShading(type);

  // Compared with the engine's state, so a value another editor wrote to the shared file takes effect too.
  const auto rendering = m_renderer->getRenderingManager();
  const bool rayTracing = usesRayTracing(renderingSettings::supportedType(type, rendering->supportsRayTracing()));
  if (rayTracing != rendering->isRayTracingEnabled())
  {
    applyRayTracing(*rendering, rayTracing);
  }

  for (const auto& view : { m_sceneView, m_particlePanelView.view() })
  {
    if (view)
    {
      // The fog is the scene's, which RenderSystem sets.
      auto settings = postProcess;
      settings.fog = view->getPostProcessSettings().fog;

      view->setPostProcessSettings(settings);
      view->setShading(shading);
    }
  }
}

// After the camera, over the player's settings applyViewSettings gave the Scene View.
void EditorApp::applyScenePostProcessing(const ObjectManager* objectManager,
                                         const graphicsQualitySettings::GraphicsQuality& quality) const
{
  const glm::vec3 camera = cameraPositionOf(m_renderSystem->viewParams(*m_assetCache).view);
  const auto blended = blendPostProcessing(
    postProcessingSettings::load(*m_settings, postProcessingSettings::editorKeys), objectManager, camera,
    &m_renderSystem->scenePreview());
  auto settings = toPostProcessSettings(graphicsQualitySettings::limitPostProcessing(blended, quality));
  settings.fog = m_sceneView->getPostProcessSettings().fog;

  m_sceneView->setPostProcessSettings(settings);
}

void EditorApp::dropStaleViewCamera(const ObjectManager* objectManager)
{
  // Drop a stale choice (the object left the scene, or lost its Camera) rather than freezing the viewport
  // on that camera's last pose.
  if (objectManager && m_viewCameraObject)
  {
    const auto object = objectManager->getObjectByUUID(*m_viewCameraObject);

    if (!object || !object->getComponent<Camera>(ComponentType::camera))
    {
      m_viewCameraObject.reset();
    }
  }
}

void EditorApp::applyViewCamera(const ObjectManager* objectManager)
{
  m_renderSystem->setFreeFlyFarPlane(editorCameraSettings::readViewDistance(*m_settings));

  // Look through the selected scene camera, or hand the viewport back to the editor's free-fly camera.
  if (objectManager && m_viewCameraObject)
  {
    m_renderSystem->updateCamera(*objectManager, *m_assetCache, m_viewCameraObject);
  }
  else
  {
    m_renderSystem->useFreeFlyCamera(*m_assetCache);
  }
}

void EditorApp::setupImGuiStyle()
{
  adoptImGuiContext(vke::ImGuiInstance::getImGuiContext());

  theme::applyStyle();

  // Otherwise dragging inside a window's body moves the window, so undocking the scene view into its own
  // OS window would drag that window instead of a gizmo handle under the cursor.
  ImGui::GetIO().ConfigWindowsMoveFromTitleBarOnly = true;
}

void EditorApp::restoreLayout()
{
  // No imgui.ini: the layout lives in the user's settings, so it follows the user rather than the build folder.
  ImGui::GetIO().IniFilename = nullptr;

  const auto layout = editorLayoutSettings::readRestorableImGuiLayout(*m_settings);

  if (!editorLayoutSettings::hasDockLayout(layout))
  {
    return;
  }

  ImGui::LoadIniSettingsFromMemory(layout.c_str(), layout.size());

  m_layoutRestored = true;
}

void EditorApp::saveLayoutIfRequested()
{
  adoptImGuiContext(vke::ImGuiInstance::getImGuiContext());

  ImGuiIO& io = ImGui::GetIO();

  // ImGui leaves the flag for the application to clear when it has no ini file.
  if (!io.WantSaveIniSettings)
  {
    return;
  }

  io.WantSaveIniSettings = false;

  saveLayout();
}

void EditorApp::saveLayout()
{
  adoptImGuiContext(vke::ImGuiInstance::getImGuiContext());

  size_t size = 0;
  const char* text = ImGui::SaveIniSettingsToMemory(&size);

  const std::string candidate(text, size);

  if (editorLayoutSettings::shouldReplaceLayout(editorLayoutSettings::readRestorableImGuiLayout(*m_settings), candidate))
  {
    editorLayoutSettings::writeImGuiLayout(*m_settings, candidate);
  }
}
