#include <gtest/gtest.h>

#include "CollisionEventFeed.h"
#include "ScriptSystemTestFixtures.h"
#include "TestScene.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"

#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {
  using scriptSystemFixtures::ScriptSystemTest;

  std::shared_ptr<Object> addBox(const fixtures::Scene& scene, const glm::vec3& position, const bool dynamic)
  {
    auto object = fixtures::addObject(scene, "Box", position);
    fixtures::addBoxCollider(object)->setIsTrigger(true);
    if (dynamic)
    {
      fixtures::addRigidBody(object);
    }

    return object;
  }

  struct Visit {
    CollisionPair pair;
    CollisionEvent event;
  };

  bool involves(const Visit& visit, const std::shared_ptr<Object>& object)
  {
    return visit.pair.a == object->getUUID() || visit.pair.b == object->getUUID();
  }
}

TEST(CollisionEventFeed, ExitsTheChangedKindFirstThenEntersStaysAndTheOtherExits)
{
  const auto scene = fixtures::makeScene();
  const auto mover = addBox(scene, { 0, 0, 0 }, true);
  const auto turns = addBox(scene, { 1, 0, 0 }, false);
  const auto leaves = addBox(scene, { -1, 0, 0 }, false);
  const auto stays = addBox(scene, { 0, 1, 0 }, false);
  const auto arrives = addBox(scene, { 0, 30, 0 }, false);

  CollisionSystem collisions;
  collisions.fixedUpdate(*scene.objectManager, 0.02f);

  turns->getComponent<Collider>(ComponentType::collider)->setIsTrigger(false);
  mover->getComponent<Collider>(ComponentType::collider)->setIsTrigger(false);
  fixtures::transformOf(leaves)->setPosition({ -30, 0, 0 });
  fixtures::transformOf(arrives)->setPosition({ 0, 0, 1 });
  collisions.fixedUpdate(*scene.objectManager, 0.02f);

  std::vector<Visit> visits;
  forEachCollisionEvent(collisions, [&visits](const CollisionPair& pair, const CollisionEvent event)
  {
    visits.push_back({ pair, event });
  });

  ASSERT_EQ(visits.size(), 5u);
  EXPECT_TRUE(involves(visits[0], turns));
  EXPECT_EQ(visits[0].event, CollisionEvent::triggerExit);

  for (const size_t i : { size_t{ 1 }, size_t{ 2 } })
  {
    EXPECT_TRUE(involves(visits[i], turns) || involves(visits[i], arrives));
    EXPECT_EQ(visits[i].event,
              involves(visits[i], turns) ? CollisionEvent::enter : CollisionEvent::triggerEnter);
  }

  EXPECT_TRUE(involves(visits[3], stays));
  EXPECT_EQ(visits[3].event, CollisionEvent::triggerStay);
  EXPECT_TRUE(involves(visits[4], leaves));
  EXPECT_EQ(visits[4].event, CollisionEvent::triggerExit);
}

namespace scriptSystemFixtures {
  TEST_F(ScriptSystemTest, ContactsAreMeasuredAndDeliveredOnlyForScriptsThatReadThem)
  {
    // Each pair is a floor and a box resting on it, far from the others.
    const auto restingPair = [this](const float x, const std::vector<std::string>& floorClasses,
                                    const std::vector<std::string>& boxClasses, const bool trigger)
    {
      const auto floor = addScriptedObject("Floor", floorClasses);
      fixtures::transformOf(floor)->setPosition({ x, -1, 0 });
      fixtures::addBoxCollider(floor)->setIsTrigger(trigger);
      const auto box = addScriptedObject("Box", boxClasses);
      fixtures::transformOf(box)->setPosition({ x, 0.99f, 0 });
      fixtures::addBoxCollider(box);
      fixtures::addRigidBody(box);

      return CollisionPair::make(floor->getUUID(), box->getUUID());
    };

    const auto scripted = restingPair(0, { "Floor", "Idle" }, { "Box", "Idle" }, false);
    const auto triggered = restingPair(20, { "Trigger" }, {}, true);
    const auto unscripted = restingPair(40, {}, {}, false);
    scriptSystem.start(manager());

    // Read from either side, since the uuids decide which object is the pair's first.
    const std::vector<std::pair<std::string, std::set<TickNeed>>> readers{
      { "Floor", {} },
      { "Floor", { TickNeed::enterContact } },
      { "Floor", { TickNeed::stayContact } },
      { "Box", { TickNeed::enterContact } },
      { "Box", { TickNeed::stayContact } }
    };
    CollisionSystem collisions;
    for (const auto kind : { CollisionEvent::enter, CollisionEvent::stay })
    {
      collisions.fixedUpdate(manager(), 0.02f);
      for (const auto& [readerClass, needs] : readers)
      {
        state.needsByClass = { { "Floor", {} }, { "Box", {} }, { "Idle", {} } };
        state.needsByClass[readerClass] = needs;
        const auto need = kind == CollisionEvent::enter ? TickNeed::enterContact : TickNeed::stayContact;
        const bool wanted = needs.contains(need);

        const auto events = gatherCollisionEvents(collisions, scriptSystem);

        ASSERT_EQ(events.size(), 2u);
        for (const auto& [pair, event, contact] : events)
        {
          EXPECT_NE(pair, unscripted);
          if (pair == triggered)
          {
            EXPECT_FALSE(contact);
            continue;
          }

          EXPECT_EQ(pair, scripted);
          EXPECT_EQ(event, kind);
          ASSERT_EQ(contact.has_value(), wanted);

          state.calls.clear();
          state.contacts.clear();
          scriptSystem.dispatchCollisionEvent(manager(), pair.a, pair.b, event, contact ? &*contact : nullptr);

          ASSERT_EQ(state.contacts.size(), 4u);
          for (size_t i = 0; i < state.contacts.size(); ++i)
          {
            const bool reader = state.calls[i].find("|" + readerClass + "|") != std::string::npos;
            EXPECT_EQ(state.contacts[i].has_value(), reader && wanted) << state.calls[i];
          }
        }
      }
    }
  }

  TEST_F(ScriptSystemTest, CollisionContactReachesEachSideFacingItAndIsNullWhenThereIsNone)
  {
    const auto a = addScriptedObject("A", { "Mover" });
    const auto b = addScriptedObject("B", { "Spinner" });
    scriptSystem.start(manager());
    EXPECT_TRUE(scriptSystem.hasScripts(a->getUUID(), b->getUUID()));
    EXPECT_FALSE(scriptSystem.hasScripts(uuids::uuid{}, uuids::uuid{}));

    CollisionContact contact;
    contact.points = { { 1, 2, 3 } };
    contact.normal = { 0, 1, 0 };
    contact.impulse = { 0, 5, 0 };
    contact.relativeSpeed = 2.0f;

    scriptSystem.dispatchCollisionEvent(manager(), a->getUUID(), b->getUUID(), CollisionEvent::enter, &contact);
    scriptSystem.dispatchCollisionEvent(manager(), a->getUUID(), b->getUUID(), CollisionEvent::triggerExit);

    ASSERT_EQ(state.contacts.size(), 4u);
    ASSERT_TRUE(state.contacts[0] && state.contacts[1]);
    fixtures::expectNear(state.contacts[0]->normal, { 0, 1, 0 });
    fixtures::expectNear(state.contacts[0]->impulse, { 0, 5, 0 });
    fixtures::expectNear(state.contacts[1]->normal, { 0, -1, 0 });
    fixtures::expectNear(state.contacts[1]->impulse, { 0, -5, 0 });
    EXPECT_EQ(state.contacts[1]->points.size(), 1u);
    EXPECT_EQ(state.contacts[1]->relativeSpeed, 2.0f);
    EXPECT_FALSE(state.contacts[2]);
    EXPECT_FALSE(state.contacts[3]);
  }
}
