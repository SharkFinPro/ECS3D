#include <gtest/gtest.h>

#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectJournal.h"
#include "objects/ObjectManager.h"
#include "objects/components/ModelRenderer.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"

#include <NewUuid.h>
#include <Protocol.h>

#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace {
  using objectJournal::Topic;

  bool notes(const Object* object, const auto& work, const Topic topic = Topic::space)
  {
    const uint64_t before = objectJournal::position(topic);
    work();
    std::vector<const Object*> noted;
    EXPECT_TRUE(objectJournal::collectSince(before, noted, topic));
    return std::ranges::find(noted, object) != noted.end();
  }

  // One write per setter, each of a value a new ModelRenderer does not hold. A new setter needs a row.
  std::vector<std::function<void(ModelRenderer&)>> modelRendererWrites()
  {
    const auto modelUUID = newUuid();
    const auto textureUUID = newUuid();
    const auto specularUUID = newUuid();

    return {
      [](ModelRenderer& renderer) { renderer.setShouldRender(true); },
      [](ModelRenderer& renderer) { renderer.setReflectivity(0.5f); },
      [](ModelRenderer& renderer) { renderer.setRefractivity(0.5f); },
      [](ModelRenderer& renderer) { renderer.setIndexOfRefraction(1.5f); },
      [](ModelRenderer& renderer) { renderer.setTwoSided(true); },
      [](ModelRenderer& renderer) { renderer.setAlphaCutoff(0.25f); },
      [](ModelRenderer& renderer) { renderer.setTextureOffset({ 0.5f, 0.0f }); },
      [](ModelRenderer& renderer) { renderer.setTextureScale({ 2.0f, 2.0f }); },
      [](ModelRenderer& renderer) { renderer.setTextureScrollSpeed({ 0.0f, 1.0f }); },
      [](ModelRenderer& renderer) { renderer.setVisibility({ .hiddenFromOwnCamera = true }); },
      [modelUUID](ModelRenderer& renderer) { renderer.setModelUUID(modelUUID); },
      [textureUUID](ModelRenderer& renderer) { renderer.setTextureUUID(textureUUID); },
      [specularUUID](ModelRenderer& renderer) { renderer.setSpecularMapUUID(specularUUID); }
    };
  }

  void unpackInto(Component& component, const Component& source)
  {
    net::Message message(net::MessageType::undefined);
    source.pack(message);
    net::MessageReader reader(message);
    static_cast<void>(reader.read<ComponentType>());
    component.unpack(reader);
  }
}

TEST(ObjectJournalTest, ModelRendererWritesNoteLookOnlyWhenAValueChanges)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Object");
  const auto renderer = std::make_shared<ModelRenderer>();
  object->addComponent(renderer);

  const auto writes = modelRendererWrites();

  for (std::size_t i = 0; i < writes.size(); ++i)
  {
    SCOPED_TRACE(i);
    const auto write = [&] { writes[i](*renderer); };

    EXPECT_FALSE(notes(object.get(), [&] { EXPECT_TRUE(notes(object.get(), write, Topic::look)); }));
    EXPECT_FALSE(notes(object.get(), write, Topic::look));
  }

  // Clamped before the comparison.
  renderer->setAlphaCutoff(1.0f);
  renderer->setRefractivity(1.0f);
  EXPECT_FALSE(notes(object.get(), [&] { renderer->setAlphaCutoff(3.0f); }, Topic::look));
  EXPECT_FALSE(notes(object.get(), [&] { renderer->setRefractivity(2.0f); }, Topic::look));
}

TEST(ObjectJournalTest, ALoadedOrUnpackedModelRendererNotesEachChangedValue)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Object");
  const auto renderer = std::make_shared<ModelRenderer>();
  object->addComponent(renderer);

  const auto writes = modelRendererWrites();
  const auto plain = std::make_shared<ModelRenderer>()->serialize();

  for (std::size_t i = 0; i < writes.size(); ++i)
  {
    SCOPED_TRACE(i);
    ModelRenderer changed;
    writes[i](changed);
    const auto saved = changed.serialize();
    ASSERT_NE(saved, plain);

    const auto load = [&] { renderer->loadFromJSON(saved); };
    EXPECT_TRUE(notes(object.get(), load, Topic::look));
    EXPECT_FALSE(notes(object.get(), load, Topic::look));
    renderer->loadFromJSON(plain);

    // loadFromJSON keeps a held asset over an absent one only for text that is not a uuid, so plain clears it.
    ASSERT_EQ(renderer->serialize(), plain);

    const auto unpack = [&] { unpackInto(*renderer, changed); };
    EXPECT_TRUE(notes(object.get(), unpack, Topic::look));
    EXPECT_FALSE(notes(object.get(), unpack, Topic::look));
    renderer->loadFromJSON(plain);
  }
}

TEST(ObjectJournalTest, AColliderRenderFlagIsNotedHoweverItIsWritten)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Object");
  const std::vector<std::function<std::shared_ptr<Collider>()>> shapes{
    [] { return std::make_shared<BoxCollider>(); },
    [] { return std::make_shared<SphereCollider>(); },
    [] { return std::make_shared<CapsuleCollider>(); },
    [] { return std::make_shared<CylinderCollider>(); },
    [] { return std::make_shared<ConvexMeshCollider>(); }
  };

  for (std::size_t i = 0; i < shapes.size(); ++i)
  {
    SCOPED_TRACE(i);
    const auto collider = shapes[i]();
    object->addComponent(collider);

    const auto set = [&] { collider->setRenderCollider(true); };
    EXPECT_FALSE(notes(object.get(), [&] { EXPECT_TRUE(notes(object.get(), set, Topic::look)); }));
    EXPECT_FALSE(notes(object.get(), set, Topic::look));

    const auto flagged = collider->serialize();
    const auto source = shapes[i]();
    source->loadFromJSON(flagged);
    collider->setRenderCollider(false);

    // A load or an unpack writes the flag with the geometry, which notes space.
    EXPECT_TRUE(notes(object.get(), [&] { collider->loadFromJSON(flagged); }));
    EXPECT_TRUE(collider->getRenderCollider());

    collider->setRenderCollider(false);
    EXPECT_TRUE(notes(object.get(), [&] { unpackInto(*collider, *source); }));
    EXPECT_TRUE(collider->getRenderCollider());

    object->removeComponent(collider);
  }
}

TEST(ObjectJournalTest, NamesAnObjectForEveryChangeASpatialCacheMustSee)
{
  const auto scene = fixtures::makeScene();
  auto& manager = *scene.objectManager;
  const auto object = std::make_shared<Object>("Object");
  const auto* noted = object.get();

  EXPECT_TRUE(notes(noted, [&] { manager.addObject(object); }));

  const auto transform = fixtures::transformOf(object);
  EXPECT_TRUE(notes(noted, [&] { transform->setPosition({ 1.0f, 0.0f, 0.0f }); }));
  EXPECT_FALSE(notes(noted, [&] { transform->setPosition({ 1.0f, 0.0f, 0.0f }); }));

  std::shared_ptr<BoxCollider> box;
  EXPECT_TRUE(notes(noted, [&] { box = fixtures::addBoxCollider(object); }));
  EXPECT_TRUE(notes(noted, [&] { box->setScale(glm::vec3(2.0f)); }));
  EXPECT_TRUE(notes(noted, [&] { object->removeComponent(box); }));
  EXPECT_TRUE(notes(noted, [&] { object->removeComponent(transform); }));
  EXPECT_TRUE(notes(noted, [&] { object->addComponent(transform); }));
  EXPECT_TRUE(notes(noted, [&]
  {
    manager.removeObject(object);
    manager.deleteObjectsMarkedForDeletion();
  }));
}

TEST(ObjectJournalTest, ForgetsNothingUntilMoreNotesArriveThanItHolds)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Object");
  const uint64_t before = objectJournal::position();
  std::vector<const Object*> noted;

  for (uint64_t i = 0; i < objectJournal::capacity; ++i)
  {
    objectJournal::note(object.get());
  }
  EXPECT_TRUE(objectJournal::collectSince(before, noted));
  EXPECT_EQ(noted.size(), objectJournal::capacity);

  objectJournal::note(object.get());
  EXPECT_FALSE(objectJournal::collectSince(before, noted));
}

TEST(ObjectJournalTest, NamesTheOwnerOfAColliderThatStartsOrStops)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Object");
  const std::vector<std::shared_ptr<Collider>> colliders{ std::make_shared<BoxCollider>(),
                                                          std::make_shared<SphereCollider>() };

  for (const auto& collider : colliders)
  {
    object->addComponent(collider);
    EXPECT_TRUE(notes(object.get(), [&] { collider->start(); }));
    EXPECT_TRUE(notes(object.get(), [&] { collider->stop(); }));
    object->removeComponent(collider);
  }
}

TEST(ObjectJournalTest, NamesEveryObjectALoadTakesOutOfTheList)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Object");
  const auto child = fixtures::addChildObject(scene, "Child", object);
  const auto saved = scene.objectManager->serialize().at("objects");

  EXPECT_TRUE(notes(object.get(), [&] { scene.objectManager->restoreFromJSON(saved); }));
  const auto replaced = scene.objectManager->getAllObjects().back();
  EXPECT_TRUE(notes(replaced.get(), [&] { scene.objectManager->restoreFromJSON(nlohmann::json::array()); }));
}
