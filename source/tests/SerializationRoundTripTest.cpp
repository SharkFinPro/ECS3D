#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "ProjectPacker.h"
#include "ProjectSerializer.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/AudioListener.h"
#include "objects/components/AudioSource.h"
#include "objects/components/Camera.h"
#include "objects/components/Environment.h"
#include "objects/components/PostProcessing.h"
#include "objects/components/LightRenderer.h"
#include "objects/components/ModelRenderer.h"
#include "objects/components/PlayerController.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Script.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/ConvexHull.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneManager.h"
#include "TestScene.h"

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstddef>
#include <glm/vec3.hpp>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
  // A whole project's live state, held together so a test can build one and rebuild into another.
  struct Project {
    std::shared_ptr<ComponentRegistry> componentRegistry = std::make_shared<ComponentRegistry>();
    std::unique_ptr<AssetRegistry> assetRegistry = std::make_unique<AssetRegistry>();
    std::unique_ptr<SceneManager> sceneManager = std::make_unique<SceneManager>();
    std::unique_ptr<ProjectSerializer> serializer;
    std::unique_ptr<ProjectPacker> packer;
  };

  Project makeProject()
  {
    Project project;
    registerDataComponents(*project.componentRegistry);

    project.serializer = std::make_unique<ProjectSerializer>(project.assetRegistry.get(),
                                                             project.sceneManager.get(),
                                                             project.componentRegistry);
    project.packer = std::make_unique<ProjectPacker>(project.assetRegistry.get(),
                                                     project.sceneManager.get(),
                                                     project.componentRegistry);

    return project;
  }

  uuids::uuid uuidFrom(const std::string& text)
  {
    return uuids::uuid::from_string(text).value();
  }

  // The asset lists, the scene list and an object's components are all serialized straight out of
  // unordered containers, so their order is not stable even between two serializations of the same
  // project. Everything else - root objects, children, an object's scripts - comes from a vector, and
  // reordering those would be a real regression, so they are compared as they are.
  bool comesFromAnUnorderedContainer(const std::string& key, const nlohmann::json& array)
  {
    if (key == "models" || key == "textures" || key == "prefabs" || key == "scenes" || key == "components")
    {
      return true;
    }

    // Two different arrays are called "scripts": the asset records, which are a map, and an object's
    // script components, which are a vector. Only the records carry a uuid.
    return key == "scripts" && !array.empty() && array.front().is_object() && array.front().contains("uuid");
  }

  nlohmann::json canonical(const nlohmann::json& value, const std::string& key = "")
  {
    if (value.is_object())
    {
      nlohmann::json result = nlohmann::json::object();

      for (const auto& [childKey, item] : value.items())
      {
        result[childKey] = canonical(item, childKey);
      }

      return result;
    }

    if (!value.is_array())
    {
      return value;
    }

    std::vector<nlohmann::json> items;
    items.reserve(value.size());

    for (const auto& item : value)
    {
      items.push_back(canonical(item, key));
    }

    if (comesFromAnUnorderedContainer(key, value))
    {
      std::ranges::sort(items, [](const nlohmann::json& first, const nlohmann::json& second) {
        return first.dump() < second.dump();
      });
    }

    return items;
  }

  std::shared_ptr<Object> addObject(const std::shared_ptr<SceneAsset>& scene, const std::string& name,
                                    const std::shared_ptr<Object>& parent = nullptr)
  {
    auto object = std::make_shared<Object>(name);

    if (parent)
    {
      object->setParent(parent);
    }

    scene->getObjectManager()->addObject(object);

    return object;
  }

  void registerProjectAssets(const Project& project)
  {
    const auto modelUUID = uuidFrom("11111111-1111-1111-1111-111111111111");
    const auto textureUUID = uuidFrom("22222222-2222-2222-2222-222222222222");

    project.assetRegistry->registerAsset({ .uuid = modelUUID, .type = AssetType::Model,
                                           .path = "assets/models/cube.glb" });
    project.assetRegistry->registerAsset({ .uuid = textureUUID, .type = AssetType::Texture,
                                           .path = "assets/textures/wood.png" });
    project.assetRegistry->registerAsset({ .uuid = uuidFrom("88888888-8888-8888-8888-888888888888"),
                                           .type = AssetType::Audio, .path = "assets/audio/jump.wav" });
    project.assetRegistry->registerAsset({ .uuid = uuidFrom("33333333-3333-3333-3333-333333333333"),
                                           .type = AssetType::Script,
                                           .path = "scripts/UserScripts/Player.cs",
                                           .className = "PlayerScript" });

    const nlohmann::json prefabBody = {
      { "name", "Block" },
      { "uuid", "55555555-5555-5555-5555-555555555555" },
      { "children", nlohmann::json::array() },
      { "components", nlohmann::json::array() },
      { "scripts", nlohmann::json::array() }
    };

    project.assetRegistry->registerAsset({ .uuid = uuidFrom("44444444-4444-4444-4444-444444444444"),
                                           .type = AssetType::Prefab, .path = "Block",
                                           .body = prefabBody.dump() });

    project.assetRegistry->renameAsset(textureUUID, "Nicer Wood");
  }

  // The scene's "Body" object: transform, rigid body, box collider, model renderer and a script.
  std::shared_ptr<Object> addBody(const std::shared_ptr<SceneAsset>& scene)
  {
    const auto modelUUID = uuidFrom("11111111-1111-1111-1111-111111111111");
    const auto textureUUID = uuidFrom("22222222-2222-2222-2222-222222222222");

    const auto body = addObject(scene, "Body");
    const auto transform = body->getComponent<Transform>(ComponentType::transform);
    transform->setPosition({ 1.5f, -2.0f, 3.25f });
    transform->setScale({ 2.0f, 2.0f, 2.0f });
    transform->setRotation({ 0.0f, 90.0f, 0.0f });

    const auto rigidBody = std::make_shared<RigidBody>();
    rigidBody->setMass(12.5f);
    rigidBody->setFriction(0.4f);
    rigidBody->setGravity(9.81f);
    rigidBody->setLinearDamping(0.2f);
    rigidBody->setAngularDamping(1.75f);
    rigidBody->setDoGravity(false);
    rigidBody->setVelocity({ 1.0f, 0.0f, 3.0f });
    rigidBody->setAngularVelocity({ 0.5f, 0.0f, -0.5f });
    rigidBody->setLockedMovement(axisLock::y);
    rigidBody->setLockedRotation(axisLock::y);
    rigidBody->setCenterOfMass({ 0.25f, -0.75f, 0.5f });
    rigidBody->setKinematic(true);
    body->addComponent(rigidBody);

    const auto boxCollider = std::make_shared<BoxCollider>();
    boxCollider->setScale({ 3.0f, 1.0f, 1.0f });
    boxCollider->setPosition({ 0.0f, 0.5f, 0.0f });
    boxCollider->setIsTrigger(true);
    boxCollider->setLayer(2);
    boxCollider->setMask(0xF0u);
    body->addComponent(boxCollider);

    const auto modelRenderer = std::make_shared<ModelRenderer>();
    modelRenderer->setModelUUID(modelUUID);
    modelRenderer->setTextureUUID(textureUUID);
    modelRenderer->setReflectivity(0.75f);
    modelRenderer->setRefractivity(0.5f);
    modelRenderer->setIndexOfRefraction(1.5f);
    modelRenderer->setShouldRender(true);
    modelRenderer->setTwoSided(true);
    modelRenderer->setAlphaCutoff(0.5f);
    modelRenderer->setTextureOffset({ 0.25f, 0.5f });
    modelRenderer->setTextureScale({ 2.0f, 3.0f });
    modelRenderer->setTextureScrollSpeed({ -1.0f, 0.5f });
    body->addComponent(modelRenderer);

    const auto script = std::make_shared<Script>();
    script->setClassName("PlayerScript");
    script->setFields(nlohmann::json{ { "speed", 4.5 }, { "jump", true } });
    body->addComponent(script);

    return body;
  }

  // The "Child" nested under the body: sphere collider, player controller and camera.
  void addChild(const std::shared_ptr<SceneAsset>& scene, const std::shared_ptr<Object>& body)
  {
    const auto child = addObject(scene, "Child", body);

    const auto sphereCollider = std::make_shared<SphereCollider>();
    sphereCollider->setRadius(2.5f);
    child->addComponent(sphereCollider);

    const auto playerController = std::make_shared<PlayerController>();
    playerController->setPlayerSlot(3);
    child->addComponent(playerController);

    const auto camera = std::make_shared<Camera>();
    camera->setDirection({ 1.0f, 0.0f, 0.0f });
    camera->setFov(70.0f);
    camera->setNearPlane(0.05f);
    camera->setFarPlane(500.0f);
    camera->setActive(false);
    child->addComponent(camera);

    const auto audioSource = std::make_shared<AudioSource>();
    audioSource->setClip(uuidFrom("88888888-8888-8888-8888-888888888888"));
    audioSource->setGroup(AudioGroup::voice);
    audioSource->setVolume(0.25f);
    audioSource->setMinDistance(40.0f);
    audioSource->setMaxDistance(8.0f);
    child->addComponent(audioSource);

    const auto audioListener = std::make_shared<AudioListener>();
    audioListener->setActive(false);
    child->addComponent(audioListener);

    const auto environment = std::make_shared<Environment>();
    environment->setSky({ .horizonColor = { 0.5f, 0.25f, 0.125f }, .starDensity = 0.75f });
    environment->setFog({ .color = { 0.25f, 0.5f, 0.75f }, .density = 0.125f, .baseHeight = 4.0f });
    child->addComponent(environment);

    const auto postProcessing = std::make_shared<PostProcessing>();
    postProcessing->setEffects({ .isVolume = true, .priority = -2, .bloom = true });
    child->addComponent(postProcessing);
  }

  void addPill(const std::shared_ptr<SceneAsset>& scene)
  {
    const auto pill = addObject(scene, "Pill");

    const auto capsuleCollider = std::make_shared<CapsuleCollider>();
    capsuleCollider->setRadius(0.75f);
    capsuleCollider->setHeight(3.5f);
    capsuleCollider->setRotation({ 0.0f, 0.0f, 90.0f });
    capsuleCollider->setRenderCollider(true);
    pill->addComponent(capsuleCollider);

    const auto drum = addObject(scene, "Drum");

    const auto cylinderCollider = std::make_shared<CylinderCollider>();
    cylinderCollider->setRadius(0.75f);
    cylinderCollider->setHeight(3.5f);
    cylinderCollider->setRotation({ 0.0f, 0.0f, 90.0f });
    cylinderCollider->setRenderCollider(true);
    drum->addComponent(cylinderCollider);
  }

  void addLamp(const std::shared_ptr<SceneAsset>& scene)
  {
    const auto lamp = addObject(scene, "Lamp");

    const auto light = std::make_shared<LightRenderer>();
    light->setColor({ 0.25f, 0.5f, 0.75f });
    light->setAmbient(0.1f);
    light->setDiffuse(0.2f);
    light->setSpecular(0.9f);
    light->setLightType(LightType::spot);
    light->setRange(18.0f);
    light->setConeAngle(25.0f);
    lamp->addComponent(light);
  }

  // A convex mesh collider with a hull that is not the default cube, built from a model.
  void addRock(const std::shared_ptr<SceneAsset>& scene)
  {
    const auto rock = addObject(scene, "Rock");

    const std::vector<glm::vec3> points{ { -1, -1, -1 }, { 1, -1, -1 }, { 0, -1, 1 }, { 0, 1, 0 } };
    const auto hull = std::make_shared<ConvexMeshCollider>();
    static_cast<void>(hull->setHull(*buildConvexHull(points)));
    hull->setSourceModel(uuidFrom("11111111-1111-1111-1111-111111111111"));
    hull->setPosition({ 0.0f, 0.25f, 0.0f });
    hull->setLayer(4);
    rock->addComponent(hull);
  }

  // A project touching every component type, a nested object, a second scene, a prefab body and a
  // display-name override.
  void buildProject(const Project& project)
  {
    registerProjectAssets(project);

    const auto scene = std::make_shared<SceneAsset>(uuidFrom("66666666-6666-6666-6666-666666666666"),
                                                    "Main", project.componentRegistry);
    project.sceneManager->addScene(scene);

    const auto body = addBody(scene);
    addChild(scene, body);
    addLamp(scene);
    addPill(scene);
    addRock(scene);

    const auto empty = std::make_shared<SceneAsset>(uuidFrom("77777777-7777-7777-7777-777777777777"),
                                                    "Empty", project.componentRegistry);
    project.sceneManager->addScene(empty);

    project.sceneManager->loadScene(scene);
  }
}

TEST(SerializationRoundTrip, TheJsonPathRebuildsAnIdenticalProject)
{
  const auto original = makeProject();
  buildProject(original);

  const auto blob = original.serializer->serialize();

  const auto rebuilt = makeProject();
  rebuilt.serializer->deserialize(blob);

  EXPECT_EQ(canonical(rebuilt.serializer->serialize()), canonical(blob));
}

TEST(SerializationRoundTrip, TheBinaryPathRebuildsAnIdenticalProject)
{
  const auto original = makeProject();
  buildProject(original);

  net::Message message(net::MessageType::snapshot);
  original.packer->pack(message);

  const auto rebuilt = makeProject();
  rebuilt.packer->unpack(message);

  // Both paths ride the same serialize/loadFromJSON contract, so a binary snapshot has to come back as
  // the project the JSON save file describes. One regression here breaks saved projects and
  // desynchronizes clients at the same time.
  EXPECT_EQ(canonical(rebuilt.serializer->serialize()), canonical(original.serializer->serialize()));
}

TEST(SerializationRoundTrip, UnpackingOverARunningProjectLeavesItStopped)
{
  const auto original = makeProject();
  buildProject(original);

  net::Message message(net::MessageType::snapshot);
  original.packer->pack(message);

  const auto running = makeProject();
  buildProject(running);
  running.sceneManager->startScene();
  ASSERT_EQ(running.sceneManager->getSceneStatus(), SceneStatus::running);

  running.packer->unpack(message);

  EXPECT_EQ(running.sceneManager->getSceneStatus(), SceneStatus::stopped);
}

TEST(SerializationRoundTrip, TheCurrentSceneSurvivesBothPaths)
{
  const auto original = makeProject();
  buildProject(original);

  const auto expected = original.sceneManager->getCurrentScene()->getUUID();

  const auto fromJson = makeProject();
  fromJson.serializer->deserialize(original.serializer->serialize());

  net::Message message(net::MessageType::snapshot);
  original.packer->pack(message);

  const auto fromBinary = makeProject();
  fromBinary.packer->unpack(message);

  ASSERT_NE(fromJson.sceneManager->getCurrentScene(), nullptr);
  ASSERT_NE(fromBinary.sceneManager->getCurrentScene(), nullptr);
  EXPECT_EQ(fromJson.sceneManager->getCurrentScene()->getUUID(), expected);
  EXPECT_EQ(fromBinary.sceneManager->getCurrentScene()->getUUID(), expected);
}

TEST(SerializationRoundTrip, AMalformedBlobLeavesTheProjectIntact)
{
  const auto project = makeProject();
  buildProject(project);

  const auto before = project.serializer->serialize();

  // An unknown component type throws part way through parsing. The commit only happens once the whole
  // blob has parsed, so the live project has to be untouched.
  // Scenes come back in an unordered map's order, so find the populated one rather than assuming.
  auto broken = before;
  bool injected = false;

  for (auto& scene : broken.at("assets").at("scenes"))
  {
    if (!scene.at("objects").empty())
    {
      scene.at("objects").at(0).at("components").push_back(nlohmann::json{ { "type", "NotAComponent" } });
      injected = true;
      break;
    }
  }

  ASSERT_TRUE(injected);

  EXPECT_THROW(project.serializer->deserialize(broken), std::runtime_error);
  EXPECT_EQ(canonical(project.serializer->serialize()), canonical(before));
}

TEST(SerializationRoundTrip, ATruncatedSnapshotLeavesTheProjectIntact)
{
  const auto project = makeProject();
  buildProject(project);

  const auto before = project.serializer->serialize();

  net::Message message(net::MessageType::snapshot);
  project.packer->pack(message);

  net::Message truncated(net::MessageType::snapshot);
  const auto bytes = message.bytes();
  for (std::size_t i = 0; i + 1 < bytes.size() / 2; ++i)
  {
    truncated.write(bytes[i]);
  }

  // The binary path is the one fed bytes off the wire, so its atomicity is the half that matters most.
  EXPECT_ANY_THROW(project.packer->unpack(truncated));
  EXPECT_EQ(canonical(project.serializer->serialize()), canonical(before));
}

TEST(SerializationRoundTrip, TheProjectLoadIdTravelsWithTheSnapshot)
{
  const auto sender = makeProject();
  buildProject(sender);
  const auto id = uuidFrom("11111111-2222-3333-4444-555555555555");
  sender.packer->setProjectLoadId(id);

  net::Message message(net::MessageType::snapshot);
  sender.packer->pack(message);

  const auto receiver = makeProject();
  ASSERT_TRUE(receiver.packer->getProjectLoadId().is_nil());

  receiver.packer->unpack(message);

  EXPECT_EQ(receiver.packer->getProjectLoadId(), id);
}

TEST(SerializationRoundTrip, ATruncatedSnapshotKeepsTheReceiversLoadIdAndProject)
{
  const auto sender = makeProject();
  buildProject(sender);
  sender.packer->setProjectLoadId(uuidFrom("11111111-2222-3333-4444-555555555555"));

  net::Message message(net::MessageType::snapshot);
  sender.packer->pack(message);

  const auto receiver = makeProject();
  const auto known = uuidFrom("99999999-8888-7777-6666-555555555555");
  receiver.packer->setProjectLoadId(known);
  const auto before = receiver.serializer->serialize();
  ASSERT_NE(canonical(before), canonical(sender.serializer->serialize()));

  net::Message truncated(net::MessageType::snapshot);
  const auto bytes = message.bytes();
  for (std::size_t i = 0; i + 1 < bytes.size(); ++i)
  {
    truncated.write(bytes[i]);
  }

  EXPECT_ANY_THROW(receiver.packer->unpack(truncated));
  EXPECT_EQ(receiver.packer->getProjectLoadId(), known);
  EXPECT_EQ(canonical(receiver.serializer->serialize()), canonical(before));
}

TEST(SerializationRoundTrip, TheProjectFingerprintTravelsWithTheSnapshot)
{
  const auto sender = makeProject();
  buildProject(sender);
  sender.packer->setProjectFingerprint(0x0123456789abcdefULL);

  net::Message message(net::MessageType::snapshot);
  sender.packer->pack(message);

  const auto receiver = makeProject();
  ASSERT_EQ(receiver.packer->getProjectFingerprint(), 0u);

  receiver.packer->unpack(message);

  EXPECT_EQ(receiver.packer->getProjectFingerprint(), 0x0123456789abcdefULL);
}

TEST(SerializationRoundTrip, ATruncatedFingerprintKeepsTheReceiversFingerprint)
{
  const auto sender = makeProject();
  buildProject(sender);
  sender.packer->setProjectFingerprint(0x0123456789abcdefULL);

  net::Message message(net::MessageType::snapshot);
  sender.packer->pack(message);

  const auto receiver = makeProject();
  receiver.packer->setProjectFingerprint(42);

  net::Message truncated(net::MessageType::snapshot);
  const auto bytes = message.bytes();
  for (std::size_t i = 0; i + 4 < bytes.size(); ++i)
  {
    truncated.write(bytes[i]);
  }

  EXPECT_ANY_THROW(receiver.packer->unpack(truncated));
  EXPECT_EQ(receiver.packer->getProjectFingerprint(), 42u);

  // Control: the whole message still unpacks.
  receiver.packer->unpack(message);
  EXPECT_EQ(receiver.packer->getProjectFingerprint(), 0x0123456789abcdefULL);
}

TEST(SerializationRoundTrip, UnpackingTwiceIntoTheSameManagerReplacesRatherThanAppends)
{
  const auto source = fixtures::makeScene();
  const auto first = fixtures::addObject(source, "First");
  const auto second = fixtures::addObject(source, "Second");
  const auto third = fixtures::addObject(source, "Third");

  net::Message snapshot(net::MessageType::snapshot);
  source.objectManager->pack(snapshot);

  const auto target = fixtures::makeScene();

  net::MessageReader firstReader(snapshot);
  target.objectManager->unpack(firstReader);

  net::MessageReader secondReader(snapshot);
  target.objectManager->unpack(secondReader);

  // A manager unpacked into twice must land exactly where a manager unpacked into once does - the
  // positive control proving the assertion below actually depends on the second unpack replacing rather
  // than merely happening to under-count.
  const auto control = fixtures::makeScene();
  net::MessageReader controlReader(snapshot);
  control.objectManager->unpack(controlReader);

  EXPECT_EQ(target.objectManager->getObjects().size(), control.objectManager->getObjects().size());
  EXPECT_EQ(target.objectManager->getAllObjects().size(), control.objectManager->getAllObjects().size());
  ASSERT_EQ(target.objectManager->getAllObjects().size(), 3u);

  for (const auto& original : { first, second, third })
  {
    EXPECT_NE(target.objectManager->getObjectByUUID(original->getUUID()), nullptr);
  }
}

TEST(SerializationRoundTrip, TwoSameNamedScenesSurviveTheJsonPathAsDistinctSelectableScenes)
{
  const auto original = makeProject();

  const auto firstScene = std::make_shared<SceneAsset>(uuidFrom("88888888-8888-8888-8888-888888888888"),
                                                        "Level", original.componentRegistry);
  const auto secondScene = std::make_shared<SceneAsset>(uuidFrom("99999999-9999-9999-9999-999999999999"),
                                                        "Level", original.componentRegistry);
  original.sceneManager->addScene(firstScene);
  original.sceneManager->addScene(secondScene);

  const auto blob = original.serializer->serialize();

  const auto rebuilt = makeProject();
  rebuilt.serializer->deserialize(blob);

  ASSERT_EQ(rebuilt.sceneManager->getScenes().size(), 2u);

  const auto rebuiltFirst = rebuilt.sceneManager->getScene(firstScene->getUUID());
  const auto rebuiltSecond = rebuilt.sceneManager->getScene(secondScene->getUUID());
  ASSERT_NE(rebuiltFirst, nullptr);
  ASSERT_NE(rebuiltSecond, nullptr);

  // Both scenes must still be there, under distinct names - otherwise the second is a ghost: saved
  // forever, but never listed and never selectable in the asset browser.
  EXPECT_NE(rebuiltFirst->getName(), rebuiltSecond->getName());

  const auto* firstRecord = rebuilt.assetRegistry->getByPath(rebuiltFirst->getName());
  const auto* secondRecord = rebuilt.assetRegistry->getByPath(rebuiltSecond->getName());
  ASSERT_NE(firstRecord, nullptr);
  ASSERT_NE(secondRecord, nullptr);
  EXPECT_EQ(firstRecord->uuid, rebuiltFirst->getUUID());
  EXPECT_EQ(secondRecord->uuid, rebuiltSecond->getUUID());

  // A second round trip through the now-unique names must not rename them again.
  const auto rebuiltAgain = makeProject();
  rebuiltAgain.serializer->deserialize(rebuilt.serializer->serialize());

  EXPECT_EQ(rebuiltAgain.sceneManager->getScene(firstScene->getUUID())->getName(), rebuiltFirst->getName());
  EXPECT_EQ(rebuiltAgain.sceneManager->getScene(secondScene->getUUID())->getName(), rebuiltSecond->getName());
}

TEST(SerializationRoundTrip, TwoSameNamedScenesSurviveTheBinaryPathAsDistinctSelectableScenes)
{
  const auto original = makeProject();

  const auto firstScene = std::make_shared<SceneAsset>(uuidFrom("88888888-8888-8888-8888-888888888888"),
                                                        "Level", original.componentRegistry);
  const auto secondScene = std::make_shared<SceneAsset>(uuidFrom("99999999-9999-9999-9999-999999999999"),
                                                        "Level", original.componentRegistry);
  original.sceneManager->addScene(firstScene);
  original.sceneManager->addScene(secondScene);

  net::Message message(net::MessageType::snapshot);
  original.packer->pack(message);

  const auto rebuilt = makeProject();
  rebuilt.packer->unpack(message);

  ASSERT_EQ(rebuilt.sceneManager->getScenes().size(), 2u);

  const auto rebuiltFirst = rebuilt.sceneManager->getScene(firstScene->getUUID());
  const auto rebuiltSecond = rebuilt.sceneManager->getScene(secondScene->getUUID());
  ASSERT_NE(rebuiltFirst, nullptr);
  ASSERT_NE(rebuiltSecond, nullptr);
  EXPECT_NE(rebuiltFirst->getName(), rebuiltSecond->getName());

  const auto* firstRecord = rebuilt.assetRegistry->getByPath(rebuiltFirst->getName());
  const auto* secondRecord = rebuilt.assetRegistry->getByPath(rebuiltSecond->getName());
  ASSERT_NE(firstRecord, nullptr);
  ASSERT_NE(secondRecord, nullptr);
  EXPECT_EQ(firstRecord->uuid, rebuiltFirst->getUUID());
  EXPECT_EQ(secondRecord->uuid, rebuiltSecond->getUUID());

  // A second round trip through the now-unique names must not rename them again.
  net::Message secondMessage(net::MessageType::snapshot);
  rebuilt.packer->pack(secondMessage);

  const auto rebuiltAgain = makeProject();
  rebuiltAgain.packer->unpack(secondMessage);

  EXPECT_EQ(rebuiltAgain.sceneManager->getScene(firstScene->getUUID())->getName(), rebuiltFirst->getName());
  EXPECT_EQ(rebuiltAgain.sceneManager->getScene(secondScene->getUUID())->getName(), rebuiltSecond->getName());
}

TEST(SerializationRoundTrip, UnpackingADifferentSceneReplacesTheObjectsAManagerAlreadyHolds)
{
  const auto oldScene = fixtures::makeScene();
  const auto oldFirst = fixtures::addObject(oldScene, "OldFirst");
  const auto oldSecond = fixtures::addObject(oldScene, "OldSecond");

  net::Message oldSnapshot(net::MessageType::snapshot);
  oldScene.objectManager->pack(oldSnapshot);

  const auto newScene = fixtures::makeScene();
  const auto newFirst = fixtures::addObject(newScene, "NewFirst");

  net::Message newSnapshot(net::MessageType::snapshot);
  newScene.objectManager->pack(newSnapshot);

  const auto target = fixtures::makeScene();

  net::MessageReader oldReader(oldSnapshot);
  target.objectManager->unpack(oldReader);

  net::MessageReader newReader(newSnapshot);
  target.objectManager->unpack(newReader);

  ASSERT_EQ(target.objectManager->getAllObjects().size(), 1u);
  EXPECT_EQ(target.objectManager->getObjectByUUID(oldFirst->getUUID()), nullptr);
  EXPECT_EQ(target.objectManager->getObjectByUUID(oldSecond->getUUID()), nullptr);
  EXPECT_NE(target.objectManager->getObjectByUUID(newFirst->getUUID()), nullptr);
}

namespace {
  std::shared_ptr<Object> findByName(const Project& project, const std::string& name)
  {
    for (const auto& object : project.sceneManager->getCurrentScene()->getObjectManager()->getAllObjects())
    {
      if (object->getName() == name)
      {
        return object;
      }
    }

    return nullptr;
  }

  // Serialize is checked on its own: a round trip compares serialize with serialize, so a constant it wrote
  // would come back identical.
  void expectNonDefaultComponentFields(const Project& project)
  {
    const auto child = findByName(project, "Child");
    ASSERT_NE(child, nullptr);
    const auto camera = child->getComponent<Camera>(ComponentType::camera);
    ASSERT_NE(camera, nullptr);
    EXPECT_FALSE(camera->isActive());
    EXPECT_NEAR(camera->getDirection().x, 1.0f, 1e-5f);
    EXPECT_NEAR(camera->getDirection().z, 0.0f, 1e-5f);

    const auto serialized = camera->serialize();
    EXPECT_FALSE(serialized.at("active").get<bool>());
    EXPECT_NEAR(serialized.at("direction").at(0).get<float>(), 1.0f, 1e-5f);
    EXPECT_NEAR(serialized.at("direction").at(2).get<float>(), 0.0f, 1e-5f);

    const auto audioSource = child->getComponent<AudioSource>(ComponentType::audioSource);
    ASSERT_NE(audioSource, nullptr);
    EXPECT_EQ(audioSource->getGroup(), AudioGroup::voice);
    EXPECT_FLOAT_EQ(audioSource->getVolume(), 0.25f);
    EXPECT_FLOAT_EQ(audioSource->getMaxDistance(), 40.0f);

    const auto audioListener = child->getComponent<AudioListener>(ComponentType::audioListener);
    ASSERT_NE(audioListener, nullptr);
    EXPECT_FALSE(audioListener->isActive());

    const auto environment = child->getComponent<Environment>(ComponentType::environment);
    ASSERT_NE(environment, nullptr);
    EXPECT_EQ(environment->getSky(), (SkySettings{ .horizonColor = { 0.5f, 0.25f, 0.125f }, .starDensity = 0.75f }));
    EXPECT_EQ(environment->getFog(), (FogSettings{ .color = { 0.25f, 0.5f, 0.75f }, .density = 0.125f,
                                                   .baseHeight = 4.0f }));

    const auto postProcessing = child->getComponent<PostProcessing>(ComponentType::postProcessing);
    ASSERT_NE(postProcessing, nullptr);
    EXPECT_EQ(postProcessing->getEffects(), (PostEffects{ .isVolume = true, .priority = -2, .bloom = true }));

    const auto body = findByName(project, "Body");
    ASSERT_NE(body, nullptr);
    const auto rigidBody = body->getComponent<RigidBody>(ComponentType::rigidBody);
    ASSERT_NE(rigidBody, nullptr);
    EXPECT_EQ(rigidBody->getVelocity(), glm::vec3(1.0f, 0.0f, 3.0f));
    EXPECT_EQ(rigidBody->getLockedMovement(), axisLock::y);
    EXPECT_EQ(rigidBody->getLockedRotation(), axisLock::y);
    EXPECT_EQ(rigidBody->getCenterOfMass(), glm::vec3(0.25f, -0.75f, 0.5f));
    EXPECT_TRUE(rigidBody->isKinematic());
    EXPECT_EQ(rigidBody->getAngularVelocity(), glm::vec3(0.5f, 0.0f, -0.5f));

    const auto lamp = findByName(project, "Lamp");
    ASSERT_NE(lamp, nullptr);
    const auto light = lamp->getComponent<LightRenderer>(ComponentType::lightRenderer);
    ASSERT_NE(light, nullptr);
    EXPECT_FLOAT_EQ(light->getDiffuse(), 0.2f);
    EXPECT_FLOAT_EQ(light->getSpecular(), 0.9f);
  }
}

TEST(SerializationRoundTrip, NonDefaultCameraRigidBodyAndLightFieldsSurviveBothPaths)
{
  const auto original = makeProject();
  buildProject(original);
  expectNonDefaultComponentFields(original);

  const auto fromJson = makeProject();
  fromJson.serializer->deserialize(original.serializer->serialize());
  expectNonDefaultComponentFields(fromJson);

  net::Message message(net::MessageType::snapshot);
  original.packer->pack(message);

  const auto fromBinary = makeProject();
  fromBinary.packer->unpack(message);
  expectNonDefaultComponentFields(fromBinary);
}
