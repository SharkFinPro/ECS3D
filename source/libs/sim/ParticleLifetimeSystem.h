#ifndef PARTICLELIFETIMESYSTEM_H
#define PARTICLELIFETIMESYSTEM_H

#include <unordered_map>
#include <vector>
#include <cstdint>
#include <uuid.h>

class AssetRegistry;
class ObjectManager;

// Destroys objects whose emitter has destroyWhenFinished once the effect has played out. The server ticks it only
// while a scene runs, so a paused or stopped scene does not advance any clock.
class ParticleLifetimeSystem {
public:
  // Covers the particles still alive after the last emission.
  static constexpr float finishGraceSeconds = 0.25f;

  // One server tick of a running scene. Marks for deletion every object whose emitter has destroyWhenFinished and
  // whose effect's finite duration (plus the grace) has elapsed since its play start; returns the uuids it newly
  // marked.
  std::vector<uuids::uuid> fixedUpdate(ObjectManager& objectManager, const AssetRegistry& assetRegistry, float dt);

  // Forgets every clock (scene start, stop, switch, project load).
  void reset();

private:
  struct Clock {
    bool playing = false;
    std::uint32_t restartSequence = 0;
    uuids::uuid effect;
    bool started = false;
    float elapsed = 0.0f;
  };

  std::unordered_map<uuids::uuid, Clock> m_clocks;
};

#endif //PARTICLELIFETIMESYSTEM_H
