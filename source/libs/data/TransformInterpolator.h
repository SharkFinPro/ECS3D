#ifndef TRANSFORMINTERPOLATOR_H
#define TRANSFORMINTERPOLATOR_H

#include "MotionSegments.h"
#include "objects/components/Component.h"
#include "scenes/SceneManager.h"
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>
#include <uuid.h>

class ObjectManager;
class ViewObjectIds;
class Transform;

namespace net {
  class Message;
}

[[nodiscard]] double steadyClockSeconds();

// The server tick the view draws, which may fall between two, and a tick's length.
struct ShownTick {
  double tick = 0.0;
  float tickSeconds = 0.0f;
};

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
  // How far past the newest delta's time a ConstantMotion is drawn: more than ordinary jitter, so that movers stop
  // soon after everything else does when the server stalls.
  static constexpr double maxMotionLead = 0.1;

  explicit TransformInterpolator(Clock clock);

  // Seconds behind the server; 0 applies each delta on arrival.
  void setDelay(double seconds);

  // Call before applying any message from the server: it must see, and replace, the server's newest values.
  void beforeApply(const net::Message& message);

  // Takes a stateDelta. Applies it at once while the scene is stopped or with no delay.
  void receive(const ObjectManager& objectManager, const net::Message& message, const ViewObjectIds& ids);

  // Writes the values as of the render time.
  void update();

  // Writes the newest received values, keeping the samples, and each ConstantMotion at the newest server time.
  void settle();

  // The same, with only these objects' ConstantMotion: those an edit is about to read or change.
  void settle(std::span<const uuids::uuid> movers);

  // Takes a motionSegments message.
  void receiveMotion(const ObjectManager& objectManager, const net::Message& message, const ViewObjectIds& ids);

  // This view sent an edit of a component of the object. After a Transform edit its motion is not written until
  // the server has echoed the edit and the delta that follows is on screen.
  void noteEditSent(const uuids::uuid& object, ComponentType component);

  // Forgets every motion, so that nothing moves on a view's own clock. For a lost connection.
  void stopMotion();

  // Objects the user is changing: their motion is not written over the change.
  void setEditedObjects(std::vector<uuids::uuid> objects) { m_edited = std::move(objects); }

  [[nodiscard]] std::size_t queuedMotionCount() const { return m_motion.queuedCount(); }

  // Writes the poses of objects in ConstantMotion as of the render time, while the scene runs. Call after update().
  void showMotion(const ObjectManager& objectManager);

  // Nothing unless the scene runs and a delta has arrived. Call after update().
  [[nodiscard]] std::optional<ShownTick> shownTick() const;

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

  // A Transform edit on its way to the server and back.
  struct Hold {
    int unanswered = 0;
    bool awaitingDelta = false;
    // The server time that must be on screen before the motion is drawn again.
    std::optional<double> releaseAt;
  };

  [[nodiscard]] static Sample makeSample(double time, const glm::vec3& position, const glm::vec3& rotation,
                                         const glm::vec3& scale);
  [[nodiscard]] static Sample blend(const Sample& from, const Sample& to, double time);
  // False when the track's object is gone or was written elsewhere.
  [[nodiscard]] bool write(Track& track, const Sample& sample);

  // Whether the track still blends this transform, with no write by anyone else since its own.
  [[nodiscard]] static bool owns(const Track& track, const Transform& transform);
  // The newest values received for the object, which a delta that leaves a part out keeps.
  [[nodiscard]] Sample newestSample(const uuids::uuid& uuid, const Transform& transform) const;

  void addSample(const uuids::uuid& uuid, const std::shared_ptr<Transform>& transform, Sample sample,
                 double tickSeconds);
  void observe(double serverTime);
  void advanceRenderTime();
  // The server time drawn, under shownTick's conditions.
  [[nodiscard]] std::optional<double> shownTime() const;
  // True when it moved the render time back behind the newest sample.
  [[nodiscard]] bool reanchor();
  // Forgets the server clock estimate, for the next delta to set afresh.
  void dropEstimate();
  void settleAndClear();
  void settleTracks();
  void settleMotion(std::optional<std::span<const uuids::uuid>> movers);
  void noteEcho(const uuids::uuid& object);
  // Waiting holds end once this server time is on screen.
  void releaseAfter(double serverTime);
  void writeMotion(const uuids::uuid& uuid, Transform& transform, const MotionPose& pose, bool ending);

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
  // The newest delta's step length; 0 until one arrives.
  float m_tickSeconds = 0.0f;
  ViewMotion m_motion;
  std::vector<uuids::uuid> m_edited;
  std::unordered_map<uuids::uuid, Hold> m_holds;
  bool m_motionSettled = true;
  // The offset of the newest delta alone, whether one arrived since the last update(), and how many such updates
  // in a row found the render time already past it.
  double m_arrivalOffset = 0.0;
  bool m_arrived = false;
  int m_lateArrivals = 0;
};

#endif //TRANSFORMINTERPOLATOR_H
