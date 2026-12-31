#ifndef STATICMESHCOLLIDER_H
#define STATICMESHCOLLIDER_H

#include "Collider.h"
#include "TriangleMesh.h"
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <uuid.h>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

// The shape of a model's own triangles, for objects that never move: its object's rigid body is ignored and it is
// never a trigger. The mesh lives in the component, so the server never needs the model file it came from; the
// source model is only a reference for display and for rebuilding. With no mesh, the default, it collides with
// nothing.
class StaticMeshCollider final : public Collider {
public:
  StaticMeshCollider();

  [[nodiscard]] glm::vec3 getLocalPosition() const;
  [[nodiscard]] glm::vec3 getLocalScale() const;
  [[nodiscard]] glm::vec3 getLocalRotation() const;

  void setPosition(const glm::vec3& position);
  void setScale(const glm::vec3& scale);
  void setRotation(const glm::vec3& rotation);

  [[nodiscard]] const uuids::uuid& getSourceModel() const;
  void setSourceModel(const uuids::uuid& sourceModel);

  // Null when there is none.
  [[nodiscard]] const std::shared_ptr<const TriangleMesh>& getMesh() const;

  // Refuses (returns false, mesh unchanged) geometry TriangleMesh::create refuses.
  [[nodiscard]] bool setMesh(std::vector<glm::vec3> positions, std::vector<uint32_t> indices);
  void clearMesh();

  // The map from the mesh's local space to the world. A negative determinant turns the mesh's winding around.
  [[nodiscard]] const glm::mat4& getWorldMatrix();

  // The matrix as getWorldMatrix or the bounding box last built it, so threads read one placement while the object
  // that carries the mesh moves. Builds it if none has.
  [[nodiscard]] const glm::mat4& getPlacedMatrix();

  [[nodiscard]] nlohmann::json serialize() override;

  // serialize() with "mesh" left empty, for a reader that holds getMesh() and has no use for its text.
  [[nodiscard]] nlohmann::json serializeWithoutMesh() const;

  void loadFromJSON(const nlohmann::json& componentData) override;

  [[nodiscard]] glm::vec3 getPosition() override;
  [[nodiscard]] glm::vec3 getScale() override;
  [[nodiscard]] glm::vec3 getRotation() override;

  // The support of the box around the mesh's local bounds under the world matrix; the owner's position when there
  // is no mesh or none of it has area.
  glm::vec3 findFurthestPoint(const glm::vec3& direction) override;

  void pack(net::Message& message) const override;

  void unpack(net::MessageReader& messageReader) override;

  // The live and authored offsets differ, so switching between them moves the mesh.
  void start() override;

  void stop() override;

private:
  std::shared_ptr<const TriangleMesh> m_mesh;
  uuids::uuid m_sourceModel;

  ComponentVariable<glm::vec3> m_position = ComponentVariable(glm::vec3(0));
  ComponentVariable<glm::vec3> m_scale = ComponentVariable(glm::vec3(1));
  ComponentVariable<glm::vec3> m_rotation = ComponentVariable(glm::vec3(0));

  // The world matrix and the corners of the world box, current while both ids match.
  glm::mat4 m_worldMatrix{ 1.0f };
  std::array<glm::vec3, 8> m_corners{};
  uint64_t m_worldUpdateID = 0;
  uint64_t m_worldRevision = 0;
  bool m_worldValid = false;

  // Every persisted field, read and checked as a whole before any of it is assigned.
  struct Data {
    glm::vec3 position{ 0.0f };
    glm::vec3 scale{ 1.0f };
    glm::vec3 rotation{ 0.0f };
    uuids::uuid sourceModel;
    std::shared_ptr<const TriangleMesh> mesh;
    bool renderCollider = false;
    uint32_t layer = 0;
    uint32_t mask = 0xFFFFFFFFu;
    float bounciness = 0.0f;
  };

  void assign(Data data);

  void refreshWorld();
};

#endif //STATICMESHCOLLIDER_H
