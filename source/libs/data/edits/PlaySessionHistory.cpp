#include "PlaySessionHistory.h"
#include <utility>

namespace edits {

EditHistory& PlaySessionHistory::current()
{
  return m_current;
}

const EditHistory& PlaySessionHistory::current() const
{
  return m_current;
}

std::uint64_t PlaySessionHistory::authoredPosition() const
{
  return m_authored.has_value() ? m_authored->position() : m_current.position();
}

bool PlaySessionHistory::requestStart()
{
  const bool stopped = m_expected.empty()
    ? m_reported == SceneStatus::stopped
    : m_expected.back() == SceneStatus::stopped;

  if (m_authored.has_value() || !stopped)
  {
    return false;
  }

  m_authored = std::move(m_current);
  m_current = EditHistory();
  m_expected.push_back(SceneStatus::running);
  return true;
}

bool PlaySessionHistory::requestStop()
{
  if (!m_authored.has_value())
  {
    return false;
  }

  m_current = std::move(*m_authored);
  m_authored.reset();
  m_expected.push_back(SceneStatus::stopped);
  return true;
}

bool PlaySessionHistory::observeStatus(const SceneStatus status)
{
  const bool reportedStopped = status == SceneStatus::stopped;

  if (!m_expected.empty())
  {
    if ((m_expected.front() == SceneStatus::stopped) == reportedStopped)
    {
      m_expected.pop_front();
    }

    m_reported = status;
    return false;
  }

  bool swapped = false;

  if (m_reported.has_value() && *m_reported != status)
  {
    if (*m_reported == SceneStatus::stopped)
    {
      m_authored = std::move(m_current);
      m_current = EditHistory();
      swapped = true;
    }
    else if (reportedStopped)
    {
      if (m_authored.has_value())
      {
        m_current = std::move(*m_authored);
      }
      else
      {
        // The authored history was dropped mid-run (a project load); keep the history that replaced it, so a
        // save point taken after that load still matches.
        m_current.clear();
      }
      m_authored.reset();
      swapped = true;
    }
  }

  m_reported = status;
  return swapped;
}

std::optional<HistoryRejection> PlaySessionHistory::reportRejected(const std::uint64_t entryId,
                                                                   const ObjectManager& objectManager,
                                                                   const AssetRegistry* assetRegistry)
{
  auto rejection = m_current.reportRejected(entryId, objectManager, assetRegistry);
  if (!rejection && m_authored.has_value())
  {
    rejection = m_authored->reportRejected(entryId, objectManager, assetRegistry);
  }

  return rejection;
}

void PlaySessionHistory::clear()
{
  m_current.clear();
  m_authored.reset();
  m_expected.clear();
}

void PlaySessionHistory::reset()
{
  clear();
  m_reported.reset();
}

bool PlaySessionHistory::hasStash() const
{
  return m_authored.has_value();
}

}
