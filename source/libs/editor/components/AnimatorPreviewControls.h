#ifndef ANIMATORPREVIEWCONTROLS_H
#define ANIMATORPREVIEWCONTROLS_H

#include <uuid.h>
#include <vector>

class AnimatorPreview;
class Object;

// Draws nothing unless the preview's target is the edited scene object, or one of the selected ones. They make no
// edit, and work also where the Inspector is read-only.
void drawAnimatorPreviewControls(AnimatorPreview& preview, const Object* owner,
                                 const std::vector<uuids::uuid>& selected);

#endif //ANIMATORPREVIEWCONTROLS_H
