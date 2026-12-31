#include "ObjectGUIManager.h"
#include "AssetDragDrop.h"
#include "GuiComponents.h"
#include "ObjectClipboard.h"
#include "ObjectTreeMove.h"
#include "ObjectTreeOrder.h"
#include "Selection.h"
#include <Log.h>
#include <NewUuid.h>
#include <Replication.h>
#include <SettingsStore.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <nlohmann/json.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace {
  constexpr const char* sortModeKey = "panels.objects.sortMode";

  using objectTreeOrder::parseSortMode;
  using objectTreeOrder::rangeBetween;
  using objectTreeOrder::sortModeToString;
  using objectTreeOrder::sortedForDisplay;

  // Heuristic icon for an object derived from its components (the mockup shows a per-object glyph). The
  // Inspector's ObjectInspector keeps its own copy of this mapping for the selected-object header chip.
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
      if (collider->second->getSubType() == ComponentType::SubComponentType_cylinderCollider)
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

  void forgetSubtree(EditorSelection& selection, const Object& object)
  {
    selection.remove(object.getUUID());
    for (const auto& child : object.getChildren())
    {
      forgetSubtree(selection, *child);
    }
  }

  // The object being dragged in the hierarchy, or null when no object drag is in flight. Resolved once
  // per frame so every row can test the drop against the engine's own cycle predicate.
  [[nodiscard]] std::shared_ptr<Object> draggedObject(const ObjectManager* objectManager)
  {
    const ImGuiPayload* payload = ImGui::GetDragDropPayload();

    if (!objectManager || !payload || !payload->IsDataType("object"))
    {
      return nullptr;
    }

    const std::string uuidStr(static_cast<const char*>(payload->Data), payload->DataSize);
    const auto dragged = uuids::uuid::from_string(uuidStr);

    return dragged.has_value() ? objectManager->getObjectByUUID(dragged.value()) : nullptr;
  }

  void sendMove(const ObjectGUIManager::SceneEditCallback& callback, const std::optional<nlohmann::json>& edit)
  {
    if (callback && edit.has_value())
    {
      callback(*edit);
    }
  }
}

std::vector<uuids::uuid> ObjectGUIManager::targetsFor(const std::shared_ptr<Object>& row) const
{
  auto targets = objectTreeOrder::actionTargets(*m_selection, row->getUUID());
  // A row acts on nothing the user cannot see; the keybinds still take the whole selection.
  if (m_treeSearch.active())
  {
    std::erase_if(targets, [this](const uuids::uuid& id) { return !m_treeSearch.isShown(id); });
  }
  return targets;
}

void ObjectGUIManager::performDelete(const std::vector<uuids::uuid>& targets)
{
  if (targets.empty() || !m_sceneEditCallback)
  {
    return;
  }

  if (targets.size() == 1)
  {
    m_sceneEditCallback(replication::buildRemoveObject(targets.front()));
  }
  else
  {
    std::vector<nlohmann::json> ops;
    ops.reserve(targets.size());
    for (const auto& uuid : targets)
    {
      ops.push_back(replication::buildRemoveObject(uuid));
    }
    m_sceneEditCallback(replication::buildBatch(ops));
  }

  // Drop just these uuids rather than the whole selection - the deleted objects may have been part of
  // a larger selection, and the rest still exist.
  if (m_selection->kind() == EditorSelection::Kind::Object)
  {
    for (const auto& uuid : targets)
    {
      m_selection->remove(uuid);
    }
  }
}

bool ObjectGUIManager::performDuplicate(const ObjectManager* objectManager,
                                        const std::vector<uuids::uuid>& targets)
{
  if (targets.empty() || !m_sceneEditCallback)
  {
    return false;
  }

  if (targets.size() == 1)
  {
    const auto duplicate = newUuid();
    m_sceneEditCallback(replication::buildDuplicateObject(targets.front(), &duplicate));
    return true;
  }

  if (!objectManager)
  {
    return false;
  }

  // Drop a target whose ancestor is also a target: duplicating the ancestor already copies it, so
  // duplicating both would produce two copies of the descendant.
  std::vector<nlohmann::json> ops;
  ops.reserve(targets.size());
  for (const auto& targetUUID : targets)
  {
    const auto object = objectManager->getObjectByUUID(targetUUID);
    if (!object)
    {
      continue;
    }

    bool hasSelectedAncestor = false;
    for (auto ancestor = object->getParent(); ancestor; ancestor = ancestor->getParent())
    {
      if (std::ranges::find(targets, ancestor->getUUID()) != targets.end())
      {
        hasSelectedAncestor = true;
        break;
      }
    }

    if (hasSelectedAncestor)
    {
      continue;
    }

    const auto duplicate = newUuid();
    ops.push_back(replication::buildDuplicateObject(targetUUID, &duplicate));
  }

  if (ops.empty())
  {
    return false;
  }

  m_sceneEditCallback(replication::buildBatch(ops));
  return true;
}

void ObjectGUIManager::requestDeleteSelection()
{
  if (!m_editable || m_selection->kind() != EditorSelection::Kind::Object || m_selection->empty())
  {
    return;
  }

  performDelete({ m_selection->items().begin(), m_selection->items().end() });
}

bool ObjectGUIManager::duplicateSelection(const ObjectManager* objectManager)
{
  if (!m_editable || m_selection->kind() != EditorSelection::Kind::Object || m_selection->empty())
  {
    return false;
  }

  return performDuplicate(objectManager, { m_selection->items().begin(), m_selection->items().end() });
}

bool ObjectGUIManager::canCopySelection() const
{
  return m_selection->kind() == EditorSelection::Kind::Object && !m_selection->empty();
}

bool ObjectGUIManager::canCutSelection() const
{
  return m_editable && canCopySelection();
}

bool ObjectGUIManager::canPaste(const ObjectManager* objectManager) const
{
  return m_editable && objectManager != nullptr;
}

void ObjectGUIManager::copySelection(const ObjectManager* objectManager)
{
  if (objectManager && canCopySelection())
  {
    performCopy(*objectManager, { m_selection->items().begin(), m_selection->items().end() });
  }
}

void ObjectGUIManager::cutSelection(const ObjectManager* objectManager)
{
  if (objectManager && canCutSelection())
  {
    performCut(*objectManager, { m_selection->items().begin(), m_selection->items().end() });
  }
}

void ObjectGUIManager::pasteClipboard(const ObjectManager* objectManager)
{
  if (!canPaste(objectManager))
  {
    return;
  }

  const auto primary = m_selection->objectUUID();
  const auto beside = primary ? objectManager->getObjectByUUID(*primary) : nullptr;
  performPaste(*objectManager, beside ? beside->getParent() : nullptr);
}

bool ObjectGUIManager::performCopy(const ObjectManager& objectManager, const std::vector<uuids::uuid>& targets)
{
  const auto text = objectClipboard::copyText(objectManager, targets);
  if (!text)
  {
    Log::warn(LogCategory::editor, "The objects could not be copied to the clipboard.");
    return false;
  }

  ImGui::SetClipboardText(text->c_str());

  // A write can fail without saying so, and a cut must not remove what the clipboard did not take.
  const char* held = ImGui::GetClipboardText();
  if (!held || *text != held)
  {
    Log::warn(LogCategory::editor, "The clipboard did not take the copied objects.");
    return false;
  }

  return true;
}

void ObjectGUIManager::performCut(const ObjectManager& objectManager, const std::vector<uuids::uuid>& targets)
{
  if (!m_sceneEditCallback || !performCopy(objectManager, targets))
  {
    return;
  }

  const auto removed = objectClipboard::topObjects(objectManager, targets);
  std::vector<nlohmann::json> ops;
  ops.reserve(removed.size());
  for (const auto& object : removed)
  {
    ops.push_back(replication::buildRemoveSubtree(object->getUUID()));
  }
  m_sceneEditCallback(ops.size() == 1 ? ops.front() : replication::buildBatch(ops));

  if (m_selection->kind() == EditorSelection::Kind::Object)
  {
    for (const auto& object : removed)
    {
      forgetSubtree(*m_selection, *object);
    }
  }
}

void ObjectGUIManager::performPaste(const ObjectManager& objectManager, const std::shared_ptr<Object>& parent)
{
  const char* text = ImGui::GetClipboardText();
  const auto paste = objectClipboard::pasteEdit(text ? text : "", objectManager, parent);
  if (!paste.edit)
  {
    Log::warn(LogCategory::editor, paste.error);
    return;
  }

  sendCreation(*paste.edit);
}

void ObjectGUIManager::displayRowMenu(const std::shared_ptr<Object>& row)
{
  const auto& objectManager = *row->getManager();

  if (m_editable && ImGui::MenuItem("Add Child"))
  {
    const auto parent = row->getUUID();
    const auto created = newUuid();
    sendCreation(replication::buildAddObject("Object", &parent, &created));
  }

  if (m_editable && ImGui::MenuItem("Cut"))
  {
    performCut(objectManager, targetsFor(row));
  }

  if (ImGui::MenuItem("Copy"))
  {
    performCopy(objectManager, targetsFor(row));
  }

  if (!m_editable)
  {
    return;
  }

  if (ImGui::MenuItem("Paste"))
  {
    performPaste(objectManager, row->getParent());
  }

  if (ImGui::MenuItem("Paste as Child"))
  {
    performPaste(objectManager, row);
  }

  if (ImGui::MenuItem("Duplicate"))
  {
    performDuplicate(&objectManager, targetsFor(row));
  }

  if (ImGui::MenuItem("Save as Prefab"))
  {
    saveAsPrefab(row);
  }

  if (ImGui::MenuItem("Delete"))
  {
    performDelete(targetsFor(row));
  }
}

void ObjectGUIManager::setSceneEditCallback(SceneEditCallback callback)
{
  m_sceneEditCallback = std::move(callback);
}

void ObjectGUIManager::setAddAssetCallback(AddAssetCallback callback)
{
  m_addAssetCallback = std::move(callback);
}

void ObjectGUIManager::setSelection(std::shared_ptr<EditorSelection> selection)
{
  m_selection = std::move(selection);
}

void ObjectGUIManager::setEditable(const bool editable)
{
  m_editable = editable;
}

void ObjectGUIManager::setReadOnlyNotice(const char* notice)
{
  m_readOnlyNotice = notice ? notice : "Read-only - server is not in edit mode";
}

void ObjectGUIManager::setSettings(SettingsStore* settings)
{
  m_settings = settings;

  if (m_settings)
  {
    m_sortMode = parseSortMode(m_settings->get<std::string>(sortModeKey, "authored"));
  }
}

ObjectGUIManager::SortMode ObjectGUIManager::sortMode() const
{
  return m_sortMode;
}

void ObjectGUIManager::setSortMode(const SortMode mode)
{
  if (m_sortMode == mode)
  {
    return;
  }

  m_sortMode = mode;

  if (m_settings)
  {
    m_settings->set(sortModeKey, std::string(sortModeToString(mode)));
  }
}

void ObjectGUIManager::revealObject(const uuids::uuid& uuid)
{
  m_pendingReveal = uuid;
}

void ObjectGUIManager::displaySearchField()
{
  if (gc::searchField("##ObjectSearch", m_search, sizeof(m_search), "Search objects"))
  {
    onSearchEdited();
  }

  revealAfterSearch();
}

void ObjectGUIManager::onSearchEdited()
{
  const bool wasActive = m_treeSearch.active();
  if (!m_treeSearch.setQuery(m_search))
  {
    return;
  }

  m_openMatches = m_treeSearch.active();
  m_revealOnSearchExit = wasActive && !m_treeSearch.active();
}

void ObjectGUIManager::revealAfterSearch()
{
  // Revealing while the field is still in use could scroll it out of view.
  if (!m_revealOnSearchExit || ImGui::GetActiveID() == ImGui::GetID("##ObjectSearch"))
  {
    return;
  }

  m_revealOnSearchExit = false;

  // A click in this panel is aimed at something on screen, which a scroll would move.
  const bool clickedHere = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
    (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right));
  if (const auto primary = m_selection->objectUUID(); primary && !clickedHere)
  {
    revealObject(*primary);
  }
}

void ObjectGUIManager::sendCreation(const nlohmann::json& edit)
{
  if (!m_sceneEditCallback)
  {
    return;
  }

  m_sceneEditCallback(edit);
  // The new object's name rarely matches the search, so it would arrive unseen.
  m_clearSearchRequested = true;
}

void ObjectGUIManager::clearSearch()
{
  m_search[0] = '\0';
  m_treeSearch.setQuery(m_search);

  // An active field edits its own copy of the text, which would come back over the cleared buffer.
  const ImGuiID field = ImGui::GetID("##ObjectSearch");
  if (auto* state = ImGui::GetInputTextState(field); state && ImGui::GetActiveID() == field)
  {
    state->ReloadUserBufAndMoveToEnd();
  }
}

void ObjectGUIManager::resolveReveal(const ObjectManager* objectManager, const bool windowVisible)
{
  m_reveal.reset();
  if (!m_pendingReveal)
  {
    return;
  }

  const auto object = objectManager ? objectManager->getObjectByUUID(*m_pendingReveal) : nullptr;
  if (!object || m_selection->kind() != EditorSelection::Kind::Object || !m_selection->contains(*m_pendingReveal))
  {
    m_pendingReveal.reset();
    return;
  }

  if (!windowVisible)
  {
    return;
  }

  if (isHiddenBySearch(*object))
  {
    clearSearch();
  }

  m_reveal = Reveal{ *m_pendingReveal, objectTreeSearch::ancestorsOf(object) };
  m_pendingReveal.reset();
}

int ObjectGUIManager::prepareRowOpenState(const uuids::uuid& uuid, const bool isLeaf) const
{
  ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_None;

  // A search keeps its own open state, so the user's is as they left it when the search is cleared.
  if (m_treeSearch.active())
  {
    ImGui::SetNextItemStorageID(ImGui::GetID("##searchNode"));
    flags = ImGuiTreeNodeFlags_DefaultOpen;

    if (m_openMatches && !isLeaf)
    {
      ImGui::SetNextItemOpen(true);
    }
  }

  if (m_reveal && std::ranges::find(m_reveal->ancestors, uuid) != m_reveal->ancestors.end())
  {
    ImGui::SetNextItemOpen(true);
  }

  return flags;
}

bool ObjectGUIManager::isHiddenBySearch(const Object& object) const
{
  return m_treeSearch.active() && !m_treeSearch.isShown(object.getUUID());
}

bool ObjectGUIManager::isLeafRow(const Object& object) const
{
  return std::ranges::all_of(object.getChildren(), [this](const std::shared_ptr<Object>& child) {
    return isHiddenBySearch(*child);
  });
}

void ObjectGUIManager::displaySiblings(const std::shared_ptr<Object>& parent,
                                       const std::vector<std::shared_ptr<Object>>& siblings)
{
  std::vector<std::shared_ptr<Object>> scratch;
  const auto& sorted = sortedForDisplay(siblings, m_sortMode, scratch);

  displayReorderDropZone(parent, 0);
  for (std::size_t i = 0; i < sorted.size(); ++i)
  {
    if (!isHiddenBySearch(*sorted[i]))
    {
      displayObjectTree(sorted[i]);
    }
    displayReorderDropZone(parent, i + 1);
  }
}

void ObjectGUIManager::displayGui(const ObjectManager* objectManager)
{
  const bool windowVisible = ImGui::Begin("Objects");

  if (m_clearSearchRequested)
  {
    clearSearch();
    m_clearSearchRequested = false;
  }

  // A fresh snapshot rebuilds every Object behind a new shared_ptr; the selection only keeps uuids
  // (never a pointer), so this drops the ones that no longer resolve to anything rather than leaving
  // them to linger as a selection nothing on screen matches.
  if (objectManager && m_selection->kind() == EditorSelection::Kind::Object)
  {
    m_selection->pruneMissing([objectManager](const uuids::uuid& id) {
      return objectManager->getObjectByUUID(id) != nullptr;
    });
  }

  if (!m_editable)
  {
    ImGui::TextColored(theme::scriptAmber, "%s", m_readOnlyNotice.c_str());
    ImGui::Separator();
  }

  // Section header with a right-aligned count pill (mockup: "OBJECTS  [10]").
  if (objectManager)
  {
    gc::sectionLabel("Objects");
    const float labelEndX = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + ImGui::GetScrollX();

    // Right-aligned items are placed from the far edge inward: the total pill, then the selected count.
    // Every object in the scene, not just the roots - matching the count the apps log on a snapshot.
    const auto count = std::to_string(objectManager->getAllObjects().size());
    const float pillWidth = ImGui::CalcTextSize(count.c_str()).x + 18.0f;
    const float rightEdge = ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX();

    const auto selectedLabel = m_selection->kind() == EditorSelection::Kind::Object
      ? objectTreeOrder::selectedCountLabel(m_selection->size())
      : std::string();
    if (!selectedLabel.empty())
    {
      const float spacing = ImGui::GetStyle().ItemSpacing.x;
      const float selectedWidth = ImGui::CalcTextSize(selectedLabel.c_str()).x + 18.0f;
      const float selectedStartX = rightEdge - pillWidth - selectedWidth - spacing;
      if (objectTreeOrder::pillFitsAfterLabel(labelEndX, selectedStartX, spacing))
      {
        ImGui::SameLine(selectedStartX);
        gc::pill(selectedLabel.c_str(), theme::accent, theme::accdim);
      }
    }

    ImGui::SameLine(rightEdge - pillWidth);
    gc::pill(count.c_str(), theme::t3);

    ImGui::Spacing();

    displaySearchField();

    ImGui::Spacing();

    displaySortControl();

    ImGui::Spacing();
  }

  ImGui::BeginDisabled(!m_editable || objectManager == nullptr);
  if (gc::accentButton("New Object", gc::SecIcon::plus))
  {
    const auto created = newUuid();
    sendCreation(replication::buildAddObject("Object", nullptr, &created));
  }
  ImGui::EndDisabled();

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  if (objectManager)
  {
    m_treeSearch.update(objectManager->getObjects());
  }
  resolveReveal(objectManager, windowVisible);

  if (objectManager)
  {
    if (const auto dragged = draggedObject(objectManager))
    {
      m_moved = objectTreeMove::movedObjects(*m_selection, *objectManager, dragged->getUUID());
    }
    m_visibleOrder.clear();

    if (m_treeSearch.active() && !m_treeSearch.anyShown())
    {
      gc::emptyState(gc::SecIcon::search, "No matches", "Try another name.");
    }
    displaySiblings(nullptr, objectManager->getObjects());

    // A Shift-click range needs the full on-screen order, which isn't known until every row above has
    // been visited - so the click a row registered this frame is only resolved now.
    applyPendingClick();
    applyHeldClick();
    handleSelectAll(objectManager);

    // The empty area below the tree is the scene root: drop an object there to reparent it to the root,
    // or a prefab from the asset browser to instantiate it.
    ImGui::Dummy(ImGui::GetContentRegionAvail());
    if (m_editable && ImGui::BeginDragDropTarget())
    {
      if (ImGui::AcceptDragDropPayload("object"))
      {
        sendMove(m_sceneEditCallback, objectTreeMove::moveOnto(*objectManager, m_moved, nullptr));
      }

      if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(assetDragDrop::prefab))
      {
        const std::string uuidStr(static_cast<const char*>(payload->Data), payload->DataSize);
        if (const auto prefab = uuids::uuid::from_string(uuidStr); prefab.has_value())
        {
          // The server resolves the prefab uuid to its body on disk, instantiates, and broadcasts the result.
          const auto instance = newUuid();
          sendCreation(replication::buildInstantiatePrefab(prefab.value(), nullptr, &instance));
        }
      }

      ImGui::EndDragDropTarget();
    }
  }

  ImGui::End();

  m_moved.clear();
  m_reveal.reset();
  m_openMatches = false;
}

bool ObjectGUIManager::canAcceptObjectDrop(const std::shared_ptr<Object>& target) const
{
  // The row refuses the drop instead of sending an edit the server rejects anyway.
  return objectTreeMove::accepts(m_moved, target);
}

void ObjectGUIManager::displayReorderDropZone(const std::shared_ptr<Object>& parent, const std::size_t index)
{
  if (!m_editable || m_sortMode != SortMode::authored || m_treeSearch.active())
  {
    return;
  }

  ImGui::PushID(parent ? parent->getUUIDCString() : "root");
  ImGui::PushID(static_cast<int>(index));

  constexpr float zoneHeight = 6.0f;
  const float width = ImGui::GetContentRegionAvail().x;
  const ImVec2 flowCursor = ImGui::GetCursorScreenPos();

  // The zone overlays the gap between rows rather than taking layout space, so the cursor is restored
  // afterward and row spacing stays what it was without the zones.
  const ImVec2 cursor(flowCursor.x, flowCursor.y - ImGui::GetStyle().ItemSpacing.y * 0.5f - zoneHeight * 0.5f);
  ImGui::SetCursorScreenPos(cursor);
  ImGui::InvisibleButton("##reorderZone", ImVec2(width, zoneHeight));

  // Acceptance walks the moved objects, so it is asked only of the hovered target.
  if (ImGui::BeginDragDropTarget())
  {
    if (canAcceptObjectDrop(parent))
    {
      // The insertion line is drawn whenever this block runs, which ImGui only allows while the zone
      // is the actively hovered drop target during a drag - so it doubles as the drop's visual feedback.
      ImDrawList* drawList = ImGui::GetWindowDrawList();
      const float lineY = cursor.y + zoneHeight * 0.5f;
      drawList->AddLine(ImVec2(cursor.x, lineY), ImVec2(cursor.x + width, lineY), theme::u32(theme::accent), 2.0f);

      if (ImGui::AcceptDragDropPayload("object") && !m_moved.empty())
      {
        sendMove(m_sceneEditCallback,
                 objectTreeMove::moveBetween(*m_moved.front()->getManager(), m_moved, parent, index));
      }
    }

    ImGui::EndDragDropTarget();
  }

  ImGui::SetCursorScreenPos(flowCursor);

  ImGui::PopID();
  ImGui::PopID();
}

void ObjectGUIManager::displaySortControl()
{
  ImGui::TextColored(theme::t3, "Sort");
  ImGui::SameLine();

  const char* label = m_sortMode == SortMode::alphabetical ? "A-Z" : "Authored";
  if (ImGui::SmallButton(label))
  {
    ImGui::OpenPopup("ObjectsSortMode");
  }

  if (ImGui::BeginPopup("ObjectsSortMode"))
  {
    if (ImGui::MenuItem("Authored Order", nullptr, m_sortMode == SortMode::authored))
    {
      setSortMode(SortMode::authored);
    }

    if (ImGui::MenuItem("Alphabetical", nullptr, m_sortMode == SortMode::alphabetical))
    {
      setSortMode(SortMode::alphabetical);
    }

    ImGui::EndPopup();
  }
}

namespace
{
// Whether keyboard navigation currently sits on this row's Add or Delete button (the row's id is on the stack).
bool rowButtonHasNavFocus()
{
  const ImGuiID navId = ImGui::GetCurrentContext()->NavId;

  if (navId == 0)
  {
    return false;
  }

  ImGui::PushID("addChild");
  const ImGuiID addId = ImGui::GetID("##b");
  ImGui::PopID();

  ImGui::PushID("deleteObject");
  const ImGuiID deleteId = ImGui::GetID("##b");
  ImGui::PopID();

  return navId == addId || navId == deleteId;
}
}

void ObjectGUIManager::displayObjectTree(const std::shared_ptr<Object>& object)
{
  ImGui::PushID(object->getUUIDCString());

  // Recorded in display order regardless of selection - this row is on screen either way, and a
  // Shift-click range is measured against exactly this list (see m_visibleOrder).
  m_visibleOrder.push_back(object->getUUID());

  const bool isSelected = m_selection->kind() == EditorSelection::Kind::Object &&
                           m_selection->contains(object->getUUID());
  const bool isLeaf = isLeafRow(*object);

  ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_FramePadding |
                             ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_AllowOverlap |
                             ImGuiTreeNodeFlags_OpenOnDoubleClick;
  if (isSelected)
  {
    flags |= ImGuiTreeNodeFlags_Selected;
  }
  if (isLeaf)
  {
    flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
  }

  // Empty label: we draw the icon + name ourselves so the row matches the mockup (per-type glyph + an
  // accent left-bar on the selected row). Accent-tint the node's selection/hover fills.
  ImGui::PushStyleColor(ImGuiCol_Header, theme::accdim);
  ImGui::PushStyleColor(ImGuiCol_HeaderHovered, theme::hover);
  ImGui::PushStyleColor(ImGuiCol_HeaderActive, theme::accdim);
  // Taller rows than the default frame padding so the row + its inline buttons have more breathing room.
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, 11.0f));
  flags |= prepareRowOpenState(object->getUUID(), isLeaf);
  const bool open = ImGui::TreeNodeEx("##node", flags);
  if (m_reveal && m_reveal->target == object->getUUID())
  {
    ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleCenterY);
  }
  ImGui::PopStyleVar();
  ImGui::PopStyleColor(3);

  // ImDrawList shape calls (icon, selection bar, button glyphs) do not cull, so an off-screen row skips its
  // drawing and row buttons. Its tree node, drag/drop and context menu stay submitted.
  const bool rowVisible = ImGui::IsItemVisible();

  if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
  {
    // Deferred to applyPendingClick(), once the full display order for this frame is known (a
    // Shift-click range needs it). The Inspector's ObjectInspector folds its Add Component list closed
    // on its own when it notices the selection changed, so nothing else is needed here.
    const auto& io = ImGui::GetIO();
    if (m_editable && !io.KeyCtrl && !io.KeyShift && targetsFor(object).size() > 1)
    {
      m_heldRow = object->getUUID();
    }
    else
    {
      m_pendingClick = PendingClick{ object->getUUID(), io.KeyCtrl, io.KeyShift };
    }
  }

  // Icon + name + accent selection bar, drawn over the (empty-label) node row.
  const float rowHeight = ImGui::GetItemRectMax().y - ImGui::GetItemRectMin().y;

  // The Add/Delete buttons take the row's right end only while the row is selected, hovered or holds keyboard
  // focus (itself or one of its buttons), so a narrow panel keeps room for the name the rest of the time.
  const bool showRowButtons = rowVisible && (isSelected || ImGui::IsItemFocused() || rowButtonHasNavFocus() ||
    (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax())));
  constexpr float buttonGap = 3.0f;
  constexpr float nameEndMargin = 8.0f;

  if (rowVisible)
  {
    const ImVec2 rmin = ImGui::GetItemRectMin();
    const ImVec2 rmax = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    if (isSelected)
    {
      dl->AddRectFilled(rmin, ImVec2(rmin.x + 2.5f, rmax.y), theme::u32(theme::accent));
    }

    const float tx = rmin.x + ImGui::GetTreeNodeToLabelSpacing();
    const float cy = (rmin.y + rmax.y) * 0.5f;
    gc::drawSecIcon(dl, ImVec2(tx + 8.0f, cy), 16.0f, iconForObject(object), theme::u32(theme::t2));

    const float textX = tx + 22.0f;
    const float buttonsWidth = showRowButtons ? rowHeight * 2.0f + buttonGap : 0.0f;
    const float nameMax = rmax.x - textX - buttonsWidth - nameEndMargin;
    const std::string shown = gc::ellipsize(object->getName().c_str(), nameMax);
    // A row shown only because something under it matches is dimmed.
    const bool context = m_treeSearch.active() && !m_treeSearch.isMatch(object->getUUID());
    dl->AddText(ImVec2(textX, cy - ImGui::GetTextLineHeight() * 0.5f), theme::u32(context ? theme::t3 : theme::t1),
                shown.c_str());

    if (shown != object->getName() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem))
    {
      ImGui::SetTooltip("%s", object->getName().c_str());
    }
  }

  // Drag this node onto another to reparent it (drop on empty space in the window reparents to root).
  // Reparenting is a mutation, so it's only available when the server is editable.
  if (m_editable && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID))
  {
    const std::string uuidStr = uuids::to_string(object->getUUID());
    ImGui::SetDragDropPayload("object", uuidStr.c_str(), uuidStr.size());
    // Empty only on the drag's first frame, before the frame start can see the payload.
    if (m_moved.empty())
    {
      m_moved = objectTreeMove::movedObjects(*m_selection, *object->getManager(), object->getUUID());
    }
    if (m_moved.size() > 1)
    {
      ImGui::Text("%d objects", static_cast<int>(m_moved.size()));
    }
    else if (!m_moved.empty())
    {
      ImGui::TextUnformatted(m_moved.front()->getName().c_str());
    }
    ImGui::EndDragDropSource();
  }

  if (m_editable && ImGui::BeginDragDropTarget())
  {
    // Acceptance walks the moved objects, so it is asked only of the hovered row.
    if (canAcceptObjectDrop(object) && ImGui::AcceptDragDropPayload("object"))
    {
      sendMove(m_sceneEditCallback, objectTreeMove::moveOnto(*object->getManager(), m_moved, object));
    }

    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(assetDragDrop::prefab))
    {
      const std::string uuidStr(static_cast<const char*>(payload->Data), payload->DataSize);
      if (const auto prefab = uuids::uuid::from_string(uuidStr); prefab.has_value())
      {
        // Same op as the empty-space drop, but with this row as the parent instead of the scene root.
        const auto parent = object->getUUID();
        const auto instance = newUuid();
        sendCreation(replication::buildInstantiatePrefab(prefab.value(), &parent, &instance));
      }
    }

    ImGui::EndDragDropTarget();
  }

  if (ImGui::BeginPopupContextItem())
  {
    displayRowMenu(object);
    ImGui::EndPopup();
  }

  // Add/Delete Buttons, flush to the right edge of the row.
  if (showRowButtons)
  {
    ImGui::SameLine();

    const float buttonWidth = rowHeight;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - buttonWidth * 2.0f - buttonGap);

    ImGui::SetNextItemAllowOverlap();
    if (gc::rowIconButton("addChild", gc::SecIcon::plus, false, buttonWidth, rowHeight))
    {
      const auto parent = object->getUUID();
      const auto created = newUuid();
      sendCreation(replication::buildAddObject("Object", &parent, &created));
    }

    ImGui::SameLine(0.0f, buttonGap);

    ImGui::SetNextItemAllowOverlap();
    if (gc::rowIconButton("deleteObject", gc::SecIcon::minus, true, buttonWidth, rowHeight))
    {
      performDelete(targetsFor(object));
    }
  }

  if (open && !isLeaf)
  {
    displaySiblings(object, object->getChildren());
    ImGui::TreePop();
  }

  ImGui::PopID();
}

void ObjectGUIManager::applyPendingClick()
{
  if (!m_pendingClick.has_value())
  {
    return;
  }

  const auto [uuid, ctrl, shift] = m_pendingClick.value();
  m_pendingClick.reset();

  // Shift-click (plain or Ctrl+Shift): select/add the contiguous range from the anchor to this row, in
  // the tree's current display order. The anchor itself doesn't move, so repeated Shift-clicks keep
  // extending from the same start.
  if (shift && m_rangeAnchor.has_value())
  {
    const auto range = rangeBetween(m_visibleOrder, m_rangeAnchor.value(), uuid);
    if (!ctrl)
    {
      m_selection->clear();
    }
    for (const auto& id : range)
    {
      m_selection->addObject(id);
    }

    // The anchor wasn't on screen (deleted, or hidden behind a collapsed ancestor) - rangeBetween fell
    // back to just this row, so start the next range from here instead of repeating the same fallback.
    if (range.size() == 1)
    {
      m_rangeAnchor = uuid;
    }
    return;
  }

  if (ctrl)
  {
    m_selection->toggleObject(uuid);
  }
  else
  {
    m_selection->selectObject(uuid);
  }
  m_rangeAnchor = uuid;
}

void ObjectGUIManager::applyHeldClick()
{
  if (!m_heldRow.has_value())
  {
    return;
  }

  const bool dragging = ImGui::GetDragDropPayload() != nullptr;
  if (!dragging && ImGui::IsMouseDown(ImGuiMouseButton_Left))
  {
    return;
  }

  if (!dragging && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
  {
    m_selection->selectObject(m_heldRow.value());
    m_rangeAnchor = m_heldRow;
  }

  m_heldRow.reset();
}

void ObjectGUIManager::handleSelectAll(const ObjectManager* objectManager)
{
  if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || ImGui::GetIO().WantTextInput ||
      !ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_A))
  {
    return;
  }

  auto all = objectTreeOrder::depthFirstOrder(objectManager->getObjects(), m_sortMode);
  // Only the matches, not the rows shown for context. A match's own hidden children still go with it in a
  // Delete.
  if (m_treeSearch.active())
  {
    std::erase_if(all, [this](const uuids::uuid& id) { return !m_treeSearch.isMatch(id); });
  }
  if (all.empty())
  {
    return;
  }

  m_selection->clear();
  for (const auto& id : all)
  {
    m_selection->addObject(id);
  }
  m_rangeAnchor = all.front();
}

void ObjectGUIManager::saveAsPrefab(const std::shared_ptr<Object>& object) const
{
  if (!m_addAssetCallback)
  {
    return;
  }

  // The prefab body is the object's own serialize() blob, carried inline in the asset record - there is no
  // file on disk, so it travels with the project and reaches a server that shares no filesystem with us.
  //
  // Prefabs are keyed by display name: saving over an existing name updates that prefab's body in place
  // (keeping its uuid) rather than adding a second one. The uuid here is only used when the name is new.
  m_addAssetCallback({
    { "assetType", "prefab" },
    { "uuid", uuids::to_string(newUuid()) },
    { "name", object->getName() },
    { "body", object->serialize().dump() }
  });
}
