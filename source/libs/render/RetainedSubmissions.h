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

// Splits a scene's submissions between a batch the renderer keeps and a tail submitted each frame; together they are
// always exactly the submissions. makeBatched turns a submission into what the batch's add takes.
template <typename Submission, typename Batch, typename MakeBatched>
class RetainedSubmissions {
public:
  // Editing the batch makes the renderer build its kept lists again, so what joins waits in the tail until the scene
  // settles, or until there is so much of it that submitting it each frame costs more than the occasional edit.
  static constexpr uint32_t settledFrames = 30;
  static constexpr std::size_t tailLimit = 256;
  static constexpr std::size_t tailBatchDivisor = 4;

  // changes are those of the submissions since the last sync.
  void sync(const std::span<const Submission> submissions, const SubmissionChanges& changes)
  {
    bool joined = false;

    if (changes.rebuilt || m_needsMatch)
    {
      joined = match(submissions);
    }
    else
    {
      for (const auto index : changes.patched)
      {
        joined = patch(index, submissions[index]) || joined;
      }
    }

    m_needsMatch = false;
    promote(joined);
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
    m_quietFrames = 0;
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
    }
  }

  // Returns whether the place now holds something new.
  bool patch(const uint32_t index, const Submission& submission)
  {
    auto& place = m_places[index];

    if (holds(place, submission))
    {
      return false;
    }

    leaveBatch(place);

    if (place.tailIndex == batched)
    {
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

    return true;
  }

  // Carries each place over to where its object and view mask now are. Returns whether any submission is new.
  bool match(const std::span<const Submission> submissions)
  {
    const std::size_t shared = std::min(m_places.size(), submissions.size());
    std::size_t start = 0;

    while (start < shared && holds(m_places[start], submissions[start]))
    {
      ++start;
    }

    if (start == m_places.size() && start == submissions.size())
    {
      return false;
    }

    std::size_t end = 0;

    while (end < shared - start &&
           holds(m_places[m_places.size() - 1 - end], submissions[submissions.size() - 1 - end]))
    {
      ++end;
    }

    const bool joined = matchMiddle(submissions, start, end);
    listTail(submissions);

    return joined;
  }

  // As match, for what lies between the start places and the end places that did not move within the array.
  bool matchMiddle(const std::span<const Submission> submissions, const std::size_t start, const std::size_t end)
  {
    m_unmatched.clear();

    for (std::size_t index = start; index < m_places.size() - end; ++index)
    {
      m_unmatched.emplace(m_places[index].object, static_cast<uint32_t>(index));
    }

    m_next.assign(m_places.begin(), m_places.begin() + static_cast<std::ptrdiff_t>(start));
    bool joined = false;

    for (std::size_t index = start; index < submissions.size() - end; ++index)
    {
      if (const auto* place = takeUnmatched(submissions[index]))
      {
        m_next.push_back(*place);
      }
      else
      {
        // Any index but batched: listTail gives the place in the tail.
        m_next.push_back({ .object = submissions[index].object, .viewMask = submissions[index].viewMask });
        joined = true;
      }
    }

    m_next.insert(m_next.end(), m_places.end() - static_cast<std::ptrdiff_t>(end), m_places.end());

    for (const auto& [object, index] : m_unmatched)
    {
      leaveBatch(m_places[index]);
    }

    m_unmatched.clear();
    m_places.swap(m_next);

    return joined;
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

    for (std::size_t index = 0; index < m_places.size(); ++index)
    {
      if (m_places[index].tailIndex != batched)
      {
        m_places[index].tailIndex = static_cast<uint32_t>(m_tail.size());
        m_tail.push_back(submissions[index]);
        m_tailPlaces.push_back(static_cast<uint32_t>(index));
      }
    }
  }

  // Moves the whole tail into the batch, in one edit, once it is due.
  void promote(const bool joined)
  {
    m_quietFrames = joined ? 0 : std::min(m_quietFrames + 1, settledFrames);

    const bool due = m_quietFrames >= settledFrames ||
                     m_tail.size() > tailLimit + m_batch->size() / tailBatchDivisor;

    if (!due || m_tail.empty())
    {
      return;
    }

    m_promoted.clear();

    for (const auto& submission : m_tail)
    {
      m_promoted.push_back(m_makeBatched(submission));
    }

    const auto entries = m_batch->add(std::span<const Batched>{ m_promoted });

    for (std::size_t i = 0; i < entries.size(); ++i)
    {
      auto& place = m_places[m_tailPlaces[i]];
      place.tailIndex = batched;
      place.entry = entries[i];
    }

    // Only the batch is to hold a share.
    m_promoted.clear();
    m_tail.clear();
    m_tailPlaces.clear();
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
  uint32_t m_quietFrames = 0;
  bool m_needsMatch = true;
};

#endif //RETAINEDSUBMISSIONS_H
