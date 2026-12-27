#ifndef SCENEPREVIEWWIRE_H
#define SCENEPREVIEWWIRE_H

#include <Protocol.h>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <uuid.h>

class Component;
class ComponentRegistry;

// One component a scene script's preview changed.
struct ScenePreviewChange {
  uuids::uuid objectUUID;
  std::shared_ptr<Component> component;
};

// MessageType::previewSceneScript: asks for a scene script's preview to be kept up to date, or with `on` false to stop.
struct ScenePreviewRequest {
  uuids::uuid scene;
  std::string className;
  bool on = false;
  // In [0, 1]; empty asks for the script's previewStart.
  std::optional<float> time;
};

enum class ScenePreviewResult : uint8_t {
  shown,
  failed,
  ended
};

// MessageType::scenePreview. The time and the changes are carried only when the result is shown.
struct ScenePreviewAnswer {
  uuids::uuid scene;
  std::string className;
  ScenePreviewResult result = ScenePreviewResult::failed;
  float time = 0.0f;
  std::vector<ScenePreviewChange> changes;
};

namespace replication {
  inline constexpr std::size_t maxPreviewClassNameBytes = 256;

  [[nodiscard]] net::Message buildPreviewSceneScript(const ScenePreviewRequest& request);

  // Throws net::MessageError for a nil scene, an empty or over-long class name, a time that is not finite or is
  // outside [0, 1], or a payload of the wrong length.
  [[nodiscard]] ScenePreviewRequest readPreviewSceneScript(const net::Message& message);

  [[nodiscard]] net::Message buildScenePreview(const ScenePreviewAnswer& answer);

  // The components are standalone ones with no owner. Throws net::MessageError for a payload that does not hold
  // exactly one well formed answer.
  [[nodiscard]] ScenePreviewAnswer readScenePreview(const net::Message& message, const ComponentRegistry& registry);
}

#endif //SCENEPREVIEWWIRE_H
