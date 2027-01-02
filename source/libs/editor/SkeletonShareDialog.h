#ifndef SKELETONSHAREDIALOG_H
#define SKELETONSHAREDIALOG_H

#include "RigImportFlow.h"
#include <uuid.h>
#include <optional>

// The modal asking whether an imported rig shares a skeleton of the project.
class SkeletonShareDialog {
public:
  struct Answer {
    uuids::uuid question;
    std::optional<uuids::uuid> skeleton;  // nothing keeps the rig separate
  };

  // Called every frame, hidden GUI or not, with the question to show, if any.
  [[nodiscard]] std::optional<Answer> display(const std::optional<RigImportFlow::Question>& question);

private:
  uuids::uuid m_skeleton{};  // the one picked in the list
  // Whether the list is open, and so takes Enter and Escape for itself.
  bool m_listOpen = false;

  void displaySkeletons(const RigImportFlow::Question& question);

  [[nodiscard]] std::optional<Answer> displayButtons(const RigImportFlow::Question& question,
                                                     bool keysFree) const;
};

#endif //SKELETONSHAREDIALOG_H
