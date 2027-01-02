#ifndef SUBMISSIONBATCH_H
#define SUBMISSIONBATCH_H

#include "RenderComponents.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace vke {
  class RiggedObject;
}

// What the pass that runs on the renderer's workers found for one scene entry, for the pass that gathers the
// submissions in entry order.
template <typename RenderObject, typename ViewMask>
struct PreparedEntry {
  // The cached render object, already given the current transform and surface; null where there is none to submit or
  // the asset cache has to resolve it first. It and object are kept while the entry is not redone.
  const std::shared_ptr<RenderObject>* renderObject = nullptr;
  // What is submitted: what renderObject points to, so gathering does not load the cache's entry, or what the last
  // visit returned.
  RenderObject* object = nullptr;
  // Set instead of renderObject where the cached object is a rig, which is posed and submitted apart every frame.
  const std::shared_ptr<vke::RiggedObject>* rig = nullptr;
  std::optional<ViewMask> views;
  bool resolvesModel = false;
  bool rendersCollider = false;
  bool highlighted = false;
  // Has work for the calling thread beyond submitting object.
  bool needsVisit = false;
  // Which views draw it depends on the player owning the object, which changes without a journal note.
  bool viewsFollowOwner = false;
};

// Whether an entry with a transform has work for the calling thread beyond submitting the object prepared for it. A
// scene that repeats a uuid visits all of them, as each render object has to be kept alive there.
template <typename RenderObject, typename ViewMask>
[[nodiscard]] bool entryNeedsVisit(const RenderComponents& components,
                                   const PreparedEntry<RenderObject, ViewMask>& prepared, const bool sceneRepeatsUuids,
                                   const bool holdsColliderGizmo)
{
  return sceneRepeatsUuids || holdsColliderGizmo || prepared.resolvesModel || prepared.highlighted ||
         prepared.rendersCollider || prepared.rig || components.lightRenderer || components.terrain;
}

// What a gather did to the submissions since the changes were last taken.
struct SubmissionChanges {
  // The array was built again, so its places need not hold what they did.
  bool rebuilt = false;
  // Where not rebuilt, the places that now hold another object or view mask. A place may be named twice.
  std::span<const uint32_t> patched;
};

// The submissions of a scene's entries, in entry order, kept between frames. visit(index) is called for an entry that
// needs it and returns what to submit, or null.
template <typename Entry, typename Submission>
class SubmissionBatch {
public:
  // Visits every entry that needs it and gathers all of them.
  template <typename Visit>
  void gatherAll(const std::span<Entry> entries, Visit&& visit)
  {
    for (std::size_t index = 0; index < entries.size(); ++index)
    {
      if (entries[index].needsVisit)
      {
        entries[index].object = visit(index);
      }
    }

    rebuild(entries);
  }

  // As gatherAll, where only the entries at indices, ascending and each once, changed since the last gather of the
  // same number of entries.
  template <typename Visit>
  void gather(const std::span<Entry> entries, const std::span<const uint32_t> indices, Visit&& visit)
  {
    bool membershipChanged = false;

    for (const auto index : indices)
    {
      auto& entry = entries[index];

      if (entry.needsVisit)
      {
        entry.object = visit(index);
      }

      const auto slot = m_slots[index];

      if ((slot != noSlot) != (entry.object != nullptr))
      {
        membershipChanged = true;
      }
      else if (entry.object && !membershipChanged)
      {
        patch(slot, submissionOf(entry));
      }
    }

    if (membershipChanged)
    {
      rebuild(entries);
    }
  }

  [[nodiscard]] const std::vector<Submission>& submissions() const { return m_submissions; }

  // The patched places are good until the next call.
  [[nodiscard]] SubmissionChanges takeChanges()
  {
    m_taken.swap(m_patched);
    m_patched.clear();

    return { std::exchange(m_rebuilt, false), m_taken };
  }

private:
  static constexpr uint32_t noSlot = std::numeric_limits<uint32_t>::max();

  [[nodiscard]] static Submission submissionOf(const Entry& entry)
  {
    return { .object = entry.object, .viewMask = *entry.views, .pickable = true };
  }

  void patch(const uint32_t slot, const Submission& submission)
  {
    auto& current = m_submissions[slot];

    if (current.object != submission.object || current.viewMask != submission.viewMask)
    {
      m_patched.push_back(slot);
    }

    current = submission;
  }

  void rebuild(const std::span<const Entry> entries)
  {
    m_rebuilt = true;
    m_patched.clear();
    m_submissions.clear();
    m_slots.assign(entries.size(), noSlot);

    for (std::size_t index = 0; index < entries.size(); ++index)
    {
      if (entries[index].object)
      {
        m_slots[index] = static_cast<uint32_t>(m_submissions.size());
        m_submissions.push_back(submissionOf(entries[index]));
      }
    }
  }

  std::vector<Submission> m_submissions;
  // By entry, its place in m_submissions.
  std::vector<uint32_t> m_slots;
  std::vector<uint32_t> m_patched;
  std::vector<uint32_t> m_taken;
  bool m_rebuilt = false;
};

// Which entries to prepare and gather again each frame: those that changed, and those whose last result does not hold
// until a change is noted.
class EntryRedoList {
public:
  void redoAll(const std::size_t count)
  {
    m_indices.resize(count);
    std::iota(m_indices.begin(), m_indices.end(), 0u);
    m_all = true;
  }

  // changed is in any order, each once.
  void redoChanged(const std::span<const uint32_t> changed)
  {
    m_changed.assign(changed.begin(), changed.end());
    std::ranges::sort(m_changed);

    m_indices.clear();
    std::set_union(m_changed.begin(), m_changed.end(), m_unsettled.begin(), m_unsettled.end(),
                   std::back_inserter(m_indices));
    m_all = false;
  }

  // Takes what the redone entries were prepared to. Every unsettled entry is among them, so the others stay settled.
  template <typename Entry>
  void settle(const std::span<const Entry> entries)
  {
    m_unsettled.clear();

    for (const auto index : m_indices)
    {
      if (entries[index].needsVisit || entries[index].viewsFollowOwner)
      {
        m_unsettled.push_back(index);
      }
    }
  }

  // Ascending, each once.
  [[nodiscard]] std::span<const uint32_t> indices() const { return m_indices; }

  [[nodiscard]] bool isAll() const { return m_all; }

private:
  std::vector<uint32_t> m_indices;
  std::vector<uint32_t> m_unsettled;
  std::vector<uint32_t> m_changed;
  bool m_all = true;
};

#endif //SUBMISSIONBATCH_H
