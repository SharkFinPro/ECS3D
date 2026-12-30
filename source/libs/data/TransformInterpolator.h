#ifndef TRANSFORMINTERPOLATOR_H
#define TRANSFORMINTERPOLATOR_H

#include "scenes/SceneManager.h"
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>
#include <uuid.h>

class ObjectManager;
class ViewObjectIds;
class Transform;

namespace net {
  class Message;
}

[[nodiscard]] double steadyClockSeconds();

// A view's replicated transforms, drawn a little in the past and blended between the server's stateDeltas.
// An object's Transform holds the blended value after update() and the newest received one after settle().
// A write by anyone else (an edit, a reparent) ends the object's blending and stands.
class TransformInterpolator {
public:
  // Seconds from any fixed point, never going back.
  using Clock = std::function<double()>;

  static constexpr double defaultDelay = 0.06;
  // Samples of one object up to this far apart blend straight across; a longer gap was a rest.
  static constexpr double maxBlendGap = 0.2;
  // In world units (5 are 1 meter) and units per second. A move beyond both is a teleport and is not blended.
  static constexpr float teleportDistance = 5.0f;
  static constexpr float teleportSpeed = 500.0f;

  explicit TransformInterpolator(Clock clock);

  // Seconds behind the server; 0 applies each delta on arrival.
  void setDelay(double seconds);

  // Call before applying any message from the server: it must see, and replace, the server's newest values.
  void beforeApply(const net::Message& message);

  // Takes a stateDelta. Applies it at once while the scene is stopped or with no delay.
  void receive(const ObjectManager& objectManager, const net::Message& message, const ViewObjectIds& ids);

  // Writes the values as of the render time.
  void update();

  // Writes the newest received values, keeping the samples.
  void settle();

  // Objects with live samples; the others cost nothing per frame.
  [[nodiscard]] std::size_t trackedCount() const;

  // How many times an object's values were written.
  [[nodiscard]] std::size_t writeCount() const;

private:
  struct Sample {
    double time = 0.0;
    glm::vec3 position{0.0f};
    glm::vec3 rotation{0.0f};
    glm::vec3 scale{1.0f};
    glm::quat orientation{1.0f, 0.0f, 0.0f, 0.0f};
    bool teleport = false;
  };

  struct Track {
    std::weak_ptr<Transform> transform;
    std::vector<Sample> samples;
    // The transform's local update id after the last write made here; another one means someone else wrote.
    uint64_t stamp = 0;
  };

  [[nodiscard]] static Sample makeSample(double time, const glm::vec3& position, const glm::vec3& rotation,
                                         const glm::vec3& scale);
  [[nodiscard]] static Sample blend(const Sample& from, const Sample& to, double time);
  // False when the track's object is gone or was written elsewhere.
  [[nodiscard]] bool write(Track& track, const Sample& sample);

  void addSample(const uuids::uuid& uuid, const std::shared_ptr<Transform>& transform, Sample sample,
                 double tickSeconds);
  void observe(double serverTime);
  void advanceRenderTime();
  // True when it moved the render time back behind the newest sample.
  [[nodiscard]] bool reanchor();
  // Forgets the server clock estimate, for the next delta to set afresh.
  void dropEstimate();
  void settleAndClear();

  Clock m_clock;
  double m_delay = defaultDelay;
  SceneStatus m_status = SceneStatus::stopped;
  std::unordered_map<uuids::uuid, Track> m_tracks;
  // Nothing has changed since the last settle(), so another has nothing to write.
  bool m_settled = true;
  std::size_t m_writes = 0;

  // Local time minus server time, smoothed.
  std::optional<double> m_offset;
  std::optional<double> m_renderTime;
  double m_lastFrame = 0.0;
  double m_lastServerTime = 0.0;
  // The offset of the newest delta alone, whether one arrived since the last update(), and how many such updates
  // in a row found the render time already past it.
  double m_arrivalOffset = 0.0;
  bool m_arrived = false;
  int m_lateArrivals = 0;
};

#endif //TRANSFORMINTERPOLATOR_H
