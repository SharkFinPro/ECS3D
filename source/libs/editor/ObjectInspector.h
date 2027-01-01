#ifndef OBJECTINSPECTOR_H
#define OBJECTINSPECTOR_H

#include "ComponentSnapshot.h"
#include "ObjectNameField.h"
#include "components/StaticMeshRebuild.h"
#include <edits/EditCommand.h>
#include <objects/ComponentFieldDelta.h>
#include <nlohmann/json_fwd.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>
#include <uuid.h>

class AssetRegistry;
class Object;
class Component;
class ComponentEditor;

// The Inspector's renderer for the Object selection kind: the object's name field, Highlight toggle,
// component + script widgets (via ComponentEditor), Add Component, and the script drop zone. Extracted
// from ObjectGUIManager so the panel can dispatch per selection kind; it reports edits back through three
// callbacks:
//   - a component VALUE change -> EditCallback(objectUUID, component), every frame the value moves
//   - the same change once it is FINISHED -> EditCommittedCallback(objectUUID, before, after), or for a
//     multi-selection MultiEditCommittedCallback(one command per changed object)
//   - a STRUCTURAL change (rename / add / remove component, add script) -> SceneEditCallback(<edit json>)
class ObjectInspector {
public:
  using EditCallback = std::function<void(const uuids::uuid& objectUUID, const std::shared_ptr<Component>& component)>;
  using SceneEditCallback = std::function<void(const nlohmann::json& edit)>;

  // One finished user action rather than one per frame: a widget edits the component in place, so a
  // slider drag fires EditCallback every frame and leaves nothing to read the pre-drag state from. The
  // pair here is the whole gesture - the value before the first frame of it, and the value it settled on.
  using EditCommittedCallback = std::function<void(const uuids::uuid& objectUUID,
                                                   const nlohmann::json& before,
                                                   const nlohmann::json& after)>;

  // A finished gesture on a multi-selection: the componentEdit commands of the objects it changed, never empty.
  using MultiEditCommittedCallback = std::function<void(std::vector<edits::EditCommand> commands)>;

  // Fires once a gesture has ended, after any committed-edit callback for it, including one that ended where it
  // started and so committed nothing.
  using GestureEndedCallback = std::function<void()>;

  explicit ObjectInspector(std::shared_ptr<ComponentEditor> componentEditor);

  void setEditCallback(EditCallback callback);

  void setEditCommittedCallback(EditCommittedCallback callback);

  void setMultiEditCommittedCallback(MultiEditCommittedCallback callback);

  void setGestureEndedCallback(GestureEndedCallback callback);

  // Fires for a frame of a gesture that changed a component and sent nothing, so the change is not lost unnoticed.
  void setEditHeldCallback(std::function<void()> callback);

  void setSceneEditCallback(SceneEditCallback callback);

  // Where Add Component reads a model's geometry for a static mesh collider.
  void setModelShapeReader(ModelShapeReader reader);

  void setAssetRegistry(const AssetRegistry* registry);

  void setEditable(bool editable);

  // When false, the "Highlight Object" checkbox at the top is omitted. The Highlight toggle only means
  // something for a live scene object (it drives the viewport highlight); the AssetInspector reuses this
  // inspector to edit a detached prefab body, where there is nothing to highlight.
  void setShowHighlightToggle(bool show);

  // The right-aligned type chip in the panel header (icon pill), drawn on the current header row.
  void displayTypeChip(const std::shared_ptr<Object>& object) const;

  // The object body: Highlight toggle, name, components, Add Component, scripts + drop zone.
  void display(const std::shared_ptr<Object>& object);

  // The multi-selection body: the components common to every object in `objects` (by componentSignature -
  // a collider's subtype, a script's class name), each rendered once against the first object and applied
  // to the rest as a field-level delta (see ComponentFieldDelta.h). No Add/Remove Component or name field:
  // those would act on a single object, so they are omitted rather than silently applying to one.
  // `objects` must hold at least two objects.
  void displayMulti(const std::vector<std::shared_ptr<Object>>& objects);

  // Hands any gathered before/after pair(s) to the committed-edit callback and clears them - both the
  // single-selection gesture and any multi-selection one in flight. display()/displayMulti() do this
  // themselves once a gesture ends; the panel has to call it on the frames it does NOT reach either (
  // nothing selected, an asset selected, the selected object gone), or the pair would sit there and be
  // reported against whatever is inspected next. A name typed but not yet sent is sent here too, so do not
  // call it on a frame that goes on to draw the same object (use commitPendingMultiEdit() for that).
  void commitPendingEdit();

  // Flushes m_multiPendingEdits: one MultiEditCommittedCallback for the objects whose before/after actually differ.
  void commitPendingMultiEdit();

  [[nodiscard]] bool highlightEnabled() const { return m_highlightObject; }

  // The objects whose Transform a widget gesture in progress has changed.
  [[nodiscard]] std::vector<uuids::uuid> editedObjects() const;

  // Whether a gesture in progress has changed a component without sending it yet (see isSentOnce).
  [[nodiscard]] bool hasUnsentEdit() const;

private:
  std::shared_ptr<ComponentEditor> m_componentEditor;

  EditCallback m_editCallback;
  EditCommittedCallback m_editCommittedCallback;
  MultiEditCommittedCallback m_multiEditCommittedCallback;
  GestureEndedCallback m_gestureEndedCallback;
  SceneEditCallback m_sceneEditCallback;
  std::function<void()> m_editHeldCallback;
  ModelShapeReader m_modelShapeReader;

  // The edit being gathered: which component is moving and what it looked like before the gesture
  // started.
  struct PendingEdit {
    uuids::uuid objectUUID;
    std::weak_ptr<Component> component;
    ComponentSnapshot before;
    ComponentSnapshot after;
    // The server has not seen the gesture yet.
    bool unsent = false;
  };

  std::optional<PendingEdit> m_pendingEdit;

  // The multi-selection counterpart of m_pendingEdit: one entry per object sharing the component
  // signature currently being gathered (m_multiPendingSignature says which). Cleared together on commit.
  std::optional<std::string> m_multiPendingSignature;
  std::vector<PendingEdit> m_multiPendingEdits;
  std::optional<componentFieldDelta::MultiEditGesture> m_multiGesture;

  // Set once a per-object apply has failed in the current gesture, so a drag warns once, not every frame.
  bool m_multiApplyWarned = false;

  // A cheap fingerprint of the multi-selection's object uuids (order-preserving), so displayMulti can tell
  // the selection changed and flush whatever gesture was in flight before it attaches to the new one.
  std::optional<std::string> m_multiSelectionKey;

  // The component whose header was right-clicked, and the selection it was clicked in.
  struct ComponentMenu {
    std::string signature;
    std::string selectionKey;
    bool opening = true;
  };

  std::optional<ComponentMenu> m_componentMenu;

  const AssetRegistry* m_assetRegistry = nullptr;

  // False when the connected server is read-only (not in edit mode); gates the mutating UI.
  bool m_editable = true;

  // Buffer for in-place name editing. The rename is sent once, when the field is left (see ObjectNameField).
  std::string m_nameEditBuffer;
  ObjectNameField m_nameField;

  bool m_highlightObject = true;

  // Whether to draw the Highlight toggle (see setShowHighlightToggle).
  bool m_showHighlightToggle = true;

  // Components whose deletion we've already sent (markedAsDeleted persists until the server's answer
  // removes the component), so we don't re-send the same removeComponent every frame. Keyed by the
  // owning object's uuid plus the component's type identity (see componentIdentity in the .cpp),
  // never by address: an address can be reused by a same-size allocation right after a free
  // (TransientObject::rebuild, replication::applySceneEdit's add/remove component path), which would
  // silently swallow a later removal for an unrelated component landing at the same address. Entries
  // are dropped once confirmed (the component's slot is gone from the object) and on selection change.
  std::unordered_set<std::string> m_pendingRemovals;

  bool m_showComponentSelector = false;

  void displayAddComponent(const std::shared_ptr<Object>& object);

  void displayScriptDragDropArea(float dropZoneStartY, const std::shared_ptr<Object>& object) const;

  void displayComponent(const uuids::uuid& objectUUID, const std::shared_ptr<Component>& component);

  // Renders one component signature common to every object in `objects` against objects[0]'s component,
  // then copies the fields the user acted on or changed to the rest of `objects`' own components (see
  // componentFieldDelta::MultiEditGesture). `objects` is the whole multi-selection, all of which are guaranteed to
  // carry `signature` (displayMulti only calls this for common signatures).
  void displayMultiComponent(const std::vector<std::shared_ptr<Object>>& objects, const std::string& signature);

  // Call right after a component's handler, with the cursor position from before it.
  void noteHeaderRightClick(const std::shared_ptr<Component>& component, float headerX, float headerY);

  // The Copy Component / Paste Values popup. Call outside any BeginDisabled.
  void displayComponentMenu(const std::vector<std::shared_ptr<Object>>& objects);

  void copyComponent(const std::shared_ptr<Component>& component) const;

  // nullopt when the object's component refuses the values or already has them.
  [[nodiscard]] std::optional<PendingEdit> pasteOnto(const std::shared_ptr<Object>& object,
                                                     const std::string& signature, const nlohmann::json& source,
                                                     bool& warned) const;

  // Pastes the clipboard onto the component matching `signature` on every object, as one undo step.
  void pasteComponentValues(const std::vector<std::shared_ptr<Object>>& objects, const std::string& signature);

  // Gives every object from `first` on its state for this frame of the multi-selection gesture, and sends it. The
  // primary object (0) is one of them only when the gesture moves it back.
  void applyMultiGesture(const std::vector<std::shared_ptr<Object>>& objects,
                         const std::vector<std::shared_ptr<Component>>& components, std::size_t first);

  [[nodiscard]] bool canSendName() const { return m_editable && m_sceneEditCallback; }

  void sendNameRenames(const std::vector<ObjectNameField::Rename>& renames) const;

  void leaveNameField();

  // Both kinds of in-flight component gesture, not the name.
  void commitGestures();

  // Sends a frame of a gesture, unless the component's gesture is sent once, when it ends.
  void sendGestureFrame(PendingEdit& edit, const std::shared_ptr<Component>& component) const;

  // Sends what a finished gesture still holds back. False when there is nothing to record: it ended where it
  // started, or its component went before it could be sent.
  [[nodiscard]] bool sendGestureResult(const PendingEdit& edit) const;

  // Once for the gesture, however many of its edits lost their component before they could be sent.
  static void warnOfDroppedEdits(std::span<const PendingEdit> edits);

  // Report one finished gesture: a single object's, or a multi-selection's.
  void commitEdit(const PendingEdit& edit) const;

  void commitEdits(const std::vector<PendingEdit>& pending) const;
};

#endif //OBJECTINSPECTOR_H
