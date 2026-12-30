#include "CameraEditor.h"
#include "../ComponentEditor.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include <objects/components/Camera.h>
#include <glm/vec3.hpp>
#include <algorithm>
#include <memory>

void registerCameraEditor(ComponentEditor& componentEditor)
{
  // Keyed by the componentTypeToString display name ("Camera") ObjectGUIManager looks the handler up by.
  componentEditor.registerHandler("Camera",
    [](const std::shared_ptr<Component>& component, const MixedFields& mixed) -> bool {
    const auto camera = std::dynamic_pointer_cast<Camera>(component);
    if (!camera)
    {
      return false;
    }

    bool edited = false;

    if (ComponentEditor::displayHeader(component))
    {
      bool active = camera->isActive();
      glm::vec3 direction = camera->getDirection();
      float fov = camera->getFov();
      float nearPlane = camera->getNearPlane();
      float farPlane = camera->getFarPlane();

      // Only an active camera is picked up by RenderSystem::updateCamera, which also pushes fov/near/far
      // into Renderer3D's projection each frame they change.
      if (gc::accentCheckbox("Active", &active, mixed.contains("active")))
      {
        camera->setActive(active);
        edited = mixed.edited("active");
      }

      // The direction the camera looks, relative to the object's rotation. (0,0,-1) = the object's forward.
      if (gc::xyzGuiBoxed("Direction", &direction.x, &direction.y, &direction.z, 0.01f,
                          mixed.contains("direction")))
      {
        camera->setDirection(direction);
        edited = mixed.edited("direction");
      }

      if (gc::accentSlider("FOV", &fov, Camera::minFovDegrees, Camera::maxFovDegrees, mixed.contains("fov")))
      {
        camera->setFov(fov);
        edited = mixed.edited("fov");
      }

      // The component itself enforces the minimum/relation now; these std::max calls just keep the
      // widget's own displayed value from visibly snapping back next frame.
      if (gc::labeledDrag("Near Plane", &nearPlane, 0.01f, mixed.contains("nearPlane")))
      {
        camera->setNearPlane(std::max(nearPlane, Camera::minNearPlane));
        edited = mixed.edited("nearPlane");
      }

      if (gc::labeledDrag("Far Plane", &farPlane, 1.0f, mixed.contains("farPlane")))
      {
        camera->setFarPlane(std::max(farPlane, Camera::minFarPlaneFor(nearPlane)));
        edited = mixed.edited("farPlane");
      }
    }

    return edited;
  });
}
