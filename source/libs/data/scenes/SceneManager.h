#ifndef SCENEMANAGER_H
#define SCENEMANAGER_H

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <uuid.h>

class SceneAsset;

// uint8_t: this is what broadcastSceneStatus/handleSceneStatus send as the sceneStatus payload, so the
// width is pinned to one byte instead of inheriting int's four.
enum class SceneStatus : uint8_t {
  running,
  stopped,
  paused
};

// Data: the scene store + the play/pause/stop state. The app loop drives the systems over
// getCurrentScene()->getObjectManager() when status == running; the Start/Pause/Stop GUI lives in the editor.
class SceneManager {
public:
  void addScene(const std::shared_ptr<SceneAsset>& scene);

  // Drop all scenes (used when (re)loading a project / applying a fresh snapshot, so stale scenes
  // don't linger - addScene is keyed by uuid and won't replace an existing entry).
  void clear();

  // Refuses (false, nothing changed) an unknown uuid, the current scene, the only remaining scene, and any
  // removal while the scene is running or paused: Stop discards the play-session history holding the undo.
  bool removeScene(const uuids::uuid& uuid);

  [[nodiscard]] std::shared_ptr<SceneAsset> getScene(const uuids::uuid& uuid) const;

  [[nodiscard]] const std::unordered_map<uuids::uuid, std::shared_ptr<SceneAsset>>& getScenes() const;

  // Null when no scene has exactly this name.
  [[nodiscard]] std::shared_ptr<SceneAsset> findSceneByName(const std::string& name) const;

  // Scenes key their AssetRegistry record off their display name, so two scenes cannot share a name
  // without one becoming unselectable. Returns `desiredName` unchanged if it is free, or if it already
  // belongs to `uuid` itself (so re-registering an already-known scene never renames it); otherwise
  // appends " (2)", " (3)", ... - stripping an existing "(N)" suffix first, so colliding with an
  // already-suffixed name grows the number instead of stacking another one - picking the lowest number
  // not already in use. `isTakenElsewhere`, when set, also rejects a name the scenes do not own (e.g. a
  // registry path key held by a prefab).
  [[nodiscard]] std::string uniqueSceneName(const uuids::uuid& uuid, const std::string& desiredName,
                                            const std::function<bool(const std::string&)>& isTakenElsewhere = {}) const;

  // The suffix rule behind uniqueSceneName, for callers that hold no SceneManager: `desiredName` (or "Scene" when
  // empty) if `isTaken` does not reject it, otherwise the lowest free " (N)" variant.
  [[nodiscard]] static std::string uniqueName(const std::string& desiredName,
                                              const std::function<bool(const std::string&)>& isTaken);

  void loadScene(const std::shared_ptr<SceneAsset>& scene);

  [[nodiscard]] std::shared_ptr<SceneAsset> getCurrentScene() const;

  void startScene();

  void pauseScene();

  void resetScene();

  [[nodiscard]] SceneStatus getSceneStatus() const;

private:
  std::unordered_map<uuids::uuid, std::shared_ptr<SceneAsset>> m_scenes;

  std::shared_ptr<SceneAsset> m_currentScene;

  SceneStatus m_sceneStatus = SceneStatus::stopped;
};



#endif //SCENEMANAGER_H
