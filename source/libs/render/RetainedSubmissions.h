#ifndef RETAINEDSUBMISSIONS_H
#define RETAINEDSUBMISSIONS_H

#include "SubmissionBatch.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

// When the tail of RetainedSubmissions moves to the batch, and when the batch is given up for a while. Each edit of
// the batch makes the renderer build its kept lists again, which costs more than submitting everything does, so joins
// are gathered up and a scene that keeps removing from the batch does without it.
class PromotionPolicy {
public:
  // How long a submission waits in the tail, the least time between such moves, and how long the batch is given up.
  static constexpr uint64_t settledFrames = 300;
  // A tail past this moves at once, as submitting it each frame costs more than the occasional edit. Not once the
  // batch was given up: what keeps changing would go back with the rest, and the batch be given up again.
  static constexpr std::size_t tailLimit = 256;
  static constexpr std::size_t tailBatchDivisor = 4;
  // A removal is an edit too, and they break even at about one frame in this many.
  static constexpr uint32_t removalPressure = 8;
  static constexpr uint32_t pressureLimit = 64;

  void advance() { ++m_frame; }

  // Takes whether a batched submission left this frame, and returns whether to give the batch up.
  [[nodiscard]] bool givesUp(const bool batchedLeft)
  {
    if (batchedLeft)
    {
      m_pressure += removalPressure;
    }
    else if (m_pressure > 0)
    {
      --m_pressure;
    }

    if (m_pressure <= pressureLimit)
    {
      return false;
    }

    m_pressure = 0;
    m_heldUntil = m_frame + settledFrames;
    m_gaveUp = true;

    return true;
  }

  [[nodiscard]] uint64_t frame() const { return m_frame; }

  // Nothing is to move to the batch.
  [[nodiscard]] bool isHeld() const { return m_frame < m_heldUntil; }

  // The whole tail is to move at once.
  [[nodiscard]] bool isOverLimit(const std::size_t tail, const std::size_t batch) const
  {
    return !m_gaveUp && tail > tailLimit + batch / tailBatchDivisor;
  }

  // oldestJoin is no later than the frame any submission in the tail joined it.
  [[nodiscard]] bool areSettledDue(const uint64_t oldestJoin) const
  {
    return m_frame >= oldestJoin + settledFrames && m_frame >= m_lastAdd + settledFrames;
  }

  void noteAdd() { m_lastAdd = m_frame; }

  void reset()
  {
    m_pressure = 0;
    m_heldUntil = 0;
    m_lastAdd = 0;
    m_gaveUp = false;
  }

private:
  uint64_t m_frame = 0;
  uint64_t m_heldUntil = 0;
  uint64_t m_lastAdd = 0;
  uint32_t m_pressure = 0;
  bool m_gaveUp = false;
};

// Splits a scene's submissions between a batch the renderer keeps and a tail submitted each frame; together they are
// always exactly the submissions. makeBatched turns a submission into what the batch's add takes.
template <typename Submission, typename Batch, typename MakeBatched>
class RetainedSubmissions {
public:
  // Called once a frame; changes are those of the submissions since the last call.
  void sync(const std::span<const Submission> submissions, const SubmissionChanges& changes)
  {
    m_policy.advance();

    if (changes.rebuilt || m_needsMatch)
    {
      match(submissions);
    }
    else
    {
      for (const auto index : changes.patched)
      {
        patch(index, submissions[index]);
      }
    }

    m_needsMatch = false;

    if (m_policy.givesUp(std::exchange(m_batchedLeft, false)))
    {
      emptyBatch(submissions);
    }

    promote(submissions);
  }

  // The next sync matches all of its submissions, whatever its changes say.
  void reset()
  {
    if (m_batch->size() > 0)
    {
      m_batch->clear();
    }

    m_places.clear();
    m_tail.clear();
    m_tailPlaces.clear();
    m_policy.reset();
    m_needsMatch = true;
  }

  // Borrows its objects, as the submissions do.
  [[nodiscard]] const std::vector<Submission>& tail() const { return m_tail; }

  [[nodiscard]] const std::shared_ptr<Batch>& batch() const { return m_batch; }

private:
  using Object = std::remove_pointer_t<decltype(Submission::object)>;
  using ViewMask = decltype(Submission::viewMask);
  using Batched = std::invoke_result_t<MakeBatched, const Submission&>;

  static constexpr uint32_t batched = std::numeric_limits<uint32_t>::max();

  // What one submission place stands for.
  struct Place {
    Object* object = nullptr;
    ViewMask viewMask;
    // Where in the tail, or batched, which entry then names.
    uint32_t tailIndex = 0;
    typename Batch::Entry entry{};
    // The frame it joined the tail.
    uint64_t joinedFrame = 0;
  };

  [[nodiscard]] static bool holds(const Place& place, const Submission& submission)
  {
    return place.object == submission.object && place.viewMask == submission.viewMask;
  }

  void leaveBatch(const Place& place)
  {
    if (place.tailIndex == batched)
    {
      m_batch->remove(place.entry);
      m_batchedLeft = true;
    }
  }

  void patch(const uint32_t index, const Submission& submission)
  {
    auto& place = m_places[index];

    if (holds(place, submission))
    {
      return;
    }

    leaveBatch(place);

    if (place.tailIndex == batched)
    {
      if (m_tail.empty())
      {
        m_oldestJoin = m_policy.frame();
      }

      place.tailIndex = static_cast<uint32_t>(m_tail.size());
      m_tail.push_back(submission);
      m_tailPlaces.push_back(index);
    }
    else
    {
      m_tail[place.tailIndex] = submission;
    }

    place.object = submission.object;
    place.viewMask = submission.viewMask;
    place.joinedFrame = m_policy.frame();
  }

  // Carries each place over to where its object and view mask now are.
  void match(const std::span<const Submission> submissions)
  {
    const std::size_t shared = std::min(m_places.size(), submissions.size());
    std::size_t start = 0;

    while (start < shared && holds(m_places[start], submissions[start]))
    {
      ++start;
    }

    if (start == m_places.size() && start == submissions.size())
    {
      return;
    }

    std::size_t end = 0;

    while (end < shared - start &&
           holds(m_places[m_places.size() - 1 - end], submissions[submissions.size() - 1 - end]))
    {
      ++end;
    }

    matchMiddle(submissions, start, end);
    listTail(submissions);
  }

  // As match, for what lies between the start places and the end places that did not move within the array.
  void matchMiddle(const std::span<const Submission> submissions, const std::size_t start, const std::size_t end)
  {
    m_unmatched.clear();

    for (std::size_t index = start; index < m_places.size() - end; ++index)
    {
      m_unmatched.emplace(m_places[index].object, static_cast<uint32_t>(index));
    }

    m_next.assign(m_places.begin(), m_places.begin() + static_cast<std::ptrdiff_t>(start));

    for (std::size_t index = start; index < submissions.size() - end; ++index)
    {
      if (const auto* place = takeUnmatched(submissions[index]))
      {
        m_next.push_back(*place);
      }
      else
      {
        // Any index but batched: listTail gives the place in the tail.
        m_next.push_back({ .object = submissions[index].object,
                           .viewMask = submissions[index].viewMask,
                           .joinedFrame = m_policy.frame() });
      }
    }

    m_next.insert(m_next.end(), m_places.end() - static_cast<std::ptrdiff_t>(end), m_places.end());

    for (const auto& [object, index] : m_unmatched)
    {
      leaveBatch(m_places[index]);
    }

    m_unmatched.clear();
    m_places.swap(m_next);
  }

  // Each old place is given out once, so an object submitted twice does not share an entry.
  [[nodiscard]] const Place* takeUnmatched(const Submission& submission)
  {
    const auto [first, last] = m_unmatched.equal_range(submission.object);

    for (auto it = first; it != last; ++it)
    {
      if (const auto& place = m_places[it->second]; holds(place, submission))
      {
        m_unmatched.erase(it);
        return &place;
      }
    }

    return nullptr;
  }

  void listTail(const std::span<const Submission> submissions)
  {
    m_tail.clear();
    m_tailPlaces.clear();
    m_oldestJoin = m_policy.frame();

    for (std::size_t index = 0; index < m_places.size(); ++index)
    {
      if (m_places[index].tailIndex != batched)
      {
        m_oldestJoin = std::min(m_oldestJoin, m_places[index].joinedFrame);
        m_places[index].tailIndex = static_cast<uint32_t>(m_tail.size());
        m_tail.push_back(submissions[index]);
        m_tailPlaces.push_back(static_cast<uint32_t>(index));
      }
    }
  }

  void emptyBatch(const std::span<const Submission> submissions)
  {
    m_batch->clear();

    for (auto& place : m_places)
    {
      if (place.tailIndex == batched)
      {
        place.tailIndex = 0;
        place.joinedFrame = m_policy.frame();
      }
    }

    listTail(submissions);
  }

  void promote(const std::span<const Submission> submissions)
  {
    if (m_tail.empty() || m_policy.isHeld())
    {
      return;
    }

    if (m_policy.isOverLimit(m_tail.size(), m_batch->size()))
    {
      addToBatch(submissions, 0);
    }
    else if (m_policy.areSettledDue(m_oldestJoin))
    {
      addToBatch(submissions, PromotionPolicy::settledFrames);
    }
  }

  // Moves what has been in the tail for age frames into the batch, in one edit.
  void addToBatch(const std::span<const Submission> submissions, const uint64_t age)
  {
    m_promoted.clear();
    m_promotedPlaces.clear();
    uint64_t oldestLeft = m_policy.frame();

    for (std::size_t i = 0; i < m_tail.size(); ++i)
    {
      if (const auto joined = m_places[m_tailPlaces[i]].joinedFrame; m_policy.frame() - joined >= age)
      {
        m_promoted.push_back(m_makeBatched(m_tail[i]));
        m_promotedPlaces.push_back(m_tailPlaces[i]);
      }
      else
      {
        oldestLeft = std::min(oldestLeft, joined);
      }
    }

    // The bound was early, as what joined then has changed since.
    if (m_promoted.empty())
    {
      m_oldestJoin = oldestLeft;
      return;
    }

    const auto entries = m_batch->add(std::span<const Batched>{ m_promoted });

    for (std::size_t i = 0; i < entries.size(); ++i)
    {
      auto& place = m_places[m_promotedPlaces[i]];
      place.tailIndex = batched;
      place.entry = entries[i];
    }

    m_policy.noteAdd();
    // Only the batch is to hold a share.
    m_promoted.clear();
    listTail(submissions);
  }

  std::shared_ptr<Batch> m_batch = std::make_shared<Batch>();
  MakeBatched m_makeBatched;
  // By submission place.
  std::vector<Place> m_places;
  std::vector<Submission> m_tail;
  // By tail index, the place.
  std::vector<uint32_t> m_tailPlaces;
  // Only used during sync, and kept for their storage.
  std::vector<Place> m_next;
  std::unordered_multimap<const Object*, uint32_t> m_unmatched;
  std::vector<Batched> m_promoted;
  std::vector<uint32_t> m_promotedPlaces;
  PromotionPolicy m_policy;
  // No later than the frame any submission in the tail joined it.
  uint64_t m_oldestJoin = 0;
  bool m_batchedLeft = false;
  bool m_needsMatch = true;
};

#endif //RETAINEDSUBMISSIONS_H
