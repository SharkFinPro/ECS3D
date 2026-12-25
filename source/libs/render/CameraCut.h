#ifndef CAMERACUT_H
#define CAMERACUT_H

#include <optional>
#include <uuid.h>

// Notices when a view jumps to something unrelated to the last frame, so temporal history can restart instead of
// smearing across it.
class CameraCut {
public:
  // What is shown from now on; a new project load or another scene counts as a cut.
  void showScene(const uuids::uuid& projectLoad, const uuids::uuid& scene)
  {
    m_next.projectLoad = projectLoad;
    m_next.scene = scene;
  }

  // The object whose camera drives the view this frame, nullopt for the free-fly camera. True on a cut.
  [[nodiscard]] bool observe(const std::optional<uuids::uuid>& camera)
  {
    m_next.camera = camera;

    const bool cut = m_next != m_last;
    m_last = m_next;

    return cut;
  }

private:
  struct Shown {
    uuids::uuid projectLoad;
    uuids::uuid scene;
    std::optional<uuids::uuid> camera;

    bool operator==(const Shown&) const = default;
  };

  Shown m_next;
  Shown m_last;
};

#endif  // CAMERACUT_H
