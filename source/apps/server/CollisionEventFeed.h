#ifndef COLLISIONEVENTFEED_H
#define COLLISIONEVENTFEED_H

#include <CollisionSystem.h>
#include <ScriptSystem.h>
#include <algorithm>
#include <optional>
#include <vector>

// Calls visit(pair, event) for each of the last tick's collision events, in the order scripts get them. A pair that
// changed between trigger and solid exits as the old kind before it enters as the new, so a script that tracks
// contacts by uuid drops it first; every other exit comes after the enters and stays.
template <typename Visit>
void forEachCollisionEvent(const CollisionSystem& system, Visit&& visit)
{
  const auto& enters = system.getCollisionEnters();
  const auto exits = [&](const bool reentered)
  {
    for (const auto& pair : system.getCollisionExits())
    {
      if (std::ranges::binary_search(enters, pair) == reentered)
      {
        visit(pair, pair.trigger ? CollisionEvent::triggerExit : CollisionEvent::exit);
      }
    }
  };

  exits(true);

  for (const auto& pair : enters)
  {
    visit(pair, pair.trigger ? CollisionEvent::triggerEnter : CollisionEvent::enter);
  }

  for (const auto& pair : system.getCollisionStays())
  {
    visit(pair, pair.trigger ? CollisionEvent::triggerStay : CollisionEvent::stay);
  }

  exits(false);
}

struct ScriptedCollisionEvent {
  CollisionPair pair;
  CollisionEvent kind;
  std::optional<CollisionContact> contact;
};

// The last tick's events for scripted pairs, a contact measured only where a script reads it. All are measured before
// the first handler runs, so no script can move or change what a later contact reads.
[[nodiscard]] inline std::vector<ScriptedCollisionEvent> gatherCollisionEvents(const CollisionSystem& system,
                                                                               const ScriptSystem& scripts)
{
  std::vector<ScriptedCollisionEvent> events;
  events.reserve(system.getCollisionEnters().size() + system.getCollisionStays().size() +
                 system.getCollisionExits().size());
  forEachCollisionEvent(system, [&](const CollisionPair& pair, const CollisionEvent kind)
  {
    if (!scripts.hasScripts(pair.a, pair.b))
    {
      return;
    }

    const bool measured = scripts.needsContact(pair.a, pair.b, kind);
    events.push_back({ pair, kind, measured ? system.contactOf(pair) : std::nullopt });
  });

  return events;
}

#endif //COLLISIONEVENTFEED_H
