#ifndef DRIFTDETECTOR_H
#define DRIFTDETECTOR_H

#include <cstdint>

// A view's decision to ask for a snapshot, from the server's checksums against its own.
class DriftDetector {
public:
  // True when this checksum is the second mismatch in a row and a snapshot should be requested. Once a requested
  // snapshot has arrived, nothing more is asked until a checksum matches or a snapshot arrives for another reason,
  // so a mismatch no snapshot cures cannot loop.
  [[nodiscard]] bool observe(const uint64_t serverHash, const uint64_t ownHash) noexcept
  {
    if (serverHash == ownHash)
    {
      m_mismatches = 0;
      m_requested = false;
      m_gaveUp = false;
      return false;
    }

    if (m_gaveUp || ++m_mismatches < 2)
    {
      return false;
    }

    m_mismatches = 0;
    m_requested = true;
    return true;
  }

  // A snapshot was applied. The first one after a request is taken as its answer.
  void noteSnapshot() noexcept
  {
    m_mismatches = 0;
    m_gaveUp = m_requested;
    m_requested = false;
  }

  // The total number of edits this view has sent. One sent since the last mismatch may be what differs, since the
  // view applies it before the server does, so the count of mismatches starts over.
  void noteEditsSent(const uint64_t total) noexcept
  {
    if (total != m_editsSent)
    {
      m_editsSent = total;
      m_mismatches = 0;
    }
  }

  // An edit is applied here but not sent yet, so the next mismatch says nothing.
  void noteUnsentEdit() noexcept
  {
    m_mismatches = 0;
  }

private:
  uint64_t m_editsSent = 0;
  uint32_t m_mismatches = 0;
  bool m_requested = false;
  bool m_gaveUp = false;
};

#endif //DRIFTDETECTOR_H
