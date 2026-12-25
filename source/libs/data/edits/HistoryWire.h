#ifndef HISTORYWIRE_H
#define HISTORYWIRE_H

#include <Protocol.h>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// The wire forms of an undo or redo step: the editor wraps each message a step sends in a historyStep naming its
// history entry, and the server answers a refused one with a historyRefused naming the same entry.
namespace edits {

inline constexpr std::size_t maxHistoryRefusalReason = 256;

struct HistoryStep {
  std::uint64_t entryId = 0;
  net::Message inner;
};

struct HistoryRefusal {
  std::uint64_t entryId = 0;
  std::string reason;
};

// What became of the edit a historyStep wrapped. A throw after the edit was applied (a broadcast, a snapshot, a
// script sync) must not read as a refusal, or the editor drops a step whose change is in the scene.
class EditVerdict {
public:
  void reset();

  void noteApplied();

  void refuse(std::string_view reason);

  void noteThrow();

  // The reason to answer with; nullopt when there is nothing to refuse.
  [[nodiscard]] const std::optional<std::string>& refusal() const;

private:
  bool m_applied = false;
  std::optional<std::string> m_refusal;
};

// historyStep: request id (uint64), the inner message's type (uint8), then its payload.
[[nodiscard]] net::Message packHistoryStep(std::uint64_t entryId, const net::Message& inner);

// nullopt for another type, a truncated header, or an inner type an undo or redo never sends.
[[nodiscard]] std::optional<HistoryStep> unpackHistoryStep(const net::Message& message);

// historyRefused: request id (uint64), then the reason, cut to maxHistoryRefusalReason bytes.
[[nodiscard]] net::Message packHistoryRefusal(std::uint64_t entryId, std::string_view reason);

[[nodiscard]] std::optional<HistoryRefusal> unpackHistoryRefusal(const net::Message& message);

}

#endif //HISTORYWIRE_H
