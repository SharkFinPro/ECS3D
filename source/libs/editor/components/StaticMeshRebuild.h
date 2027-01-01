#ifndef STATICMESHREBUILD_H
#define STATICMESHREBUILD_H

#include <nlohmann/json_fwd.hpp>
#include <glm/vec3.hpp>
#include <uuid.h>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class Object;
class StaticMeshCollider;

// A model's geometry as a collider is built from it.
struct ModelShape {
  std::vector<glm::vec3> positions;
  std::vector<uint32_t> indices;
};

struct ModelSize {
  std::size_t vertices = 0;
  std::size_t triangles = 0;
};

// nullopt for a model that is unknown or cannot be loaded.
using ModelShapeReader = std::function<std::optional<ModelShape>(const uuids::uuid&)>;

struct StaticMeshBuild {
  bool changed = false;
  // Why the model gave no mesh, to show the user; empty when it did.
  std::string problem;
};

[[nodiscard]] ModelSize modelSizeOf(const ModelShape& shape);

// One vertex for each position the triangles use. A model repeats a position for every normal and UV it has there,
// which a collider does not need and which would count against the limit. An index out of range leaves it as it is.
[[nodiscard]] ModelShape weldModelShape(ModelShape shape);

// Why no mesh can be built from a model of this size (nullopt: it could not be loaded); empty when one can be tried.
[[nodiscard]] std::string staticMeshProblem(const std::optional<ModelSize>& size);

// Builds the collider's mesh from the model's geometry and records the source model. A model that gives no mesh
// leaves the collider as it was. reportUnchanged counts a rebuild that changes nothing as a change, so a multi-object
// selection can still spread it.
[[nodiscard]] StaticMeshBuild rebuildStaticMesh(StaticMeshCollider& collider, std::optional<ModelShape> shape,
                                                const uuids::uuid& sourceModel, bool reportUnchanged = false);

// What a refused rebuild said, kept while the collider it was on goes on being drawn, so that it goes with the
// selection.
class RebuildRefusal {
public:
  // Call every frame the collider is drawn, before any rebuild. scope tells one selection's widgets from another's.
  void drawn(const uuids::uuid& object, unsigned int scope, int frame);

  // What a rebuild from the model said; an empty problem clears.
  void set(const uuids::uuid& model, std::string problem);

  [[nodiscard]] const std::string& problem() const { return m_problem; }
  [[nodiscard]] const uuids::uuid& model() const { return m_model; }

  // The problem, naming the refused model, which need not be the collider's.
  [[nodiscard]] std::string text(const std::string& modelName) const;

private:
  uuids::uuid m_object;
  uuids::uuid m_model;
  std::string m_problem;
  unsigned int m_scope = 0;
  int m_frame = 0;
};

// The addComponent edit for a registry key. A static mesh collider arrives with the mesh of the object's model, so
// adding it is one edit, and one undo step; with a model that gives no mesh it still records that model.
[[nodiscard]] nlohmann::json buildAddComponentEdit(const Object& object, const std::string& key,
                                                   const ModelShapeReader& read);

#endif //STATICMESHREBUILD_H
