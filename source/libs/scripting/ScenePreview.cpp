#include "ScenePreview.h"
#include "ScriptSystem.h"
#include "bindings/BindingContext.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/Script.h>
#include <objects/components/Transform.h>
#include <scenes/SceneAsset.h>
#include <algorithm>
#include <cstdint>
#include <limits>
#include <unordered_set>
#include <utility>

namespace {
  bool holds(const Object& object, const std::shared_ptr<Component>& component)
  {
    const auto isComponent = [&component](const auto& entry) { return entry.second == component; };

    return std::ranges::any_of(object.getComponents(), isComponent) ||
           std::ranges::find(object.getScripts(), component) != object.getScripts().end();
  }

  // The component edits the preview recorded, and every Transform it moved since transformsAfter (transforms
  // ride the state delta, so no edit is recorded for them). The copy is never started, so World refuses to spawn
  // on it and getAllObjects() is every object a script can have reached.
  std::vector<ScenePreviewChange> collectChanges(const ObjectManager& objects, const uint64_t transformsAfter)
  {
    std::vector<ScenePreviewChange> changes;
    const auto edits = BindingContext::takeComponentEdits();

    for (const auto& object : objects.getAllObjects())
    {
      if (objects.isMarkedForDeletion(object))
      {
        continue;
      }

      const auto uuid = object->getUUID();
      std::unordered_set<const Component*> added;

      for (const auto& [editedUUID, component] : edits)
      {
        if (editedUUID == uuid && holds(*object, component) && added.insert(component.get()).second)
        {
          changes.push_back({ uuid, component });
        }
      }

      const auto transform = object->getComponent<Transform>(ComponentType::transform);
      if (transform && transform->getLocalUpdateID() > transformsAfter && !added.contains(transform.get()))
      {
        changes.push_back({ uuid, transform });
      }
    }

    return changes;
  }
}

std::optional<ScenePreview> ScriptSystem::previewSceneScript(SceneAsset& scene,
                                                             const std::string& className,
                                                             const std::optional<float> time)
{
  const auto authored = scene.getObjectManager();
  const auto script = scene.findScript(className);
  if (authored->isStarted() || !script)
  {
    return std::nullopt;
  }

  ensureEngine();

  ScenePreview preview;
  preview.objects = makeScratchCopy(*authored);

  // Opened before attaching, so a constructor cannot reach the authored scene either.
  const BindingContext::PreviewScope previewScope(*preview.objects);
  const ObjectManager::ScriptPassGuard scriptPassGuard(*preview.objects);

  const auto sceneUUID = scene.getUUID();

  // An instance left over from a replaced entry would lend the preview its old field values. Only this one is
  // swept: the whole-scene sweep would also stop another scene's scripts.
  if (const auto attached = m_attachedSceneScripts.find(cacheKey(sceneUUID, className));
      attached != m_attachedSceneScripts.end() && attached->second.component.lock() != script)
  {
    if (m_startedSceneScripts.contains(attached->first))
    {
      m_engine->stop(uuids::to_string(sceneUUID).c_str(), className.c_str());
    }

    detachSceneScript(sceneUUID, className);
  }

  attachSceneScript(scene, script);
  if (!isSceneScriptAttached(sceneUUID, className))
  {
    return std::nullopt;
  }

  // What a constructor or a replaced instance's stop() wrote is not the preview's change.
  (void)BindingContext::takeComponentEdits();
  const auto transformsAfter = Transform::latestUpdateID();

  preview.time = time.value_or(std::numeric_limits<float>::quiet_NaN());
  if (!m_engine->previewSceneScript(uuids::to_string(sceneUUID).c_str(), className.c_str(), preview.time))
  {
    return std::nullopt;
  }

  preview.changes = collectChanges(*preview.objects, transformsAfter);

  return preview;
}
