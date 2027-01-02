#include "ScriptSystemTestFixtures.h"
#include "ComponentRegistry.h"
#include "assets/AnimationAssets.h"
#include "assets/AssetRegistry.h"

#include "bindings/AnimatorBindings.h"
#include "bindings/LightRendererBindings.h"
#include "bindings/TransformBindings.h"
#include "bindings/WorldBindings.h"
#include "objects/components/Animator.h"
#include "objects/components/LightRenderer.h"
#include "objects/components/Transform.h"
#include "scenes/SceneAsset.h"

#include <Log.h>
#include <RingBufferSink.h>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <vector>

namespace {
  void setPositionOf(const std::string& uuid, const float x, const float y, const float z)
  {
    const auto bindings = TransformBindingsProvider::getBindings();
    bindings.setPosition(bindings.acquireHandle(uuid.c_str()), x, y, z);
  }

  using namespace scriptSystemFixtures;

  const auto sceneUUID = uuids::uuid::from_string("99999999-9999-9999-9999-999999999999").value();

  // Object::serialize writes components from an unordered map.
  nlohmann::json sorted(nlohmann::json value)
  {
    for (auto& child : value)
    {
      if (child.is_structured())
      {
        child = sorted(child);
      }
    }

    // Only the arrays of objects: the order inside a vector matters.
    if (value.is_array() && std::all_of(value.begin(), value.end(), [](const auto& item) { return item.is_object(); }))
    {
      std::vector<nlohmann::json> items(value.begin(), value.end());
      std::sort(items.begin(), items.end());
      value = items;
    }

    return value;
  }

  class ScenePreviewTest : public ScriptSystemTest {
  protected:
    std::shared_ptr<SceneAsset> previewed =
      std::make_shared<SceneAsset>(sceneUUID, "Main", scene.componentRegistry);
    std::shared_ptr<Object> sun = addTo("Sun");
    std::shared_ptr<Object> other = addTo("Other");

    void SetUp() override
    {
      sun->addComponent(std::make_shared<LightRenderer>());
      ASSERT_TRUE(previewed->addScript(std::make_shared<Script>("Cycle")));
    }

    void TearDown() override
    {
      (void)BindingContext::takeComponentEdits();
      (void)BindingContext::takeSpawned();
      (void)BindingContext::takeDestroyed();
      (void)BindingContext::takeStructuralComponentChanges();
      BindingContext::discardSounds();
      ScriptSystemTest::TearDown();
    }

    std::shared_ptr<Object> addTo(const std::string& name) const
    {
      const auto object = std::make_shared<Object>(name);
      previewed->getObjectManager()->addObject(object);

      return object;
    }

    // Moves and recolors the sun through the same bindings a script uses.
    void moveAndRecolorSun()
    {
      state.previewHook = [this](const std::string&, const std::string&, float&)
      {
        setPositionOf(id(sun), 1.0f, 2.0f, 3.0f);
        LightRendererBindingsProvider::getBindings().setColor(id(sun).c_str(), 0.25f, 0.5f, 0.75f);

        return true;
      };
    }

    [[nodiscard]] std::optional<ScenePreview> preview(const std::optional<float> time = 0.5f)
    {
      return scriptSystem.previewSceneScript(*previewed, "Cycle", time);
    }

    template <typename T>
    [[nodiscard]] static std::shared_ptr<T> changed(const ScenePreview& result, const std::shared_ptr<Object>& object)
    {
      for (const auto& [objectUUID, component] : result.changes)
      {
        if (const auto typed = std::dynamic_pointer_cast<T>(component); typed && objectUUID == object->getUUID())
        {
          return typed;
        }
      }

      return nullptr;
    }
  };

  TEST_F(ScenePreviewTest, LeavesAnAnimatorAloneAsTheSceneIsNotRunning)
  {
    const auto animator = std::make_shared<Animator>();
    AssetRegistry registry;
    const auto model = uuids::uuid::from_string("88888888-8888-8888-8888-888888888888").value();
    registry.registerAsset({ .uuid = model, .type = AssetType::Model, .path = "models/knight.glb" });
    const BoneTrack track{ "hip", {}, { glm::vec3(1.0f) }, {} };
    const auto clip = makeClipRecord(model, { .name = "walk", .duration = 1.0f, .tracks = { track } });
    registry.registerAsset(makeSkeletonRecord(model, Skeleton::create({ Bone{ .name = "hip" } }).value()));
    registry.registerAsset(clip);
    animator->setClip(clip.uuid);
    animator->setSpeed(-2.0f);
    animator->setLoop(false);
    sun->addComponent(animator);
    state.previewHook = [this, &registry](const std::string&, const std::string&, float&)
    {
      const auto previous = BindingContext::getAssetRegistry();
      BindingContext::setAssetRegistry(&registry);
      const auto bindings = AnimatorBindingsProvider::getBindings();
      bindings.setSpeed(id(sun).c_str(), 3.0f);
      EXPECT_EQ(bindings.getSpeed(id(sun).c_str()), -2.0f);
      EXPECT_STREQ(bindings.getClipName(id(sun).c_str()), "walk");
      EXPECT_EQ(bindings.getPhase(id(sun).c_str()), 1.0f);
      EXPECT_FALSE(bindings.isFinished(id(sun).c_str()));
      BindingContext::setAssetRegistry(previous);

      return true;
    };

    const auto result = preview();

    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result->changes.empty());
  }

  TEST_F(ScenePreviewTest, ReportsWhatTheScriptChangedAndLeavesTheSceneAsAuthored)
  {
    const auto before = sorted(previewed->serialize());
    moveAndRecolorSun();

    const auto result = preview();

    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->changes.size(), 2u);
    const auto transform = changed<Transform>(*result, sun);
    const auto light = changed<LightRenderer>(*result, sun);
    ASSERT_NE(transform, nullptr);
    ASSERT_NE(light, nullptr);
    fixtures::expectNear(transform->getPosition(), { 1.0f, 2.0f, 3.0f });
    fixtures::expectNear(light->getColor(), { 0.25f, 0.5f, 0.75f });
    EXPECT_EQ(transform->getOwner(), result->objects->getObjectByUUID(sun->getUUID()).get());
    EXPECT_NE(transform->getOwner(), sun.get());
    EXPECT_EQ(sorted(previewed->serialize()), before);
    EXPECT_EQ(count(describe("start", uuids::to_string(sceneUUID).c_str(), "Cycle")), 0);
  }

  TEST_F(ScenePreviewTest, ReportsAComponentChangedThroughTheBoundObjectManagerOnce)
  {
    state.previewHook = [this](const std::string&, const std::string&, float&)
    {
      const auto object = BindingContext::getObjectManager()->getObjectByUUID(sun->getUUID());
      const auto transform = object->getComponent<Transform>(ComponentType::transform);
      transform->setScale({ 2.0f, 2.0f, 2.0f });
      BindingContext::recordComponentEdit(sun->getUUID(), transform);

      return true;
    };

    const auto result = preview();

    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->changes.size(), 1u);
    ASSERT_NE(changed<Transform>(*result, sun), nullptr);
    fixtures::expectNear(changed<Transform>(*result, sun)->getScale(), { 2.0f, 2.0f, 2.0f });
    fixtures::expectNear(fixtures::transformOf(sun)->getScale(), { 1.0f, 1.0f, 1.0f });
  }

  TEST_F(ScenePreviewTest, KeepsTheBufferedChangesAndTheBoundObjectManager)
  {
    const auto sink = std::make_shared<RingBufferSink>(64);
    Log::addSink(sink);
    const auto capWarnings = [&sink]
    {
      const auto entries = sink->snapshot();
      return std::ranges::count_if(entries, [](const LogEntry& entry)
      {
        return entry.message.find("sounds in one tick") != std::string::npos;
      });
    };

    const auto light = sun->getComponent<LightRenderer>(ComponentType::lightRenderer);
    BindingContext::setObjectManager(&manager());
    BindingContext::recordSpawn(other);
    BindingContext::recordComponentEdit(sun->getUUID(), light);
    BindingContext::recordDestroy(other->getUUID());
    BindingContext::recordStructuralComponentChange(other->getUUID());

    // One tick over the cap, so it has warned, then a tick with room for one more sound.
    BindingContext::beginSoundTick();
    for (std::size_t i = 0; i <= BindingContext::maxSoundsPerTick; ++i)
    {
      (void)BindingContext::recordSound({});
    }
    BindingContext::beginSoundTick();
    for (std::size_t i = 1; i < BindingContext::maxSoundsPerTick; ++i)
    {
      ASSERT_TRUE(BindingContext::recordSound({}));
    }
    ASSERT_EQ(capWarnings(), 1);

    state.previewHook = [](const std::string&, const std::string&, float&)
    {
      EXPECT_TRUE(BindingContext::recordSound({}));

      return true;
    };

    ASSERT_TRUE(preview().has_value());

    EXPECT_EQ(BindingContext::getObjectManager(), &manager());
    EXPECT_EQ(BindingContext::takeSpawned(), std::vector{ other });
    const auto edits = BindingContext::takeComponentEdits();
    ASSERT_EQ(edits.size(), 1u);
    EXPECT_EQ(edits.front().second, light);
    EXPECT_EQ(BindingContext::takeDestroyed(), std::vector{ other->getUUID() });
    EXPECT_EQ(BindingContext::takeStructuralComponentChanges(), std::vector{ other->getUUID() });
    EXPECT_TRUE(BindingContext::recordSound({}));
    EXPECT_FALSE(BindingContext::recordSound({}));
    EXPECT_EQ(capWarnings(), 1);
    EXPECT_EQ(BindingContext::takeSounds().size(), 2 * BindingContext::maxSoundsPerTick);

    Log::removeSink(sink);
  }

  TEST_F(ScenePreviewTest, LeavesOutWhatAttachingAndStoppingAReplacedInstanceWrote)
  {
    const auto lamp = addTo("Lamp");
    lamp->addComponent(std::make_shared<LightRenderer>());
    other->addComponent(std::make_shared<LightRenderer>());

    scriptSystem.start(*previewed);
    ASSERT_TRUE(previewed->removeScript("Cycle"));
    ASSERT_TRUE(previewed->addScript(std::make_shared<Script>("Cycle")));

    const auto setAmbient = [](const std::shared_ptr<Object>& object)
    {
      LightRendererBindingsProvider::getBindings().setAmbient(id(object).c_str(), 0.9f);
    };
    state.stopHook = [this, &setAmbient](const std::string&, const std::string&) { setAmbient(sun); };
    state.attachSceneHook = [this, &setAmbient](const std::string&, const std::string&) { setAmbient(other); };
    state.previewHook = [&lamp, &setAmbient](const std::string&, const std::string&, float&)
    {
      setAmbient(lamp);

      return true;
    };
    state.calls.clear();

    const auto result = preview();

    const auto uuid = uuids::to_string(sceneUUID);
    EXPECT_EQ(count(describe("stop", uuid.c_str(), "Cycle")), 1);
    EXPECT_EQ(count(describe("attachScene", uuid.c_str(), "Cycle")), 1);
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->changes.size(), 1u);
    EXPECT_NE(changed<LightRenderer>(*result, lamp), nullptr);
  }

  TEST_F(ScenePreviewTest, DropsWhatTheScriptSpawnsDestroysAndPlays)
  {
    state.previewHook = [this](const std::string&, const std::string&, float&)
    {
      const auto spawned = std::make_shared<Object>("Spawned");
      BindingContext::getObjectManager()->addObject(spawned);
      BindingContext::recordSpawn(spawned);
      BindingContext::recordComponentEdit(spawned->getUUID(),
                                          spawned->getComponent<Transform>(ComponentType::transform));
      setPositionOf(id(other), 5.0f, 0.0f, 0.0f);
      EXPECT_STREQ(WorldBindingsProvider::getBindings().spawnObject("Refused", 0.0f, 0.0f, 0.0f), "");
      WorldBindingsProvider::getBindings().destroyObject(id(other).c_str(), false);
      BindingContext::recordStructuralComponentChange(sun->getUUID());
      EXPECT_TRUE(BindingContext::recordSound({}));
      setPositionOf(id(sun), 1.0f, 0.0f, 0.0f);

      return true;
    };

    const auto result = preview();

    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->changes.size(), 1u);
    EXPECT_NE(changed<Transform>(*result, sun), nullptr);
    EXPECT_TRUE(BindingContext::takeSpawned().empty());
    EXPECT_TRUE(BindingContext::takeDestroyed().empty());
    EXPECT_TRUE(BindingContext::takeStructuralComponentChanges().empty());
    EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
    EXPECT_TRUE(BindingContext::takeSounds().empty());
    EXPECT_FALSE(previewed->getObjectManager()->isMarkedForDeletion(other));
    EXPECT_EQ(previewed->getObjectManager()->getAllObjects().size(), 2u);
  }

  TEST_F(ScenePreviewTest, PassesTheTimeThroughAndReturnsTheOneUsed)
  {
    std::vector<float> asked;
    state.previewHook = [&asked](const std::string&, const std::string&, float& time)
    {
      asked.push_back(time);
      time = 0.125f;

      return true;
    };

    const auto timed = preview(0.75f);
    const auto untimed = preview(std::nullopt);

    ASSERT_TRUE(timed.has_value());
    ASSERT_TRUE(untimed.has_value());
    ASSERT_EQ(asked.size(), 2u);
    EXPECT_EQ(asked[0], 0.75f);
    EXPECT_TRUE(std::isnan(asked[1]));
    EXPECT_EQ(timed->time, 0.125f);
    EXPECT_EQ(untimed->time, 0.125f);
    EXPECT_EQ(count(describe("attachScene", uuids::to_string(sceneUUID).c_str(), "Cycle")), 1);
  }

  TEST_F(ScenePreviewTest, AttachesAgainForAReplacedScriptEntry)
  {
    moveAndRecolorSun();
    ASSERT_TRUE(preview().has_value());

    ASSERT_TRUE(previewed->removeScript("Cycle"));
    ASSERT_TRUE(previewed->addScript(std::make_shared<Script>("Cycle")));
    ASSERT_TRUE(preview().has_value());

    const auto uuid = uuids::to_string(sceneUUID);
    EXPECT_EQ(count(describe("attachScene", uuid.c_str(), "Cycle")), 2);
    EXPECT_EQ(count(describe("detach", uuid.c_str(), "Cycle")), 1);
  }

  TEST_F(ScenePreviewTest, HasNoResultWithoutASceneScriptToPreviewOnAStoppedScene)
  {
    moveAndRecolorSun();
    ASSERT_TRUE(previewed->addScript(std::make_shared<Script>("Missing")));
    state.unresolvedClasses.insert("Missing");

    EXPECT_TRUE(preview().has_value());
    EXPECT_FALSE(scriptSystem.previewSceneScript(*previewed, "Unknown", 0.5f).has_value());
    EXPECT_FALSE(scriptSystem.previewSceneScript(*previewed, "Missing", 0.5f).has_value());

    state.previewHook = nullptr;
    EXPECT_FALSE(preview().has_value());

    moveAndRecolorSun();
    previewed->start();
    EXPECT_FALSE(preview().has_value());
    previewed->stop();
    EXPECT_TRUE(preview().has_value());
  }

  TEST_F(ScenePreviewTest, AThrowingPreviewRestoresTheBindings)
  {
    const auto light = sun->getComponent<LightRenderer>(ComponentType::lightRenderer);
    BindingContext::setObjectManager(&manager());
    BindingContext::recordComponentEdit(sun->getUUID(), light);
    state.previewHook = [this](const std::string&, const std::string&, float&) -> bool
    {
      LightRendererBindingsProvider::getBindings().setAmbient(id(sun).c_str(), 0.9f);
      const auto copy = BindingContext::getObjectManager()->getObjectByUUID(sun->getUUID());
      EXPECT_FLOAT_EQ(copy->getComponent<LightRenderer>(ComponentType::lightRenderer)->getAmbient(), 0.9f);
      throw std::runtime_error("preview failed");
    };

    EXPECT_THROW((void)preview(), std::runtime_error);

    EXPECT_EQ(BindingContext::getObjectManager(), &manager());
    const auto edits = BindingContext::takeComponentEdits();
    ASSERT_EQ(edits.size(), 1u);
    EXPECT_EQ(edits.front().second, light);
    EXPECT_NE(light->getAmbient(), 0.9f);
  }
}
