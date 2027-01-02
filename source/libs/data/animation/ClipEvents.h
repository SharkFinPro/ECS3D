#ifndef CLIPEVENTS_H
#define CLIPEVENTS_H

#include "AnimationClip.h"
#include <cstddef>
#include <vector>

// A stretch of playback, in unwrapped positions (positionAt).
struct ClipStretch {
  double from = 0.0;
  double to = 0.0;           // below from: backward
  bool loop = false;
  bool includesFrom = false; // playback began at from, so an event there counts too
};

// Indices of clip.events passed on the way, in the order passed, each at most once. The far end of a stretch counts
// and the near one does not, so that stretches that meet neither miss nor repeat an event.
[[nodiscard]] std::vector<std::size_t> crossedEvents(const AnimationClip& clip, const ClipStretch& stretch);

// Another clip's events fitted to this duration: later ones move to its end.
[[nodiscard]] std::vector<ClipEvent> eventsWithin(std::vector<ClipEvent> events, float duration);

#endif //CLIPEVENTS_H
