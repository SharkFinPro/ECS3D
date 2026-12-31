#ifndef COMPONENTSNAPSHOT_H
#define COMPONENTSNAPSHOT_H

#include <nlohmann/json.hpp>
#include <memory>

class Component;
class TriangleMesh;

// A component's serialize(), taken without copying a static mesh's text, so it can be taken every frame: the mesh
// is held instead.
class ComponentSnapshot {
public:
  explicit ComponentSnapshot(Component& component);

  // Differs between two snapshots exactly where their full() does. A static mesh's "mesh" is a number naming the
  // mesh, since equal meshes are one object.
  [[nodiscard]] const nlohmann::json& comparable() const { return m_fields; }

  // What serialize() gave.
  [[nodiscard]] nlohmann::json full() const;

private:
  nlohmann::json m_fields;
  std::shared_ptr<const TriangleMesh> m_mesh;
  bool m_holdsStaticMesh = false;
};

// Whether a gesture on the component is sent once, when it ends, rather than every frame: an edit carries the whole
// component, which with a mesh can be megabytes.
[[nodiscard]] bool isSentOnce(const Component& component);

#endif //COMPONENTSNAPSHOT_H
