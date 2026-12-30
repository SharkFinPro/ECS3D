#include "TestScene.h"

#include "ComponentRegistry.h"
#include "Replication.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"

#include <RenderSceneCache.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <vector>

namespace {
  void expectSame(const RenderComponents& found, const RenderComponents& expected)
  {
    EXPECT_EQ(found.transform, expected.transform);
    EXPECT_EQ(found.modelRenderer, expected.modelRenderer);
    EXPECT_EQ(found.lightRenderer, expected.lightRenderer);
    EXPECT_EQ(found.particleEmitter, expected.particleEmitter);
    EXPECT_EQ(found.environment, expected.environment);
    EXPECT_EQ(found.postProcessing, expected.postProcessing);
    EXPECT_EQ(found.box, expected.box);
    EXPECT_EQ(found.sphere, expected.sphere);
    EXPECT_EQ(found.capsule, expected.capsule);
    EXPECT_EQ(found.cylinder, expected.cylinder);
    EXPECT_EQ(found.convexMesh, expected.convexMesh);
    EXPECT_EQ(found.terrain, expected.terrain);
    EXPECT_EQ(found.previewedTransform, expected.previewedTransform);
  }

  class RenderSceneCacheTest : public testing::Test {
  protected:
    void SetUp() override
    {
      m_first = fixtures::addObject(m_scene, "First");
      m_parent = fixtures::addObject(m_scene, "Parent");
      m_child = fixtures::addChildObject(m_scene, "Child", m_parent);
      m_last = fixtures::addObject(m_scene, "Last");

      add(m_parent, "LightRenderer");
      add(m_child, "ModelRenderer");
      add(m_child, "ParticleEmitter");
      add(m_child, "Environment");
      add(m_last, "Terrain");
      add(m_last, "LightRenderer");
      add(m_last, "Environment");
    }

    std::shared_ptr<Component> add(const std::shared_ptr<Object>& object, const std::string& type) const
    {
      auto component = m_scene.componentRegistry->create(type);
      object->addComponent(component);
      return component;
    }

    [[nodiscard]] ObjectManager& manager() const { return *m_scene.objectManager; }

    // Refreshes, checks every entry and list against the scene, and returns whether that rebuilt the cache.
    bool refreshAndCheck()
    {
      const auto before = m_cache.rebuildCount();
      m_cache.refresh(manager());

      const auto& objects = manager().getAllObjects();
      EXPECT_EQ(m_cache.entries().size(), objects.size());

      std::vector<uint32_t> lights;
      std::vector<uint32_t> emitters;
      std::vector<uint32_t> terrains;
      const RenderSceneCache::Entry* environment = nullptr;

      for (std::size_t i = 0; i < std::min(objects.size(), m_cache.entries().size()); ++i)
      {
        const auto& entry = m_cache.entries()[i];
        const auto expected = gatherRenderComponents(*objects[i]);
        const auto index = static_cast<uint32_t>(i);

        EXPECT_EQ(entry.object, objects[i].get());
        expectSame(entry.components, expected);

        if (expected.lightRenderer) { lights.push_back(index); }
        if (expected.particleEmitter) { emitters.push_back(index); }
        if (expected.terrain) { terrains.push_back(index); }
        if (expected.environment && !environment) { environment = &entry; }
      }

      EXPECT_EQ(m_cache.lights(), lights);
      EXPECT_EQ(m_cache.particleEmitters(), emitters);
      EXPECT_EQ(m_cache.terrains(), terrains);
      EXPECT_EQ(m_cache.firstEnvironment(), environment);

      return m_cache.rebuildCount() != before;
    }

    fixtures::Scene m_scene = fixtures::makeScene();
    std::shared_ptr<Object> m_first;
    std::shared_ptr<Object> m_parent;
    std::shared_ptr<Object> m_child;
    std::shared_ptr<Object> m_last;
    RenderSceneCache m_cache;
  };
}

TEST_F(RenderSceneCacheTest, ARefreshWithNothingChangedKeepsTheEntries)
{
  EXPECT_TRUE(refreshAndCheck());
  EXPECT_FALSE(refreshAndCheck());

  fixtures::transformOf(m_first)->setPosition({ 1.0f, 2.0f, 3.0f });

  EXPECT_FALSE(refreshAndCheck());
  EXPECT_EQ(m_cache.rebuildCount(), 1u);
}

TEST_F(RenderSceneCacheTest, ComponentsAddedAndRemovedAreSeen)
{
  refreshAndCheck();

  for (const auto* type : { "ModelRenderer", "LightRenderer", "ParticleEmitter", "Environment", "Box", "Terrain" })
  {
    SCOPED_TRACE(type);

    const auto component = add(m_first, type);
    EXPECT_TRUE(refreshAndCheck());

    m_first->removeComponent(component);
    EXPECT_TRUE(refreshAndCheck());
  }

  m_first->removeComponent(fixtures::transformOf(m_first));
  EXPECT_TRUE(refreshAndCheck());
}

TEST_F(RenderSceneCacheTest, ObjectsAddedMovedAndRemovedAreSeen)
{
  refreshAndCheck();

  const auto added = fixtures::addObject(m_scene, "Added");
  EXPECT_TRUE(refreshAndCheck());

  manager().moveObject(added, m_parent, false);
  EXPECT_TRUE(refreshAndCheck());

  manager().removeObject(m_first);
  manager().deleteObjectsMarkedForDeletion();
  EXPECT_TRUE(refreshAndCheck());

  const auto body = m_parent->serialize();
  manager().removeSubtree(m_parent);
  EXPECT_TRUE(refreshAndCheck());

  static_cast<void>(manager().restoreSubtree(body, nullptr, 0));
  EXPECT_TRUE(refreshAndCheck());
}

TEST_F(RenderSceneCacheTest, AnAdditionIsSeenOnceAScriptPassFlushesIt)
{
  refreshAndCheck();

  {
    const ObjectManager::ScriptPassGuard guard(manager());
    add(fixtures::addObject(m_scene, "Spawned"), "LightRenderer");
  }
  refreshAndCheck();

  manager().flushPendingAdditions();
  EXPECT_TRUE(refreshAndCheck());
  EXPECT_EQ(m_cache.entries().size(), 5u);
}

TEST_F(RenderSceneCacheTest, AnObjectUnpackedIntoIsSeen)
{
  const auto withoutLight = replication::buildObjectComponentsChanged(*m_first);
  add(m_first, "LightRenderer");
  const auto withLight = replication::buildObjectComponentsChanged(*m_first);
  refreshAndCheck();

  replication::applyObjectComponentsChanged(manager(), withoutLight);
  EXPECT_TRUE(refreshAndCheck());

  replication::applyObjectComponentsChanged(manager(), withLight);
  EXPECT_TRUE(refreshAndCheck());
}

TEST_F(RenderSceneCacheTest, AStoppedSceneRestoredToItsStartIsSeen)
{
  const auto authored = manager().serialize().at("objects");
  manager().start();
  refreshAndCheck();

  add(m_first, "ModelRenderer");
  manager().stop();
  manager().restoreFromJSON(authored);

  EXPECT_TRUE(refreshAndCheck());
}

TEST_F(RenderSceneCacheTest, AnotherManagerIsGathered)
{
  refreshAndCheck();

  const auto other = fixtures::makeScene();
  fixtures::addObject(other, "Other");
  m_cache.refresh(*other.objectManager);

  ASSERT_EQ(m_cache.entries().size(), 1u);
  EXPECT_TRUE(m_cache.lights().empty());
  EXPECT_EQ(m_cache.firstEnvironment(), nullptr);
  EXPECT_TRUE(refreshAndCheck());
}

TEST_F(RenderSceneCacheTest, APreviewIsAppliedOverTheEntries)
{
  refreshAndCheck();

  ScenePreviewOverlay overlay;
  overlay.replace({
    { m_child->getUUID(), m_scene.componentRegistry->create("Transform") },
    { m_child->getUUID(), m_scene.componentRegistry->create("Environment") },
    { m_parent->getUUID(), m_scene.componentRegistry->create("LightRenderer") },
    { m_first->getUUID(), m_scene.componentRegistry->create("LightRenderer") }
  });

  RenderComponents storage;
  for (const auto& entry : m_cache.entries())
  {
    const auto& found = RenderSceneCache::previewed(entry, &overlay, storage);
    expectSame(found, gatherRenderComponents(*entry.object, &overlay));
  }

  const auto& child = m_cache.entries()[2];
  EXPECT_NE(RenderSceneCache::previewed(child, &overlay, storage).transform, child.components.transform);
  EXPECT_EQ(&RenderSceneCache::previewed(child, nullptr, storage), &child.components);
  EXPECT_FALSE(refreshAndCheck());
}
