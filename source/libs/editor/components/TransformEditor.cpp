#include "TransformEditor.h"
#include "../ComponentEditor.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include <objects/components/Transform.h>
#include <glm/vec3.hpp>
#include <memory>

void registerTransformEditor(ComponentEditor& componentEditor)
{
  componentEditor.registerHandler("Transform",
    [](const std::shared_ptr<Component>& component, const MixedFields& mixed) -> bool {
    const auto transform = std::dynamic_pointer_cast<Transform>(component);
    if (!transform)
    {
      return false;
    }

    bool edited = false;

    if (ComponentEditor::displayHeader(component))
    {
      // The editor edits this object's own (local) transform; the systems handle the parent-combined
      // world transform.
      glm::vec3 position = transform->getLocalPosition();
      glm::vec3 rotation = transform->getLocalRotation();
      glm::vec3 scale = transform->getLocalScale();

      if (gc::xyzGuiBoxed("Position", &position.x, &position.y, &position.z, 0.1f, mixed.contains("position")))
      {
        transform->setPosition(position);
        edited = mixed.edited("position");
      }

      if (gc::xyzGuiBoxed("Rotation", &rotation.x, &rotation.y, &rotation.z, 0.1f, mixed.contains("rotation")))
      {
        transform->setRotation(rotation);
        edited = mixed.edited("rotation");
      }

      if (gc::xyzGuiBoxed("Scale", &scale.x, &scale.y, &scale.z, 0.1f, mixed.contains("scale")))
      {
        transform->setScale(scale);
        edited = mixed.edited("scale");
      }

      float combinedScale = (scale.x + scale.y + scale.z) / 3.0f;
      if (gc::accentSlider("Scale All", &combinedScale, 0.0f, 10.0f, mixed.contains("scale")))
      {
        transform->setScale(glm::vec3(combinedScale));
        edited = mixed.edited("scale");
      }
    }

    return edited;
  });
}
