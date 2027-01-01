#include "ComponentEditor.h"
#include "GuiComponents.h"
#include <objects/components/Component.h>
#include <imgui.h>

namespace {
  gc::SecIcon iconForComponent(const ComponentType type)
  {
    switch (type)
    {
      case ComponentType::transform:
      case ComponentType::constantMotion: return gc::SecIcon::transform;
      case ComponentType::modelRenderer:
      case ComponentType::animator:       return gc::SecIcon::image;
      case ComponentType::lightRenderer:  return gc::SecIcon::image;
      case ComponentType::rigidBody:      return gc::SecIcon::rigid;
      case ComponentType::collider:       return gc::SecIcon::collider;
      case ComponentType::hingeJoint:     return gc::SecIcon::rigid;
      case ComponentType::particleEmitter: return gc::SecIcon::sphere;
      case ComponentType::audioSource:
      case ComponentType::audioListener:  return gc::SecIcon::speaker;
      case ComponentType::environment:
      case ComponentType::postProcessing: return gc::SecIcon::light;
      default:                            return gc::SecIcon::none;
    }
  }
}

void ComponentEditor::registerHandler(const std::string& typeName, GuiHandler handler)
{
  m_handlers[typeName] = std::move(handler);
}

bool ComponentEditor::displayGui(const std::string& typeName, const std::shared_ptr<Component>& component,
                                 const MixedFields& mixedFields) const
{
  if (const auto it = m_handlers.find(typeName); it != m_handlers.end())
  {
    return it->second(component, mixedFields);
  }

  return false;
}

bool ComponentEditor::displayHeader(const std::shared_ptr<Component>& component, const std::string& componentName)
{
  auto componentDisplayName = componentTypeToString.at(
    component->getSubType() != ComponentType::SubComponentType_none ? component->getSubType() : component->getType());

  if (!componentName.empty())
  {
    componentDisplayName = componentName;
  }

  // Transform is intrinsic to every object, so it has no remove button.
  const bool removable = component->getType() != ComponentType::transform;

  // No PushID(component.get()) here: the caller (ObjectInspector::displayComponent) already scopes the
  // whole component body under a uuid/type-based id that survives a structural edit rebuilding the
  // object's components, so the section's open/closed state (kept in ImGuiStorage under that scope)
  // does not reset when this component comes back behind a new address.
  bool removeClicked = false;
  const bool open = gc::sectionHeader(componentDisplayName.c_str(), removable, &removeClicked,
                                      iconForComponent(component->getType()));
  if (removeClicked)
  {
    component->markAsDeleted();
  }

  return open;
}
