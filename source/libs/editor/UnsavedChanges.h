#ifndef UNSAVEDCHANGES_H
#define UNSAVEDCHANGES_H
#include <cstdint>


// What a request to discard the loaded project should do, given whether it has unsaved edits and whether
// an unsaved-changes prompt is already waiting on an answer.
enum class DiscardDecision {
  performNow,
  ignore,
  prompt
};

// The file dialogs and discards on the stack. A native dialog runs the message loop, so close and drop
// requests can arrive inside one.
class DiscardActivity {
public:
  class Scope {
  public:
    explicit Scope(DiscardActivity& activity)
      : m_activity(activity)
    {
      ++m_activity.m_depth;
    }

    ~Scope()
    {
      --m_activity.m_depth;
    }

    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

  private:
    DiscardActivity& m_activity;
  };

  [[nodiscard]] Scope begin()
  {
    return Scope(*this);
  }

  [[nodiscard]] bool isBusy() const
  {
    return m_depth > 0;
  }

private:
  int m_depth = 0;
};

[[nodiscard]] inline DiscardDecision decideDiscard(const bool dirty, const bool promptShowing,
                                                   const bool busy = false)
{
  // Whatever is on the stack decides what happens to the project.
  if (busy)
  {
    return DiscardDecision::ignore;
  }

  if (!dirty)
  {
    return DiscardDecision::performNow;
  }

  // A second request must not steal the pending one's answer.
  if (promptShowing)
  {
    return DiscardDecision::ignore;
  }

  return DiscardDecision::prompt;
}

// Answers a window's close request. The window is already marked to close, and the frame loop reads that
// before any GUI code runs, so a close that has to wait is vetoed here. A prompt cannot be seen on a minimized
// window, so one that is wanted restores it.
template<typename Window>
[[nodiscard]] DiscardDecision answerCloseRequest(Window& window, const bool dirty, const bool promptShowing,
                                                 const bool busy)
{
  const auto decision = decideDiscard(dirty, promptShowing, busy);
  if (decision != DiscardDecision::performNow)
  {
    window.cancelClose();

    if (!busy && window.isMinimized())
    {
      window.restore();
    }
  }

  return decision;
}

// Whether an edit that went into the undo history must also hold the project dirty until the next save.
[[nodiscard]] inline bool editNeedsLatch(const bool playSessionRunning, const bool connected)
{
  return playSessionRunning || !connected;
}

// The project is clean exactly when it matches what was last saved, loaded or created. The undo history's
// position (EditHistory::position) stands for the edits that can be undone, so undoing back to the save
// point reads clean. Two things have no reverse and keep the project dirty until the next save: an edit
// outside the history, and a value edit still in progress (its commit is what records it). An import still being read
// counts too, for as long as it is pending.
class UnsavedChanges {
public:
  using HistoryPosition = std::uint64_t;

  // An edit the history does not hold.
  void markEdited()
  {
    m_editedOutsideHistory = true;
  }

  void beginUncommittedEdit()
  {
    m_uncommittedEdit = true;
  }

  void endUncommittedEdit()
  {
    m_uncommittedEdit = false;
  }

  void markSaved(const HistoryPosition position)
  {
    m_savedPosition = position;
    m_editedOutsideHistory = false;
    m_uncommittedEdit = false;
  }

  // importPending is asked for rather than latched: an import may end without changing anything, and the end of a
  // value edit must not clear it.
  [[nodiscard]] bool isDirty(const HistoryPosition position, const bool importPending = false) const
  {
    return m_editedOutsideHistory || m_uncommittedEdit || importPending || position != m_savedPosition;
  }

private:
  HistoryPosition m_savedPosition = 0;
  bool m_editedOutsideHistory = false;
  bool m_uncommittedEdit = false;
};

#endif //UNSAVEDCHANGES_H
