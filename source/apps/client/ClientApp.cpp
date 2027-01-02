#include "ClientApp.h"
#include <AudioPlayback.h>
#include <AudioSettings.h>
#include <AudioVolumeApply.h>
#include <ComponentRegistry.h>
#include <CursorGrab.h>
#include <CursorLockReplication.h>
#include <ComponentRegistration.h>
#include <ProjectChecksum.h>
#include <ProjectPaths.h>
#include <ProjectPacker.h>
#include <AssetBroadcast.h>
#include <EditBroadcast.h>
#include <Replication.h>
#include <PlayerSlots.h>
#include <assets/AssetRegistry.h>
#include <scenes/SceneManager.h>
#include <scenes/SceneAsset.h>
#include <terrain/TerrainBinding.h>
#include <terrain/TerrainStore.h>
#include <terrain/TerrainStreamFocus.h>
#include <objects/ObjectManager.h>
#include <objects/Object.h>
#include <GpuAssetCache.h>
#include <ImGuiContextAdoption.h>
#include <RenderSystem.h>
#include <InputCapture.h>
#include <KeyEventRecorder.h>
#include <InputView.h>
#include <PostProcessingBlend.h>
#include <PostProcessingConversion.h>
#include <GraphicsQualityConversion.h>
#include <RenderQualityConversion.h>
#include <objects/CameraSelection.h>
#include <NetClient.h>
#include <ManagedClientTransport.h>
#include <ServerArguments.h>
#include <PortFile.h>
#include <ServerConnector.h>
#include <ServerProcess.h>
#include <UserDataDirectory.h>
#include <ManagedHost.h>
#include <Log.h>
#include <ProfileScope.h>
#include <LogSetup.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/assets/AssetManager.h>
#include <VulkanEngine/components/window/Window.h>
#include <VulkanEngine/components/imGui/ImGuiInstance.h>
#include <VulkanEngine/components/profiler/Profiler.h>
#include <VulkanEngine/components/renderingManager/RenderingManager.h>
#include <VulkanEngine/components/renderingManager/View.h>
#include <VulkanEngine/components/renderingManager/ViewRules.h>
#include <VulkanEngine/components/window/PresentMode.h>
#include <ProfilerCharts.h>
#include <ClientDisplaySettings.h>
#include <FramePacingSettings.h>
#include <InterpolationSettings.h>
#include <PostProcessingSettings.h>
#include <RenderQualitySettings.h>
#include <RenderingSettings.h>
#include <RenderingTypeConversion.h>
#include <SettingsStore.h>
#include <imgui.h>
#include <glm/matrix.hpp>
#include <algorithm>
#include <chrono>
#include <exception>
#include <random>

namespace
{
  vke::PresentMode presentModeFor(const bool vsync)
  {
    return vsync ? vke::PresentMode::fifo : vke::PresentMode::immediate;
  }
}

ClientApp::ClientApp(ConnectOptions options)
  : m_options(std::move(options)),
    m_host(std::make_shared<ManagedHost>()),
    m_componentRegistry(std::make_shared<ComponentRegistry>()),
    m_assetRegistry(std::make_shared<AssetRegistry>()),
    m_terrainStore(std::make_shared<terrain::TerrainStore>()),
    m_terrainBinder(std::make_shared<terrain::TerrainBinder>()),
    m_sceneManager(std::make_shared<SceneManager>()),
    m_settings(std::make_unique<SettingsStore>(clientDisplaySettings::defaultFile()))
{
  // Boot the CLR from the net transport's runtimeconfig (the client only needs the socket assembly).
  m_host->init("net/Transport");

  m_statsMode = initialStatsOverlayMode(m_options.showStats);
  m_stateIntervalCounter = m_profileLane.counterId("stateInterval");

  registerDataComponents(*m_componentRegistry);

  m_projectPacker = std::make_shared<ProjectPacker>(m_assetRegistry.get(), m_sceneManager.get(), m_componentRegistry,
                                                  m_terrainStore.get());

  createRenderer();
  m_keyEventRecorder = std::make_unique<input::KeyEventRecorder>(m_renderer);
  m_cursorGrab = std::make_unique<input::CursorGrab>(m_renderer);

  m_assetCache = std::make_shared<GpuAssetCache>(m_renderer, m_assetRegistry.get());
  if (m_options.project.empty())
  {
    Log::info(LogCategory::client, "No project folder is set; project assets fall back to the built-in ones.");
  }
  else
  {
    m_assetCache->setProjectRoot(locateProject(m_options.project).root);
  }
  m_renderSystem = std::make_shared<RenderSystem>();
  m_renderSystem->setTerrainStore(m_terrainStore);
  m_renderSystem->setView(m_sceneView);
  m_renderSystem->setLimits(toRenderLimits(m_graphicsQuality));
  m_audio = std::make_unique<AudioPlayback>(*m_assetRegistry);
  m_windowStateListener = m_renderer->getWindow()->on<vke::WindowStateEvent>(
    [this](const vke::WindowStateEvent& event) {
      if (m_audio)
      {
        m_audio->windowStateChanged(event.minimized);
      }
    });
  m_audio->windowStateChanged(m_renderer->getWindow()->isMinimized());

  m_netClient = std::make_shared<net::NetClient>(std::make_shared<net::ManagedClientTransport>(m_host));

  if (!m_options.launchLocalServer || launchServer())
  {
    connectToServer();
  }
}

ClientApp::~ClientApp()
{
  // Silent from here on, however long the connection and the CLR take to close.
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

bool ClientApp::isActive() const
{
  return m_renderer->isActive();
}

void ClientApp::run()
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

      net::Message message;
      while (m_joined && m_netClient->poll(message))
      {
        if (message.getType() == net::MessageType::stateDelta)
        {
          m_stateUpdateGap.onStateDelta(std::chrono::steady_clock::now());
        }

        // A malformed message costs the message, not the session. Without this the exception escapes run()
        // and main exits, so one bad packet closes the window.
        try
        {
          applyMessage(message);
        }
        catch (const std::exception& e)
        {
          Log::error(LogCategory::client, std::string("Failed to apply a message from the server: ") + e.what());
          m_connectionNotice = "Received a malformed message; see the log for details.";
        }
      }

      if (const uint32_t gap = m_stateUpdateGap.takeFrameMax(); gap > 0)
      {
        m_profileLane.addCounter(m_stateIntervalCounter, gap);
      }

      if (m_joined && m_netClient->takeConnectionLost())
      {
        m_connectionLost = true;
        m_interpolator.stopMotion();
        m_loading.cancel();
        m_connectionNotice = "Connection to the server was lost.";
        m_scriptFaults.clear();
        m_objectIds.clear();
        Log::error(LogCategory::client, m_connectionNotice);
      }
    }

    {
      ECS3D_PROFILE_SCOPE("Input");

      updateCursorLock();

      if (m_joined && !m_loading.covering())
      {
        sendInput();
      }
      else if (m_joined)
      {
        // Dropped rather than replayed at the player once the screen lifts, and the held state is then sent anew.
        static_cast<void>(m_keyEventRecorder->take());
        m_inputSent = false;
      }
    }

    displayConnectionNotice();

    if (ImGui::IsKeyPressed(ImGuiKey_F3, false) && !ImGui::GetIO().WantTextInput)
    {
      m_statsMode = nextStatsOverlayMode(m_statsMode);
    }

    if (ImGui::IsKeyPressed(ImGuiKey_F11, false) && !ImGui::GetIO().WantTextInput)
    {
      toggleFullscreen();
    }

    displaySoundControls();

    displayScriptFaults();

    m_settings->update();

    displayStatsOverlay();

    variableUpdate();
  }
}

void ClientApp::updateCursorLock()
{
  auto inputs = m_cursorGrab->readInputs(*m_sceneView);
  inputs.wanted = m_cursorWanted && !m_connectionLost;
  inputs.menuOpen = inputs.menuOpen || m_showSoundControls || m_connector || m_loading.covering() || !m_connectionNotice.empty();
  inputs.sceneRunning = m_sceneStatus == SceneStatus::running;
  inputs.throughPlayerCamera = resolvePlayerCamera().has_value();

  m_cursorLock.update(inputs);
  m_cursorGrab->set(m_cursorLock.isLocked());
}

void ClientApp::sendInput()
{
  auto snapshot = input::capture(*m_renderer, m_keyEventRecorder->take());
  m_cursorLock.filterCapture(snapshot);

  std::optional<uuids::uuid> viewCamera;
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    if (const auto camera = findActiveCamera(*scene->getObjectManager(), resolvePlayerCamera()))
    {
      viewCamera = camera->getUUID();
    }
  }

  const auto rect = m_sceneView->getRect();
  const input::ViewRect viewRect{ rect.x, rect.y, rect.width, rect.height };
  const auto& mousePos = ImGui::GetIO().MousePos;
  input::setView(snapshot, mousePos.x, mousePos.y, viewRect, snapshot.focused ? viewCamera : std::nullopt);

  if (m_cursorLock.isLocked())
  {
    const auto origin = ImGui::GetMainViewport()->Pos;
    input::pinToViewCenter(snapshot, viewRect, origin.x, origin.y);
  }

  // Clicks and scrolling on the sound window are not the game's.
  if (m_showSoundControls && ImGui::GetIO().WantCaptureMouse)
  {
    snapshot.buttons = 0;
    snapshot.scrollY = 0.0f;
  }

  // Discrete state we de-dup on (don't resend an unchanged keyboard/button/cursor every frame). Cursor
  // position is included so mouse movement triggers a send; delta rides along in the same message.
  const bool discreteChanged = !m_inputSent
    || snapshot.keys != m_lastInputKeys
    || snapshot.focused != m_lastInputFocused
    || snapshot.buttons != m_lastButtons
    || snapshot.mouseX != m_lastMouseX
    || snapshot.mouseY != m_lastMouseY
    || snapshot.view != m_lastView;

  // Scroll and movement are per-frame amounts with no resting position, so they are sent on any frame they are
  // non-zero (a locked cursor's position never changes). Key events likewise.
  const bool scrolled = snapshot.scrollY != 0.0f;
  const bool moved = snapshot.mouseDeltaX != 0.0f || snapshot.mouseDeltaY != 0.0f;

  if (m_inputSent && !discreteChanged && !scrolled && !moved && snapshot.keyEvents.empty())
  {
    return;
  }

  m_lastInputKeys = snapshot.keys;
  m_lastInputFocused = snapshot.focused;
  m_lastButtons = snapshot.buttons;
  m_lastMouseX = snapshot.mouseX;
  m_lastMouseY = snapshot.mouseY;
  m_lastView = snapshot.view;
  m_inputSent = true;

  m_netClient->send(replication::buildInputState(input::toPayload(snapshot)));
}

void ClientApp::displayConnecting()
{
  const auto viewport = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(viewport->GetCenter().x, viewport->GetCenter().y), ImGuiCond_Always, ImVec2(0.5f, 0.5f));

  constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove
    | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;

  ImGui::Begin("Connecting", nullptr, flags);
  if (m_connector->state() == net::ServerConnector::State::cancelled)
  {
    ImGui::TextUnformatted("Canceling...");
  }
  else
  {
    ImGui::TextUnformatted(m_connector->progressText().c_str());
    ImGui::Text("%d s", static_cast<int>(m_connector->elapsed().count()));
    if (ImGui::Button("Cancel"))
    {
      m_connector->cancel();
    }
  }
  ImGui::End();
}

void ClientApp::displayConnectionNotice()
{
  // Until the connector is gone, which after Cancel can take as long as the attempt in progress.
  if (m_connector)
  {
    displayConnecting();
    return;
  }

  if (m_connectionNotice.empty())
  {
    return;
  }

  // No automatic reconnect: this is a dead end for the session, so the notice stays up until the user
  // closes the window rather than clearing itself.
  const auto viewport = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(viewport->GetCenter().x, viewport->GetCenter().y), ImGuiCond_Always, ImVec2(0.5f, 0.5f));

  constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove
    | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;

  ImGui::Begin("Connection Notice", nullptr, flags);
  ImGui::TextUnformatted(m_connectionNotice.c_str());
  if (ImGui::Button("Close"))
  {
    glfwSetWindowShouldClose(m_renderer->getWindow()->getWindow(), true);
  }
  ImGui::End();
}

void ClientApp::displaySoundControls()
{
  if (ImGui::IsKeyPressed(ImGuiKey_F2, false) && !ImGui::GetIO().WantTextInput)
  {
    m_showSoundControls = !m_showSoundControls;
  }

  if (!m_showSoundControls)
  {
    return;
  }

  const auto viewport = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

  constexpr auto flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize
    | ImGuiWindowFlags_NoSavedSettings;

  if (ImGui::Begin("Sound", &m_showSoundControls, flags))
  {
    auto volumes = audioSettings::load(*m_settings, audioSettings::clientKeys);
    const auto slider = [](const char* label, float& volume) {
      return ImGui::SliderFloat(label, &volume, audioSettings::minVolume, audioSettings::maxVolume, "%.2f",
                                ImGuiSliderFlags_AlwaysClamp);
    };

    // Not short-circuited: every slider has to draw each frame.
    bool changed = slider("Master", volumes.master);
    changed |= slider("Music", volumes.music);
    changed |= slider("Effects", volumes.effects);
    changed |= slider("Ambience", volumes.ambience);
    changed |= slider("Voice", volumes.voice);

    if (changed)
    {
      audioSettings::save(*m_settings, audioSettings::clientKeys, volumes);
    }
  }
  ImGui::End();
}

void ClientApp::displayScriptFaults() const
{
  const auto line = scriptFaultText::clientLine(m_scriptFaults.report());
  if (line.empty())
  {
    return;
  }

  const auto viewport = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + 8.0f, viewport->WorkPos.y + viewport->WorkSize.y - 8.0f),
                          ImGuiCond_Always, ImVec2(0.0f, 1.0f));
  ImGui::SetNextWindowBgAlpha(0.55f);

  constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs
    | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing
    | ImGuiWindowFlags_NoNav;

  if (ImGui::Begin("Script Faults", nullptr, flags))
  {
    ImGui::TextUnformatted(line.c_str());
  }
  ImGui::End();
}

void ClientApp::displayStatsOverlay()
{
  m_inboundRates.update(m_netClient->traffic().totalIn(), std::chrono::steady_clock::now());

  if (m_statsMode == StatsOverlayMode::off)
  {
    return;
  }

  ECS3D_PROFILE_SCOPE("Profiler");

  const auto& history = m_profileLane.history();
  const auto summary = profile::summarizeLane(history, profile::windowSize(history, 1.0));

  const auto viewport = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - 8.0f, viewport->WorkPos.y + 8.0f),
                          ImGuiCond_Always, ImVec2(1.0f, 0.0f));
  ImGui::SetNextWindowBgAlpha(0.55f);

  constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs
    | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing
    | ImGuiWindowFlags_NoNav;

  if (ImGui::Begin("Stats Overlay", nullptr, flags))
  {
    ImGui::Text("%.1f ms  %.0f fps", summary.averageMillis, summary.samplesPerSecond);
    ImGui::Text("net %.1f KB/s", m_inboundRates.totalBytesPerSecond() / 1024.0);
    ImGui::Text("interpolation %d ms",
                interpolationSettings::readDelayMs(*m_settings, interpolationSettings::clientDelayKey));

    if (m_statsMode == StatsOverlayMode::detailed)
    {
      displayDetailedStats();
    }
  }
  ImGui::End();
}

void ClientApp::displayDetailedStats()
{
  const auto& history = m_profileLane.history();

  constexpr float chartWidth = 360.0f;
  constexpr double chartSeconds = 5.0;

  const auto nodes = profile::viewNodes(m_profileLane.tree());
  const auto groups = profile::displayGroups(profile::LaneKind::frame);
  const auto groupOfNode = profile::groupOfNodes(profile::LaneKind::frame, nodes);
  const std::size_t window = profile::windowSize(history, chartSeconds);
  const double scaleMillis = profile::autoScaleMillis(statsOverlay::p99WallMicros(history, window));
  const auto columns = profile::buildColumns(history, window, nodes, groupOfNode, 0,
                                             static_cast<std::size_t>(chartWidth));
  const float chartHeight = ImGui::GetFontSize() * 4.0f;

  if (ImGui::BeginChild("##statsChart", ImVec2(chartWidth, chartHeight), 0,
                        ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoScrollbar))
  {
    profilerCharts::drawStackedBars(columns, groups, scaleMillis, std::nullopt, 0, chartHeight);
  }
  ImGui::EndChild();

  for (const auto& line : rendererTimings::overlayLines(m_rendererTimings, chartSeconds, 5))
  {
    ImGui::TextUnformatted(line.c_str());
  }

  const auto intervals = statsOverlay::summarizeIntervals(history, window, m_stateIntervalCounter);
  if (intervals.count == 0)
  {
    ImGui::TextUnformatted("state updates: none");
  }
  else
  {
    ImGui::Text("state updates  avg %.1f ms  p95 %.1f ms  max %.1f ms", intervals.averageMillis,
                intervals.p95Millis, intervals.maxMillis);
  }

  const auto& rows = m_inboundRates.rows();
  for (std::size_t i = 0; i < rows.size() && i < 5; ++i)
  {
    ImGui::Text("%.*s  %.1f KB/s", static_cast<int>(rows[i].name.size()), rows[i].name.data(),
                rows[i].bytesPerSecond / 1024.0);
  }

  ImGui::Text("last snapshot  %.1f KB", static_cast<double>(m_lastSnapshotBytes) / 1024.0);
}

bool ClientApp::launchServer()
{
  // Singleplayer: spawn a local server (same netcode path as remote, just over loopback).
  m_serverProcess = std::make_unique<net::ServerProcess>();
  // --ephemeral: this spawned server should exit when its last connection drops, so it can't outlive
  // the client if it connected; one the client never reached ends when its stdin pipe closes.
  // Its own log file rather than the server's default: a client and an editor on one machine would
  // otherwise truncate and interleave the same one. This app's --log-file/--no-log-file are not
  // forwarded - the child's log is the child's.
  // --client-timeout 0: the OS reports a dead local parent at once, and a debugger pause must not end the session.
  std::string arguments = "--ephemeral --client-timeout 0 " + spawnedServerLogFileArgument("client-server");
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
  if (!m_options.project.empty())
  {
    arguments += " --project " + quotedProjectArgument(m_options.project);
  }
  if (!m_serverProcess->launch("ECS3DServer", { .arguments = arguments,
                                                .showConsole = m_options.showServerConsole }))
  {
    m_connectionNotice = "Failed to launch local server (ECS3DServer) next to this executable.";
    Log::error(LogCategory::client, m_connectionNotice);
    if (!m_portFile.empty())
    {
      stopSpawnedServer();
      return false;
    }
  }

  return true;
}

void ClientApp::connectToServer()
{
  net::ServerConnector::Hooks hooks;
  hooks.attempt = [client = m_netClient, host = m_options.host](const int port) {
    return client->connect(host, port, net::Role::player, "");
  };
  hooks.close = [client = m_netClient] { client->disconnect(); };
  if (m_serverProcess)
  {
    hooks.childExited = [process = m_serverProcess.get()] { return process->hasExited(); };
  }

  m_netClient->holdSends();
  m_connector = std::make_unique<net::ServerConnector>(
    net::ServerConnector::Target { .host = m_options.host, .port = m_options.port, .portFile = m_portFile },
    std::move(hooks));
}

void ClientApp::pollConnector()
{
  if (!m_connector || !m_connector->finished())
  {
    return;
  }

  switch (m_connector->state())
  {
    case net::ServerConnector::State::connected:
      joinServer();
      break;
    case net::ServerConnector::State::failed:
      m_connectionNotice = m_connector->failureText(spawnedServerLogFile("client-server"));
      Log::error(LogCategory::client, m_connectionNotice);
      break;
    default:
      m_connectionNotice = "Connecting was canceled.";
      Log::info(LogCategory::client, m_connectionNotice);
      break;
  }

  m_connector.reset();

  if (!m_joined)
  {
    stopSpawnedServer();
  }
}

void ClientApp::joinServer()
{
  m_options.port = m_connector->port();
  m_portFile.clear();
  m_netClient->releaseSends();
  m_joined = true;

  // A random per-session tag so the server can echo back this client's player slot (see handlePlayerSlot).
  std::random_device rd;
  m_joinNonce = (static_cast<uint64_t>(rd()) << 32) ^ rd();

  // Ask the server for the initial Snapshot, tagged with our nonce so the reply's slot is identifiable.
  net::Message message(net::MessageType::join);
  message.write(m_joinNonce);
  m_netClient->send(message);

  beginLoading();
}

void ClientApp::stopSpawnedServer()
{
  m_serverProcess.reset();

  if (!m_portFile.empty())
  {
    net::removePortFile(m_portFile);
    m_portFile.clear();
  }
}

void ClientApp::createRenderer()
{
  const bool vsync = framePacingSettings::resolveVsync(*m_settings, framePacingSettings::clientKeys, m_options.vsync);
  const int maxFps = framePacingSettings::resolveMaxFps(*m_settings, framePacingSettings::clientKeys, m_options.maxFps);

  // Without this the engine ray traces wherever the device can; it ignores the request elsewhere.
  const auto renderingType = renderingSettings::load(*m_settings, renderingSettings::clientKey);

  // Graphics quality and model and texture detail are one choice for both apps, set in the editor and only read here.
  const SettingsStore shared(SettingsStore::defaultFile());
  const auto quality = renderQualitySettings::load(shared);
  m_graphicsQuality = graphicsQualitySettings::load(shared);

  // The client is a lightweight view, so no custom ImGui style.
  vke::EngineConfig engineConfig {
    .window {
      .width = 1280,
      .height = 720,
      .title = "ECS3D Client",
      .fullscreen = clientDisplaySettings::startsFullscreen(*m_settings, m_options.windowed)
    },
    .camera {
      .position = { 0, 5, -50 }
    },
    .imGui {
      .useDockspace = false,
      .maxTextures = 100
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

  setGraphicsQuality(engineConfig.rendering, m_graphicsQuality);

  m_renderer = std::make_shared<vke::VulkanEngine>(engineConfig);
  const auto postProcessing = postProcessingSettings::load(*m_settings, postProcessingSettings::clientKeys);

  m_sceneView = m_renderer->getRenderingManager()->createView({
    .name = "Scene View",
    .presentation = vke::ViewPresentation::mainWindow,
    .camera = m_renderer->getCamera(),
    .directionalShadows = drawsDirectionalShadows(m_graphicsQuality),
    .shading = toViewShading(renderingType),
    .postProcess = toPostProcessSettings(
      graphicsQualitySettings::limitPostProcessing(postProcessing, m_graphicsQuality)),
    .resolution = toRenderResolution(m_graphicsQuality)
  });

  logFramePacing(vsync);
  Log::info(LogCategory::client, std::string("Rendering type: ") + renderingSettings::name(
    renderingSettings::supportedType(renderingType, m_renderer->getRenderingManager()->supportsRayTracing())));
  Log::info(LogCategory::client, "Render quality: " + renderQualitySettings::describe(
    withActiveCompression(quality, m_renderer->getAssetManager()->getTextureCompression())));
  Log::info(LogCategory::client, "Graphics quality: " + graphicsQualitySettings::describe(
    { m_graphicsQuality, quality }, m_renderer->getGpuCapabilities().textureCompression));
  Log::info(LogCategory::client, "Post processing: " + postProcessingSettings::describe(postProcessing));

  // ImGui lives in the VulkanEngine library, so this executable's copy of the context pointer starts null.
  adoptImGuiContext(vke::ImGuiInstance::getImGuiContext());
}

void ClientApp::logFramePacing(const bool vsyncRequested) const
{
  const auto rendering = m_renderer->getRenderingManager();
  const vke::PresentMode active = rendering->getActivePresentMode();
  const double limit = rendering->getFrameRateLimit();

  const std::string limitText = limit > 0.0 ? "limited to " + std::to_string(static_cast<int>(limit)) + " fps"
                                            : "no frame rate limit";
  const bool vsyncOn = active == vke::PresentMode::fifo || active == vke::PresentMode::fifoRelaxed;

  Log::info(LogCategory::client, std::string("Frame pacing: vsync ") + (vsyncOn ? "on" : "off") + " (present mode "
    + vke::toString(active) + "), " + limitText);

  if (!vsyncRequested && active != vke::PresentMode::immediate)
  {
    Log::warn(LogCategory::client, std::string("Vsync off is not fully available on this display; presenting with ")
      + vke::toString(active) + " instead, so frames still follow the display's refresh.");
  }
}

void ClientApp::toggleFullscreen()
{
  const auto window = m_renderer->getWindow();
  window->setFullscreen(!window->isFullscreen());

  // Read back rather than store the request: the switch fails when there is no monitor to go fullscreen on.
  const bool fullscreen = window->isFullscreen();
  clientDisplaySettings::writeFullscreen(*m_settings, fullscreen);

  Log::info(LogCategory::client, fullscreen ? "Switched to fullscreen." : "Switched to windowed mode.");
}

void ClientApp::variableUpdate()
{
  {
    ECS3D_PROFILE_SCOPE("Scene prep");

    m_terrainBinder->bind(*m_terrainStore, *m_sceneManager);
    m_interpolator.setDelay(
      interpolationSettings::readDelayMs(*m_settings, interpolationSettings::clientDelayKey) / 1000.0);
    m_interpolator.update();

    RenderSystem::setGridVisible(*m_assetCache, false);

    if (const auto scene = m_sceneManager->getCurrentScene())
    {
      m_interpolator.showMotion(*scene->getObjectManager());
      m_renderSystem->setParticleFrame({m_sceneStatus, false, false});
      m_renderSystem->setAnimationFrame({ m_sceneStatus == SceneStatus::stopped, m_interpolator.shownTick() });
      // This client's own player camera (the object with our PlayerController slot + a Camera); nullopt falls back
      // to the scene's first active camera / free-fly.
      const auto playerCamera = resolvePlayerCamera();
      m_renderSystem->setViewer(PlayerViewer<vke::ViewMask>{
        m_playerSlot < 0 ? std::nullopt : std::optional(m_playerSlot),
        cameraPlayerOf(*scene->getObjectManager(), playerCamera), m_sceneView->getViewMask() });
      m_assetCache->setSceneCovered(m_loading.covering());

      if (m_hiddenWalks.due(m_loading.covering(), m_assetCache->loadStatus()))
      {
        m_renderSystem->variableUpdate(*scene->getObjectManager(), *m_assetCache);
      }
      else
      {
        m_assetCache->applyPendingReset();
        m_assetCache->advanceLoads({});
      }

      m_renderSystem->setShownScene(m_projectPacker->getProjectLoadId(), scene->getUUID());

      m_renderSystem->updateCamera(*scene->getObjectManager(), *m_assetCache, playerCamera);
    }

    applyScenePostProcessing();
  }

  updateLoading();

  {
    ECS3D_PROFILE_SCOPE("Audio");

    updateAudio();
  }

  {
    ECS3D_PROFILE_SCOPE("Renderer");

    m_renderer->render();

    m_rendererTimings.record(m_renderer->getRenderingManager()->getProfiler()->getFrameStatistics(),
                             std::chrono::steady_clock::now());
  }
}

// After the camera, since a volume's weight depends on where it is.
void ClientApp::applyScenePostProcessing() const
{
  const auto scene = m_sceneManager->getCurrentScene();
  const glm::vec3 camera = cameraPositionOf(m_renderSystem->viewParams(*m_assetCache).view);
  const auto blended = blendPostProcessing(
    postProcessingSettings::load(*m_settings, postProcessingSettings::clientKeys),
    scene ? scene->getObjectManager().get() : nullptr, camera, &m_renderSystem->scenePreview());
  auto settings = toPostProcessSettings(graphicsQualitySettings::limitPostProcessing(blended, m_graphicsQuality));
  settings.fog = m_sceneView->getPostProcessSettings().fog;

  m_sceneView->setPostProcessSettings(settings);
}

void ClientApp::beginLoading()
{
  m_loading.begin();
  releaseInput();
}

void ClientApp::releaseInput()
{
  // Unfocused, with no keys or buttons.
  m_netClient->send(replication::buildInputState({}));
}

void ClientApp::updateLoading()
{
  if (!m_loading.covering())
  {
    return;
  }

  SceneLoadingStatus status;

  if (!m_loading.awaitingSnapshot())
  {
    const auto scene = m_sceneManager->getCurrentScene();
    const auto camera = glm::vec3(glm::inverse(m_renderSystem->viewParams(*m_assetCache).view)[3]);

    status = scene ? sceneLoadingStatus(*scene->getObjectManager(), *m_terrainStore, camera,
                                        m_loading.focuses(),
                                        [this](const uuids::uuid& terrain, const terrain::SampleBox& held,
                                               const glm::vec3 point, const float radius) {
                                          return m_assetCache->terrainPendingNear(terrain, held, point, radius);
                                        })
                   : SceneLoadingStatus{ true, 1.0f, false };
    // Only a drawn scene advances the loads, so without one there is nothing to wait for.
    if (scene)
    {
      status.assets = m_hiddenWalks.reported(m_assetCache->loadStatus());
    }

    status.playerCameraMissing = m_sceneStatus == SceneStatus::running && m_playerSlot >= 0
      && !resolvePlayerCamera().has_value();
  }

  switch (m_loading.update(status))
  {
    case LoadingGate::Event::loaded:
      Log::info(LogCategory::client, "Scene loaded in " + std::to_string(m_loading.elapsedSeconds()) + " s.");
      break;
    case LoadingGate::Event::timedOut:
      Log::warn(LogCategory::client, "The scene was still loading after "
        + std::to_string(static_cast<int>(m_loading.elapsedSeconds())) + " s; showing it as it is.");
      break;
    case LoadingGate::Event::none:
      displayLoading(status.assets);
      break;
  }
}

void ClientApp::displayLoading(const AssetLoadStatus& assets) const
{
  const auto viewport = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(viewport->Pos);
  ImGui::SetNextWindowSize(viewport->Size);

  // Stays behind the other windows, so notices and overlays remain readable.
  constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove
    | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus
    | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;

  ImVec4 background = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
  background.w = 1.0f;
  ImGui::PushStyleColor(ImGuiCol_WindowBg, background);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);

  if (ImGui::Begin("Loading", nullptr, flags))
  {
    constexpr float barWidth = 320.0f;
    const float left = (viewport->Size.x - barWidth) * 0.5f;

    ImGui::SetCursorPos(ImVec2(left, viewport->Size.y * 0.5f - ImGui::GetTextLineHeightWithSpacing()));
    ImGui::TextUnformatted(loadingText(assets).c_str());
    ImGui::SetCursorPosX(left);
    ImGui::ProgressBar(m_loading.progress(), ImVec2(barWidth, 0.0f));
  }
  ImGui::End();

  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
}

void ClientApp::updateAudio() const
{
  const auto scene = m_sceneManager->getCurrentScene();

  // Every frame, so that what is heard always matches the stored volumes.
  applyAudioVolumes(*m_audio, audioSettings::load(*m_settings, audioSettings::clientKeys));
  m_audio->setProjectRoot(m_assetCache->getProjectRoot());
  m_audio->update({
    .status = m_connectionLost ? SceneStatus::stopped : m_sceneStatus,
    .scene = { m_projectPacker->getProjectLoadId(), scene ? scene->getUUID() : uuids::uuid{} },
    .objects = scene ? scene->getObjectManager().get() : nullptr,
    .playerSlot = m_playerSlot < 0 ? std::nullopt : std::optional(m_playerSlot),
    .fallbackListener = audioListenerFromView(m_renderSystem->viewParams(*m_assetCache).view),
    .assetResetCount = m_assetCache->getResetCount()
  });
}

void ClientApp::applyMessage(const net::Message& message)
{
  m_interpolator.beforeApply(message);

  switch (message.getType())
  {
    case net::MessageType::snapshot:
      handleSnapshot(message);
      break;

    case net::MessageType::stateDelta:
      handleStateDelta(message);
      break;

    case net::MessageType::terrainChunks:
      handleTerrainChunks(message);
      break;

    case net::MessageType::editComponent:
      handleEditComponent(message);
      break;

    case net::MessageType::playerSlot:
      handlePlayerSlot(message);
      break;

    case net::MessageType::sceneStatus:
      handleSceneStatus(message);
      break;

    case net::MessageType::cursorLock:
      m_cursorWanted = replication::readCursorLock(message);
      break;

    case net::MessageType::projectChecksum:
      handleProjectChecksum(message);
      break;

    case net::MessageType::scriptFaults:
      m_scriptFaults.receive(message);
      break;

    default:
      applyStructureMessage(message);
      break;
  }
}

void ClientApp::applyStructureMessage(const net::Message& message)
{
  switch (message.getType())
  {
    case net::MessageType::sceneEdit:
      handleSceneEdit(message);
      break;

    case net::MessageType::objectIds:
      m_objectIds.receive(message);
      break;

    case net::MessageType::motionSegments:
      if (const auto scene = m_sceneManager->getCurrentScene())
      {
        m_interpolator.receiveMotion(*scene->getObjectManager(), message, m_objectIds);
      }
      break;

    case net::MessageType::objectSpawned:
      handleObjectSpawned(message);
      break;

    case net::MessageType::objectDestroyed:
      handleObjectDestroyed(message);
      break;

    case net::MessageType::objectComponentsChanged:
      handleObjectComponentsChanged(message);
      break;

    case net::MessageType::addAsset:
    case net::MessageType::renameAsset:
    case net::MessageType::removeAsset:
    case net::MessageType::setModelSkeleton:
      handleAssetChange(message);
      break;

    default:
      m_audio->receive(message);
      break;
  }
}

void ClientApp::handleSnapshot(const net::Message& message)
{
  ECS3D_PROFILE_SCOPE("Snapshot apply");

  const auto currentSceneUUID = [this]
  {
    const auto current = m_sceneManager->getCurrentScene();
    return current ? std::optional(current->getUUID()) : std::nullopt;
  };
  const auto heldScene = currentSceneUUID();

  // Full state on join: rebuild the replicated scene from the packed project blob.
  m_projectPacker->unpack(message);
  m_driftDetector.noteSnapshot();
  const bool newProject = m_terrainSync.observeSnapshot(*m_terrainStore, m_projectPacker->getProjectLoadId());
  m_lastSnapshotBytes = message.size();

  const auto scene = m_sceneManager->getCurrentScene();
  Log::info(LogCategory::client, "Applied snapshot (" + std::to_string(message.size()) + " bytes). Current scene: "
    + (scene ? scene->getName() : "<none>") + " ("
    + std::to_string(scene ? scene->getObjectManager()->getAllObjects().size() : 0) + " objects).");

  if (newProject)
  {
    // The server restarts a new project's streams from each terrain's origin.
    beginLoading();
    m_loading.snapshotApplied({});
  }
  else if (m_loading.awaitingSnapshot())
  {
    // The server orders a join's stream from the player's position, or the world origin without one.
    const auto player = scene && m_playerSlot >= 0
      ? terrain::playerPosition(*scene->getObjectManager(), m_playerSlot) : std::nullopt;
    m_loading.snapshotApplied(scene
      ? streamFocuses(*scene->getObjectManager(), *m_terrainStore, player.value_or(glm::vec3(0.0f)))
      : StreamFocuses{});
  }
  else if (m_loading.changeScene(heldScene, currentSceneUUID()))
  {
    releaseInput();
  }
}

void ClientApp::handleTerrainChunks(const net::Message& message)
{
  const auto outcome = m_terrainSync.apply(*m_terrainStore, *m_sceneManager, message);

  for (const auto& line : outcome.log)
  {
    Log::write(line.level, LogCategory::client, line.text);
  }
}

void ClientApp::handleStateDelta(const net::Message& message) const
{
  const auto scene = m_sceneManager->getCurrentScene();

  if (scene)
  {
    m_interpolator.receive(*scene->getObjectManager(), message, m_objectIds);
  }
}

void ClientApp::handleEditComponent(const net::Message& message) const
{
  // The server applied an editor's component change; mirror it into the replicated scene. A missed edit
  // is logged rather than silently dropped, so a real desync is distinguishable from the ordinary case
  // of a rebroadcast for an object this view has not been sent yet or has already dropped.
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    const auto result = replication::applyComponentEdit(*scene->getObjectManager(), message);
    replication::logMissedComponentEdit(result, message, LogCategory::client);
  }
}

void ClientApp::handleAssetChange(const net::Message& message) const
{
  replication::applyAssetBroadcast(*m_assetRegistry, *m_sceneManager, m_componentRegistry, message,
                                   LogCategory::client);
}

void ClientApp::handleSceneEdit(const net::Message& message) const
{
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    replication::applyReplayedEdit(*scene, message, m_assetRegistry.get(), LogCategory::client);
  }
}

void ClientApp::handleObjectSpawned(const net::Message& message) const
{
  // A script spawned an object at runtime; splice the packed object into the replicated scene.
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    replication::applyObjectSpawned(*scene->getObjectManager(), message);
  }
}

void ClientApp::handleObjectDestroyed(const net::Message& message) const
{
  // A script destroyed an object at runtime; drop it from the replicated scene.
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    replication::applyObjectDestroyed(*scene->getObjectManager(), message);
  }
}

void ClientApp::handleObjectComponentsChanged(const net::Message& message) const
{
  // A script added/removed a component on an object that already exists here; reconcile it in place.
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    replication::applyObjectComponentsChanged(*scene->getObjectManager(), message);
  }
}

void ClientApp::handlePlayerSlot(const net::Message& message) const
{
  // The server broadcasts every client's slot assignment; keep only the one tagged with our own nonce.
  const auto payload = replication::parsePlayerSlot(message);

  if (payload && payload->nonce == m_joinNonce)
  {
    m_playerSlot = payload->slot;
  }
}

void ClientApp::handleSceneStatus(const net::Message& message)
{
  m_audio->receive(message);

  if (const auto status = replication::parseSceneStatus(message))
  {
    m_sceneStatus = *status;
  }
}

void ClientApp::handleProjectChecksum(const net::Message& message)
{
  if (replication::observeProjectChecksum(m_driftDetector, message, *m_assetRegistry, *m_sceneManager))
  {
    Log::warn(LogCategory::client, "This view's project differs from the server's; requesting a snapshot.");
    m_netClient->send(replication::buildSnapshotRequest());
  }
}

std::optional<uuids::uuid> ClientApp::resolvePlayerCamera() const
{
  if (m_playerSlot < 0)
  {
    return std::nullopt;
  }

  const auto scene = m_sceneManager->getCurrentScene();
  if (!scene)
  {
    return std::nullopt;
  }

  // Our player object is the one whose PlayerController holds our slot; render through its Camera.
  return findPlayerCamera(*scene->getObjectManager(), m_playerSlot);
}
