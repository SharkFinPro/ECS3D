#include <gtest/gtest.h>

#include "ScriptSystemTestFixtures.h"

#include "EditBroadcast.h"
#include "NewUuid.h"
#include "Replication.h"
#include "bindings/WorldBindings.h"
#include "objects/components/Animator.h"
#include "objects/components/Transform.h"
#include "scenes/SceneAsset.h"

#include <Protocol.h>
#include <StructuralChanges.h>
#include <Log.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <uuid.h>

namespace {
  using fixtures::addChildObject;
  using fixtures::addObject;
  using fixtures::expectNear;
  using fixtures::transformOf;
  using scriptSystemFixtures::ScriptSystemTest;

  std::string idOf(const std::shared_ptr<Object>& object)
  {
    return uuids::to_string(object->getUUID());
  }

  void describeTree(const std::vector<std::shared_ptr<Object>>& objects, std::string& out)
  {
    for (const auto& object : objects)
    {
      out += object->getName() + "(";
      describeTree(object->getChildren(), out);
      out += ")";
    }
  }

  std::string tree(const ObjectManager& manager)
  {
    std::string out;
    describeTree(manager.getObjects(), out);
    return out;
  }

  void apply(ObjectManager& view, const net::Message& message)
  {
    switch (message.getType())
    {
      case net::MessageType::sceneEdit:
        EXPECT_EQ(replication::applyReplayedEdit(view, message, nullptr, LogCategory::client),
                  replication::SceneEditResult::applied);
        break;
      case net::MessageType::objectSpawned:
        replication::applyObjectSpawned(view, message);
        break;
      case net::MessageType::editComponent:
        EXPECT_EQ(replication::applyComponentEdit(view, message), replication::ComponentEditResult::applied);
        break;
      case net::MessageType::objectDestroyed:
        replication::applyObjectDestroyed(view, message);
        break;
      case net::MessageType::objectComponentsChanged:
        replication::applyObjectComponentsChanged(view, message);
        break;
      default:
        ADD_FAILURE() << "unexpected message";
    }
  }

  class ScriptHierarchyTest : public ScriptSystemTest {
  protected:
    WorldBindings bindings = WorldBindingsProvider::getBindings();

    void SetUp() override
    {
      discardBuffers();
      BindingContext::setObjectManager(&manager());
    }

    void TearDown() override
    {
      discardBuffers();
      ScriptSystemTest::TearDown();
    }

    static void discardBuffers()
    {
      [[maybe_unused]] const auto moves = BindingContext::takeMoves();
      [[maybe_unused]] const auto spawned = BindingContext::takeSpawned();
      [[maybe_unused]] const auto destroyed = BindingContext::takeDestroyed();
      [[maybe_unused]] const auto changed = BindingContext::takeStructuralComponentChanges();
    }

    bool setParent(const std::shared_ptr<Object>& object, const std::shared_ptr<Object>& parent,
                   const bool keepWorld = true) const
    {
      return bindings.setParent(idOf(object).c_str(), parent ? idOf(parent).c_str() : "", keepWorld);
    }

    [[nodiscard]] std::shared_ptr<Object> spawn(const char* name) const
    {
      const auto id = uuids::uuid::from_string(std::string(bindings.spawnObject(name, 0, 0, 0)));
      return id ? manager().getObjectByUUID(*id) : nullptr;
    }

    // Stands in for the scene event handlers that run while a tick replicates.
    using Handler = std::function<void(const std::vector<uuids::uuid>& spawned)>;

    [[nodiscard]] std::vector<net::Message> replicate(const Handler& handler = {}) const
    {
      std::vector<net::Message> messages;
      const auto unannounced = replicateStructuralChanges(
        &manager(),
        &BindingContext::takeComponentEdits,
        &BindingContext::takeMoves,
        &BindingContext::takeSpawned,
        &BindingContext::takeDestroyed,
        &BindingContext::takeStructuralComponentChanges,
        [&messages](const net::Message& message) { messages.push_back(message); },
        [this, &handler](const std::vector<uuids::uuid>& spawned, const std::vector<uuids::uuid>&)
        {
          if (handler)
          {
            const ObjectManager::ScriptPassGuard guard(manager());
            handler(spawned);
          }
        });
      BindingContext::deferSpawnEvents(unannounced);

      return messages;
    }

    [[nodiscard]] fixtures::Scene replica() const
    {
      fixtures::Scene view = fixtures::makeScene();
      view.objectManager->restoreFromJSON(manager().serialize().at("objects"));
      view.objectManager->start();
      return view;
    }

    // The view applies the tick and ends with the server's tree and world positions.
    void expectViewFollows(const fixtures::Scene& view, const Handler& handler = {}) const
    {
      for (const auto& message : replicate(handler))
      {
        apply(*view.objectManager, message);
      }

      EXPECT_EQ(tree(*view.objectManager), tree(manager()));
      ASSERT_EQ(view.objectManager->getAllObjects().size(), manager().getAllObjects().size());

      for (const auto& object : manager().getAllObjects())
      {
        const auto copy = view.objectManager->getObjectByUUID(object->getUUID());
        ASSERT_NE(copy, nullptr) << object->getName();
        expectNear(object->getName().c_str(), transformOf(copy)->getPosition(), transformOf(object)->getPosition(),
                   1e-4f);
      }
    }

    [[nodiscard]] std::size_t rootCount(const std::shared_ptr<Object>& object) const
    {
      return static_cast<std::size_t>(std::ranges::count(manager().getObjects(), object));
    }
  };

  TEST_F(ScriptHierarchyTest, ReadsParentChildrenAndDescendants)
  {
    const auto root = addObject(scene, "Root");
    const auto first = addChildObject(scene, "First", root);
    const auto second = addChildObject(scene, "Second", root);
    const auto deepFirst = addChildObject(scene, "Muzzle", first);
    const auto direct = addChildObject(scene, "Muzzle", root);
    const auto deepOnly = addChildObject(scene, "Sight", second);

    EXPECT_EQ(std::string(bindings.getParent(idOf(first).c_str())), idOf(root));
    EXPECT_EQ(std::string(bindings.getParent(idOf(root).c_str())), "");
    EXPECT_EQ(std::string(bindings.getParent("nonsense")), "");

    EXPECT_EQ(std::string(bindings.getChildren(idOf(root).c_str())),
              idOf(first) + "," + idOf(second) + "," + idOf(direct));
    EXPECT_EQ(std::string(bindings.getChildren(idOf(deepOnly).c_str())), "");

    // A direct child wins over a grandchild found earlier in the walk.
    EXPECT_EQ(std::string(bindings.findChild(idOf(root).c_str(), "Muzzle")), idOf(direct));
    EXPECT_EQ(std::string(bindings.findChild(idOf(first).c_str(), "Muzzle")), idOf(deepFirst));
    EXPECT_EQ(std::string(bindings.findChild(idOf(root).c_str(), "Sight")), idOf(deepOnly));
    EXPECT_EQ(std::string(bindings.findChild(idOf(root).c_str(), "Root")), "");
  }

  TEST_F(ScriptHierarchyTest, RefusesAStoppedScene)
  {
    const auto a = addObject(scene, "A");
    const auto b = addObject(scene, "B");

    EXPECT_FALSE(setParent(a, b));
    EXPECT_EQ(a->getParent(), nullptr);

    manager().start();
    EXPECT_TRUE(setParent(a, b));
    EXPECT_EQ(a->getParent(), b);
  }

  TEST_F(ScriptHierarchyTest, RefusesUnknownObjectsAndLoops)
  {
    const auto a = addObject(scene, "A");
    const auto b = addChildObject(scene, "B", a);
    const auto c = addChildObject(scene, "C", b);
    const auto other = addObject(scene, "Other");
    manager().start();

    const auto unknown = uuids::to_string(newUuid());
    EXPECT_FALSE(bindings.setParent(unknown.c_str(), idOf(a).c_str(), true));
    EXPECT_FALSE(bindings.setParent(idOf(a).c_str(), unknown.c_str(), true));
    EXPECT_FALSE(bindings.setParent(idOf(b).c_str(), "nonsense", true));
    EXPECT_FALSE(setParent(a, a));
    EXPECT_FALSE(setParent(a, c));
    EXPECT_EQ(tree(manager()), "A(B(C()))Other()");
    EXPECT_TRUE(BindingContext::takeMoves().messages.empty());

    EXPECT_TRUE(setParent(other, c));
    EXPECT_EQ(tree(manager()), "A(B(C(Other())))");
  }

  TEST_F(ScriptHierarchyTest, RefusesObjectsBeingDestroyed)
  {
    const auto doomed = addObject(scene, "Doomed");
    const auto a = addObject(scene, "A");
    const auto b = addObject(scene, "B");
    manager().start();
    bindings.destroyObject(idOf(doomed).c_str(), false);

    EXPECT_FALSE(setParent(doomed, a));
    EXPECT_FALSE(setParent(a, doomed));
    EXPECT_EQ(a->getParent(), nullptr);
    EXPECT_TRUE(setParent(a, b));
  }

  TEST_F(ScriptHierarchyTest, RefusesATreeNestedTooDeep)
  {
    auto deepest = addObject(scene, "0");
    for (std::size_t depth = 1; depth < maxObjectDepth; ++depth)
    {
      deepest = addChildObject(scene, std::to_string(depth), deepest);
    }

    const auto pair = addObject(scene, "Pair");
    addChildObject(scene, "PairChild", pair);
    const auto leaf = addObject(scene, "Leaf");
    manager().start();

    EXPECT_FALSE(setParent(pair, deepest));
    EXPECT_EQ(pair->getParent(), nullptr);
    EXPECT_TRUE(setParent(leaf, deepest));
  }

  TEST_F(ScriptHierarchyTest, TheSameParentIsAcceptedAndChangesNothing)
  {
    const auto a = addObject(scene, "A");
    const auto first = addChildObject(scene, "First", a);
    addChildObject(scene, "Second", a);
    manager().start();

    EXPECT_TRUE(setParent(first, a));
    EXPECT_TRUE(setParent(a, nullptr));
    EXPECT_EQ(tree(manager()), "A(First()Second())");
    EXPECT_TRUE(BindingContext::takeMoves().messages.empty());
  }

  TEST_F(ScriptHierarchyTest, KeepsTheWorldTransformAcrossRotatedAndScaledParents)
  {
    const auto from = addObject(scene, "From", { 3.0f, 1.0f, -2.0f }, { 2.0f, 2.0f, 2.0f });
    const auto to = addObject(scene, "To", { -4.0f, 0.0f, 5.0f }, { 0.5f, 0.5f, 0.5f });
    transformOf(from)->setRotation({ 0.0f, 90.0f, 0.0f });
    transformOf(to)->setRotation({ 30.0f, 0.0f, 45.0f });
    const auto child = addChildObject(scene, "Child", from);
    transformOf(child)->setPosition({ 1.0f, 2.0f, 3.0f });
    transformOf(child)->setRotation({ 10.0f, 20.0f, 30.0f });
    manager().start();

    const auto transform = transformOf(child);
    const auto position = transform->getPosition();
    const auto scale = transform->getScale();
    const auto forward = transform->getOrientation() * glm::vec3(0, 0, 1);

    for (const auto& parent : { to, std::shared_ptr<Object>() })
    {
      ASSERT_TRUE(setParent(child, parent));
      expectNear("position", transform->getPosition(), position, 1e-4f);
      expectNear("scale", transform->getScale(), scale, 1e-4f);
      expectNear("forward", transform->getOrientation() * glm::vec3(0, 0, 1), forward, 1e-4f);
    }
  }

  TEST_F(ScriptHierarchyTest, KeepsTheLocalTransformWhenAsked)
  {
    const auto parent = addObject(scene, "Parent", { 10.0f, 0.0f, 0.0f });
    const auto child = addObject(scene, "Child", { 1.0f, 0.0f, 0.0f });
    manager().start();
    const auto view = replica();

    ASSERT_TRUE(setParent(child, parent, false));

    expectNear("local", transformOf(child)->getLocalPosition(), { 1.0f, 0.0f, 0.0f });
    expectNear("world", transformOf(child)->getPosition(), { 11.0f, 0.0f, 0.0f });
    expectViewFollows(view);
  }

  TEST_F(ScriptHierarchyTest, AViewBehindTheServerGetsTheServersLocalTransform)
  {
    const auto parent = addObject(scene, "Parent", { 10.0f, 0.0f, 0.0f });
    const auto child = addObject(scene, "Child");
    manager().start();
    const auto view = replica();

    // Moved in the same tick, so no state delta has told the view.
    transformOf(child)->setPosition({ 5.0f, 5.0f, 5.0f });
    ASSERT_TRUE(setParent(child, parent));

    expectViewFollows(view);
  }

  TEST_F(ScriptHierarchyTest, ReplaysEveryMoveInTheOrderMade)
  {
    const auto a = addObject(scene, "A");
    const auto b = addChildObject(scene, "B", a);
    manager().start();
    const auto view = replica();

    ASSERT_TRUE(setParent(b, nullptr));
    ASSERT_TRUE(setParent(a, b));
    ASSERT_TRUE(setParent(a, nullptr));
    ASSERT_TRUE(setParent(b, a));
    ASSERT_TRUE(setParent(a, nullptr));

    expectViewFollows(view);
  }

  TEST_F(ScriptHierarchyTest, MovingAnObjectOutBeforeItsParentIsDestroyedReachesTheView)
  {
    const auto doomed = addObject(scene, "Doomed", { 2.0f, 0.0f, 0.0f });
    const auto saved = addChildObject(scene, "Saved", doomed);
    const auto keeper = addObject(scene, "Keeper");
    manager().start();
    const auto view = replica();

    ASSERT_TRUE(setParent(saved, keeper));
    bindings.destroyObject(idOf(doomed).c_str(), false);

    expectViewFollows(view);
    EXPECT_EQ(tree(manager()), "Keeper(Saved())");
  }

  TEST_F(ScriptHierarchyTest, AnObjectSpawnedAndGivenAParentInOnePassHasOneMembership)
  {
    const auto parent = addObject(scene, "Parent");
    manager().start();
    const auto view = replica();

    std::shared_ptr<Object> child;
    {
      const ObjectManager::ScriptPassGuard guard(manager());
      child = spawn("Child");
      ASSERT_NE(child, nullptr);
      ASSERT_TRUE(setParent(child, parent));
    }

    expectViewFollows(view);
    EXPECT_EQ(rootCount(child), 0u);
    EXPECT_EQ(parent->getChildren().size(), 1u);
    EXPECT_EQ(std::ranges::count(manager().getAllObjects(), child), 1);
  }

  TEST_F(ScriptHierarchyTest, ASpawnedAnimatorIsPackedStartedHoweverItIsSent)
  {
    const auto parent = addObject(scene, "Parent");
    const auto mover = addObject(scene, "Mover");
    manager().start();
    const auto view = replica();
    const auto clip = newUuid();
    BindingContext::setTick(7);

    std::vector<std::shared_ptr<Object>> spawned;
    const auto spawnAnimated = [&](const char* name)
    {
      spawned.push_back(spawn(name));
      const auto animator = std::make_shared<Animator>();
      animator->setClip(clip);
      spawned.back()->addComponent(animator);
    };
    {
      const ObjectManager::ScriptPassGuard guard(manager());
      // Sealed by its own move, sealed by another object's move, and taken at the flush.
      spawnAnimated("Moved");
      ASSERT_TRUE(setParent(spawned.back(), parent));
      spawnAnimated("Beside");
      ASSERT_TRUE(setParent(mover, parent));
      spawnAnimated("Still");
    }

    for (const auto& message : replicate())
    {
      if (message.getType() == net::MessageType::objectSpawned)
      {
        replication::applyObjectSpawned(*view.objectManager, message);
      }
    }

    for (const auto& object : spawned)
    {
      const auto copy = view.objectManager->getObjectByUUID(object->getUUID());
      ASSERT_NE(copy, nullptr) << object->getName();
      const auto state = copy->getComponent<Animator>(ComponentType::animator)->getState();
      EXPECT_EQ(state.clip, clip) << object->getName();
      EXPECT_EQ(state.startTick, 7u) << object->getName();
    }
  }

  TEST_F(ScriptHierarchyTest, ASpawnMovedBackToTheRootBeforeTheFlushIsListedOnce)
  {
    const auto parent = addObject(scene, "Parent");
    manager().start();
    const auto view = replica();

    std::shared_ptr<Object> child;
    std::shared_ptr<Object> later;
    {
      const ObjectManager::ScriptPassGuard guard(manager());
      child = spawn("Child");
      later = spawn("Later");
      ASSERT_TRUE(setParent(child, parent));
      ASSERT_TRUE(setParent(child, nullptr));
    }

    expectViewFollows(view);
    EXPECT_EQ(rootCount(child), 1u);
    EXPECT_EQ(rootCount(later), 1u);
  }

  TEST_F(ScriptHierarchyTest, ExistingObjectsAndSpawnsMovedUnderEachOtherReachTheViewOnce)
  {
    const auto held = addObject(scene, "Held", { 1.0f, 2.0f, 3.0f });
    manager().start();
    const auto view = replica();

    {
      const ObjectManager::ScriptPassGuard guard(manager());
      const auto hand = spawn("Hand");
      const auto arm = spawn("Arm");
      ASSERT_TRUE(setParent(held, hand));
      ASSERT_TRUE(setParent(hand, arm));
      ASSERT_NE(spawn("Afterwards"), nullptr);
    }

    expectViewFollows(view);
    EXPECT_EQ(tree(manager()), "Arm(Hand(Held()))Afterwards()");
  }

  TEST_F(ScriptHierarchyTest, AHandlerMovingAnObjectIntoAChangedObjectCreatesNoSecondCopy)
  {
    const auto changed = addObject(scene, "Changed");
    const auto moved = addObject(scene, "Moved");
    manager().start();
    const auto view = replica();

    BindingContext::recordStructuralComponentChange(changed->getUUID());
    ASSERT_NE(spawn("Trigger"), nullptr);

    expectViewFollows(view, [&](const std::vector<uuids::uuid>& spawned)
    {
      if (!spawned.empty())
      {
        EXPECT_TRUE(setParent(moved, changed));
      }
    });
    EXPECT_EQ(tree(manager()), "Changed(Moved())Trigger()");
  }

  TEST_F(ScriptHierarchyTest, AHandlerMovingAChildOutOfAChangedObjectKeepsIt)
  {
    const auto changed = addObject(scene, "Changed");
    const auto child = addChildObject(scene, "Child", changed);
    manager().start();
    const auto view = replica();

    BindingContext::recordStructuralComponentChange(changed->getUUID());
    ASSERT_NE(spawn("Trigger"), nullptr);

    expectViewFollows(view, [&](const std::vector<uuids::uuid>& spawned)
    {
      if (!spawned.empty())
      {
        EXPECT_TRUE(setParent(child, nullptr));
      }
    });
    EXPECT_EQ(tree(manager()), "Changed()Trigger()Child()");
  }

  TEST_F(ScriptHierarchyTest, AHandlerSpawningAndMovingReportsEachSpawnOnce)
  {
    const auto changed = addObject(scene, "Changed");
    manager().start();
    const auto view = replica();

    BindingContext::recordStructuralComponentChange(changed->getUUID());
    const auto trigger = spawn("Trigger");
    ASSERT_NE(trigger, nullptr);

    std::vector<uuids::uuid> reported;
    std::shared_ptr<Object> added;
    const Handler handler = [&](const std::vector<uuids::uuid>& spawned)
    {
      reported.insert(reported.end(), spawned.begin(), spawned.end());
      if (!added && !spawned.empty())
      {
        added = spawn("Added");
        EXPECT_TRUE(setParent(added, changed));
      }
    };
    expectViewFollows(view, handler);
    expectViewFollows(view, handler);

    ASSERT_NE(added, nullptr);
    EXPECT_EQ(reported, (std::vector<uuids::uuid>{ trigger->getUUID(), added->getUUID() }));
    EXPECT_EQ(tree(manager()), "Changed(Added())Trigger()");
  }

  TEST_F(ScriptHierarchyTest, HandlersThatKeepMovingStopAtTheBoundAndLoseNothing)
  {
    const auto changed = addObject(scene, "Changed");
    manager().start();
    const auto view = replica();

    BindingContext::recordStructuralComponentChange(changed->getUUID());
    const auto trigger = spawn("Trigger");
    ASSERT_NE(trigger, nullptr);

    std::vector<uuids::uuid> expected{ trigger->getUUID() };
    std::vector<uuids::uuid> reported;
    int moving = 0;
    bool keepMoving = true;
    const Handler handler = [&](const std::vector<uuids::uuid>& spawned)
    {
      reported.insert(reported.end(), spawned.begin(), spawned.end());
      if (keepMoving && !spawned.empty())
      {
        const auto added = spawn("Added");
        ASSERT_NE(added, nullptr);
        expected.push_back(added->getUUID());
        EXPECT_TRUE(setParent(added, changed));
        ++moving;
      }
    };

    // Every move is sent in this call, so the view matches, but the last spawn is not yet reported.
    expectViewFollows(view, handler);
    EXPECT_EQ(moving, maxStructuralHandlerRounds);
    EXPECT_EQ(reported.size(), expected.size() - 1);
    EXPECT_TRUE(BindingContext::takeStructuralComponentChanges().empty());

    keepMoving = false;
    expectViewFollows(view, handler);
    expectViewFollows(view, handler);
    EXPECT_EQ(reported, expected);
  }

  TEST_F(ScriptHierarchyTest, ALaterJoinerGetsTheNewTree)
  {
    const auto parent = addObject(scene, "Parent");
    const auto child = addObject(scene, "Child");
    manager().start();
    ASSERT_TRUE(setParent(child, parent));
    [[maybe_unused]] const auto messages = replicate();

    net::Message snapshot(net::MessageType::snapshot);
    manager().pack(snapshot);
    const auto joiner = fixtures::makeScene();
    net::MessageReader reader(snapshot);
    joiner.objectManager->unpack(reader);

    EXPECT_EQ(tree(*joiner.objectManager), "Parent(Child())");
  }

  TEST_F(ScriptHierarchyTest, StoppingTheSceneRestoresTheAuthoredTree)
  {
    SceneAsset asset(newUuid(), "Play", scene.componentRegistry);
    const auto objects = asset.getObjectManager();
    const auto parent = std::make_shared<Object>("Parent");
    const auto child = std::make_shared<Object>("Child");
    objects->addObject(parent);
    objects->addObject(child);
    BindingContext::setObjectManager(objects.get());

    asset.start();
    ASSERT_TRUE(setParent(child, parent));
    ASSERT_EQ(tree(*objects), "Parent(Child())");

    asset.stop();
    EXPECT_EQ(tree(*objects), "Parent()Child()");
  }
}
