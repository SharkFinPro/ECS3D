#ifndef SCENELOADING_H
#define SCENELOADING_H

#include "AssetLoadStatus.h"
#include <terrain/TerrainTypes.h>
#include <terrain/TerrainVolume.h>
#include <glm/vec3.hpp>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <uuid.h>

class ObjectManager;
namespace terrain
{
  class TerrainStore;
}

// Ground within this distance of the camera has to show before a view counts as loaded.
inline constexpr float loadingRadius = 64.0f * 5.0f;  // 64 m in world units
// A view is shown anyway this long after waiting for its snapshot, and again this long after applying it or after
// its last asset load.
inline constexpr double loadingTimeLimitSeconds = 15.0;
// How long after the snapshot a view waits for a script to spawn its player before taking the scene's camera.
inline constexpr double playerCameraGraceSeconds = 1.0;

// How much of one frame's scene is there to be seen.
struct SceneLoadingStatus
{
  bool ready = false;
  float progress = 0.0f;  // [0, 1]
  // The scene runs and this view has a player slot, but no camera of its own yet.
  bool playerCameraMissing = false;
  AssetLoadStatus assets{};
};

// The line the loading screen shows over its progress bar.
[[nodiscard]] std::string loadingText(const AssetLoadStatus& assets);

// The share of a terrain's surface near localPoint that does not show yet, 0 when all of it does. held covers the
// samples of the chunks the view holds there, and point and radius are in the terrain's local space.
using SurfacePendingQuery = std::function<float(const uuids::uuid& terrain, const terrain::SampleBox& held,
                                                glm::vec3 localPoint, float radius)>;

// Where the server ordered each terrain's chunk stream from, in its local space. A terrain not listed was ordered
// from its origin.
using StreamFocuses = std::unordered_map<uuids::uuid, glm::vec3>;

// The focuses of a join's streams, which the server fixes at the join: worldPoint as each terrain stands now.
[[nodiscard]] StreamFocuses streamFocuses(const ObjectManager& objects, const terrain::TerrainStore& store,
                                          glm::vec3 worldPoint);

// Whether every chunk the stream sends within radius of camera is there. The stream sends the chunks nearest focus
// first, so one farther out than any near chunk can be proves it. Both points are in the terrain's local space.
[[nodiscard]] bool nearChunksArrived(const terrain::TerrainVolume& volume, glm::vec3 focus, glm::vec3 camera,
                                     float radius);

// The sample box around the held chunks within radius of localPoint; empty when there is none.
[[nodiscard]] terrain::SampleBox nearChunkBounds(const terrain::TerrainVolume& volume, glm::vec3 localPoint,
                                                 float radius);

// The status of the terrains the objects draw, seen from camera (world space). To be called after the frame's render
// submission, so every held chunk has reached its surface.
[[nodiscard]] SceneLoadingStatus sceneLoadingStatus(const ObjectManager& objects, const terrain::TerrainStore& store,
                                                    glm::vec3 camera, const StreamFocuses& focuses,
                                                    const SurfacePendingQuery& surfacePending);

// Whether a view is still loading its scene, and so should stay covered.
class LoadingGate
{
public:
  enum class Event
  {
    none,
    loaded,
    timedOut
  };

  // clock answers in seconds and only ever rises.
  explicit LoadingGate(std::function<double()> clock);

  // A join or a new project: covered until a snapshot is applied and the scene it brings is ready.
  void begin();

  // focuses as sceneLoadingStatus takes them. Ignored unless a snapshot is awaited.
  void snapshotApplied(StreamFocuses focuses);

  // Covers again, and answers true, when a snapshot moved the view from one scene to another. held is the scene before
  // it, empty for a view's first, and shown the one after it.
  bool changeScene(const std::optional<uuids::uuid>& held, const std::optional<uuids::uuid>& shown);

  // Uncovers without a result, for a view that has nothing left to wait for.
  void cancel();

  // Once per covered frame. Releases when the scene was ready on two frames in a row, or at the time limit. A missing player
  // camera counts against ready during the grace period, and so do assets that are not settled.
  Event update(const SceneLoadingStatus& status);

  [[nodiscard]] bool covering() const;

  [[nodiscard]] bool awaitingSnapshot() const;

  // True once the latest begin() ended with everything ready, not by the time limit or cancel().
  [[nodiscard]] bool loaded() const;

  // [0, 1], never falling until the next begin().
  [[nodiscard]] float progress() const;

  [[nodiscard]] double elapsedSeconds() const;

  [[nodiscard]] const StreamFocuses& focuses() const;

private:
  enum class State
  {
    idle,
    awaitingSnapshot,
    loading,
    loaded
  };

  std::function<double()> m_clock;
  State m_state = State::idle;
  double m_beganAt = 0.0;
  // What the time limit and the grace period count from.
  double m_waitingSince = 0.0;
  // The loads completed at the last update, and when that number last changed, which the time limit also counts
  // from.
  std::size_t m_assetsCompleted = 0;
  double m_assetsChangedAt = 0.0;
  float m_progress = 0.0f;
  bool m_readyLastFrame = false;
  StreamFocuses m_focuses;
};

#endif //SCENELOADING_H
