#include "ObjectInspector.h"
#include "AssetDragDrop.h"
#include "ComponentEditor.h"
#include "GuiComponents.h"
#include "MixedFields.h"
#include <Log.h>
#include <Replication.h>
#include <assets/AssetRegistry.h>
#include <assets/ScriptClassAssets.h>
#include <objects/ComponentFieldDelta.h>
#include <objects/Object.h>
#include <objects/components/Component.h>
#include <objects/components/Script.h>
#include <objects/components/collisions/Collider.h>
#include <nlohmann/json.hpp>
#include <imgui.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {
  // The components the "Add Component" menu can attach.
  // checkType is the ComponentType whose presence on the object hides this entry.
  // Transform is omitted (every object already has one); scripts attach via drag & drop only.
  struct AddableComponent { const char* label; const char* key; ComponentType checkType; gc::SecIcon icon; };
  constexpr std::array<AddableComponent, 10> addableComponents {{
    { "Rigid Body",        "RigidBody",        ComponentType::rigidBody,        gc::SecIcon::rigid    },
    { "Hinge Joint",       "HingeJoint",       ComponentType::hingeJoint,       gc::SecIcon::rigid    },
    { "Model Renderer",    "ModelRenderer",    ComponentType::modelRenderer,    gc::SecIcon::image    },
    { "Light Renderer",    "LightRenderer",    ComponentType::lightRenderer,    gc::SecIcon::light    },
    { "Box Collider",      "Box",              ComponentType::collider,         gc::SecIcon::collider },
    { "Sphere Collider",   "Sphere",           ComponentType::collider,         gc::SecIcon::sphere   },
    { "Capsule Collider",  "Capsule",          ComponentType::collider,         gc::SecIcon::collider },
    { "Convex Mesh Collider", "ConvexMesh",    ComponentType::collider,         gc::SecIcon::collider },
    { "Player Controller", "PlayerController", ComponentType::playerController, gc::SecIcon::none     },
    { "Camera",            "Camera",           ComponentType::camera,           gc::SecIcon::none     }
  }};

  // Whether the menu lists the entry for the object. A terrain is static geometry, so it takes no rigid body
  // and no joint.
  bool isOffered(const Object& object, const AddableComponent& entry)
  {
    const auto& components = object.getComponents();
    if (components.contains(entry.checkType))
    {
      return false;
    }

    if (entry.checkType == ComponentType::rigidBody || entry.checkType == ComponentType::hingeJoint)
    {
      const auto collider = components.find(ComponentType::collider);

      return collider == components.end() || !static_cast<const Collider&>(*collider->second).isTerrain();
    }

    return true;
  }

  // Heuristic icon for an object derived from its components (the mockup shows a per-object glyph). The
  // object tree in ObjectGUIManager keeps its own copy of this mapping for the tree rows.
  gc::SecIcon iconForObject(const std::shared_ptr<Object>& object)
  {
    const auto& components = object->getComponents();

    if (components.contains(ComponentType::lightRenderer))
    {
      return gc::SecIcon::light;
    }

    if (const auto collider = components.find(ComponentType::collider); collider != components.end())
    {
      if (collider->second->getSubType() == ComponentType::SubComponentType_sphereCollider)
      {
        return gc::SecIcon::sphere;
      }
      if (collider->second->getSubType() == ComponentType::SubComponentType_capsuleCollider)
      {
        return gc::SecIcon::collider;
      }
      if (collider->second->getSubType() == ComponentType::SubComponentType_convexMeshCollider)
      {
        return gc::SecIcon::model;
      }
      if (collider->second->getSubType() == ComponentType::SubComponentType_terrain)
      {
        return gc::SecIcon::collider;
      }
      return components.contains(ComponentType::rigidBody) ? gc::SecIcon::rigidblock : gc::SecIcon::block;
    }

    if (components.contains(ComponentType::modelRenderer))
    {
      return gc::SecIcon::model;
    }

    return gc::SecIcon::block;
  }

  // The short type label shown in the inspector's selected-object chip (mirrors iconForObject's
  // component heuristic).
  const char* labelForObject(const std::shared_ptr<Object>& object)
  {
    const auto& components = object->getComponents();

    if (components.contains(ComponentType::lightRenderer))
    {
      return "Light";
    }

    if (const auto collider = components.find(ComponentType::collider); collider != components.end())
    {
      if (collider->second->getSubType() == ComponentType::SubComponentType_sphereCollider)
      {
        return "Sphere";
      }
      if (collider->second->getSubType() == ComponentType::SubComponentType_capsuleCollider)
      {
        return "Capsule";
      }
      if (collider->second->getSubType() == ComponentType::SubComponentType_convexMeshCollider)
      {
        return "Convex Mesh";
      }
      if (collider->second->getSubType() == ComponentType::SubComponentType_terrain)
      {
        return "Terrain";
      }
      return components.contains(ComponentType::rigidBody) ? "Rigid Block" : "Block";
    }

    if (components.contains(ComponentType::modelRenderer))
    {
      return "Model";
    }

    return "Object";
  }

  void restoreAfterFailedApply(const std::shared_ptr<Component>& component, const nlohmann::json& snapshot)
  {
    try
    {
      component->loadFromJSON(snapshot);
    }
    catch (const std::exception& e)
    {
      Log::error(LogCategory::editor, std::string("Multi-select edit could not be rolled back: ") + e.what());
    }
  }

  // Stable identity for the pending-removal guard (m_pendingRemovals): the owning object's uuid plus
  // the component's type, using the same sub-type-aware label displayComponent already computes.
  // Object::addComponent allows only one non-script component per ComponentType, so type is enough to
  // identify those - but it deduplicates scripts by class name instead, letting several coexist under
  // ComponentType::script, so a script's identity also folds in its class name.
  std::string componentIdentity(const uuids::uuid& objectUUID, const std::shared_ptr<Component>& component)
  {
    auto identity = to_string(objectUUID) + ":" + componentTypeToString.at(
      component->getSubType() != ComponentType::SubComponentType_none ? component->getSubType() : component->getType());

    if (component->getType() == ComponentType::script)
    {
      if (const auto script = std::dynamic_pointer_cast<Script>(component))
      {
        identity += ":" + script->getClassName();
      }
    }

    return identity;
  }
}

ObjectInspector::ObjectInspector(std::shared_ptr<ComponentEditor> componentEditor)
  : m_componentEditor(std::move(componentEditor))
{}

void ObjectInspector::setEditCallback(EditCallback callback)
{
  m_editCallback = std::move(callback);
}

void ObjectInspector::setEditCommittedCallback(EditCommittedCallback callback)
{
  m_editCommittedCallback = std::move(callback);
}

void ObjectInspector::setGestureEndedCallback(GestureEndedCallback callback)
{
  m_gestureEndedCallback = std::move(callback);
}

void ObjectInspector::setSceneEditCallback(SceneEditCallback callback)
{
  m_sceneEditCallback = std::move(callback);
}

void ObjectInspector::setAssetRegistry(const AssetRegistry* registry)
{
  m_assetRegistry = registry;
}

void ObjectInspector::setEditable(const bool editable)
{
  m_editable = editable;
}

void ObjectInspector::setShowHighlightToggle(const bool show)
{
  m_showHighlightToggle = show;
}

void ObjectInspector::displayTypeChip(const std::shared_ptr<Object>& object) const
{
  const char* typeLabel = labelForObject(object);
  ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - gc::iconPillWidth(typeLabel));
  gc::iconPill(iconForObject(object), typeLabel);
}

void ObjectInspector::display(const std::shared_ptr<Object>& object)
{
  if (m_showHighlightToggle)
  {
    gc::accentCheckbox("Highlight Object", &m_highlightObject);

    ImGui::Separator();
  }

  // When the selection changes, fold the shown object back to a closed
  // Add Component list, so a viewport pick (which writes the shared selection directly) matches the
  // tree click's reset.
  if (!m_nameField.isShowing(object->getUUID()))
  {
    commitGestures();

    m_showComponentSelector = false;
    // Bounds the guard's lifetime: an entry can only accumulate while its object stays selected, and
    // this drops it (confirmed or not) the moment selection moves elsewhere.
    m_pendingRemovals.clear();
  }

  // Forget guard entries whose component no longer occupies that slot on this object - either the
  // removal was confirmed (the next snapshot rebuilt the object without it) or the slot was freed and
  // refilled by a new component of the same type/class, which must be free to send its own removal
  // later. Without this, re-adding a component of a type just removed could never be deleted again.
  {
    std::unordered_set<std::string> present;
    for (const auto& [type, component] : object->getComponents())
    {
      present.insert(componentIdentity(object->getUUID(), component));
    }
    for (const auto& script : object->getScripts())
    {
      present.insert(componentIdentity(object->getUUID(), script));
    }

    const auto prefix = to_string(object->getUUID()) + ":";
    std::erase_if(m_pendingRemovals, [&](const std::string& entry) {
      return entry.starts_with(prefix) && !present.contains(entry);
    });
  }

  ImGui::BeginDisabled(!m_editable);
  gc::rowLabel("Name");
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  sendNameRenames(m_nameField.frame(object->getUUID(), object->getName(), m_nameEditBuffer, canSendName(),
    [&](std::string& text) {
      std::array<char, 256> chars{};
      text.copy(chars.data(), std::min(text.size(), chars.size() - 1));

      ObjectNameField::Report report;
      report.edited = ImGui::InputText(std::string("##objectName" + to_string(object->getUUID())).c_str(),
                                       chars.data(), chars.size());
      report.active = ImGui::IsItemActive();
      report.deactivatedAfterEdit = ImGui::IsItemDeactivatedAfterEdit();

      text = chars.data();
      return report;
    }));
  ImGui::EndDisabled();

  ImGui::Separator();

  // Read-only: the component widgets still show their values for inspection, but are disabled so
  // they neither edit nor (via the header "-") remove anything.
  ImGui::BeginDisabled(!m_editable);

  for (const auto& [type, component] : object->getComponents())
  {
    displayComponent(object->getUUID(), component);
  }

  ImGui::Separator();
  displayAddComponent(object);

  ImGui::EndDisabled();

  ImGui::Spacing();
  const float scriptDropZoneStartY = ImGui::GetCursorScreenPos().y;
  gc::sectionLabel("Scripts");

  ImGui::BeginDisabled(!m_editable);

  if (object->getScripts().empty())
  {
    gc::dashedBox("No scripts attached");
  }
  else
  {
    for (const auto& script : object->getScripts())
    {
      displayComponent(object->getUUID(), script);
    }
  }

  ImGui::EndDisabled();

  if (m_editable)
  {
    displayScriptDragDropArea(scriptDropZoneStartY, object);
  }

  // The gesture is over once no widget is still being held (the drag was released, the field left), or
  // once the component it was moving is gone from under it.
  if (m_pendingEdit && (m_pendingEdit->component.expired() || !ImGui::IsAnyItemActive()))
  {
    commitPendingEdit();
  }
}

void ObjectInspector::sendNameRenames(const std::vector<ObjectNameField::Rename>& renames) const
{
  for (const auto& rename : renames)
  {
    m_sceneEditCallback(replication::buildRenameObject(rename.objectUUID, rename.name));
  }
}

void ObjectInspector::leaveNameField()
{
  if (const auto rename = m_nameField.leave(m_nameEditBuffer, canSendName()))
  {
    sendNameRenames({ *rename });
  }
}

void ObjectInspector::commitPendingEdit()
{
  leaveNameField();
  commitGestures();
}

void ObjectInspector::commitGestures()
{
  // Whichever selection kind (single or multi) had a gesture in flight, flush it - the caller just wants
  // any pending edit resolved before moving on.
  commitPendingMultiEdit();

  if (!m_pendingEdit)
  {
    return;
  }

  const PendingEdit pending = std::move(*m_pendingEdit);
  m_pendingEdit.reset();

  // A gesture that ended where it started is not an edit at all - a click that dragged nowhere, or a
  // value typed back to what it was.
  if (m_editCommittedCallback && pending.before != pending.after)
  {
    m_editCommittedCallback(pending.objectUUID, nlohmann::json::parse(pending.before),
                            nlohmann::json::parse(pending.after));
  }

  if (m_gestureEndedCallback)
  {
    m_gestureEndedCallback();
  }
}

void ObjectInspector::commitPendingMultiEdit()
{
  if (m_multiPendingEdits.empty())
  {
    return;
  }

  const std::vector<PendingEdit> pending = std::move(m_multiPendingEdits);
  m_multiPendingEdits.clear();
  m_multiPendingSignature.reset();

  // One EditCommittedCallback per object, same as a single-selection edit would send for its one object -
  // so undo records one entry per object rather than one entry for the whole multi-edit.
  for (const auto& edit : pending)
  {
    if (!m_editCommittedCallback || edit.before == edit.after)
    {
      continue;
    }

    m_editCommittedCallback(edit.objectUUID, nlohmann::json::parse(edit.before), nlohmann::json::parse(edit.after));
  }

  if (m_gestureEndedCallback)
  {
    m_gestureEndedCallback();
  }
}

void ObjectInspector::displayMulti(const std::vector<std::shared_ptr<Object>>& objects)
{
  // The name field is not drawn here, so a name typed just before the selection grew never saw its
  // deactivation.
  leaveNameField();

  // A fingerprint of the selected uuids in order: if it changed since last frame (a different set of
  // objects, even if still more than one), whatever gesture was gathering belongs to the old selection.
  std::string selectionKey;
  for (const auto& object : objects)
  {
    selectionKey += to_string(object->getUUID()) + ";";
  }

  if (m_multiSelectionKey != selectionKey)
  {
    commitPendingMultiEdit();
    m_multiSelectionKey = selectionKey;
  }

  const auto common = componentFieldDelta::commonComponentSignatures(objects);
  const auto all = componentFieldDelta::allComponentSignatures(objects);

  const std::string countLabel = std::to_string(objects.size()) + " objects selected";
  ImGui::TextColored(theme::t2, "%s", countLabel.c_str());

  if (all.size() > common.size())
  {
    const auto hiddenCount = all.size() - common.size();
    const std::string message = std::to_string(hiddenCount) +
      (hiddenCount == 1 ? " component not shared" : " components not shared") +
      " by every selected object are hidden";
    ImGui::TextColored(theme::t3, "%s", message.c_str());
  }

  ImGui::Spacing();
  ImGui::Separator();

  // No Add/Remove Component or name field here: every one of those would act on a single object (the
  // first one), which is exactly the silent-overwrite this view exists to avoid, so they are left out of
  // the multi-selection body entirely rather than wired to just one object.
  ImGui::BeginDisabled(!m_editable);

  for (const auto& signature : common)
  {
    displayMultiComponent(objects, signature);
  }

  ImGui::EndDisabled();

  // Same end-of-gesture check as the single-selection display(): the drag ended (released, or the
  // component it was moving is gone from under it) once no widget is active any more.
  if (!m_multiPendingEdits.empty())
  {
    const bool anyGone = std::ranges::any_of(m_multiPendingEdits,
      [](const PendingEdit& edit) { return edit.component.expired(); });

    if (anyGone || !ImGui::IsAnyItemActive())
    {
      commitPendingMultiEdit();
    }
  }
}

void ObjectInspector::displayMultiComponent(const std::vector<std::shared_ptr<Object>>& objects,
                                            const std::string& signature)
{
  std::vector<std::shared_ptr<Component>> components;
  components.reserve(objects.size());
  for (const auto& object : objects)
  {
    const auto component = componentFieldDelta::findComponentBySignature(object, signature);
    if (!component)
    {
      // Shouldn't happen - displayMulti only calls this for a signature common to every object - but bail
      // rather than dereference a missing component if the scene changed mid-frame.
      return;
    }
    components.push_back(component);
  }

  const auto& primary = components.front();

  ImGui::PushID(signature.c_str());

  std::vector<nlohmann::json> jsons;
  jsons.reserve(components.size());
  for (const auto& component : components)
  {
    jsons.push_back(component->serialize());
  }

  const auto mixedKeys = componentFieldDelta::mixedTopLevelKeys(jsons);
  if (!mixedKeys.empty())
  {
    // Still worth naming even though the widgets below show their own mixed state now: a few fields
    // (an asset reference slot, the collider layer mask popup, a non-numeric script field) have no
    // per-widget mixed affordance, so this is the only place those show up as differing.
    std::string mixedLabel = "Mixed values: ";
    for (std::size_t i = 0; i < mixedKeys.size(); ++i)
    {
      if (i > 0)
      {
        mixedLabel += ", ";
      }
      mixedLabel += mixedKeys[i];
    }
    ImGui::TextColored(theme::t3, "%s", mixedLabel.c_str());
  }

  const MixedFields mixedFields(std::unordered_set<std::string>(mixedKeys.begin(), mixedKeys.end()));

  const bool gatheringThisComponent = m_multiPendingSignature == signature;
  const auto key = componentTypeToString.at(
    primary->getSubType() != ComponentType::SubComponentType_none ? primary->getSubType() : primary->getType());

  if (m_componentEditor->displayGui(key, primary, mixedFields))
  {
    if (!gatheringThisComponent)
    {
      // A different component started gathering (or nothing was): flush it first, then capture every
      // object's own pre-edit state as this gesture's "before".
      commitPendingMultiEdit();
      m_multiPendingSignature = signature;
      m_multiApplyWarned = false;
      m_multiPendingEdits.clear();
      for (std::size_t i = 0; i < objects.size(); ++i)
      {
        m_multiPendingEdits.push_back(PendingEdit{ objects[i]->getUUID(), components[i], jsons[i].dump(), jsons[i].dump() });
      }
    }

    // The field(s) that changed on the primary since the gesture started - not just since last frame, so
    // a multi-frame drag still resolves to the one field the user is actually moving.
    const auto primaryBefore = nlohmann::json::parse(m_multiPendingEdits.front().before);
    const auto primaryAfter = primary->serialize();
    auto primaryChanged = componentFieldDelta::changedTopLevelKeys(primaryBefore, primaryAfter);
    if (primaryChanged.empty())
    {
      // A drop of the hull the primary already holds still means "set the selection to this".
      primaryChanged = componentFieldDelta::linkedMixedKeys(mixedKeys);
    }
    const auto changedKeys = componentFieldDelta::withLinkedKeys(primaryChanged, primaryAfter);

    if (m_editCallback)
    {
      m_editCallback(objects.front()->getUUID(), primary);
    }
    m_multiPendingEdits[0].after = primaryAfter.dump();

    // Apply just the changed field(s) to every other object's own component - never the whole component,
    // which would overwrite whatever else already differs about it - then send each object's own edit
    // through the same path a single-selection edit uses.
    for (std::size_t i = 1; i < objects.size(); ++i)
    {
      // Restored on failure because a loader may assign field by field and be left half-changed.
      const auto snapshot = components[i]->serialize();
      try
      {
        components[i]->loadFromJSON(componentFieldDelta::applyKeyDelta(snapshot, primaryBefore, primaryAfter,
                                                                       changedKeys));
      }
      catch (const std::exception& e)
      {
        restoreAfterFailedApply(components[i], snapshot);
        if (!m_multiApplyWarned)
        {
          m_multiApplyWarned = true;
          Log::warn(LogCategory::editor, std::string("Multi-select edit skipped for an object: ") + e.what());
        }
        continue;
      }

      if (m_editCallback)
      {
        m_editCallback(objects[i]->getUUID(), components[i]);
      }
      m_multiPendingEdits[i].after = components[i]->serialize().dump();
    }
  }

  ImGui::PopID();
}

void ObjectInspector::displayAddComponent(const std::shared_ptr<Object>& object)
{
  if (!m_showComponentSelector)
  {
    if (gc::dashedButton("Add Component", gc::SecIcon::plus))
    {
      m_showComponentSelector = true;
    }
    return;
  }

  // Open state: an accent header button (click to cancel) over an inline list of addable components, so
  // the selector reads as the same control as the dashed button that revealed it.
  if (gc::accentButton("Select Component", gc::SecIcon::plus))
  {
    m_showComponentSelector = false;
  }

  ImGui::Spacing();

  // Count the not-yet-present components so the enclosing popup box can size to its rows. getComponents
  // rather than getComponent: the latter falls back to the parent for a RigidBody, which would hide the
  // entry on every child of an object that has one.
  int addableCount = 0;
  for (const auto& component : addableComponents)
  {
    if (isOffered(*object, component))
    {
      ++addableCount;
    }
  }

  constexpr float rowHeight = 34.0f;
  constexpr float rowGap = 2.0f;
  constexpr float boxPad = 6.0f;
  const float boxHeight = (addableCount > 0 ? addableCount * rowHeight + (addableCount - 1) * rowGap
                                            : rowHeight) + boxPad * 2.0f;

  // Enclose the list in a bordered, rounded surface so it reads as a foldable popup.
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::head);
  ImGui::PushStyleColor(ImGuiCol_Border, theme::line2);
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 7.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(boxPad, boxPad));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, rowGap));

  ImGui::BeginChild("##addComponentList", ImVec2(0.0f, boxHeight), true);

  if (addableCount == 0)
  {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::t3, "All components added");
  }
  else
  {
    for (const auto& entry : addableComponents)
    {
      if (!isOffered(*object, entry))
      {
        continue;
      }

      if (gc::menuRow(entry.label, entry.icon, rowHeight) && m_sceneEditCallback)
      {
        m_sceneEditCallback(replication::buildAddComponent(object->getUUID(), entry.key));
        m_showComponentSelector = false;
      }
    }
  }

  ImGui::EndChild();

  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor(2);
}

void ObjectInspector::displayScriptDragDropArea(const float dropZoneStartY,
                                                const std::shared_ptr<Object>& object) const
{
  if (ImGui::GetDragDropPayload() == nullptr)
  {
    return;
  }

  const ImVec2 windowPos     = ImGui::GetWindowPos();
  const float  windowRight   = windowPos.x + ImGui::GetWindowWidth();
  const float  contentBottom = windowPos.y + ImGui::GetWindowHeight() - ImGui::GetStyle().WindowPadding.y;

  ImGui::SetCursorScreenPos({ windowPos.x, dropZoneStartY });
  ImGui::SetNextItemAllowOverlap();
  ImGui::InvisibleButton("##scriptDropZone",
      { windowRight - windowPos.x, contentBottom - dropZoneStartY });

  if (ImGui::BeginDragDropTarget())
  {
    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(assetDragDrop::script))
    {
      const std::string uuidStr(static_cast<const char*>(payload->Data), payload->DataSize);
      if (const auto parsed = uuids::uuid::from_string(uuidStr))
      {
        if (m_assetRegistry)
        {
          if (const auto* record = m_assetRegistry->getByUUID(parsed.value()))
          {
            if (usableOnObject(*record) && !record->className.empty() && m_sceneEditCallback)
            {
              m_sceneEditCallback(replication::buildAddScript(object->getUUID(), record->className));
            }
          }
        }
      }
    }

    ImGui::EndDragDropTarget();
  }
}

void ObjectInspector::displayComponent(const uuids::uuid& objectUUID, const std::shared_ptr<Component>& component)
{
  const auto key = componentTypeToString.at(
    component->getSubType() != ComponentType::SubComponentType_none ? component->getSubType() : component->getType());

  // Scope every widget for this component (including the section header's open/closed state, kept in
  // ImGuiStorage) under a stable identity rather than the component's address: a structural edit
  // (add/remove component) round-trips through the server and rebuilds the object's components, so a
  // surviving component can come back behind a new address (or reuse a freed one), which would otherwise
  // reset or cross-contaminate collapsed sections. componentIdentity is stable across that rebuild.
  ImGui::PushID(componentIdentity(objectUUID, component).c_str());

  // displayGui edits the component in place, so by the time it reports a change the previous value is
  // already gone: serializing the selected object's few components once a frame is the price of still
  // knowing it. Skipped while this component is the one already being gathered - its "before" is the
  // value from the frame the gesture started on, not from this one.
  const bool gatheringThisComponent = m_pendingEdit && m_pendingEdit->component.lock() == component;
  const std::string frameBefore = gatheringThisComponent ? std::string{} : component->serialize().dump();

  if (m_componentEditor->displayGui(key, component))
  {
    if (!gatheringThisComponent)
    {
      commitPendingEdit();
      m_pendingEdit = PendingEdit{ objectUUID, component, frameBefore, frameBefore };
    }

    m_pendingEdit->after = component->serialize().dump();

    if (m_editCallback)
    {
      m_editCallback(objectUUID, component);
    }
  }

  // The header's "-" button marks the component deleted; turn that into a structural removeComponent
  // (sent once - the next snapshot rebuilds the object without it).
  if (component->markedAsDeleted() && m_sceneEditCallback &&
      m_pendingRemovals.insert(componentIdentity(objectUUID, component)).second)
  {
    m_sceneEditCallback(replication::buildRemoveComponent(objectUUID, component));
  }

  ImGui::PopID();
}
