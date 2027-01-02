#include "EditorApp.h"
#include <EditorTheme.h>
#include <Log.h>
#include <LogSetup.h>
#include <NetClient.h>
#include <PortFile.h>
#include <ServerConnector.h>
#include <ServerProcess.h>
#include <imgui.h>
#include <memory>
#include <string>
#include <utility>

namespace {
  constexpr const char* connectPopupId = "Server Connection";
}

void EditorApp::connectToServer()
{
  m_serverEditable = false;
  m_connectionTracker.onConnecting();

  if (m_serverLaunchFailed)
  {
    m_connectFailure = "Failed to launch local server (ECS3DServer) next to this executable.";
    return;
  }

  net::ServerConnector::Hooks hooks;
  hooks.attempt = [client = m_netClient, host = m_options.host, token = m_authToken](const int port) {
    return client->connect(host, port, net::Role::editor, token);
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

void EditorApp::pollConnector()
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
      m_connectFailure = m_connector->failureText(spawnedServerLogFile("editor-server"));
      Log::error(LogCategory::editor, m_connectFailure);
      if (m_connector->result() == net::ConnectResult::wrongToken)
      {
        m_connectionTracker.onTokenRejected();
      }
      break;
    default:
      Log::info(LogCategory::editor, "Connecting was canceled.");
      break;
  }

  m_connector.reset();

  if (!m_joined)
  {
    stopSpawnedServer();
  }
}

void EditorApp::joinServer()
{
  m_options.port = m_connector->port();
  m_portFile.clear();
  m_netClient->releaseSends();
  m_joined = true;

  // A slot belongs to one connection, so nothing from the session being left carries over.
  m_playerSlot = -1;
  m_cursorWanted = false;
  m_requestedPlayerSlot.reset();
  m_connectionTracker.onConnect();
  m_serverEditable = true;
  // Subscribes again if the Profiler asked while there was no connection.
  m_statsSubscribed = false;

  // Whatever is on the stacks was recorded against the session being left; the join snapshot replaces
  // every object it named.
  clearEditHistory();
  m_terrainPalettePending.clear();
  m_playHistory.reset();
  m_historyScope.reset(std::nullopt);
  m_projectLoads.reset();
  m_projectIdentity.reset();
  resetScenePreview();
  m_animatorPreview.reset();
  m_scriptFaults.clear();
  m_objectIds.clear();

  sendJoin();
}

void EditorApp::stopSpawnedServer()
{
  m_serverProcess.reset();

  if (!m_portFile.empty())
  {
    net::removePortFile(m_portFile);
    m_portFile.clear();
  }
}

void EditorApp::displayConnectDialog()
{
  const bool connecting = m_connector && net::isConnecting(m_connector->state());
  const bool wanted = connecting || !m_connectFailure.empty();
  if (wanted)
  {
    ImGui::OpenPopup(connectPopupId);
  }

  const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
  ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));

  if (!ImGui::BeginPopupModal(connectPopupId, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
  {
    return;
  }

  if (!wanted)
  {
    ImGui::CloseCurrentPopup();
  }
  else if (connecting)
  {
    displayConnectProgress();
  }
  else
  {
    displayConnectFailure();
  }

  ImGui::EndPopup();
}

void EditorApp::displayConnectProgress() const
{
  ImGui::TextUnformatted(m_connector->progressText().c_str());
  ImGui::TextColored(theme::t3, "%d s", static_cast<int>(m_connector->elapsed().count()));
  ImGui::Separator();

  if (ImGui::Button("Cancel", ImVec2(100, 0)))
  {
    m_connector->cancel();
  }
}

void EditorApp::displayConnectFailure()
{
  ImGui::TextUnformatted(m_connectFailure.c_str());
  ImGui::Separator();

  if (ImGui::Button("Close", ImVec2(100, 0)))
  {
    m_connectFailure.clear();
    ImGui::CloseCurrentPopup();
  }
}
