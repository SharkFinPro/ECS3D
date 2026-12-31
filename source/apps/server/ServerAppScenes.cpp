#include "ServerApp.h"
#include "ServerPolicy.h"
#include <NetServer.h>
#include <Replication.h>
#include <scenes/SceneAsset.h>
#include <scenes/SceneCarry.h>
#include <scenes/SceneManager.h>
#include <terrain/TerrainStore.h>
#include <objects/ObjectManager.h>
#include <CollisionSystem.h>
#include <ParticleLifetimeSystem.h>
#include <ScriptSystem.h>
#include <bindings/BindingContext.h>
#include <Log.h>
#include <exception>
#include <string>
#include <uuid.h>

bool ServerApp::loadScene(const std::string& sceneUUID)
{
  const auto parsed = uuids::uuid::from_string(sceneUUID);
  if (!parsed.has_value())
  {
    return false;
  }

  const auto scene = m_sceneManager->getScene(parsed.value());
  if (!scene)
  {
    return false;
  }

  // Stop the outgoing scene's scripts before switching the active scene.
  if (const auto current = m_sceneManager->getCurrentScene())
  {
    stopScriptsLogged(*current);
  }

  m_playedScene.reset();
  switchCurrentScene(scene, m_sceneManager->getSceneStatus() == SceneStatus::stopped);

  Log::info(LogCategory::server, "Switched to scene '" + scene->getName() + "' ("
    + std::to_string(scene->getObjectManager()->getAllObjects().size()) + " objects, stopped).");

  broadcastSnapshot(net::SnapshotReason::sceneControl);
  return true;
}

void ServerApp::switchCurrentScene(const std::shared_ptr<SceneAsset>& scene, const bool wasStopped)
{
  m_sceneManager->loadScene(scene);
  endScenePreviews();

  if (restoreTerrainOnSceneSwitch(wasStopped))
  {
    restoreTerrainAfterStop();
  }

  // Contact history from the previous scene is meaningless in this one.
  m_collisionSystem->reset();
  m_particleLifetimeSystem->reset();
}

void ServerApp::changeSceneIfRequested()
{
  // A request made while paused waits for the resume.
  if (!sceneRunning())
  {
    return;
  }

  const auto change = BindingContext::takeSceneChange();
  if (!change)
  {
    return;
  }

  const auto target = m_sceneManager->getScene(change->scene);
  if (!target)
  {
    Log::error(LogCategory::server, "The scene a script asked for no longer exists.");
    return;
  }

  try
  {
    changeScene(target, change->carried);
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::server, std::string("Changing the scene failed: ") + e.what());
    resumeAfterFailedSceneChange();
  }
}

void ServerApp::changeScene(const std::shared_ptr<SceneAsset>& target, const std::vector<uuids::uuid>& carriedRoots)
{
  const auto source = m_sceneManager->getCurrentScene();
  auto& sourceObjects = *source->getObjectManager();

  stopScriptsLogged(*source, subtreeUUIDs(sourceObjects, carriedRoots));
  const auto carried = takeCarriedObjects(sourceObjects, carriedRoots);

  switchCurrentScene(target, false);
  if (m_options.editMode)
  {
    m_terrainPlaySnapshot.capture(*m_terrainStore);
  }

  m_constantMotion.reset();
  m_sceneManager->startScene();
  placeCarriedObjects(*target->getObjectManager(), carried);

  // On a stopped status views drop the old scene's sounds and preloads, and an editor its play history.
  m_netServer->broadcast(replication::buildSceneStatus(SceneStatus::stopped));
  // Ahead of the scripts' start, so what start() spawns or edits reaches views that hold the new scene.
  broadcastSnapshot(net::SnapshotReason::sceneControl);
  startScriptsLogged(*target);

  Log::info(LogCategory::server, "A script changed to scene '" + target->getName() + "' ("
    + std::to_string(target->getObjectManager()->getAllObjects().size()) + " objects, "
    + std::to_string(carried.size()) + " carried).");
}

void ServerApp::resumeAfterFailedSceneChange()
{
  // A play server has no one to press play, so whichever scene is current runs again.
  try
  {
    m_sceneManager->startScene();
    broadcastSnapshot(net::SnapshotReason::sceneControl);
    startScriptsLogged(*m_sceneManager->getCurrentScene());
  }
  catch (const std::exception& e)
  {
    Log::error(LogCategory::server, std::string("The scene could not be resumed: ") + e.what());
  }
}

void ServerApp::returnToPlayedScene()
{
  if (const auto scene = sceneToReturnTo(*m_sceneManager, m_playedScene))
  {
    m_sceneManager->loadScene(scene);
    Log::info(LogCategory::server, "Returned to scene '" + scene->getName() + "', where play began.");
  }

  m_playedScene.reset();
}
