#include "TestScene.h"

#include "ComponentRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectJournal.h"
#include "objects/ObjectManager.h"
#include "objects/components/ModelRenderer.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"

#include <EntryChanges.h>
#include <RenderSceneCache.h>

#include <gtest/gtest.h>

#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <random>
#include <string>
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

TEST_F(EntryChangesTest, AQuietFrameNamesNothing)
{
  EXPECT_EQ(changed(), Objects{});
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

TEST_F(EntryChangesTest, AnOverflowedJournalRedoesEverything)
{
  for (const auto topic : { objectJournal::Topic::space, objectJournal::Topic::look })
  {
    for (uint64_t i = 0; i <= objectJournal::capacity; ++i)
    {
      objectJournal::note(m_sibling.get(), topic);
    }

    EXPECT_FALSE(collect());
    EXPECT_EQ(changed(), Objects{});
  }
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

namespace {
  // What an entry is drawn from that the journal has to report.
  struct Look {
    uint64_t pushID = 0;
    std::string renderer;
    bool rendersCollider = false;

    bool operator==(const Look&) const = default;
  };

  Look lookOf(const RenderSceneCache& cache, const RenderSceneCache::Entry& entry)
  {
    Look look;
    look.pushID = cache.transformPushID(entry, entry.components);

    if (entry.components.modelRenderer)
    {
      look.renderer = entry.components.modelRenderer->serialize().dump();
    }

    look.rendersCollider = entry.components.box && entry.components.box->getRenderCollider();

    return look;
  }

  class SceneEditor {
  public:
    explicit SceneEditor(const fixtures::Scene& scene) : m_scene(scene)
    {
      for (int i = 0; i < 40; ++i)
      {
        add();
      }
    }

    // Mostly value writes, with now and then an edit of the structure.
    void edit()
    {
      const auto& objects = m_scene.objectManager->getAllObjects();
      const auto object = objects[pick(objects.size())];
      const auto value = static_cast<float>(pick(3));

      switch (pick(4))
      {
        case 0: editTransform(*object, value); break;
        case 1: editRenderer(*object, value); break;
        case 2: withBox(*object, [&](BoxCollider& box) { box.setRenderCollider(value > 0.0f); }); break;
        default: editStructure(object, objects[pick(objects.size())]); break;
      }
    }

    [[nodiscard]] std::size_t pick(const std::size_t count) { return m_random() % count; }

  private:
    void editTransform(const Object& object, const float value)
    {
      const auto transform = object.getComponent<Transform>(ComponentType::transform);

      switch (pick(3))
      {
        case 0: transform->setPosition(glm::vec3(value)); break;
        case 1: transform->setRotation(glm::vec3(value)); break;
        default: transform->setScale(glm::vec3(value + 1.0f)); break;
      }
    }

    void editRenderer(const Object& object, const float value)
    {
      const auto renderer = object.getComponent<ModelRenderer>(ComponentType::modelRenderer);

      if (!renderer)
      {
        return;
      }

      switch (pick(4))
      {
        case 0: renderer->setShouldRender(value > 0.0f); break;
        case 1: renderer->setReflectivity(value); break;
        case 2: renderer->setTextureOffset({ value, 0.0f }); break;
        default: renderer->setTwoSided(value > 0.0f); break;
      }
    }

    // Rarely an add or a removal, as either has every entry redone.
    void editStructure(const std::shared_ptr<Object>& object, const std::shared_ptr<Object>& other)
    {
      const auto choice = pick(16);

      if (choice == 0)
      {
        add();
      }
      else if (choice == 1)
      {
        remove(object);
      }
      else if (choice < 6)
      {
        reparent(object, other);
      }
    }

    void add()
    {
      const auto& objects = m_scene.objectManager->getAllObjects();
      const bool child = !objects.empty() && pick(2) == 0;
      const auto object = child ? fixtures::addChildObject(m_scene, "Child", objects[pick(objects.size())])
                                : fixtures::addObject(m_scene, "Root");

      if (pick(4) != 0)
      {
        object->addComponent(std::make_shared<ModelRenderer>());
      }

      if (pick(2) == 0)
      {
        fixtures::addBoxCollider(object);
      }
    }

    void remove(const std::shared_ptr<Object>& object) const
    {
      if (m_scene.objectManager->getAllObjects().size() > 10)
      {
        m_scene.objectManager->removeObject(object);
        m_scene.objectManager->deleteObjectsMarkedForDeletion();
      }
    }

    void reparent(const std::shared_ptr<Object>& object, const std::shared_ptr<Object>& parent) const
    {
      if (object != parent && !object->isAncestorOf(parent))
      {
        m_scene.objectManager->moveObject(object, parent, false);
      }
    }

    static void withBox(const Object& object, const auto& work)
    {
      if (const auto collider = object.getComponent<BoxCollider>(ComponentType::collider))
      {
        work(*collider);
      }
    }

    const fixtures::Scene& m_scene;
    std::mt19937 m_random{ 4321 };
  };
}

TEST(EntryChangesEquivalenceTest, AnEntryThatIsNotNamedIsDrawnAsBefore)
{
  const auto scene = fixtures::makeScene();
  SceneEditor editor(scene);
  RenderSceneCache cache;
  EntryChanges changes;
  std::vector<Look> seen;
  std::size_t namedFrames = 0;
  std::size_t namedChanges = 0;

  for (int frame = 0; frame < 2000; ++frame)
  {
    SCOPED_TRACE(frame);

    for (std::size_t edits = editor.pick(4); edits > 0; --edits)
    {
      editor.edit();
    }

    cache.refresh(*scene.objectManager);
    const bool named = changes.collect(*scene.objectManager, cache);
    const auto& entries = cache.entries();
    std::vector<bool> redo(entries.size(), !named);

    for (const auto index : changes.changed())
    {
      redo[index] = true;
    }

    seen.resize(entries.size());

    for (std::size_t i = 0; i < entries.size(); ++i)
    {
      const auto look = lookOf(cache, entries[i]);

      if (!redo[i])
      {
        ASSERT_TRUE(look == seen[i]) << "entry " << i;
      }
      else if (named && !(look == seen[i]))
      {
        ++namedChanges;
      }

      seen[i] = look;
    }

    namedFrames += named ? 1 : 0;
  }

  // The frames compared were not all redone, and they did see changes.
  EXPECT_GT(namedFrames, 1000u);
  EXPECT_GT(namedChanges, 500u);
}
