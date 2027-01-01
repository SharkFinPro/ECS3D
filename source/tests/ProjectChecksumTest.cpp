#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "DriftDetector.h"
#include "ProjectChecksum.h"
#include "ProjectPacker.h"
#include "ProjectSerializer.h"
#include "WireTruncationFixtures.h"
#include "WireTypes.h"
#include "objects/components/Component.h"
#include "objects/components/HingeJoint.h"
#include "objects/components/ModelRenderer.h"

#include <Protocol.h>
#include <glm/geometric.hpp>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {
  using wiretest::Project;

  const auto modelUUID = "11111111-1111-1111-1111-111111111111";
  const auto mainSceneUUID = "66666666-6666-6666-6666-666666666666";

  [[nodiscard]] Project makeSource()
  {
    auto project = wiretest::makeProject();
    wiretest::buildSnapshotProject(project);

    const auto scene = project.sceneManager->getScene(wiretest::uuidFrom(mainSceneUUID));
    for (const auto* className : { "Rules", "Spawner" })
    {
      const auto script = std::make_shared<Script>(className);
      script->setFields(nlohmann::json::array({ { { "name", "limit" }, { "type", "float" }, { "value", 3.0 } } }));
      scene->addScript(script);
    }

    project.sceneManager->loadScene(scene);

    return project;
  }

  [[nodiscard]] Project viewOf(const Project& source)
  {
    net::Message snapshot(net::MessageType::snapshot);
    source.packer->pack(snapshot);

    auto view = wiretest::makeProject();
    view.packer->unpack(snapshot);

    return view;
  }

  [[nodiscard]] uint64_t checksumOf(const Project& project, const ChecksumScope scope)
  {
    return projectChecksum(*project.assetRegistry, *project.sceneManager, scope);
  }

  [[nodiscard]] std::shared_ptr<SceneAsset> mainScene(const Project& project)
  {
    return project.sceneManager->getScene(wiretest::uuidFrom(mainSceneUUID));
  }

  [[nodiscard]] std::shared_ptr<Object> objectNamed(const Project& project, const std::string& name)
  {
    for (const auto& object : mainScene(project)->getObjectManager()->getAllObjects())
    {
      if (object->getName() == name)
      {
        return object;
      }
    }

    return nullptr;
  }

  // Both scopes differ after change is applied to one of two equal views.
  template <typename Change>
  void expectChangesBoth(const char* what, Change&& change)
  {
    const auto source = makeSource();
    const auto view = viewOf(source);
    change(view);

    EXPECT_NE(checksumOf(source, ChecksumScope::structure), checksumOf(view, ChecksumScope::structure)) << what;
    EXPECT_NE(checksumOf(source, ChecksumScope::values), checksumOf(view, ChecksumScope::values)) << what;
  }

  template <typename Change>
  void expectChangesValuesOnly(const char* what, Change&& change)
  {
    const auto source = makeSource();
    const auto view = viewOf(source);
    change(view);

    EXPECT_EQ(checksumOf(source, ChecksumScope::structure), checksumOf(view, ChecksumScope::structure)) << what;
    EXPECT_NE(checksumOf(source, ChecksumScope::values), checksumOf(view, ChecksumScope::values)) << what;
  }

  [[nodiscard]] std::vector<uint8_t> packed(const Component& component)
  {
    net::Message message;
    component.pack(message);
    const auto bytes = message.bytes();

    return { bytes.begin(), bytes.end() };
  }

  // What a view holds after unpacking a component's packed bytes, packed again.
  [[nodiscard]] std::vector<uint8_t> repacked(const ComponentRegistry& registry, const std::string& key,
                                              const Component& component)
  {
    net::Message message;
    component.pack(message);
    net::MessageReader reader(message);

    const auto type = reader.read<ComponentType>();
    const auto copy = registry.create(key);
    if (type == ComponentType::script)
    {
      std::static_pointer_cast<Script>(copy)->setClassName(reader.readString());
    }
    copy->unpack(reader);

    return packed(*copy);
  }

  // Values away from each component's defaults, merged over its serialized form.
  [[nodiscard]] nlohmann::json changedValues(const std::string& key)
  {
    const nlohmann::json offset = { 0.1, -0.7, 0.3 };
    const nlohmann::json offset2 = { 0.1, -0.7 };
    const std::string uuid = modelUUID;
    const std::vector<std::pair<std::string, nlohmann::json>> changes = {
      { "Transform", { { "position", offset }, { "rotation", { 190.1, -95.3, 0.7 } } } },
      { "RigidBody", { { "velocity", offset }, { "mass", 0.0 }, { "doGravity", false } } },
      { "ModelRenderer",
        { { "reflectivity", 0.3 }, { "refractivity", 0.7 }, { "indexOfRefraction", 1.5 }, { "modelUUID", uuid },
          { "twoSided", true }, { "alphaCutoff", 0.3 }, { "textureOffset", offset2 }, { "textureScale", offset2 },
          { "textureScrollSpeed", offset2 }, { "hiddenFromOwnCamera", true }, { "visibleToPlayers", 5u } } },
      { "LightRenderer", { { "lightType", "spot" }, { "direction", offset }, { "range", -0.0 } } },
      { "Box", { { "position", offset }, { "layer", 40 } } },
      { "Sphere", { { "radius", 0.3 } } },
      { "Capsule", { { "rotation", offset }, { "radius", 0.3 } } },
      { "Cylinder", { { "rotation", offset }, { "height", 0.7 } } },
      { "ConvexMesh", { { "scale", { 0.1, 0.7, 0.3 } }, { "sourceModel", uuid } } },
      { "Terrain", { { "terrainUUID", uuid }, { "openSides", 3 } } },
      // One triangle: (0,0,0), (1,0,0), (0,1,0).
      { "StaticMesh", { { "vertexCount", 3 }, { "triangleCount", 1 },
                        { "mesh", "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAEAAAACAAAA" } } },
      { "Script", { { "className", "A" }, { "fields", { { "x", 0.1 } } } } },
      { "PlayerController", { { "playerSlot", 2 } } },
      { "Camera", { { "direction", offset }, { "nearPlane", 5.0 }, { "farPlane", 1.0 } } },
      { "FixedJoint", { { "connectedObject", uuid } } },
      { "HingeJoint", { { "axis", offset }, { "anchor", offset } } },
      { "ParticleEmitter",
        { { "effect", uuid }, { "speed", 0.3 }, { "hiddenFromOwnCamera", true }, { "visibleToPlayers", 5u } } },
      { "AudioSource", { { "clip", uuid }, { "volume", 0.3 }, { "minDistance", 40.0 }, { "maxDistance", 8.0 } } },
      { "AudioListener", { { "active", false } } },
      { "Animator", { { "clip", uuid }, { "speed", 0.3 } } },
      { "ConstantMotion", { { "spin", offset }, { "velocity", offset }, { "period", 0.3 }, { "repeat", "backAndForth" } } },
      { "Environment", { { "zenithColor", { 0.1, 0.7, 0.3 } }, { "discRadius", 0.3 }, { "starDensity", 0.7 },
                         { "fogColor", { 0.1, 0.7, 0.3 } }, { "fogDensity", 0.3 }, { "fogAmbient", 0.7 } } },
      { "PostProcessing", { { "volumeSize", { 0.1, 0.7, 0.3 } }, { "exposureEv", 0.3 }, { "toneMap", "reinhard" } } }
    };

    for (const auto& [name, change] : changes)
    {
      if (name == key)
      {
        return change;
      }
    }

    return nullptr;
  }
}

TEST(ProjectChecksum, AViewBuiltFromASnapshotHashesEqualInBothScopes)
{
  const auto source = makeSource();
  const auto view = viewOf(source);

  EXPECT_EQ(checksumOf(source, ChecksumScope::structure), checksumOf(view, ChecksumScope::structure));
  EXPECT_EQ(checksumOf(source, ChecksumScope::values), checksumOf(view, ChecksumScope::values));
  EXPECT_NE(checksumOf(source, ChecksumScope::structure), checksumOf(source, ChecksumScope::values));
}

TEST(ProjectChecksum, EachStructuralChangeAltersBothScopes)
{
  expectChangesBoth("object rename", [](const Project& view) { objectNamed(view, "Lamp")->setName("Lantern"); });

  expectChangesBoth("component add", [](const Project& view)
  {
    objectNamed(view, "Lamp")->addComponent(std::make_shared<RigidBody>());
  });

  expectChangesBoth("root order", [](const Project& view)
  {
    const auto manager = mainScene(view)->getObjectManager();
    const auto first = manager->getObjects().front();
    manager->removeObjectFromRoot(first);
    manager->addObjectToRoot(first);
  });

  expectChangesBoth("asset rename", [](const Project& view)
  {
    view.assetRegistry->renameAsset(wiretest::uuidFrom(modelUUID), "Crate");
  });

  expectChangesBoth("scene script order", [](const Project& view)
  {
    EXPECT_TRUE(mainScene(view)->moveScript("Spawner", 0));
  });
}

TEST(ProjectChecksum, AScriptsPreviewFlagAltersBothScopes)
{
  const auto uuid = wiretest::uuidFrom("88888888-8888-8888-8888-888888888888");
  const auto source = makeSource();
  source.assetRegistry->registerAsset({ .uuid = uuid, .type = AssetType::Script, .className = "Rules",
                                        .scriptKind = ScriptKind::Scene });
  const auto view = viewOf(source);
  ASSERT_EQ(checksumOf(source, ChecksumScope::values), checksumOf(view, ChecksumScope::values));

  ASSERT_TRUE(view.assetRegistry->setScriptKind(uuid, ScriptKind::Scene, true));

  EXPECT_NE(checksumOf(source, ChecksumScope::structure), checksumOf(view, ChecksumScope::structure));
  EXPECT_NE(checksumOf(source, ChecksumScope::values), checksumOf(view, ChecksumScope::values));
}

TEST(ProjectChecksum, AValueChangeAltersValuesOnly)
{
  expectChangesValuesOnly("component value", [](const Project& view)
  {
    objectNamed(view, "Lamp")->getComponent<Transform>(ComponentType::transform)->setPosition({ 0.0f, 4.0f, 0.0f });
  });

  expectChangesValuesOnly("scene script field", [](const Project& view)
  {
    mainScene(view)->findScript("Rules")->setFields(
      nlohmann::json::array({ { { "name", "limit" }, { "type", "float" }, { "value", 4.0 } } }));
  });
}

TEST(ProjectChecksum, ARunningScenesValuesDoNotAlterTheStructureChecksum)
{
  const auto source = makeSource();
  const auto view = viewOf(source);
  source.sceneManager->startScene();
  objectNamed(source, "Body")->getComponent<RigidBody>(ComponentType::rigidBody)->setVelocity({ 1.0f, 2.0f, 3.0f });

  const auto scope = checksumScopeFor(source.sceneManager->getSceneStatus());
  EXPECT_EQ(scope, ChecksumScope::structure);
  EXPECT_EQ(checksumOf(source, scope), checksumOf(view, scope));
  EXPECT_NE(checksumOf(source, ChecksumScope::values), checksumOf(view, ChecksumScope::values));
}

TEST(ProjectChecksum, ScriptFieldsThatMeanTheSameHashEqual)
{
  const auto source = makeSource();
  const auto view = viewOf(source);
  mainScene(source)->findScript("Rules")->setFields(nlohmann::json::array({
    { { "name", "speed" }, { "value", static_cast<double>(0.1f) } },
    { { "name", "count" }, { "value", 5.0 } },
    { { "name", "offset" }, { "value", { 0.0, 1.0, 2.0 } } } }));
  mainScene(view)->findScript("Rules")->setFields(nlohmann::json::array({
    { { "name", "count" }, { "value", 5 } },
    { { "name", "offset" }, { "value", { -0.0, 1, 2 } } },
    { { "name", "speed" }, { "value", 0.1 } } }));

  EXPECT_EQ(checksumOf(source, ChecksumScope::values), checksumOf(view, ChecksumScope::values));

  mainScene(view)->findScript("Rules")->setFields(nlohmann::json::array());
  EXPECT_NE(checksumOf(source, ChecksumScope::values), checksumOf(view, ChecksumScope::values));
}

TEST(ProjectChecksum, ScriptIntegersTooWideForADoubleHashExactly)
{
  const auto source = makeSource();
  const auto view = viewOf(source);
  const auto setMask = [](const Project& project, const nlohmann::json& value)
  {
    mainScene(project)->findScript("Rules")->setFields(
      nlohmann::json::array({ { { "name", "players" }, { "value", value } } }));
  };
  const auto expectDifferent = [&](const nlohmann::json& a, const nlohmann::json& b)
  {
    setMask(source, a);
    setMask(view, b);
    EXPECT_NE(checksumOf(source, ChecksumScope::values), checksumOf(view, ChecksumScope::values)) << a << " " << b;
  };

  constexpr uint64_t every = ~uint64_t{0};
  constexpr int64_t wide = int64_t{1} << 60;
  expectDifferent(every, every ^ 1u);
  expectDifferent(wide, wide + 1);
  expectDifferent(-wide, -wide - 1);
  expectDifferent(every, -1);

  // The same value held signed and unsigned agrees.
  setMask(source, wide);
  setMask(view, static_cast<uint64_t>(wide));
  EXPECT_EQ(checksumOf(source, ChecksumScope::values), checksumOf(view, ChecksumScope::values));
}

TEST(ProjectChecksum, APlayerMaskDifferingInOneBitAltersTheValuesChecksum)
{
  const auto withMask = [](const Project& project, const uint64_t players)
  {
    const auto renderer = std::make_shared<ModelRenderer>();
    renderer->setVisibility({ false, players });
    objectNamed(project, "Lamp")->addComponent(renderer);
  };
  const auto source = makeSource();
  const auto view = viewOf(source);
  withMask(source, PlayerVisibility::everyPlayer);
  withMask(view, PlayerVisibility::everyPlayer ^ 1u);

  EXPECT_NE(checksumOf(source, ChecksumScope::values), checksumOf(view, ChecksumScope::values));
}

TEST(ProjectChecksum, ANameCutAtItsNulHashesAsTheViewHoldsIt)
{
  const auto source = makeSource();
  objectNamed(source, "Lamp")->setName(std::string("Lamp\0hidden", 11));
  const auto view = viewOf(source);

  EXPECT_EQ(checksumOf(source, ChecksumScope::structure), checksumOf(view, ChecksumScope::structure));
}

TEST(ProjectChecksum, EveryRegisteredComponentPacksTheSameBytesAfterARoundTrip)
{
  ComponentRegistry registry;
  registerDataComponents(registry);

  for (const auto& key : registry.registeredNames())
  {
    const auto component = registry.create(key);
    EXPECT_EQ(packed(*component), repacked(registry, key, *component)) << key << " by default";

    const auto change = changedValues(key);
    ASSERT_FALSE(change.is_null()) << key << " has no changed values here";

    const auto before = packed(*component);
    auto data = component->serialize();
    data.merge_patch(change);
    component->loadFromJSON(data);

    EXPECT_NE(packed(*component), before) << key;
    EXPECT_EQ(packed(*component), repacked(registry, key, *component)) << key << " changed";
  }
}

TEST(ProjectChecksum, AHingeAxisKeepsItsBytesThroughARoundTrip)
{
  ComponentRegistry registry;
  registerDataComponents(registry);
  HingeJoint joint;

  for (int i = 1; i <= 500; ++i)
  {
    joint.setAxis({ 1.0f, static_cast<float>(i) * 0.013f, static_cast<float>(i) * -0.0071f });
    ASSERT_EQ(packed(joint), repacked(registry, "HingeJoint", joint)) << i;
  }

  EXPECT_NEAR(glm::length(joint.getAxis()), 1.0f, 1e-5f);
}

TEST(ProjectChecksum, ThePayloadRoundTripsAndATruncatedOrUnknownOneIsRefused)
{
  const auto message = replication::buildProjectChecksum(ChecksumScope::values, 0x0123456789abcdefULL);
  EXPECT_EQ(message.getType(), net::MessageType::projectChecksum);

  const auto payload = replication::parseProjectChecksum(message);
  ASSERT_TRUE(payload.has_value());
  EXPECT_EQ(payload->scope, ChecksumScope::values);
  EXPECT_EQ(payload->hash, 0x0123456789abcdefULL);

  const auto bytes = message.bytes();
  for (std::size_t length = 0; length < bytes.size(); ++length)
  {
    const net::Message truncated(net::MessageType::projectChecksum, bytes.first(length));
    EXPECT_FALSE(replication::parseProjectChecksum(truncated).has_value()) << length;
  }

  net::Message unknown(net::MessageType::projectChecksum);
  unknown.write(static_cast<uint8_t>(2)).write(static_cast<uint64_t>(1));
  EXPECT_FALSE(replication::parseProjectChecksum(unknown).has_value());

  EXPECT_EQ(replication::buildSnapshotRequest().getType(), net::MessageType::snapshotRequest);
  EXPECT_EQ(replication::buildSnapshotRequest().size(), 0u);
}

TEST(ProjectChecksum, AViewAsksAfterItsSecondMismatchingChecksum)
{
  const auto source = makeSource();
  const auto view = viewOf(source);
  DriftDetector detector;

  const auto message = replication::buildProjectChecksum(
    ChecksumScope::values, checksumOf(source, ChecksumScope::values));
  const auto observe = [&] {
    return replication::observeProjectChecksum(detector, message, *view.assetRegistry, *view.sceneManager);
  };

  EXPECT_FALSE(observe());
  EXPECT_FALSE(observe());

  objectNamed(view, "Lamp")->setName("Lantern");
  EXPECT_FALSE(observe());
  EXPECT_TRUE(observe());
}
