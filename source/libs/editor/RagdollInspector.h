#ifndef RAGDOLLINSPECTOR_H
#define RAGDOLLINSPECTOR_H

#include "RagdollEdits.h"
#include <uuid.h>
#include <string>
#include <vector>

struct AssetRecord;
class AssetRegistry;

// The Inspector's body for a ragdoll asset: the bodies and the selected one's settings. It only draws;
// RagdollEdits decides what an edit does and when it commits.
class RagdollInspector {
public:
  void setCommitCallback(RagdollEdits::CommitCallback callback);

  void setAssetRegistry(const AssetRegistry* registry);

  // When false (read-only server), bodies can be looked at but not changed.
  void setEditable(bool editable);

  void display(const AssetRecord& record);

  // Commits an edit still pending, for the frames that do not draw a ragdoll.
  void settle();

  [[nodiscard]] bool hasPendingEdit() const;

private:
  RagdollEdits m_edits;
  RagdollRotationField m_rotation;
  const AssetRegistry* m_assetRegistry = nullptr;
  bool m_editable = true;
  bool m_scrollToSelected = false;   // set when code, not a click, changes the selection

  void displayBodyList(const std::vector<RagdollRow>& rows);

  void displaySelectedBody(const RagdollRow& row);

  void displayShape(RagdollShape& shape, bool& edited);

  static void displayJoint(RagdollJoint& joint, bool& edited);

  void displayActions(const Skeleton& skeleton);

  void displayAddBone(const Skeleton& skeleton);
};

#endif //RAGDOLLINSPECTOR_H
