#include <gtest/gtest.h>

#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectJournal.h"
#include "objects/ObjectManager.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"

#include <glm/vec3.hpp>
#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

namespace {
  bool notes(const Object* object, const auto& work)
  {
    const uint64_t before = objectJournal::position();
    work();
    std::vector<const Object*> noted;
    EXPECT_TRUE(objectJournal::collectSince(before, noted));
    return std::ranges::find(noted, object) != noted.end();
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
