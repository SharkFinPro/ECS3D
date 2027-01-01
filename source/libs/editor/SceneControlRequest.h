#ifndef SCENECONTROLREQUEST_H
#define SCENECONTROLREQUEST_H

#include <Protocol.h>
#include <edits/PlaySessionHistory.h>

// The server applies what it is sent in order, so an edit the view still holds goes ahead of a scene control, and is
// recorded before a start or stop swaps the histories. Returns whether they swapped.
template<typename Commit, typename Send>
[[nodiscard]] bool requestSceneControl(const net::SceneControlOp op, edits::PlaySessionHistory& history,
                                       const Commit& commit, const Send& send)
{
  commit();

  const bool swapped = (op == net::SceneControlOp::start && history.requestStart()) ||
                       (op == net::SceneControlOp::stop && history.requestStop());

  send();

  return swapped;
}

#endif
