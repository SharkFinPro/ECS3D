#include <gtest/gtest.h>

#include "TestScene.h"

#include "BindingContext.h"
#include "ObjectHandles.h"
#include "TransformBindings.h"

#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Component.h"
#include "objects/components/Transform.h"

#include <nlohmann/json.hpp>
#include <glm/vec3.hpp>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <uuid.h>
#include <vector>

namespace {
  std::string textOf(const std::shared_ptr<Object>& object)
  {
    return uuids::to_string(object->getUUID());
  }

  uint64_t acquire(const std::shared_ptr<Object>& object)
  {
    return ObjectHandles::acquire(textOf(object).c_str());
  }

  void destroy(const fixtures::Scene& scene, const std::shared_ptr<Object>& object)
  {
    scene.objectManager->removeObject(object);
    scene.objectManager->deleteObjectsMarkedForDeletion();
  }

  class ObjectHandlesTest : public ::testing::Test {
  protected:
    void SetUp() override
    {
      scene = fixtures::makeScene();
      BindingContext::setObjectManager(scene.objectManager.get());
    }

    void TearDown() override
    {
      BindingContext::setObjectManager(nullptr);
    }

    fixtures::Scene scene;
    TransformBindings transform = TransformBindingsProvider::getBindings();
  };

  TEST_F(ObjectHandlesTest, OneObjectKeepsOneHandle)
  {
    const auto object = fixtures::addObject(scene, "object");
    const auto other = fixtures::addObject(scene, "other");

    const auto handle = acquire(object);

    EXPECT_NE(handle, 0u);
    EXPECT_EQ(acquire(object), handle);
    EXPECT_NE(acquire(other), handle);
    EXPECT_EQ(ObjectHandles::resolve(handle), object);
  }

  TEST_F(ObjectHandlesTest, NothingToNameGivesZeroAndZeroResolvesToNothing)
  {
    const auto object = fixtures::addObject(scene, "object");

    EXPECT_EQ(ObjectHandles::acquire(nullptr), 0u);
    EXPECT_EQ(ObjectHandles::acquire("not-a-uuid"), 0u);
    EXPECT_EQ(ObjectHandles::acquire("12345678-1234-1234-1234-123456789012"), 0u);
    EXPECT_EQ(ObjectHandles::resolve(0), nullptr);
    EXPECT_EQ(ObjectHandles::resolve(acquire(object) + 1), nullptr);

    BindingContext::setObjectManager(nullptr);
    EXPECT_EQ(acquire(object), 0u);
  }

  TEST_F(ObjectHandlesTest, ADestroyedObjectIsStaleEvenWhileSomethingStillHoldsIt)
  {
    const auto object = fixtures::addObject(scene, "object", glm::vec3(1, 2, 3));
    const auto handle = acquire(object);

    destroy(scene, object);

    glm::vec3 position(7.0f);
    EXPECT_EQ(transform.getPosition(handle, &position), TransformAccess::stale);
    EXPECT_EQ(transform.setPosition(handle, 9, 9, 9), TransformAccess::stale);
    fixtures::expectNear(position, glm::vec3(7.0f));
    fixtures::expectNear(fixtures::positionOf(object), glm::vec3(1, 2, 3));
  }

  TEST_F(ObjectHandlesTest, ARecreatedObjectUnderTheSameUuidNeedsANewHandle)
  {
    const auto object = fixtures::addObject(scene, "object", glm::vec3(1, 2, 3));
    const auto handle = acquire(object);
    const auto body = object->serialize();
    destroy(scene, object);

    const auto restored = scene.objectManager->restoreSubtree(body, nullptr, 0);

    EXPECT_EQ(ObjectHandles::resolve(handle), nullptr);
    const auto fresh = acquire(restored);
    EXPECT_NE(fresh, handle);
    EXPECT_EQ(ObjectHandles::resolve(fresh), restored);
  }

  TEST_F(ObjectHandlesTest, AStopThatRestoresTheSceneNeedsANewHandle)
  {
    const auto object = fixtures::addObject(scene, "object", glm::vec3(1, 2, 3));
    const auto authored = scene.objectManager->serialize();
    scene.objectManager->start();
    const auto handle = acquire(object);
    EXPECT_EQ(transform.setPosition(handle, 9, 9, 9), TransformAccess::done);

    scene.objectManager->stop();
    scene.objectManager->restoreFromJSON(authored.at("objects"));

    EXPECT_EQ(transform.setPosition(handle, 9, 9, 9), TransformAccess::stale);
    const auto restored = scene.objectManager->getObjectByUUID(object->getUUID());
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(ObjectHandles::resolve(acquire(object)), restored);
    fixtures::expectNear(fixtures::positionOf(restored), glm::vec3(1, 2, 3));
  }

  TEST_F(ObjectHandlesTest, ADestroyedManagersObjectStaysStaleForTheNextOne)
  {
    // Emplaced twice, so the next manager has the address the held object still points at.
    std::optional<ObjectManager> manager;
    manager.emplace(scene.componentRegistry);
    BindingContext::setObjectManager(&*manager);
    const auto held = std::make_shared<Object>("held");
    manager->addObject(held);
    const auto handle = acquire(held);
    EXPECT_EQ(ObjectHandles::resolve(handle), held);

    manager.reset();
    manager.emplace(scene.componentRegistry);

    EXPECT_EQ(held->getManager(), &*manager);
    EXPECT_EQ(ObjectHandles::resolve(handle), nullptr);
    EXPECT_EQ(acquire(held), 0u);
    BindingContext::setObjectManager(nullptr);
  }

  TEST_F(ObjectHandlesTest, AHandleOnlyResolvesForItsOwnManager)
  {
    const auto object = fixtures::addObject(scene, "object", glm::vec3(1, 2, 3));
    const auto handle = acquire(object);
    const auto copy = makeScratchCopy(*scene.objectManager);

    BindingContext::setObjectManager(copy.get());
    EXPECT_EQ(transform.setPosition(handle, 9, 9, 9), TransformAccess::stale);
    const auto copyHandle = acquire(object);
    EXPECT_EQ(transform.setPosition(copyHandle, 4, 5, 6), TransformAccess::done);

    BindingContext::setObjectManager(scene.objectManager.get());
    EXPECT_EQ(ObjectHandles::resolve(handle), object);
    EXPECT_EQ(ObjectHandles::resolve(copyHandle), nullptr);
    fixtures::expectNear(fixtures::positionOf(object), glm::vec3(1, 2, 3));
  }

  TEST_F(ObjectHandlesTest, AHandleFollowsTheObjectToAnotherParent)
  {
    const auto parent = fixtures::addObject(scene, "parent", glm::vec3(10, 0, 0));
    const auto object = fixtures::addObject(scene, "object", glm::vec3(1, 0, 0));
    const auto handle = acquire(object);

    scene.objectManager->removeObjectFromRoot(object);
    object->setParent(parent);
    parent->addChild(object);

    glm::vec3 position(0.0f);
    EXPECT_EQ(transform.getPosition(handle, &position), TransformAccess::done);
    fixtures::expectNear(position, glm::vec3(11, 0, 0));
  }

  TEST_F(ObjectHandlesTest, AnObjectStillPendingAdditionHasAHandle)
  {
    const ObjectManager::ScriptPassGuard guard(*scene.objectManager);
    const auto object = fixtures::addObject(scene, "object");

    EXPECT_EQ(ObjectHandles::resolve(acquire(object)), object);
  }

  TEST_F(ObjectHandlesTest, SpawningAndDestroyingReusesSlotsWithoutReviving)
  {
    const auto keeper = fixtures::addObject(scene, "keeper");
    const auto kept = acquire(keeper);
    std::vector<uint64_t> dead;

    for (int i = 0; i < 2000; ++i)
    {
      const auto object = fixtures::addObject(scene, "spawned");
      dead.push_back(acquire(object));
      destroy(scene, object);
    }

    EXPECT_LE(ObjectHandles::slotCount(), 128u);
    EXPECT_EQ(ObjectHandles::resolve(kept), keeper);
    for (const auto handle : dead)
    {
      ASSERT_EQ(ObjectHandles::resolve(handle), nullptr);
    }
  }

  TEST_F(ObjectHandlesTest, AnObjectWithoutATransformIsMissingRatherThanStale)
  {
    const auto object = fixtures::addObject(scene, "object");
    const auto handle = acquire(object);
    object->removeComponent(object->getComponent<Transform>(ComponentType::transform));

    glm::vec3 position(7.0f);
    EXPECT_EQ(transform.getPosition(handle, &position), TransformAccess::missing);
    fixtures::expectNear(position, glm::vec3(7.0f));
  }

  TEST_F(ObjectHandlesTest, BatchCallsZeroStaleHandlesAndCountTheRest)
  {
    const auto first = fixtures::addObject(scene, "first", glm::vec3(1, 0, 0));
    const auto gone = fixtures::addObject(scene, "gone", glm::vec3(2, 0, 0));
    const auto last = fixtures::addObject(scene, "last", glm::vec3(3, 0, 0));
    uint64_t handles[] = { acquire(first), acquire(gone), acquire(last) };
    destroy(scene, gone);

    glm::vec3 positions[] = { glm::vec3(7.0f), glm::vec3(7.0f), glm::vec3(7.0f) };
    EXPECT_EQ(transform.getPositions(handles, 3, positions), 2);
    fixtures::expectNear(positions[0], glm::vec3(1, 0, 0));
    fixtures::expectNear(positions[1], glm::vec3(0));
    fixtures::expectNear(positions[2], glm::vec3(3, 0, 0));
    EXPECT_EQ(handles[1], 0u);
    EXPECT_NE(handles[0], 0u);

    const glm::vec3 targets[] = { glm::vec3(4.0f), glm::vec3(5.0f), glm::vec3(6.0f) };
    EXPECT_EQ(transform.setPositions(handles, 3, targets), 2);
    fixtures::expectNear(fixtures::positionOf(first), glm::vec3(4.0f));
    fixtures::expectNear(fixtures::positionOf(last), glm::vec3(6.0f));
  }

  TEST_F(ObjectHandlesTest, BatchCallsKeepTheHandleOfAnObjectWithoutATransform)
  {
    const auto bare = fixtures::addObject(scene, "bare");
    const auto placed = fixtures::addObject(scene, "placed", glm::vec3(1, 0, 0));
    uint64_t handles[] = { acquire(bare), acquire(placed) };
    bare->removeComponent(bare->getComponent<Transform>(ComponentType::transform));

    glm::vec3 positions[] = { glm::vec3(7.0f), glm::vec3(7.0f) };
    EXPECT_EQ(transform.getPositions(handles, 2, positions), 1);
    fixtures::expectNear(positions[0], glm::vec3(0));
    EXPECT_NE(handles[0], 0u);

    const glm::vec3 targets[] = { glm::vec3(4.0f), glm::vec3(5.0f) };
    EXPECT_EQ(transform.setPositions(handles, 2, targets), 1);
    fixtures::expectNear(fixtures::positionOf(placed), glm::vec3(5.0f));
    EXPECT_NE(handles[0], 0u);
  }

  // Run with --gtest_also_run_disabled_tests.
  TEST_F(ObjectHandlesTest, DISABLED_TimesTenThousandTransformReadsATick)
  {
    constexpr int objectCount = 1000;
    constexpr int callsPerTick = 10000;
    constexpr int ticks = 50;

    std::vector<uint64_t> handles;
    for (int i = 0; i < objectCount; ++i)
    {
      handles.push_back(acquire(fixtures::addObject(scene, "object")));
    }

    std::vector<glm::vec3> positions(objectCount);
    const auto report = [&](const char* label, const auto& tick) {
      const auto begin = std::chrono::steady_clock::now();
      for (int i = 0; i < ticks; ++i)
      {
        tick();
      }

      const std::chrono::duration<double, std::nano> elapsed = std::chrono::steady_clock::now() - begin;
      std::printf("%-14s %8.1f ns/read  %7.3f ms per %d reads\n", label,
                  elapsed.count() / (ticks * callsPerTick), elapsed.count() / (ticks * 1.0e6), callsPerTick);
    };

    report("getPosition", [&] {
      for (int i = 0; i < callsPerTick; ++i)
      {
        transform.getPosition(handles[i % objectCount], &positions[i % objectCount]);
      }
    });
    report("getPositions", [&] {
      for (int i = 0; i < callsPerTick / objectCount; ++i)
      {
        transform.getPositions(handles.data(), objectCount, positions.data());
      }
    });
  }
}
