#include <gtest/gtest.h>

#include <RenderComponents.h>
#include <ScenePreviewOverlay.h>
#include <TransformPushGate.h>

#include "NewUuid.h"
#include "ProjectChecksum.h"
#include "ProjectSerializer.h"
#include "TestScene.h"
#include "WireTruncationFixtures.h"
#include "objects/ObjectManager.h"
#include "objects/components/Component.h"

#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <memory>
#include <vector>

namespace {
  [[nodiscard]] std::shared_ptr<Transform> transformAt(const glm::vec3& position)
  {
    return std::make_shared<Transform>(position, glm::vec3(1), glm::vec3(0));
  }

  [[nodiscard]] std::shared_ptr<Object> makeObject(const std::vector<std::shared_ptr<Component>>& components = {})
  {
    // Starts with a Transform, as any object does.
    const auto object = std::make_shared<Object>("Test", newUuid());

    for (const auto& component : components)
    {
      object->addComponent(component);
    }

    return object;
  }

  [[nodiscard]] ScenePreviewOverlay overlayFor(const Object& object,
                                               const std::vector<std::shared_ptr<Component>>& components)
  {
    std::vector<ScenePreviewChange> changes;

    for (const auto& component : components)
    {
      changes.push_back({ object.getUUID(), component });
    }

    ScenePreviewOverlay overlay;
    overlay.replace(changes);

    return overlay;
  }
}

TEST(ScenePreviewOverlay, EachDrawnComponentTypeIsSubstituted)
{
  const auto object = makeObject({
    std::make_shared<ModelRenderer>(), std::make_shared<LightRenderer>(),
    std::make_shared<ParticleEmitter>(), std::make_shared<Environment>(), std::make_shared<PostProcessing>()
  });
  const auto transform = std::make_shared<Transform>();
  const auto model = std::make_shared<ModelRenderer>();
  const auto light = std::make_shared<LightRenderer>();
  const auto emitter = std::make_shared<ParticleEmitter>();
  const auto environment = std::make_shared<Environment>();
  const auto postProcessing = std::make_shared<PostProcessing>();
  const auto overlay = overlayFor(*object, { transform, model, light, emitter, environment, postProcessing });

  const auto found = gatherRenderComponents(*object, &overlay);

  EXPECT_EQ(found.transform, transform.get());
  EXPECT_EQ(found.modelRenderer, model.get());
  EXPECT_EQ(found.lightRenderer, light.get());
  EXPECT_EQ(found.particleEmitter, emitter.get());
  EXPECT_EQ(found.environment, environment.get());
  EXPECT_EQ(found.postProcessing, postProcessing.get());
  EXPECT_EQ(transform->getOwner(), object.get());
  EXPECT_TRUE(found.previewedTransform);
}

TEST(ScenePreviewOverlay, AnObjectNeverGainsAComponentItLacks)
{
  const auto object = makeObject();
  const auto transform = transformAt(glm::vec3(5));
  const auto overlay = overlayFor(*object, { transform, std::make_shared<LightRenderer>(),
                                             std::make_shared<Environment>(), std::make_shared<ModelRenderer>(),
                                             std::make_shared<ParticleEmitter>() });

  const auto found = gatherRenderComponents(*object, &overlay);

  EXPECT_EQ(found.lightRenderer, nullptr);
  EXPECT_EQ(found.environment, nullptr);
  EXPECT_EQ(found.modelRenderer, nullptr);
  EXPECT_EQ(found.particleEmitter, nullptr);
  EXPECT_EQ(found.transform, transform.get());
  EXPECT_TRUE(found.previewedTransform);
}

TEST(ScenePreviewOverlay, AnUnknownObjectAndAClearedOverlayLeaveTheAuthoredOnes)
{
  const auto object = makeObject();
  const auto other = makeObject();
  const auto authored = object->getComponent<Transform>(ComponentType::transform);
  auto overlay = overlayFor(*other, { transformAt(glm::vec3(5)) });

  EXPECT_EQ(gatherRenderComponents(*object, &overlay).transform, authored.get());

  overlay = overlayFor(*object, { transformAt(glm::vec3(5)) });
  EXPECT_NE(gatherRenderComponents(*object, &overlay).transform, authored.get());

  overlay.clear();
  EXPECT_TRUE(overlay.empty());
  EXPECT_EQ(gatherRenderComponents(*object, &overlay).transform, authored.get());
}

TEST(ScenePreviewOverlay, ReplacingDropsWhatTheLastAnswerHeld)
{
  const auto first = makeObject();
  const auto second = makeObject();
  auto overlay = overlayFor(*first, { transformAt(glm::vec3(5)) });

  overlay.replace({ { second->getUUID(), transformAt(glm::vec3(7)) } });

  EXPECT_EQ(overlay.find(first->getUUID()), nullptr);
  EXPECT_NE(overlay.find(second->getUUID()), nullptr);
}

TEST(ScenePreviewOverlay, AParentedPreviewComposesWithItsParent)
{
  const auto scene = fixtures::makeScene();
  const auto parent = fixtures::addObject(scene, "Parent", glm::vec3(10, 0, 0));
  const auto child = fixtures::addChildObject(scene, "Child", parent);
  const auto overlay = overlayFor(*child, { transformAt(glm::vec3(1, 2, 3)) });

  const auto found = gatherRenderComponents(*child, &overlay);

  fixtures::expectNear(found.transform->getPosition(), glm::vec3(11, 2, 3));
}

TEST(ScenePreviewOverlay, AnObjectReplacedUnderTheSameUuidOwnsTheComponentOnTheNextLookup)
{
  const auto uuid = newUuid();
  const auto preview = transformAt(glm::vec3(1, 2, 3));
  ScenePreviewOverlay overlay;
  overlay.replace({ { uuid, preview } });

  const auto scene = fixtures::makeScene();
  auto old = std::make_shared<Object>("Old", uuid);
  EXPECT_EQ(gatherRenderComponents(*old, &overlay).transform, preview.get());
  old.reset();

  const auto root = fixtures::addObject(scene, "Root", glm::vec3(100, 0, 0));
  const auto replacement = std::make_shared<Object>("New", uuid);
  replacement->setParent(root);

  const auto found = gatherRenderComponents(*replacement, &overlay);

  EXPECT_EQ(found.transform->getOwner(), replacement.get());
  fixtures::expectNear(found.transform->getPosition(), glm::vec3(101, 2, 3));
}

TEST(ScenePreviewOverlay, AModelGoesToThePreviewPoseAndBack)
{
  const auto object = makeObject();
  const auto overlay = overlayFor(*object, { transformAt(glm::vec3(5)) });
  TransformPushGate gate;

  EXPECT_TRUE(gate.needsPush(gatherRenderComponents(*object).transformPushID()));
  EXPECT_TRUE(gate.needsPush(gatherRenderComponents(*object, &overlay).transformPushID()));
  EXPECT_FALSE(gate.needsPush(gatherRenderComponents(*object, &overlay).transformPushID()));
  EXPECT_TRUE(gate.needsPush(gatherRenderComponents(*object).transformPushID()));
}

TEST(ScenePreviewOverlay, AModelComesBackAfterItsParentMovedDuringThePreview)
{
  const auto scene = fixtures::makeScene();
  const auto parent = fixtures::addObject(scene, "Parent");
  const auto child = fixtures::addChildObject(scene, "Child", parent);
  const auto overlay = overlayFor(*child, { transformAt(glm::vec3(5)) });
  static_cast<void>(gatherRenderComponents(*child, &overlay));
  fixtures::transformOf(parent)->setPosition(glm::vec3(1, 0, 0));
  TransformPushGate gate;

  EXPECT_TRUE(gate.needsPush(gatherRenderComponents(*child, &overlay).transformPushID()));
  EXPECT_TRUE(gate.needsPush(gatherRenderComponents(*child).transformPushID()));
}

TEST(ScenePreviewOverlay, ASavedProjectAndItsChecksumDoNotSeeAPreview)
{
  auto project = wiretest::makeProject();
  wiretest::buildSnapshotProject(project);

  std::vector<ScenePreviewChange> changes;
  std::vector<std::shared_ptr<Object>> objects;
  for (const auto& object : project.sceneManager->getCurrentScene()->getObjectManager()->getAllObjects())
  {
    if (object->getComponent<Transform>(ComponentType::transform))
    {
      changes.push_back({ object->getUUID(), transformAt(glm::vec3(123)) });
      objects.push_back(object);
    }
  }
  ASSERT_FALSE(objects.empty());

  const ProjectSerializer serializer(project.assetRegistry.get(), project.sceneManager.get(),
                                     project.componentRegistry);
  const auto saved = serializer.serialize();
  const auto hash = projectChecksum(*project.assetRegistry, *project.sceneManager, ChecksumScope::values);

  ScenePreviewOverlay overlay;
  overlay.replace(changes);
  for (const auto& object : objects)
  {
    ASSERT_TRUE(gatherRenderComponents(*object, &overlay).previewedTransform);
  }

  EXPECT_EQ(serializer.serialize(), saved);
  EXPECT_EQ(projectChecksum(*project.assetRegistry, *project.sceneManager, ChecksumScope::values), hash);
}

TEST(ScenePreviewOverlay, TheRevisionMovesWithWhatItHolds)
{
  const auto object = makeObject();

  ScenePreviewOverlay overlay;
  const auto first = overlay.revision();

  overlay.clear();
  EXPECT_EQ(overlay.revision(), first);

  overlay.replace({ { object->getUUID(), transformAt(glm::vec3(1.0f)) } });
  const auto replaced = overlay.revision();
  EXPECT_NE(replaced, first);

  overlay.clear();
  EXPECT_NE(overlay.revision(), replaced);
}
