#include "PlayerSession.h"
#include <AssetBroadcast.h>
#include <ComponentRegistration.h>
#include <ComponentRegistry.h>
#include <EditBroadcast.h>
#include <Log.h>
#include <NetClient.h>
#include <OneShotSound.h>
#include <PlayerSlots.h>
#include <ProjectPacker.h>
#include <ServerConnector.h>
#include <TransformInterpolator.h>
#include <assets/AssetRegistry.h>
#include <objects/CameraSelection.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Transform.h>
#include <scenes/SceneAsset.h>
#include <scenes/SceneManager.h>
#include <terrain/TerrainStore.h>
#include <chrono>
#include <exception>
#include <random>
#include <thread>
#include <utility>

namespace testplayer {

namespace {
  constexpr auto pollInterval = std::chrono::milliseconds(5);
  constexpr double joinTimeoutSeconds = 15.0;
  // The view a ClientApp window reports, which scripts that aim with the cursor read.
  constexpr float viewWidth = 1280.0f;
  constexpr float viewHeight = 720.0f;

  ViewMotion::Lookup motionTargets(const ObjectManager& objects)
  {
    return [&objects](const uuids::uuid& uuid)
    {
      const auto object = objects.getObjectByUUID(uuid);
      return object ? object->getComponent<Transform>(ComponentType::transform) : nullptr;
    };
  }
}

PlayerSession::PlayerSession(std::shared_ptr<net::NetClient> client, const bool editor)
  : m_client(std::move(client)),
    m_editor(editor),
    m_componentRegistry(std::make_shared<ComponentRegistry>()),
    m_assetRegistry(std::make_shared<AssetRegistry>()),
    m_sceneManager(std::make_shared<SceneManager>()),
    m_terrainStore(std::make_shared<terrain::TerrainStore>())
{
  registerDataComponents(*m_componentRegistry);
  m_packer = std::make_shared<ProjectPacker>(m_assetRegistry.get(), m_sceneManager.get(), m_componentRegistry,
                                             m_terrainStore.get());
}

PlayerSession::~PlayerSession() = default;

bool PlayerSession::play(const std::string& host, const int port, std::vector<Command> commands)
{
  if (!join(host, port))
  {
    return false;
  }

  ScriptRunner runner(std::move(commands), steadyClockSeconds);
  const bool passed = run(runner);
  m_client->disconnect();

  return passed;
}

bool PlayerSession::join(const std::string& host, const int port)
{
  net::ServerConnector::Hooks hooks;
  const auto role = m_editor ? net::Role::editor : net::Role::player;
  hooks.attempt = [client = m_client, host, role](const int attemptPort) {
    return client->connect(host, attemptPort, role, "");
  };
  hooks.close = [client = m_client] { client->disconnect(); };

  m_client->holdSends();
  const net::ServerConnector connector({ .host = host, .port = port }, std::move(hooks));
  while (!connector.finished())
  {
    std::this_thread::sleep_for(pollInterval);
  }

  if (connector.state() != net::ServerConnector::State::connected)
  {
    Log::error(LogCategory::client, connector.failureText({}));
    return false;
  }

  m_client->releaseSends();

  std::random_device rd;
  m_joinNonce = (static_cast<uint64_t>(rd()) << 32) ^ rd();

  net::Message message(net::MessageType::join);
  message.write(m_joinNonce);
  m_client->send(message);

  return true;
}

bool PlayerSession::run(ScriptRunner& runner)
{
  const double deadline = steadyClockSeconds() + joinTimeoutSeconds;
  bool joined = false;

  while (true)
  {
    receive();

    if (m_client->takeConnectionLost())
    {
      Log::error(LogCategory::client, "Connection to the server was lost.");
      return false;
    }

    if (!joined && m_hasSnapshot && m_slot >= 0)
    {
      joined = true;
      Log::info(LogCategory::client, "Joined as player slot " + std::to_string(m_slot) + ".");
    }

    if (joined)
    {
      const auto status = runner.update(view());
      sendCommands(runner);

      if (status == ScriptRunner::Status::failed)
      {
        Log::error(LogCategory::client, "Expectation failed, " + runner.failure());
        return false;
      }

      if (status == ScriptRunner::Status::passed)
      {
        Log::info(LogCategory::client, "The script passed.");
        return true;
      }
    }
    else if (steadyClockSeconds() > deadline)
    {
      Log::error(LogCategory::client, "The server did not answer the join with a player slot and a snapshot.");
      return false;
    }

    std::this_thread::sleep_for(pollInterval);
  }
}

void PlayerSession::receive()
{
  net::Message message;
  while (m_client->poll(message))
  {
    try
    {
      receiveMessage(message);
    }
    catch (const std::exception& e)
    {
      Log::error(LogCategory::client, std::string("Failed to apply a message from the server: ") + e.what());
    }
  }
}

void PlayerSession::receiveMessage(const net::Message& message)
{
  switch (message.getType())
  {
    case net::MessageType::snapshot:
      m_motion.clear();
      m_packer->unpack(message);
      m_hasSnapshot = true;
      break;

    case net::MessageType::playerSlot:
      if (const auto payload = replication::parsePlayerSlot(message); payload && payload->nonce == m_joinNonce)
      {
        m_slot = payload->slot;
      }
      break;

    case net::MessageType::objectIds:
      m_objectIds.receive(message);
      break;

    case net::MessageType::playSound:
      static_cast<void>(replication::readPlaySound(message));
      ++m_soundsHeard;
      break;

    case net::MessageType::addAsset:
    case net::MessageType::renameAsset:
    case net::MessageType::removeAsset:
    case net::MessageType::setModelSkeleton:
      replication::applyAssetBroadcast(*m_assetRegistry, *m_sceneManager, m_componentRegistry, message,
                                       LogCategory::client);
      break;

    default:
      applyToScene(message);
      break;
  }
}

void PlayerSession::applyToScene(const net::Message& message)
{
  const auto scene = m_sceneManager->getCurrentScene();
  if (!scene)
  {
    return;
  }

  auto& objects = *scene->getObjectManager();
  switch (message.getType())
  {
    case net::MessageType::motionSegments:
      m_motion.receive(message, m_objectIds, motionTargets(objects));
      break;
    case net::MessageType::stateDelta:
      applyStateDelta(objects, message);
      break;
    case net::MessageType::editComponent:
      replication::applyComponentEdit(objects, message);
      break;
    case net::MessageType::sceneEdit:
      replication::applyReplayedEdit(*scene, message, m_assetRegistry.get(), LogCategory::client);
      break;
    case net::MessageType::objectSpawned:
      replication::applyObjectSpawned(objects, message);
      break;
    case net::MessageType::objectDestroyed:
      replication::applyObjectDestroyed(objects, message);
      break;
    case net::MessageType::objectComponentsChanged:
      replication::applyObjectComponentsChanged(objects, message);
      break;
    default:
      break;
  }
}

// The server sends a tick's segments before its delta, and a delta every tick while anything is in motion.
void PlayerSession::applyStateDelta(const ObjectManager& objects, const net::Message& message)
{
  const auto clock = replication::unpackStateDelta(objects, message, m_objectIds);

  m_motion.prune(motionTargets(objects));
  m_motion.show(static_cast<double>(clock.tick), clock.tickSeconds,
    [](const uuids::uuid&, Transform& transform, const MotionPose& pose, const bool ending)
    {
      // The delta just applied already has the pose an ended motion left.
      if (!ending)
      {
        transform.setPosition(pose.position);
        transform.setRotation(pose.rotation);
      }
    });
}

View PlayerSession::view() const
{
  const auto scene = m_sceneManager->getCurrentScene();
  return { scene ? scene->getObjectManager().get() : nullptr, m_soundsHeard, m_assetRegistry.get() };
}

void PlayerSession::sendCommands(ScriptRunner& runner)
{
  sendInput(runner);
  for (const auto& command : runner.takeEditorCommands())
  {
    sendEditorCommand(command);
  }
}

void PlayerSession::sendEditorCommand(const Command& command) const
{
  // Not applied here, so that `expect skeleton` sees the server's reply.
  if (command.kind == CommandKind::setSkeleton)
  {
    m_client->send(replication::packSetModelSkeleton(
      replication::buildSetModelSkeleton(command.asset, command.skeleton)));
    return;
  }

  if (command.kind != CommandKind::shift)
  {
    net::Message message(net::MessageType::sceneControl);
    message.write(command.kind == CommandKind::play ? net::SceneControlOp::start : net::SceneControlOp::pause);
    m_client->send(message);
    return;
  }

  const auto objects = view().objects;
  if (!objects)
  {
    return;
  }

  for (const auto& object : objects->getAllObjects())
  {
    const auto transform = object->getComponent<Transform>(ComponentType::transform);
    if (object->getName() == command.text && transform)
    {
      transform->setPosition(transform->getPosition() + command.position);
      m_client->send(replication::buildComponentEdit(object->getUUID(), transform));
      return;
    }
  }

  Log::warn(LogCategory::client, "No object \"" + command.text + "\" to shift.");
}

void PlayerSession::sendInput(ScriptRunner& runner)
{
  replication::InputStatePayload input {
    .focused = true,
    .keysPressed = { runner.heldKeys().begin(), runner.heldKeys().end() },
    .keyEvents = runner.takeKeyEvents(),
    // At the center of the view, where ClientApp puts a locked cursor.
    .mouseX = viewWidth / 2.0f,
    .mouseY = viewHeight / 2.0f,
    .view = replication::InputView {
      .cursorX = viewWidth / 2.0f, .cursorY = viewHeight / 2.0f, .width = viewWidth, .height = viewHeight }
  };

  if (const auto objects = view().objects)
  {
    if (const auto camera = findActiveCamera(*objects, findPlayerCamera(*objects, m_slot)))
    {
      input.view->camera = uuids::to_string(camera->getUUID());
    }
  }

  // Sent on change only, as ClientApp does.
  if (m_sentInput && input.keyEvents.empty() && input.keysPressed == m_sentInput->keysPressed
      && input.view == m_sentInput->view)
  {
    return;
  }

  m_client->send(replication::buildInputState(input));
  m_sentInput = std::move(input);
}

}
