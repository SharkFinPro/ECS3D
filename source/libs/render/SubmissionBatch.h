#ifndef SUBMISSIONBATCH_H
#define SUBMISSIONBATCH_H

#include "RenderComponents.h"
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <vector>

// What the pass that runs on the renderer's workers found for one scene entry, for the pass that gathers the
// submissions in entry order.
template <typename RenderObject, typename ViewMask>
struct PreparedEntry {
  // The cached render object, already given this frame's transform and surface; null where there is none to submit or
  // the asset cache has to resolve it first.
  const std::shared_ptr<RenderObject>* renderObject = nullptr;
  // What renderObject points to, so gathering does not load the cache's entry.
  RenderObject* object = nullptr;
  std::optional<ViewMask> views;
  bool resolvesModel = false;
  bool rendersCollider = false;
  bool highlighted = false;
  // Has work for the calling thread beyond submitting object.
  bool needsVisit = false;
};

// Whether an entry with a transform has work for the calling thread beyond submitting the object prepared for it. A
// scene that repeats a uuid visits all of them, as each render object has to be kept alive there.
template <typename RenderObject, typename ViewMask>
[[nodiscard]] bool entryNeedsVisit(const RenderComponents& components,
                                   const PreparedEntry<RenderObject, ViewMask>& prepared, const bool sceneRepeatsUuids,
                                   const bool holdsColliderGizmo)
{
  return sceneRepeatsUuids || holdsColliderGizmo || prepared.resolvesModel || prepared.highlighted ||
         prepared.rendersCollider || components.lightRenderer || components.terrain;
}

// Replaces submissions with those of the entries, in entry order. visit(index) is called for an entry that needs it and
// returns what to submit, or null; submitted(index, object) follows each submission.
template <typename Entry, typename Submission, typename Visit, typename Submitted>
void gatherSubmissions(const std::span<const Entry> entries, std::vector<Submission>& submissions, Visit&& visit,
                       Submitted&& submitted)
{
  submissions.clear();

  for (std::size_t index = 0; index < entries.size(); ++index)
  {
    const auto& entry = entries[index];
    auto* const object = entry.needsVisit ? visit(index) : entry.object;

    if (!object)
    {
      continue;
    }

    submissions.push_back({ .object = object, .viewMask = *entry.views, .pickable = true });
    submitted(index, object);
  }
}

#endif //SUBMISSIONBATCH_H
