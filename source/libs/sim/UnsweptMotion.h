#ifndef UNSWEPTMOTION_H
#define UNSWEPTMOTION_H

#include <glm/vec3.hpp>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class Collider;
class Object;
class ObjectManager;
class RigidBody;

// The smallest half thickness of the body's thickest solid collider, or a lower bound of it, in world units and
// however the body is turned: 0 when it has no solid collider.
[[nodiscard]] float halfThicknessOf(const RigidBody& body);

// Tests moves the contact solve has not swept, for one physics step. The scene's solid colliders and hinged pairs
// are gathered at the first move that needs them.
class UnsweptMoveTest {
public:
  explicit UnsweptMoveTest(const ObjectManager& objectManager);

  // Whether body, moved by displacement, could end up in or through something: the move is longer than the smallest
  // half thickness of one of its colliders, and along it one of them goes into a collider of another body or a static
  // one, not just along or out of it. Others count as standing still, and nothing is turned.
  [[nodiscard]] bool meets(const RigidBody& body, const glm::vec3& displacement);

private:
  struct SolidCollider {
    std::shared_ptr<Object> object;
    std::shared_ptr<Collider> collider;
  };

  struct Scene {
    std::vector<SolidCollider> solids;
    // Keys as collisions::orderedKeys makes them, of the sides a hinge keeps from colliding.
    std::vector<std::pair<const void*, const void*>> jointed;
  };

  const ObjectManager& m_objectManager;
  std::optional<Scene> m_scene;

  [[nodiscard]] const Scene& scene();

  [[nodiscard]] bool meetsSolid(const SolidCollider& other, const RigidBody& body,
                                const std::vector<SolidCollider>& moving, const glm::vec3& displacement);
};

#endif //UNSWEPTMOTION_H
