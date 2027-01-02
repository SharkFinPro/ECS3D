#include "TestScene.h"

#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/ModelRenderer.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"

#include <EntryChanges.h>
#include <RenderSceneCache.h>

#include <gtest/gtest.h>

#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <vector>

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

  // Checks every entry left out of redo against the frame before, and counts the redone ones that did change.
  void expectOthersAsBefore(const RenderSceneCache& cache, const std::vector<bool>& redo, std::vector<Look>& seen,
                            std::size_t& redrawn)
  {
    const auto& entries = cache.entries();
    seen.resize(entries.size());

    for (std::size_t i = 0; i < entries.size(); ++i)
    {
      const auto look = lookOf(cache, entries[i]);
      const bool same = look == seen[i];

      ASSERT_TRUE(redo[i] || same) << "entry " << i;

      redrawn += same ? 0 : 1;
      seen[i] = look;
    }
  }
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
    std::vector<bool> redo(cache.entries().size(), !named);

    for (const auto index : changes.changed())
    {
      redo[index] = true;
    }

    std::size_t redrawn = 0;
    ASSERT_NO_FATAL_FAILURE(expectOthersAsBefore(cache, redo, seen, redrawn));

    namedChanges += named ? redrawn : 0;
    namedFrames += named ? 1 : 0;
  }

  // The frames compared were not all redone, and they did see changes.
  EXPECT_GT(namedFrames, 1000u);
  EXPECT_GT(namedChanges, 500u);
}
