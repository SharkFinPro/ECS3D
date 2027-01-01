#include "ObjectInspector.h"
#include "AddComponentOffer.h"
#include "AssetDragDrop.h"
#include "ClipboardText.h"
#include "ComponentClipboard.h"
#include "ComponentEditor.h"
#include "GuiComponents.h"
#include "MixedFields.h"
#include "NameInput.h"
#include "ObjectIcon.h"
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
#include <cstddef>
#include <exception>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {
  gc::SecIcon iconForAddable(const addComponentOffer::Entry& entry)
  {
    switch (entry.checkType)
    {
    case ComponentType::rigidBody:
    case ComponentType::hingeJoint:
      return gc::SecIcon::rigid;
    case ComponentType::constantMotion:
      return gc::SecIcon::transform;
    case ComponentType::modelRenderer:
    case ComponentType::animator:
      return gc::SecIcon::image;
    case ComponentType::lightRenderer:
    case ComponentType::environment:
    case ComponentType::postProcessing:
      return gc::SecIcon::light;
    case ComponentType::particleEmitter:
      return gc::SecIcon::sphere;
    case ComponentType::audioSource:
    case ComponentType::audioListener:
      return gc::SecIcon::speaker;
    case ComponentType::collider:
      return std::string_view(entry.key) == "Sphere" ? gc::SecIcon::sphere : gc::SecIcon::collider;
    default:
      return gc::SecIcon::none;
    }
  }

  const char* labelForCollider(const ComponentType subType, const bool hasRigidBody)
  {
    switch (subType)
    {
    case ComponentType::SubComponentType_sphereCollider:
      return "Sphere";
    case ComponentType::SubComponentType_capsuleCollider:
      return "Capsule";
    case ComponentType::SubComponentType_cylinderCollider:
      return "Cylinder";
    case ComponentType::SubComponentType_convexMeshCollider:
      return "Convex Mesh";
    case ComponentType::SubComponentType_staticMeshCollider:
      return "Static Mesh";
    case ComponentType::SubComponentType_terrain:
      return "Terrain";
    default:
      return hasRigidBody ? "Rigid Block" : "Block";
    }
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
      return labelForCollider(collider->second->getSubType(), components.contains(ComponentType::rigidBody));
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

  std::string selectionKeyOf(const std::vector<std::shared_ptr<Object>>& objects)
  {
    std::string key;
    for (const auto& object : objects)
    {
      key += to_string(object->getUUID()) + ";";
    }

    return key;
  }

  void warnClipboard(const std::string& reason)
  {
    Log::warn(LogCategory::editor, reason);
  }

  // The component serialized in `text`, or nullopt after logging why there is none to paste.
  std::optional<nlohmann::json> readCopiedComponent(const char* text)
  {
    auto parsed = clipboardText::parse(text ? text : "", componentClipboard::clipboardKind);
    if (!parsed.content)
    {
      warnClipboard(parsed.error);
    }

    return std::move(parsed.content);
  }

  std::optional<std::string> pasteRefusal(const nlohmann::json& target, const nlohmann::json& source)
  {
    auto refusal = componentClipboard::kindMismatch(target, source);
    return refusal ? refusal : componentClipboard::unfitValue(target, source);
  }

  // False, leaving the component as it was, when it refuses the state.
  bool applyPasted(const std::shared_ptr<Component>& component, const nlohmann::json& snapshot,
                   const nlohmann::json& source, const uuids::uuid& objectUUID, bool& warned)
  {
    try
    {
      component->loadFromJSON(componentClipboard::pastedState(snapshot, source, objectUUID));
      return true;
    }
    catch (const std::exception& e)
    {
      restoreAfterFailedApply(component, snapshot);
      if (!warned)
      {
        warned = true;
        warnClipboard(std::string("Paste Values skipped for an object: ") + e.what());
      }
      return false;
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

void ObjectInspector::setMultiEditCommittedCallback(MultiEditCommittedCallback callback)
{
  m_multiEditCommittedCallback = std::move(callback);
}

void ObjectInspector::setGestureEndedCallback(GestureEndedCallback callback)
{
  m_gestureEndedCallback = std::move(callback);
}

void ObjectInspector::setModelShapeReader(ModelShapeReader reader)
{
  m_modelShapeReader = std::move(reader);
}

void ObjectInspector::setEditHeldCallback(std::function<void()> callback)
{
  m_editHeldCallback = std::move(callback);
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
  gc::iconPill(iconForObject(*object), typeLabel);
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
  // removal was confirmed (the object no longer has it) or the slot was freed and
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
    [&](std::string& text) { return drawNameInput("##objectName" + to_string(object->getUUID()), text); }));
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

  displayComponentMenu({ object });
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

std::vector<uuids::uuid> ObjectInspector::editedObjects() const
{
  std::vector<uuids::uuid> objects;
  const auto takeTransformEdit = [&objects](const PendingEdit& edit) {
    const auto component = edit.component.lock();
    if (component && component->getType() == ComponentType::transform)
    {
      objects.push_back(edit.objectUUID);
    }
  };

  if (m_pendingEdit)
  {
    takeTransformEdit(*m_pendingEdit);
  }

  std::ranges::for_each(m_multiPendingEdits, takeTransformEdit);

  return objects;
}

bool ObjectInspector::hasUnsentEdit() const
{
  return (m_pendingEdit && m_pendingEdit->unsent)
         || std::ranges::any_of(m_multiPendingEdits, [](const PendingEdit& edit) { return edit.unsent; });
}

void ObjectInspector::sendGestureFrame(PendingEdit& edit, const std::shared_ptr<Component>& component) const
{
  if (isSentOnce(*component))
  {
    edit.unsent = true;
    if (m_editHeldCallback)
    {
      m_editHeldCallback();
    }

    return;
  }

  if (m_editCallback)
  {
    m_editCallback(edit.objectUUID, component);
  }
}

bool ObjectInspector::sendGestureResult(const PendingEdit& edit) const
{
  if (edit.before.comparable() == edit.after.comparable())
  {
    return false;
  }

  if (!edit.unsent)
  {
    return true;
  }

  const auto component = edit.component.lock();
  if (!component)
  {
    return false;
  }

  // What is sent is what the history records, so a change that arrived during the gesture loses to it.
  if (ComponentSnapshot(*component).comparable() != edit.after.comparable())
  {
    component->loadFromJSON(edit.after.full());
  }

  if (m_editCallback)
  {
    m_editCallback(edit.objectUUID, component);
  }

  return true;
}

void ObjectInspector::warnOfDroppedEdits(const std::span<const PendingEdit> edits)
{
  const auto dropped = [](const PendingEdit& edit) {
    return edit.unsent && edit.component.expired() && edit.before.comparable() != edit.after.comparable();
  };

  if (std::ranges::any_of(edits, dropped))
  {
    Log::warn(LogCategory::editor, "A change to a component was dropped: the component was replaced or removed "
                                   "before the change could be sent");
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

  commitEdit(pending);
}

void ObjectInspector::commitEdit(const PendingEdit& edit) const
{
  // A gesture that ended where it started is not an edit at all - a click that dragged nowhere, or a
  // value typed back to what it was.
  warnOfDroppedEdits({ &edit, 1 });

  if (sendGestureResult(edit) && m_editCommittedCallback)
  {
    m_editCommittedCallback(edit.objectUUID, edit.before.full(), edit.after.full());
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
  m_multiGesture.reset();

  commitEdits(pending);
}

void ObjectInspector::commitEdits(const std::vector<PendingEdit>& pending) const
{
  warnOfDroppedEdits(pending);

  std::vector<edits::EditCommand> commands;
  for (const auto& edit : pending)
  {
    if (sendGestureResult(edit))
    {
      commands.push_back(
        edits::EditCommand::componentEdit(edit.objectUUID, edit.before.full(), edit.after.full()));
    }
  }

  if (m_multiEditCommittedCallback && !commands.empty())
  {
    m_multiEditCommittedCallback(std::move(commands));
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
  const std::string selectionKey = selectionKeyOf(objects);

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

  displayComponentMenu(objects);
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

  std::vector<ComponentSnapshot> snapshots;
  std::vector<nlohmann::json> jsons;
  snapshots.reserve(components.size());
  jsons.reserve(components.size());
  for (const auto& component : components)
  {
    snapshots.emplace_back(*component);
    jsons.push_back(snapshots.back().comparable());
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
    gc::textWrappedColored(theme::t3, mixedLabel.c_str());
  }

  std::vector<uuids::uuid> selectedUUIDs;
  selectedUUIDs.reserve(objects.size());
  for (const auto& object : objects)
  {
    selectedUUIDs.push_back(object->getUUID());
  }

  const MixedFields mixedFields(std::unordered_set<std::string>(mixedKeys.begin(), mixedKeys.end()),
                                std::move(selectedUUIDs));

  const bool gatheringThisComponent = m_multiPendingSignature == signature;
  const auto key = componentTypeToString.at(
    primary->getSubType() != ComponentType::SubComponentType_none ? primary->getSubType() : primary->getType());

  const ImVec2 headerMin = ImGui::GetCursorScreenPos();
  const bool edited = m_componentEditor->displayGui(key, primary, mixedFields);
  noteHeaderRightClick(primary, headerMin.x, headerMin.y);

  if (edited)
  {
    if (!gatheringThisComponent)
    {
      // A different component started gathering (or nothing was): flush it first, then capture every
      // object's own pre-edit state as this gesture's "before".
      commitPendingMultiEdit();
      m_multiPendingSignature = signature;
      m_multiApplyWarned = false;
      m_multiPendingEdits.clear();
      std::vector<nlohmann::json> starts;
      for (std::size_t i = 0; i < objects.size(); ++i)
      {
        m_multiPendingEdits.push_back(PendingEdit{ objects[i]->getUUID(), components[i], snapshots[i],
                                                   snapshots[i] });
        starts.push_back(snapshots[i].full());
      }
      m_multiGesture.emplace(std::move(starts));
    }

    const auto primaryAfter = primary->serialize();
    m_multiGesture->advance(mixedFields.named(), primaryAfter);
    for (const auto& reverted : mixedFields.revertedKeys())
    {
      m_multiGesture->revert(reverted);
    }

    const bool movesPrimary = !mixedFields.revertedKeys().empty();
    if (!movesPrimary)
    {
      sendGestureFrame(m_multiPendingEdits[0], primary);
      m_multiPendingEdits[0].after = ComponentSnapshot(*primary);
    }

    applyMultiGesture(objects, components, movesPrimary ? 0 : 1);
  }

  ImGui::PopID();
}

void ObjectInspector::applyMultiGesture(const std::vector<std::shared_ptr<Object>>& objects,
                                        const std::vector<std::shared_ptr<Component>>& components,
                                        const std::size_t first)
{
  // Each object's own component takes only the gesture's fields - never the whole of the primary's, which would
  // overwrite whatever else already differs about it - and sends its own edit like a single selection does.
  for (std::size_t i = first; i < objects.size(); ++i)
  {
    // Restored on failure because a loader may assign field by field and be left half-changed.
    const auto snapshot = components[i]->serialize();
    try
    {
      components[i]->loadFromJSON(m_multiGesture->stateFor(i, snapshot));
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

    sendGestureFrame(m_multiPendingEdits[i], components[i]);
    m_multiPendingEdits[i].after = ComponentSnapshot(*components[i]);
  }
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
  for (const auto& component : addComponentOffer::entries)
  {
    if (addComponentOffer::isOffered(*object, component))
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
    for (const auto& entry : addComponentOffer::entries)
    {
      if (!addComponentOffer::isOffered(*object, entry))
      {
        continue;
      }

      if (gc::menuRow(entry.label, iconForAddable(entry), rowHeight) && m_sceneEditCallback)
      {
        m_sceneEditCallback(buildAddComponentEdit(*object, entry.key, m_modelShapeReader));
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
  // ImGuiStorage) under a stable identity rather than the component's address: a snapshot rebuilds
  // the object's components, so a surviving component can come back behind a new address (or reuse a freed
  // one), which would otherwise reset or cross-contaminate collapsed sections.
  ImGui::PushID(componentIdentity(objectUUID, component).c_str());

  // displayGui edits the component in place, so by the time it reports a change the previous value is
  // already gone: a snapshot of the selected object's few components once a frame is the price of still
  // knowing it. Skipped while this component is the one already being gathered - its "before" is the
  // value from the frame the gesture started on, not from this one.
  const bool gatheringThisComponent = m_pendingEdit && m_pendingEdit->component.lock() == component;
  std::optional<ComponentSnapshot> frameBefore;
  if (!gatheringThisComponent)
  {
    frameBefore.emplace(*component);
  }

  const ImVec2 headerMin = ImGui::GetCursorScreenPos();
  const bool edited = m_componentEditor->displayGui(key, component);
  noteHeaderRightClick(component, headerMin.x, headerMin.y);

  if (edited)
  {
    if (!gatheringThisComponent)
    {
      commitPendingEdit();
      m_pendingEdit = PendingEdit{ objectUUID, component, *frameBefore, *frameBefore };
    }

    m_pendingEdit->after = ComponentSnapshot(*component);
    sendGestureFrame(*m_pendingEdit, component);
  }

  // The header's "-" button marks the component deleted; turn that into a structural removeComponent
  // (sent once - the server's answer removes it from the object).
  if (component->markedAsDeleted() && m_sceneEditCallback &&
      m_pendingRemovals.insert(componentIdentity(objectUUID, component)).second)
  {
    m_sceneEditCallback(replication::buildRemoveComponent(objectUUID, component));
  }

  ImGui::PopID();
}

void ObjectInspector::noteHeaderRightClick(const std::shared_ptr<Component>& component, const float headerX,
                                           const float headerY)
{
  // A type with no registered handler draws nothing, so it has no header to click.
  if (ImGui::GetCursorScreenPos().y <= headerY || !ImGui::IsMouseReleased(ImGuiMouseButton_Right)
      || !ImGui::IsWindowHovered())
  {
    return;
  }

  const ImVec2 headerMax(headerX + ImGui::GetContentRegionAvail().x, headerY + gc::sectionHeaderHeight);
  if (ImGui::IsMouseHoveringRect(ImVec2(headerX, headerY), headerMax))
  {
    m_componentMenu = ComponentMenu{ componentFieldDelta::componentSignature(component), {} };
  }
}

void ObjectInspector::displayComponentMenu(const std::vector<std::shared_ptr<Object>>& objects)
{
  constexpr const char* popupId = "##componentMenu";

  if (m_componentMenu && m_componentMenu->opening)
  {
    m_componentMenu->opening = false;
    m_componentMenu->selectionKey = selectionKeyOf(objects);
    ImGui::OpenPopup(popupId);
  }

  if (!ImGui::BeginPopup(popupId))
  {
    return;
  }

  const auto component = m_componentMenu && m_componentMenu->selectionKey == selectionKeyOf(objects)
    ? componentFieldDelta::findComponentBySignature(objects.front(), m_componentMenu->signature) : nullptr;

  if (!component)
  {
    ImGui::CloseCurrentPopup();
  }
  else if (ImGui::MenuItem("Copy Component"))
  {
    copyComponent(component);
  }
  else if (ImGui::MenuItem("Paste Values", nullptr, false, m_editable))
  {
    pasteComponentValues(objects, m_componentMenu->signature);
  }

  ImGui::EndPopup();
}

void ObjectInspector::copyComponent(const std::shared_ptr<Component>& component) const
{
  if (const auto text = componentClipboard::copyText(*component))
  {
    ImGui::SetClipboardText(text->c_str());
  }
  else
  {
    warnClipboard("The component holds text that is not UTF-8, so it cannot be copied.");
  }
}

std::optional<ObjectInspector::PendingEdit> ObjectInspector::pasteOnto(const std::shared_ptr<Object>& object,
                                                                       const std::string& signature,
                                                                       const nlohmann::json& source, bool& warned) const
{
  const auto component = componentFieldDelta::findComponentBySignature(object, signature);
  if (!component)
  {
    return std::nullopt;
  }

  const ComponentSnapshot before(*component);
  const auto snapshot = component->serialize();
  if (!applyPasted(component, snapshot, source, object->getUUID(), warned))
  {
    return std::nullopt;
  }

  PendingEdit edit{ object->getUUID(), component, before, ComponentSnapshot(*component) };
  if (edit.before.comparable() == edit.after.comparable())
  {
    return std::nullopt;
  }

  if (m_editCallback)
  {
    m_editCallback(edit.objectUUID, component);
  }

  return edit;
}

void ObjectInspector::pasteComponentValues(const std::vector<std::shared_ptr<Object>>& objects,
                                           const std::string& signature)
{
  // Not commitPendingEdit: the object stays shown, so its name field must be left as it is.
  commitGestures();

  const auto source = readCopiedComponent(ImGui::GetClipboardText());
  const auto first = componentFieldDelta::findComponentBySignature(objects.front(), signature);
  if (!source || !first)
  {
    return;
  }

  // Every object's component matches the signature, so the first one stands for their kind.
  if (const auto refusal = pasteRefusal(first->serialize(), *source))
  {
    warnClipboard(*refusal);
    return;
  }

  std::vector<PendingEdit> pasted;
  bool warned = false;
  for (const auto& object : objects)
  {
    if (auto edit = pasteOnto(object, signature, *source, warned))
    {
      pasted.push_back(std::move(*edit));
    }
  }

  if (pasted.empty())
  {
    return;
  }

  if (objects.size() == 1)
  {
    commitEdit(pasted.front());
  }
  else
  {
    commitEdits(pasted);
  }
}
