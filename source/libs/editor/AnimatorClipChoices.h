#ifndef ANIMATORCLIPCHOICES_H
#define ANIMATORCLIPCHOICES_H

#include "ObjectTreeOrder.h"
#include <assets/AnimationAssets.h>
#include <assets/AssetRegistry.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Animator.h>
#include <objects/components/ModelRenderer.h>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>
#include <uuid.h>

// Which clips an Animator can be given: those of the skeleton of the edited objects' models.
namespace animatorClipChoices {
  // In order of precedence: across a selection the earliest of these is the one reported.
  enum class Outcome { noModel, noSkeleton, differentSkeletons, skeleton };

  struct Target {
    Outcome outcome = Outcome::noModel;
    // Nil unless the outcome is skeleton.
    uuids::uuid skeleton;
  };

  struct Choice {
    uuids::uuid clip;
    std::string name;
  };

  // The edited objects that have an Animator. A prefab body has no manager, so only its owner is edited.
  [[nodiscard]] inline std::vector<const Object*> animatedObjects(const Object* owner,
                                                                  const std::vector<uuids::uuid>& selected)
  {
    const ObjectManager* manager = owner ? owner->getManager() : nullptr;
    if (!manager || selected.empty())
    {
      return owner ? std::vector<const Object*>{ owner } : std::vector<const Object*>{};
    }

    std::vector<const Object*> objects;
    for (const auto& uuid : selected)
    {
      const auto object = manager->getObjectByUUID(uuid);
      if (object && object->getComponent<Animator>(ComponentType::animator))
      {
        objects.push_back(object.get());
      }
    }

    return objects;
  }

  [[nodiscard]] inline Target targetOf(const AssetRegistry& registry, const Object& object)
  {
    const auto renderer = object.getComponent<ModelRenderer>(ComponentType::modelRenderer);
    const auto model = renderer ? renderer->getModelUUID() : uuids::uuid{};
    if (!registry.getByUUIDOfType(model, AssetType::Model))
    {
      return { Outcome::noModel, {} };
    }

    const auto skeleton = skeletonForModel(registry, model);

    return skeleton ? Target{ Outcome::skeleton, *skeleton } : Target{ Outcome::noSkeleton, {} };
  }

  [[nodiscard]] inline Target targetSkeleton(const AssetRegistry& registry, const Object* owner,
                                             const std::vector<uuids::uuid>& selected)
  {
    const auto objects = animatedObjects(owner, selected);
    if (objects.empty())
    {
      return {};
    }

    Target target = targetOf(registry, *objects.front());
    for (const auto* object : objects)
    {
      const Target next = targetOf(registry, *object);
      if (next.outcome < target.outcome)
      {
        target = next;
      }
      else if (target.outcome == Outcome::skeleton && next.skeleton != target.skeleton)
      {
        target = { Outcome::differentSkeletons, {} };
      }
    }

    return target;
  }

  // Sorted by the name shown, which is what assetDisplay::name gives a clip, ignoring case.
  [[nodiscard]] inline std::vector<Choice> clipChoices(const AssetRegistry& registry, const uuids::uuid& skeleton)
  {
    std::vector<Choice> choices;
    for (const auto& clip : clipsForSkeleton(registry, skeleton))
    {
      const auto* record = registry.getByUUID(clip);
      choices.push_back({ clip, record->displayName.empty() ? animationAssetLabel(record->type, record->path)
                                                            : record->displayName });
    }

    std::ranges::stable_sort(choices, objectTreeOrder::ciNameLess, &Choice::name);

    return choices;
  }

  // False for a nil skeleton, and for a uuid that names no clip.
  [[nodiscard]] inline bool accepts(const AssetRegistry& registry, const uuids::uuid& skeleton,
                                    const uuids::uuid& clip)
  {
    const auto asset = registry.animationClip(clip);

    return asset && asset->skeleton == skeleton;
  }
}

#endif //ANIMATORCLIPCHOICES_H
