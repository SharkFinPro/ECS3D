#ifndef PLAYERVIEWS_H
#define PLAYERVIEWS_H

#include <objects/Object.h>
#include <objects/components/PlayerController.h>
#include <objects/components/PlayerVisibility.h>
#include <cstdint>
#include <memory>
#include <optional>

// Templated on the view mask so the test suite can use it without the engine.

// The player a view belongs to. No viewer at all (the editor) is shown everything.
template <typename ViewMask>
struct PlayerViewer {
  std::optional<int32_t> playerSlot;
  ViewMask ownView;
};

// Whether the nearest PlayerController on the object or above it holds the slot.
[[nodiscard]] inline bool ownedByPlayer(const Object& object, const int32_t slot)
{
  std::shared_ptr<Object> parent;

  for (const Object* current = &object; current; parent = current->getParent(), current = parent.get())
  {
    if (const auto controller = current->getComponent<PlayerController>(ComponentType::playerController))
    {
      return controller->getPlayerSlot() == slot;
    }
  }

  return false;
}

// The views to submit a drawing of the object in, or nullopt when this viewer is not to see it at all. Leaving the
// viewer's own view out of a submission keeps the shadow, which the renderer casts into every view.
template <typename ViewMask>
[[nodiscard]] std::optional<ViewMask> drawnViews(const PlayerVisibility& visibility, const Object& object,
                                                 const std::optional<PlayerViewer<ViewMask>>& viewer,
                                                 const ViewMask sceneViews)
{
  if (!viewer)
  {
    return sceneViews;
  }

  if (!visibility.isVisibleTo(viewer->playerSlot))
  {
    return std::nullopt;
  }

  if (visibility.hiddenFromOwnCamera && viewer->playerSlot && ownedByPlayer(object, *viewer->playerSlot))
  {
    return sceneViews.without(viewer->ownView);
  }

  return sceneViews;
}

#endif //PLAYERVIEWS_H
