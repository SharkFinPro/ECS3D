#include "TestScene.h"

#include "ComponentRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectJournal.h"
#include "objects/ObjectManager.h"
#include "objects/components/ModelRenderer.h"
#include "objects/components/Transform.h"

#include <EntryChanges.h>
#include <RenderSceneCache.h>

#include <gtest/gtest.h>

#include <glm/vec3.hpp>
#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

namespace {
  using Objects = std::vector<const Object*>;

  class EntryChangesTest : public testing::Test {
  protected:
    void SetUp() override
    {
      m_parent = fixtures::addObject(m_scene, "Parent");
      m_child = fixtures::addChildObject(m_scene, "Child", m_parent);
      m_grandchild = fixtures::addChildObject(m_scene, "Grandchild", m_child);
      m_sibling = fixtures::addObject(m_scene, "Sibling");
      m_renderer = std::make_shared<ModelRenderer>();
      m_parent->addComponent(m_renderer);

      EXPECT_FALSE(collect());
    }

    [[nodiscard]] ObjectManager& manager() const { return *m_scene.objectManager; }

    bool collect()
    {
      m_cache.refresh(manager());
      return m_changes.collect(manager(), m_cache);
    }

    // The objects of the named entries, in entry order.
    Objects changed()
    {
      EXPECT_TRUE(collect());

      std::vector<uint32_t> indices(m_changes.changed().begin(), m_changes.changed().end());
      std::ranges::sort(indices);

      Objects objects;

      for (const auto index : indices)
      {
        objects.push_back(m_cache.entries()[index].object);
      }

      return objects;
    }

    static void move(const std::shared_ptr<Object>& object, const float x)
    {
      fixtures::transformOf(object)->setPosition({ x, 0.0f, 0.0f });
    }

    fixtures::Scene m_scene = fixtures::makeScene();
    std::shared_ptr<Object> m_parent;
    std::shared_ptr<Object> m_child;
    std::shared_ptr<Object> m_grandchild;
    std::shared_ptr<Object> m_sibling;
    std::shared_ptr<ModelRenderer> m_renderer;
    RenderSceneCache m_cache;
    EntryChanges m_changes;
  };
}

TEST_F(EntryChangesTest, AMoveNamesTheObjectAndItsDescendants)
{
  move(m_parent, 1.0f);

  EXPECT_EQ(changed(), (Objects{ m_parent.get(), m_child.get(), m_grandchild.get() }));
  EXPECT_EQ(changed(), Objects{});

  move(m_child, 1.0f);
  EXPECT_EQ(changed(), (Objects{ m_child.get(), m_grandchild.get() }));
}

TEST_F(EntryChangesTest, TheWalkPassesAnObjectWithoutATransform)
{
  m_child->removeComponent(fixtures::transformOf(m_child));
  EXPECT_FALSE(collect());

  move(m_parent, 1.0f);

  EXPECT_EQ(changed(), (Objects{ m_parent.get(), m_child.get(), m_grandchild.get() }));
}

TEST_F(EntryChangesTest, APendingChildHasNoEntry)
{
  const ObjectManager::ScriptPassGuard guard(manager());
  const auto pending = std::make_shared<Object>("Pending");
  pending->setParent(m_parent);
  m_parent->addChild(pending);
  manager().addObject(pending);
  static_cast<void>(collect());

  move(m_parent, 1.0f);

  EXPECT_EQ(changed(), (Objects{ m_parent.get(), m_child.get(), m_grandchild.get() }));
}

TEST_F(EntryChangesTest, ALookNoteNamesOnlyItsObject)
{
  m_renderer->setShouldRender(true);

  EXPECT_EQ(changed(), Objects{ m_parent.get() });
}

TEST_F(EntryChangesTest, ALookAndAMoveOfAParentStillNameItsDescendants)
{
  m_renderer->setShouldRender(true);
  move(m_parent, 1.0f);

  EXPECT_EQ(changed(), (Objects{ m_parent.get(), m_child.get(), m_grandchild.get() }));
}

TEST_F(EntryChangesTest, EachEntryIsNamedOnce)
{
  move(m_child, 1.0f);
  move(m_parent, 1.0f);
  move(m_parent, 2.0f);
  move(m_grandchild, 1.0f);
  m_renderer->setShouldRender(true);
  m_renderer->setShouldRender(false);

  EXPECT_EQ(changed(), (Objects{ m_parent.get(), m_child.get(), m_grandchild.get() }));
}

TEST_F(EntryChangesTest, ARebuildRedoesEverythingWhoeverRefreshed)
{
  fixtures::addObject(m_scene, "Added");
  // As another traversal of the frame does before this one.
  m_cache.refresh(manager());

  EXPECT_FALSE(collect());
  EXPECT_EQ(changed(), Objects{});
}

TEST_F(EntryChangesTest, ManyNotesRedoEverything)
{
  for (int i = 0; i < 200; ++i)
  {
    objectJournal::note(m_sibling.get());
  }

  EXPECT_FALSE(collect());
  EXPECT_EQ(changed(), Objects{});
}

TEST_F(EntryChangesTest, ManyMarkedEntriesRedoEverything)
{
  for (int i = 0; i < 200; ++i)
  {
    fixtures::addChildObject(m_scene, "Filler", m_parent);
  }

  EXPECT_FALSE(collect());

  // One note, which marks nearly the whole scene.
  move(m_parent, 1.0f);

  EXPECT_FALSE(collect());
  EXPECT_EQ(changed(), Objects{});
}

TEST_F(EntryChangesTest, NotesOfObjectsOutsideTheSceneAreIgnored)
{
  const auto other = fixtures::makeScene();
  const auto foreign = fixtures::addObject(other, "Foreign");
  auto removed = fixtures::addObject(m_scene, "Removed");
  const auto* dead = removed.get();
  manager().removeObject(removed);
  manager().deleteObjectsMarkedForDeletion();
  removed.reset();
  EXPECT_FALSE(collect());

  objectJournal::note(dead);
  objectJournal::note(dead, objectJournal::Topic::look);
  move(foreign, 1.0f);

  EXPECT_EQ(changed(), Objects{});
}
