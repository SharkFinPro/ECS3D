#include <gtest/gtest.h>

#include "ObjectManagerFixtures.h"
#include "WireTruncation.h"

#include <NewUuid.h>
#include <Protocol.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <iostream>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
  using namespace objectManagerFixtures;

  // The brute-force answer the index has to match: the list in order, then the pending additions.
  template<typename Predicate>
  std::shared_ptr<Object> scan(const ObjectManager& manager, const Predicate& matches)
  {
    for (const auto* list : { &manager.getAllObjects(), &manager.getPendingAdditions() })
    {
      for (const auto& object : *list)
      {
        if (matches(*object))
        {
          return object;
        }
      }
    }

    return nullptr;
  }

  std::shared_ptr<Object> scanUUID(const ObjectManager& manager, const uuids::uuid& uuid)
  {
    return scan(manager, [&uuid](const Object& object) { return object.getUUID() == uuid; });
  }

  std::shared_ptr<Object> scanName(const ObjectManager& manager, const std::string& name)
  {
    return scan(manager, [&name](const Object& object) { return object.getName() == name; });
  }

  std::shared_ptr<Object> add(const Scene& scene, const std::string& name, const uuids::uuid& uuid = {})
  {
    auto object = std::make_shared<Object>(name, uuid);
    scene.objectManager->addObject(object);
    return object;
  }

  // A live object takes another's uuid and name, as a payload written over it does.
  void unpackOver(Object& target, const Object& source)
  {
    net::Message message;
    source.pack(message);
    net::MessageReader reader(message);
    target.unpack(reader);
  }
}

TEST(ObjectManagerLookup, ADuplicateKeyResolvesToTheFirstInListOrderAndRemovalExposesTheNext)
{
  const auto scene = makeScene();
  const auto first = add(scene, "Twin", unknownUUID());
  const auto second = add(scene, "Twin", unknownUUID());

  EXPECT_EQ(scene.objectManager->findObjectByName("Twin"), first);
  EXPECT_EQ(scene.objectManager->getObjectByUUID(unknownUUID()), first);

  scene.objectManager->removeSubtree(first);

  EXPECT_EQ(scene.objectManager->findObjectByName("Twin"), second);
  EXPECT_EQ(scene.objectManager->getObjectByUUID(unknownUUID()), second);

  scene.objectManager->removeObject(second);
  EXPECT_EQ(scene.objectManager->findObjectByName("Twin"), second);
  scene.objectManager->deleteObjectsMarkedForDeletion();

  EXPECT_EQ(scene.objectManager->findObjectByName("Twin"), nullptr);
  EXPECT_EQ(scene.objectManager->getObjectByUUID(unknownUUID()), nullptr);
}

TEST(ObjectManagerLookup, APendingAdditionIsFoundButLosesToAnObjectInTheList)
{
  const auto scene = makeScene();
  std::shared_ptr<Object> pending;
  std::shared_ptr<Object> restored;

  {
    const ObjectManager::ScriptPassGuard guard(*scene.objectManager);
    pending = add(scene, "Twin");
    EXPECT_EQ(scene.objectManager->findObjectByName("Twin"), pending);
    EXPECT_EQ(scene.objectManager->getObjectByUUID(pending->getUUID()), pending);

    // restoreSubtree appends to the list even mid pass.
    restored = scene.objectManager->restoreSubtree(Object("Twin", unknownUUID()).serialize(), nullptr, 0);
    EXPECT_EQ(scene.objectManager->findObjectByName("Twin"), restored);
  }

  scene.objectManager->flushPendingAdditions();
  EXPECT_EQ(scene.objectManager->findObjectByName("Twin"), restored);

  scene.objectManager->removeSubtree(restored);
  EXPECT_EQ(scene.objectManager->findObjectByName("Twin"), pending);
}

TEST(ObjectManagerLookup, AnObjectSpawnedAndDestroyedInOnePassLeavesBothLookups)
{
  const auto scene = makeScene();
  const auto kept = add(scene, "Kept");
  std::shared_ptr<Object> spawned;

  {
    const ObjectManager::ScriptPassGuard guard(*scene.objectManager);
    spawned = add(scene, "Spawned");
    scene.objectManager->removeObject(spawned);
  }

  scene.objectManager->flushPendingAdditions();
  scene.objectManager->deleteObjectsMarkedForDeletion();

  EXPECT_EQ(scene.objectManager->findObjectByName("Spawned"), nullptr);
  EXPECT_EQ(scene.objectManager->getObjectByUUID(spawned->getUUID()), nullptr);
  EXPECT_EQ(scene.objectManager->findObjectByName("Kept"), kept);
}

TEST(ObjectManagerLookup, RenameAndAUuidAssignedAfterRegistrationMoveTheKeys)
{
  const auto scene = makeScene();
  const auto first = add(scene, "A");
  const auto second = add(scene, "B");
  const auto oldUUID = second->getUUID();

  second->setName("A");
  EXPECT_EQ(scene.objectManager->findObjectByName("A"), first);
  EXPECT_EQ(scene.objectManager->findObjectByName("B"), nullptr);

  first->setName("");
  EXPECT_EQ(scene.objectManager->findObjectByName("A"), second);
  EXPECT_EQ(scene.objectManager->findObjectByName(""), first);

  unpackOver(*second, Object("C", unknownUUID()));
  EXPECT_EQ(scene.objectManager->getObjectByUUID(unknownUUID()), second);
  EXPECT_EQ(scene.objectManager->getObjectByUUID(oldUUID), nullptr);
  EXPECT_EQ(scene.objectManager->findObjectByName("C"), second);
}

TEST(ObjectManagerLookup, RenamingARemovedObjectDoesNotBringItBack)
{
  auto scene = makeScene();
  const auto removed = add(scene, "Removed");
  const auto outlives = add(scene, "Outlives");

  scene.objectManager->removeSubtree(removed);
  removed->setName("Back");
  EXPECT_EQ(scene.objectManager->findObjectByName("Back"), nullptr);
  EXPECT_EQ(scene.objectManager->findObjectByName("Outlives"), outlives);

  // Neither has a manager to reach once it is gone.
  scene.objectManager.reset();
  removed->setName("Later");
  outlives->setName("Later");
  EXPECT_EQ(outlives->getName(), "Later");
}

TEST(ObjectManagerLookup, UnpackingASnapshotReplacesWhatTheLookupsHold)
{
  const auto source = makeScene();
  const auto parent = add(source, "Parent");
  const auto child = std::make_shared<Object>("Child");
  child->setParent(parent);
  source.objectManager->addObject(child);

  const auto target = makeScene();
  const auto stale = add(target, "Stale");

  net::Message message;
  source.objectManager->pack(message);
  net::MessageReader reader(message);
  target.objectManager->unpack(reader);

  EXPECT_EQ(target.objectManager->findObjectByName("Stale"), nullptr);
  EXPECT_EQ(target.objectManager->getObjectByUUID(stale->getUUID()), nullptr);

  for (const auto& original : { parent, child })
  {
    const auto copy = target.objectManager->getObjectByUUID(original->getUUID());
    ASSERT_NE(copy, nullptr);
    EXPECT_EQ(target.objectManager->findObjectByName(original->getName()), copy);
  }
}

TEST(ObjectManagerLookup, RestoreScratchCopyAndDuplicateIndexTheirOwnObjects)
{
  const auto scene = makeScene();
  const auto original = add(scene, "Original");
  const auto saved = scene.objectManager->serialize();

  scene.objectManager->duplicateObject(original);
  const auto duplicate = scene.objectManager->findObjectByName("Original - Copy");
  ASSERT_NE(duplicate, nullptr);
  EXPECT_EQ(scene.objectManager->getObjectByUUID(duplicate->getUUID()), duplicate);

  const auto scratch = makeScratchCopy(*scene.objectManager);
  const auto copied = scratch->getObjectByUUID(original->getUUID());
  ASSERT_NE(copied, nullptr);
  EXPECT_NE(copied, original);
  copied->setName("Scratch");
  EXPECT_EQ(scratch->findObjectByName("Scratch"), copied);
  EXPECT_EQ(scene.objectManager->findObjectByName("Scratch"), nullptr);

  scene.objectManager->restoreFromJSON(saved.at("objects"));
  EXPECT_EQ(scene.objectManager->findObjectByName("Original - Copy"), nullptr);
  const auto restored = scene.objectManager->getObjectByUUID(original->getUUID());
  ASSERT_NE(restored, nullptr);
  EXPECT_NE(restored, original);
  EXPECT_EQ(scene.objectManager->findObjectByName("Original"), restored);
}

namespace {
  void expectMatchesScan(const ObjectManager& manager, const std::vector<std::shared_ptr<Object>>& keys)
  {
    for (const auto& key : keys)
    {
      EXPECT_EQ(manager.findObjectByName(key->getName()), scanName(manager, key->getName())) << key->getName();
      EXPECT_EQ(manager.getObjectByUUID(key->getUUID()), scanUUID(manager, key->getUUID())) << key->getName();
    }
  }

  // Root, child and grandchild, each the parent of the next.
  std::vector<std::shared_ptr<Object>> makeChain()
  {
    std::vector<std::shared_ptr<Object>> chain;
    for (const auto* name : { "Root", "Child", "Grandchild" })
    {
      chain.push_back(std::make_shared<Object>(name, newUuid()));
    }

    chain[0]->addChild(chain[1]);
    chain[1]->addChild(chain[2]);
    return chain;
  }

  // The chain's save shape, its grandchild naming a component no build knows.
  nlohmann::json badBody(const std::vector<std::shared_ptr<Object>>& chain)
  {
    auto body = chain[0]->serialize();
    body["children"][0]["children"][0]["components"][0]["type"] = "Unknown";
    return body;
  }

  void expectFailedBuildsLeaveTheLookupsRight(const bool inPass)
  {
    const auto scene = makeScene();
    auto& manager = *scene.objectManager;
    const auto chain = makeChain();
    const auto existing = add(scene, "Child");

    std::unique_ptr<ObjectManager::ScriptPassGuard> pass;
    if (inPass)
    {
      pass = std::make_unique<ObjectManager::ScriptPassGuard>(manager);
    }

    auto keys = chain;
    keys.push_back(existing);

    EXPECT_THROW((void)manager.restoreSubtree(badBody(chain), nullptr, 0), std::runtime_error);
    expectMatchesScan(manager, keys);
    EXPECT_THROW((void)manager.instantiate(badBody(chain)), std::runtime_error);
    expectMatchesScan(manager, keys);

    pass.reset();
    manager.flushPendingAdditions();
    expectMatchesScan(manager, keys);
    EXPECT_EQ(manager.findObjectByName("Root"), nullptr);
    EXPECT_EQ(manager.findObjectByName("Child"), existing);
  }

  // Random membership and key changes over a few names and uuids, so that both repeat often.
  class RandomEdits {
  public:
    void step()
    {
      auto& manager = *m_scene.objectManager;

      if (manager.getAllObjects().size() + manager.getPendingAdditions().size() > 40)
      {
        manager.removeSubtree(pick());
        return;
      }

      // One slot per value of the draw; spawn holds three, so that the scene fills up.
      static constexpr std::array<void (RandomEdits::*)(), 12> operations{
        &RandomEdits::spawn,
        &RandomEdits::spawn,
        &RandomEdits::rename,
        &RandomEdits::overwrite,
        &RandomEdits::togglePass,
        &RandomEdits::flushAndDelete,
        &RandomEdits::removePickedObject,
        &RandomEdits::removePickedSubtree,
        &RandomEdits::duplicatePicked,
        &RandomEdits::restoreCopy,
        &RandomEdits::reloadOccasionally,
        &RandomEdits::spawn
      };

      (this->*operations[below(operations.size())])();
    }

    void expectMatchesScan() const
    {
      const auto& manager = *m_scene.objectManager;

      for (const auto& name : m_names)
      {
        EXPECT_EQ(manager.findObjectByName(name), scanName(manager, name));
        EXPECT_EQ(manager.findObjectByName(name + " - Copy"), scanName(manager, name + " - Copy"));
      }

      for (const auto& uuid : m_uuids)
      {
        EXPECT_EQ(manager.getObjectByUUID(uuid), scanUUID(manager, uuid));
      }

      for (const auto* list : { &manager.getAllObjects(), &manager.getPendingAdditions() })
      {
        for (const auto& object : *list)
        {
          EXPECT_EQ(manager.getObjectByUUID(object->getUUID()), scanUUID(manager, object->getUUID()));
        }
      }
    }

  private:
    Scene m_scene = makeScene();
    std::mt19937 m_random{ 20260101u };
    std::unique_ptr<ObjectManager::ScriptPassGuard> m_pass;
    const std::vector<std::string> m_names{ "", "Object", "A", "B", "C" };
    const std::vector<uuids::uuid> m_uuids{ unknownUUID(), newUuid(), newUuid(), newUuid() };

    std::size_t below(const std::size_t count) { return m_random() % count; }

    std::shared_ptr<Object> pick()
    {
      std::vector<std::shared_ptr<Object>> objects = m_scene.objectManager->getAllObjects();
      const auto& pending = m_scene.objectManager->getPendingAdditions();
      objects.insert(objects.end(), pending.begin(), pending.end());

      return objects.empty() ? nullptr : objects[below(objects.size())];
    }

    template<typename Edit>
    void withPicked(const Edit& edit)
    {
      if (const auto object = pick())
      {
        edit(*m_scene.objectManager, object);
      }
    }

    void removePickedObject()
    {
      withPicked([](ObjectManager& manager, const auto& object) { manager.removeObject(object); });
    }

    void removePickedSubtree()
    {
      withPicked([](ObjectManager& manager, const auto& object) { manager.removeSubtree(object); });
    }

    void duplicatePicked()
    {
      withPicked([](ObjectManager& manager, const auto& object) { manager.duplicateObject(object); });
    }

    void reloadOccasionally()
    {
      if (below(10) == 0)
      {
        reload();
      }
    }

    std::shared_ptr<Object> detached()
    {
      const auto uuid = below(2) == 0 ? m_uuids[below(m_uuids.size())] : uuids::uuid{};
      return std::make_shared<Object>(m_names[below(m_names.size())], uuid);
    }

    void spawn()
    {
      const auto object = detached();
      if (below(3) == 0)
      {
        object->setParent(pick());
      }

      m_scene.objectManager->addObject(object);
    }

    void rename()
    {
      if (const auto object = pick())
      {
        object->setName(m_names[below(m_names.size())]);
      }
    }

    void overwrite()
    {
      if (const auto object = pick())
      {
        const auto source = detached();
        if (source->getUUID().is_nil())
        {
          unpackOver(*object, Object("B", newUuid()));
        }
        else
        {
          unpackOver(*object, *source);
        }
      }
    }

    void togglePass()
    {
      if (m_pass)
      {
        m_pass.reset();
      }
      else
      {
        m_pass = std::make_unique<ObjectManager::ScriptPassGuard>(*m_scene.objectManager);
      }
    }

    void flushAndDelete()
    {
      m_scene.objectManager->flushPendingAdditions();
      m_scene.objectManager->deleteObjectsMarkedForDeletion();
    }

    void restoreCopy()
    {
      if (const auto object = pick())
      {
        const auto index = below(4);
        (void)m_scene.objectManager->restoreSubtree(object->serialize(), nullptr, index);
      }
    }

    // Round trips the whole tree through the save shape or the wire.
    void reload()
    {
      auto& manager = *m_scene.objectManager;

      if (below(2) == 0)
      {
        const auto saved = manager.serialize();
        manager.restoreFromJSON(saved.at("objects"));
        return;
      }

      net::Message message;
      manager.pack(message);
      net::MessageReader reader(message);
      try
      {
        manager.unpack(reader);
      }
      catch (const std::runtime_error&)
      {
        // Repeated sibling uuids are refused part way; the lookups still have to match what was left.
      }
    }
  };
}

TEST(ObjectManagerLookup, RandomOperationsAlwaysAgreeWithAScan)
{
  RandomEdits edits;

  for (int i = 0; i < 3000 && !HasFailure(); ++i)
  {
    SCOPED_TRACE("step " + std::to_string(i));
    edits.step();
    edits.expectMatchesScan();
  }
}

TEST(ObjectManagerLookup, AFailedRestoreOrInstantiateLeavesNothingBehind)
{
  expectFailedBuildsLeaveTheLookupsRight(false);
}

TEST(ObjectManagerLookup, AFailedRestoreOrInstantiateInAScriptPassLeavesNothingBehind)
{
  expectFailedBuildsLeaveTheLookupsRight(true);
}

TEST(ObjectManagerLookup, ATruncatedUnpackLeavesTheLookupsMatchingWhatWasRead)
{
  const auto source = makeScene();
  const auto chain = makeChain();
  (void)source.objectManager->restoreSubtree(chain[0]->serialize(), nullptr, 0);
  (void)add(source, "Sibling");

  net::Message message;
  source.objectManager->pack(message);

  wiretest::forEachProperPrefix(message, [&chain](const net::Message& prefix, std::size_t)
  {
    const auto target = makeScene();
    auto keys = chain;
    keys.push_back(add(target, "Stale"));

    net::MessageReader reader(prefix);
    EXPECT_ANY_THROW(target.objectManager->unpack(reader));

    const auto& objects = target.objectManager->getAllObjects();
    keys.insert(keys.end(), objects.begin(), objects.end());
    expectMatchesScan(*target.objectManager, keys);
  });
}

namespace {
  // Nanoseconds per call, over targets spread across the list.
  template<typename Lookup>
  double timeLookups(const std::vector<std::shared_ptr<Object>>& objects, const int calls, const Lookup& lookup)
  {
    std::vector<std::shared_ptr<Object>> targets;
    for (std::size_t i = 0; i < 64; ++i)
    {
      targets.push_back(objects[(i * 2654435761u) % objects.size()]);
    }

    int hits = 0;
    const auto start = std::chrono::steady_clock::now();

    for (int i = 0; i < calls; ++i)
    {
      hits += lookup(*targets[i % targets.size()]) ? 1 : 0;
    }

    const std::chrono::duration<double, std::nano> elapsed = std::chrono::steady_clock::now() - start;
    EXPECT_EQ(hits, calls);

    return elapsed.count() / calls;
  }
}

// Run by hand: --gtest_also_run_disabled_tests --gtest_filter=ObjectManagerLookup.*
TEST(ObjectManagerLookup, DISABLED_LookupCost)
{
  for (const int count : { 100, 5000, 100000 })
  {
    const auto scene = makeScene();
    for (int i = 0; i < count; ++i)
    {
      add(scene, "Object " + std::to_string(i));
    }

    const auto& manager = *scene.objectManager;
    const auto& objects = manager.getAllObjects();
    const int scanCalls = 10'000'000 / count;
    constexpr int indexCalls = 1'000'000;

    const double uuidScan = timeLookups(objects, scanCalls, [&manager](const Object& target)
      { return scanUUID(manager, target.getUUID()) != nullptr; });
    const double uuidIndex = timeLookups(objects, indexCalls, [&manager](const Object& target)
      { return manager.getObjectByUUID(target.getUUID()) != nullptr; });
    const double nameScan = timeLookups(objects, scanCalls, [&manager](const Object& target)
      { return scanName(manager, target.getName()) != nullptr; });
    const double nameIndex = timeLookups(objects, indexCalls, [&manager](const Object& target)
      { return manager.findObjectByName(target.getName()) != nullptr; });

    std::cout << count << " objects, ns/lookup: uuid scan " << uuidScan << ", uuid index " << uuidIndex
              << ", name scan " << nameScan << ", name index " << nameIndex << '\n';
  }
}
