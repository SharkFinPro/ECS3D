#ifndef SCENEPREVIEW_H
#define SCENEPREVIEW_H

#include <memory>
#include <vector>
#include <uuid.h>

class Component;
class ObjectManager;

struct ScenePreviewChange {
  uuids::uuid objectUUID;
  std::shared_ptr<Component> component;
};

// What a scene script's preview changed, made by ScriptSystem::previewSceneScript.
struct ScenePreview {
  // The 0-1 time the script was given.
  float time = 0.0f;
  // The copy of the scene the preview ran on. Held because the changed components point back into it.
  std::shared_ptr<ObjectManager> objects;
  std::vector<ScenePreviewChange> changes;
};

#endif //SCENEPREVIEW_H
