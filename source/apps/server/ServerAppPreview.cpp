#include "ServerApp.h"
#include "ServerPolicy.h"
#include <scenes/SceneManager.h>
#include <scenes/SceneAsset.h>
#include <ScriptSystem.h>
#include <NetServer.h>
#include <Log.h>
#include <PrintableText.h>
#include <chrono>
#include <exception>
#include <string>

namespace {
  net::Message previewAnswer(const ScenePreviewRequest& request, const ScenePreviewResult result)
  {
    return replication::buildScenePreview({ .scene = request.scene, .className = request.className, .result = result });
  }
}

void ServerApp::handlePreviewSceneScript(const net::Message& message, const int32_t senderId)
{
  if (!mayPreviewSceneScript(m_options.editMode, m_netServer->isEditor(senderId),
                             m_joinedConnections.contains(senderId)))
  {
    reportBadMessage(senderId, "Discarded a scene preview request: not a joined editor of an edit-mode server.",
                     BadMessageSeverity::offense);
    return;
  }

  m_previewRequests.apply(senderId, replication::readPreviewSceneScript(message));
}

void ServerApp::sendDuePreviews(const std::chrono::steady_clock::time_point now)
{
  for (const auto& [connId, request] : m_previewRequests.takeDue(now, std::chrono::duration<float>(m_fixedUpdateDt)))
  {
    sendPreview(connId, request);
  }
}

void ServerApp::sendPreview(const int32_t connId, const ScenePreviewRequest& request)
{
  const auto scene = m_sceneManager->getCurrentScene();

  // Only the current scene: a preview attaches the script, and another scene's would be left where lookups find it.
  if (!scene || scene->getUUID() != request.scene || m_sceneManager->getSceneStatus() != SceneStatus::stopped
      || !scene->findScript(request.className))
  {
    m_previewRequests.stop(connId);
    m_netServer->sendTo(connId, previewAnswer(request, ScenePreviewResult::ended));
    return;
  }

  try
  {
    const auto preview = m_scriptSystem->previewSceneScript(*scene, request.className, request.time);

    m_netServer->sendTo(connId, preview
      ? replication::buildScenePreview({ .scene = request.scene, .className = request.className,
                                         .result = ScenePreviewResult::shown, .time = preview->time,
                                         .changes = preview->changes })
      : previewAnswer(request, ScenePreviewResult::failed));

    if (preview)
    {
      m_previewRequests.noteSuccess(connId);
    }
  }
  catch (const std::exception& e)
  {
    if (m_previewRequests.noteFailure(connId))
    {
      Log::error(LogCategory::server, "Previewing scene script '" + printableText(request.className) + "' failed: " +
                                        printableText(e.what()));
    }

    m_netServer->sendTo(connId, previewAnswer(request, ScenePreviewResult::failed));
  }
}

void ServerApp::endScenePreviews()
{
  for (const auto& [connId, request] : m_previewRequests.endAll())
  {
    m_netServer->sendTo(connId, previewAnswer(request, ScenePreviewResult::ended));
  }
}
