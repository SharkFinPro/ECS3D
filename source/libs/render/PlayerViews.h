#ifndef PLAYERVIEWS_H
#define PLAYERVIEWS_H

#include <objects/CameraSelection.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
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
  // The player owning the camera the view looks through this frame; empty in free-fly and for an unowned camera.
  std::optional<int32_t> cameraPlayer;
  ViewMask ownView;

  bool operator==(const PlayerViewer&) const = default;
};

// The slot of the nearest PlayerController on the object or above it.
[[nodiscard]] inline std::optional<int32_t> owningPlayer(const Object& object)
{
  std::shared_ptr<Object> parent;

  for (const Object* current = &object; current; parent = current->getParent(), current = parent.get())
  {
    if (const auto controller = current->getComponent<PlayerController>(ComponentType::playerController))
    {
      return controller->getPlayerSlot();
    }
  }

  return std::nullopt;
}

// Who owns the camera RenderSystem::updateCamera looks through for the same request.
[[nodiscard]] inline std::optional<int32_t> cameraPlayerOf(const ObjectManager& objectManager,
                                                          const std::optional<uuids::uuid>& cameraObject)
{
  const auto camera = findActiveCamera(objectManager, cameraObject);

  return camera && cameraViewOf(*camera) ? owningPlayer(*camera) : std::nullopt;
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

  if (visibility.hiddenFromOwnCamera && viewer->cameraPlayer && owningPlayer(object) == viewer->cameraPlayer)
  {
    return sceneViews.without(viewer->ownView);
  }

  return sceneViews;
}

#endif //PLAYERVIEWS_H
