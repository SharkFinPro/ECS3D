#include <gtest/gtest.h>

#include "TestScene.h"
#include "collisions/MeshContact.h"
#include "collisions/NarrowPhase.h"
#include "objects/Object.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/ConvexHull.h"
#include "objects/components/collisions/ConvexHullValidation.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/StaticMeshCollider.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/common.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

// Seeded comparisons of mesh contacts against answers found another way.
namespace {
  std::shared_ptr<Transform> transformOf(const Collider& collider)
  {
    return collider.getOwner()->getComponent<Transform>(ComponentType::transform);
  }

  struct Geometry {
    std::vector<glm::vec3> positions;
    std::vector<uint32_t> indices;

    uint32_t vertex(const glm::vec3& at)
    {
      const auto found = std::ranges::find(positions, at);
      if (found != positions.end())
      {
        return static_cast<uint32_t>(found - positions.begin());
      }
      positions.push_back(at);

      return static_cast<uint32_t>(positions.size() - 1);
    }

    // The parallelogram from corner along u and v, facing cross(u, v), cut into cuts * cuts quads.
    void face(const glm::vec3& corner, const glm::vec3& u, const glm::vec3& v, const int cuts)
    {
      const auto at = [&](const int i, const int j)
      {
        return vertex(corner + u * (static_cast<float>(i) / static_cast<float>(cuts)) +
                      v * (static_cast<float>(j) / static_cast<float>(cuts)));
      };
      for (int i = 0; i < cuts; ++i)
      {
        for (int j = 0; j < cuts; ++j)
        {
          indices.insert(indices.end(), { at(i, j), at(i + 1, j), at(i + 1, j + 1) });
          indices.insert(indices.end(), { at(i, j), at(i + 1, j + 1), at(i, j + 1) });
        }
      }
    }
  };

  const glm::vec3 boxHalf(1.0f, 0.5f, 0.75f);

  Geometry boxMesh(const int cuts)
  {
    const glm::vec3 h = boxHalf;
    const glm::vec3 x(2 * h.x, 0, 0);
    const glm::vec3 y(0, 2 * h.y, 0);
    const glm::vec3 z(0, 0, 2 * h.z);
    Geometry g;
    g.face({ h.x, -h.y, -h.z }, y, z, cuts);
    g.face({ -h.x, -h.y, -h.z }, z, y, cuts);
    g.face({ -h.x, h.y, -h.z }, z, x, cuts);
    g.face({ -h.x, -h.y, -h.z }, x, z, cuts);
    g.face({ -h.x, -h.y, h.z }, x, y, cuts);
    g.face({ -h.x, -h.y, -h.z }, y, x, cuts);

    return g;
  }

  std::vector<glm::vec3> prismPoints()
  {
    std::vector<glm::vec3> points;
    for (int i = 0; i < 6; ++i)
    {
      const float angle = static_cast<float>(i) * 1.0471976f;
      points.emplace_back(std::cos(angle), -0.5f, -std::sin(angle));
      points.emplace_back(std::cos(angle), 0.5f, -std::sin(angle));
    }

    return points;
  }

  Geometry prismMesh()
  {
    const auto points = prismPoints();
    Geometry g;
    const auto p = [&](const int i, const int top)
    {
      return g.vertex(points[static_cast<size_t>((i % 6) * 2 + top)]);
    };
    for (int i = 0; i < 6; ++i)
    {
      g.indices.insert(g.indices.end(), { p(i, 0), p(i + 1, 0), p(i + 1, 1), p(i, 0), p(i + 1, 1), p(i, 1) });
    }
    for (int i = 1; i < 5; ++i)
    {
      g.indices.insert(g.indices.end(), { p(0, 1), p(i, 1), p(i + 1, 1), p(0, 0), p(i + 1, 0), p(i, 0) });
    }

    return g;
  }

  enum class Kind { sphere, capsule, box, cylinder, hull, plank, disc };
  constexpr std::array<Kind, 7> kinds{ Kind::sphere, Kind::capsule, Kind::box, Kind::cylinder, Kind::hull,
                                       Kind::plank, Kind::disc };
  constexpr std::array<const char*, 7> names{ "sphere", "capsule", "box", "cylinder", "hull", "plank", "disc" };
  constexpr float sphereRadius = 0.4f;

  struct Scene {
    fixtures::Scene scene = fixtures::makeScene();

    static std::shared_ptr<Collider> hull(const std::shared_ptr<Object>& object)
    {
      const auto collider = std::make_shared<ConvexMeshCollider>();
      const std::vector<glm::vec3> points{ { -1, -1, -1 }, { 1, -1, -0.6f }, { 0, -0.7f, 1 }, { 0.2f, 1, 0 },
                                           { -0.9f, 0.3f, 0.4f } };
      EXPECT_TRUE(collider->setHull(*buildConvexHull(points)));
      object->addComponent(collider);

      return collider;
    }

    static std::shared_ptr<Collider> colliderOn(const std::shared_ptr<Object>& object, const Kind kind)
    {
      switch (kind)
      {
        case Kind::sphere:
          return fixtures::addSphereCollider(object, sphereRadius);
        case Kind::capsule:
          return fixtures::addCapsuleCollider(object, 0.25f, 1.2f);
        case Kind::box:
        case Kind::plank:
          return fixtures::addBoxCollider(object);
        case Kind::cylinder:
          return fixtures::addCylinderCollider(object, 0.4f, 0.8f);
        case Kind::disc:
          return fixtures::addCylinderCollider(object, 0.9f, 0.1f);
        case Kind::hull:
          break;
      }

      return hull(object);
    }

    std::shared_ptr<Collider> body(const Kind kind)
    {
      const auto scale = kind == Kind::box ? glm::vec3(0.4f, 0.3f, 0.5f)
                         : kind == Kind::plank ? glm::vec3(2.0f, 0.05f, 0.5f)
                         : kind == Kind::hull ? glm::vec3(0.4f) : glm::vec3(1);

      return colliderOn(fixtures::addObject(scene, "Body", { 0, 0, 0 }, scale), kind);
    }

    std::shared_ptr<StaticMeshCollider> mesh(const Geometry& geometry)
    {
      const auto object = fixtures::addObject(scene, "Mesh");
      const auto collider = std::make_shared<StaticMeshCollider>();
      object->addComponent(collider);
      EXPECT_TRUE(collider->setMesh(geometry.positions, geometry.indices));

      return collider;
    }
  };

  struct Random {
    std::mt19937 engine;

    explicit Random(const uint32_t seed) : engine(seed) {}

    float in(const float low, const float high)
    {
      return std::uniform_real_distribution<float>(low, high)(engine);
    }

    glm::vec3 within(const glm::vec3& half)
    {
      const float x = in(-half.x, half.x);
      const float y = in(-half.y, half.y);
      const float z = in(-half.z, half.z);

      return { x, y, z };
    }

    void pose(Collider& collider, const glm::vec3& at)
    {
      const auto transform = transformOf(collider);
      transform->setPosition(at);
      // Some poses flat or square, where features are parallel to the faces.
      const float kind = in(0.0f, 1.0f);
      const glm::vec3 turned = within(glm::vec3(180.0f));
      transform->setRotation(kind < 0.15f ? glm::vec3(0) : kind < 0.3f ? glm::vec3(0, turned.y, 0) : turned);
    }
  };

  std::string describe(const Collider& collider, const Kind kind)
  {
    const auto transform = transformOf(collider);
    const auto at = transform->getPosition();
    const auto turn = transform->getRotation();

    return std::string(names[static_cast<size_t>(kind)]) + " at " + std::to_string(at.x) + " " +
           std::to_string(at.y) + " " + std::to_string(at.z) + " turned " + std::to_string(turn.x) + " " +
           std::to_string(turn.y) + " " + std::to_string(turn.z);
  }

  struct Tally {
    int poses = 0;
    int missed = 0;  // no touching contact
    int tooDeep = 0; // a contact deeper than the least push that frees the body
    int wrong = 0;   // the deepest contact differs from that push
    std::string first;
  };

  void compare(const std::vector<collisions::Contact>& contacts, const collisions::Contact& least, Tally& tally,
               const std::string& what)
  {
    const float depth = least.overlap();
    const float tolerance = std::max(0.01f, 0.2f * depth);
    const auto deepest = std::ranges::max_element(contacts, {}, &collisions::Contact::overlap);
    ++tally.poses;
    const int before = tally.missed + tally.tooDeep + tally.wrong;
    if (deepest == contacts.end() || !(deepest->overlap() > 0.0f))
    {
      ++tally.missed;
    }
    else if (deepest->overlap() > depth + tolerance)
    {
      ++tally.tooDeep;
    }
    else if (deepest->overlap() < depth - tolerance || glm::dot(deepest->normal(), least.normal()) < 0.95f)
    {
      ++tally.wrong;
    }
    if (tally.first.empty() && tally.missed + tally.tooDeep + tally.wrong > before)
    {
      tally.first = what + ": least " + std::to_string(depth);
      for (const auto& contact : contacts)
      {
        const auto n = contact.normal();
        tally.first += " | " + std::to_string(contact.overlap()) + " along " + std::to_string(n.x) + " " +
                       std::to_string(n.y) + " " + std::to_string(n.z);
      }
    }
  }

  // Random shallow poses of every body against a closed convex mesh, beside the same shape as a convex collider.
  void expectAsTheSolid(const Geometry& geometry, const std::shared_ptr<Collider>& solid, Scene& scene,
                        const glm::vec3& reach, const std::string& what)
  {
    const auto mesh = scene.mesh(geometry);
    Random random(5);
    for (const Kind kind : kinds)
    {
      const auto body = scene.body(kind);
      Tally tally;
      for (int i = 0; i < 40000 && tally.poses < 600; ++i)
      {
        random.pose(*body, random.within(reach));
        const auto center = body->getPosition();
        // The middle well outside, as of a body that came from there.
        const auto inside = collisions::findContact(*body, *solid);
        if (!inside || !(inside->overlap() > 0.002f) || inside->overlap() > 0.04f ||
            !(glm::dot(inside->normal(), center) > 0.0f))
        {
          continue;
        }
        compare(mesh->getMesh() ? collisions::findMeshContacts(*body, *mesh, glm::vec3(0))
                                : std::vector<collisions::Contact>{},
                *inside, tally, describe(*body, kind));
      }
      const std::string label = what + " " + names[static_cast<size_t>(kind)];
      EXPECT_GT(tally.poses, 50) << label;
      // Edges are met one triangle at a time, so a few poses at a corner differ. A thin disc's flat cap makes the
      // penetration search stop short more often.
      const int few = kind == Kind::disc ? tally.poses / 25 : tally.poses / 100;
      EXPECT_LE(tally.missed, few) << label << " of " << tally.poses << " " << tally.first;
      EXPECT_LE(tally.tooDeep, few) << label << " of " << tally.poses << " " << tally.first;
      EXPECT_LE(tally.wrong, tally.poses / 40) << label << " of " << tally.poses << " " << tally.first;
      transformOf(*body)->setPosition({ 100, 100, 100 });
    }
  }

  struct Ground {
    static constexpr int cells = 8;
    static constexpr float cell = 0.5f;
    Geometry geometry;
    std::vector<float> heights;

    Ground(Random& random, const float bump)
    {
      for (int i = 0; i < (cells + 1) * (cells + 1); ++i)
      {
        heights.push_back(random.in(-bump, bump));
      }
      for (int z = 0; z < cells; ++z)
      {
        for (int x = 0; x < cells; ++x)
        {
          const auto a = at(x, z);
          const auto b = at(x, z + 1);
          const auto c = at(x + 1, z);
          const auto d = at(x + 1, z + 1);
          geometry.indices.insert(geometry.indices.end(), { a, b, c, c, b, d });
        }
      }
    }

    uint32_t at(const int x, const int z)
    {
      constexpr float half = cells * cell * 0.5f;

      return geometry.vertex({ x * cell - half, heights[static_cast<size_t>(z * (cells + 1) + x)], z * cell - half });
    }

    // The surface's height at x and z, or far below off the grid.
    [[nodiscard]] float height(const float x, const float z) const
    {
      constexpr float half = cells * cell * 0.5f;
      const float u = (x + half) / cell;
      const float w = (z + half) / cell;
      const int i = static_cast<int>(std::floor(u));
      const int j = static_cast<int>(std::floor(w));
      if (i < 0 || j < 0 || i >= cells || j >= cells)
      {
        return -1000.0f;
      }
      const float a = u - static_cast<float>(i);
      const float b = w - static_cast<float>(j);
      const auto h = [&](const int di, const int dj)
      {
        return heights[static_cast<size_t>((j + dj) * (cells + 1) + i + di)];
      };

      return a + b <= 1.0f ? h(0, 0) + a * (h(1, 0) - h(0, 0)) + b * (h(0, 1) - h(0, 0))
                           : h(1, 1) + (1 - a) * (h(0, 1) - h(1, 1)) + (1 - b) * (h(1, 0) - h(1, 1));
    }
  };

  // Points over a triangle, close enough together to find where the ground pokes into it.
  void sampleTriangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, std::vector<glm::vec3>& points)
  {
    const float longest = std::max({ glm::length(b - a), glm::length(c - a), glm::length(c - b) });
    const int cuts = static_cast<int>(longest / 0.05f) + 1;
    for (int i = 0; i <= cuts; ++i)
    {
      for (int j = 0; i + j <= cuts; ++j)
      {
        points.push_back(a + (b - a) * (static_cast<float>(i) / static_cast<float>(cuts)) +
                         (c - a) * (static_cast<float>(j) / static_cast<float>(cuts)));
      }
    }
  }

  // The faces of a box or hull, about the body's middle and not yet turned.
  std::vector<glm::vec3> faceSamples(Collider& body, const Kind kind)
  {
    std::vector<glm::vec3> points;
    if (kind == Kind::hull)
    {
      const auto& hull = static_cast<ConvexMeshCollider&>(body).getHull();
      for (size_t i = 0; i < hull.indices.size(); i += 3)
      {
        sampleTriangle(hull.vertices[hull.indices[i]] * 0.4f, hull.vertices[hull.indices[i + 1]] * 0.4f,
                       hull.vertices[hull.indices[i + 2]] * 0.4f, points);
      }

      return points;
    }

    const glm::vec3 h = body.getScale();
    for (int axis = 0; axis < 3; ++axis)
    {
      for (const float side : { -1.0f, 1.0f })
      {
        glm::vec3 o(0);
        glm::vec3 u(0);
        glm::vec3 v(0);
        o[axis] = side * h[axis];
        u[(axis + 1) % 3] = h[(axis + 1) % 3];
        v[(axis + 2) % 3] = h[(axis + 2) % 3];
        sampleTriangle(o - u - v, o + u - v, o + u + v, points);
        sampleTriangle(o - u - v, o + u + v, o - u + v, points);
      }
    }

    return points;
  }

  // The caps and side of a cylinder, where support points alone leave the flats bare.
  void sampleCylinder(const float radius, const float half, std::vector<glm::vec3>& points)
  {
    for (int i = 0; i < 96; ++i)
    {
      const float angle = static_cast<float>(i) * 0.06544985f;
      const glm::vec3 out(std::cos(angle), 0, std::sin(angle));
      for (int k = 0; k <= 16; ++k)
      {
        points.push_back(out * radius * (static_cast<float>(k) / 16.0f) + glm::vec3(0, half, 0));
        points.push_back(out * radius * (static_cast<float>(k) / 16.0f) - glm::vec3(0, half, 0));
        points.push_back(out * radius + glm::vec3(0, half * (static_cast<float>(k) / 8.0f - 1.0f), 0));
      }
    }
  }

  std::vector<glm::vec3> flatSamples(Collider& body, const Kind kind)
  {
    std::vector<glm::vec3> points;
    if (kind == Kind::box || kind == Kind::plank || kind == Kind::hull)
    {
      points = faceSamples(body, kind);
    }
    else if (kind == Kind::cylinder || kind == Kind::disc)
    {
      sampleCylinder(kind == Kind::disc ? 0.9f : 0.4f, kind == Kind::disc ? 0.05f : 0.4f, points);
    }

    return points;
  }

  std::vector<glm::vec3> surfaceOf(Collider& body, const Kind kind)
  {
    const auto center = body.getPosition();
    const auto turn = transformOf(body)->getOrientation();
    const bool faceted = kind == Kind::box || kind == Kind::plank || kind == Kind::hull;
    const std::vector<glm::vec3> local = flatSamples(body, kind);

    std::vector<glm::vec3> points;
    for (const auto& point : local)
    {
      points.push_back(center + turn * point);
    }
    for (int i = 0; !faceted && i < 3000; ++i)
    {
      const float y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / 3000.0f;
      const float ring = std::sqrt(1.0f - y * y);
      const float angle = 2.3999632f * static_cast<float>(i);
      points.push_back(body.findFurthestPoint(turn * glm::vec3(std::cos(angle) * ring, y, std::sin(angle) * ring)));
    }

    return points;
  }

  // How far the body's surface is below the ground, at most.
  float sunk(Collider& body, const Kind kind, const Ground& ground)
  {
    float deepest = -1000.0f;
    for (const auto& point : surfaceOf(body, kind))
    {
      deepest = std::max(deepest, ground.height(point.x, point.z) - point.y);
    }

    return deepest;
  }

  float insideHull(const ConvexHull& hull, const glm::vec3& q)
  {
    float inside = 1000.0f;
    for (size_t i = 0; i < hull.indices.size(); i += 3)
    {
      const glm::vec3 a = hull.vertices[hull.indices[i]] * 0.4f;
      const glm::vec3 n = glm::normalize(glm::cross(hull.vertices[hull.indices[i + 1]] * 0.4f - a,
                                                    hull.vertices[hull.indices[i + 2]] * 0.4f - a));
      inside = std::min(inside, glm::dot(n, a - q));
    }

    return inside;
  }

  // How far inside the body the point is: zero on its surface, negative outside. Capsules are judged apart.
  float insideBy(Collider& body, const Kind kind, const glm::vec3& point)
  {
    const auto turn = transformOf(body)->getOrientation();
    const glm::vec3 q = glm::inverse(turn) * (point - body.getPosition());
    if (kind == Kind::sphere)
    {
      return sphereRadius - glm::length(q);
    }
    if (kind == Kind::box || kind == Kind::plank)
    {
      const glm::vec3 inside = body.getScale() - glm::abs(q);

      return std::min({ inside.x, inside.y, inside.z });
    }
    if (kind == Kind::hull)
    {
      return insideHull(static_cast<ConvexMeshCollider&>(body).getHull(), q);
    }
    const float radius = kind == Kind::disc ? 0.9f : 0.4f;
    const float half = kind == Kind::disc ? 0.05f : 0.4f;

    return std::min(half - std::abs(q.y), radius - std::hypot(q.x, q.z));
  }

  struct Fault {
    int count = 0;
    std::string first;

    void note(const std::string& what)
    {
      if (++count == 1)
      {
        first = what;
      }
    }
  };

  struct Faults {
    Fault uncovered;
    Fault tooDeep;
    Fault offSurface;
    Fault torque;
    Fault doubled;
  };

  // How far the point is from where the body's surface can be for a contact along normal.
  float offBy(Collider& body, const Kind kind, const glm::vec3& point, const glm::vec3& normal)
  {
    if (kind != Kind::capsule)
    {
      return std::abs(insideBy(body, kind, point));
    }
    // A capsule's points are its caps' and side's lowest along the normal, some a little inside a tilted one.
    const auto turn = transformOf(body)->getOrientation();
    const glm::vec3 q = glm::inverse(turn) * (point + normal * 0.25f - body.getPosition());

    return glm::length(q - glm::vec3(0, std::clamp(q.y, -0.35f, 0.35f), 0));
  }

  void checkContacts(Collider& body, const Kind kind, const std::vector<collisions::Contact>& contacts,
                     const float depth, Faults& faults)
  {
    for (const auto& contact : contacts)
    {
      const auto n = contact.normal();
      if (contact.overlap() > std::max(depth, 0.0f) + 0.02f)
      {
        faults.tooDeep.note(describe(body, kind) + " pushes " + std::to_string(contact.overlap()) + " sunk " +
                            std::to_string(depth) + " along " + std::to_string(n.x) + " " + std::to_string(n.y) + " " +
                            std::to_string(n.z));
      }
      const auto points = contact.contactPoints();
      for (size_t i = 0; i < points.size(); ++i)
      {
        for (size_t j = i + 1; j < points.size(); ++j)
        {
          if (glm::distance(points[i], points[j]) < 1e-4f)
          {
            faults.doubled.note(describe(body, kind) + " gives a point twice");
          }
        }
      }
      for (const auto& point : points)
      {
        const float off = offBy(body, kind, point, n);
        if (off > 0.03f)
        {
          faults.offSurface.note(describe(body, kind) + " point off by " + std::to_string(off));
        }
        if (kind == Kind::sphere && glm::length(glm::cross(point - body.getPosition(), n)) > 0.01f)
        {
          faults.torque.note(describe(body, kind) + " arm off the normal");
        }
      }
    }
  }

  // One pose sunk a little into the ground, its middle above it.
  void checkOnePose(Collider& body, const Kind kind, const Ground& ground, StaticMeshCollider& mesh,
                    const bool moving, Random& random, Faults& faults)
  {
    random.pose(body, { random.in(-1, 1), 0, random.in(-1, 1) });
    const float below = sunk(body, kind, ground);
    const float target = random.in(moving ? -0.05f : 0.012f, 0.06f);
    const auto at = body.getPosition() + glm::vec3(0, below - target, 0);
    transformOf(body)->setPosition(at);
    if (!(at.y > ground.height(at.x, at.z) + 0.02f))
    {
      return;
    }
    const glm::vec3 sweep = moving ? random.within(glm::vec3(0.6f)) : glm::vec3(0);
    const auto contacts = collisions::findMeshContacts(body, mesh, sweep);
    const float depth = sunk(body, kind, ground);
    if (depth > 0.01f && std::ranges::none_of(contacts, [](const auto& c) { return c.overlap() > 0.0f; }))
    {
      faults.uncovered.note(describe(body, kind) + " sunk " + std::to_string(depth));
    }
    checkContacts(body, kind, contacts, depth, faults);
  }

  void expectSoundOver(const bool moving, const uint32_t seed)
  {
    Scene scene;
    Random random(seed);
    Faults faults;
    std::vector<std::shared_ptr<Collider>> bodies;
    for (const Kind kind : kinds)
    {
      bodies.push_back(scene.body(kind));
      transformOf(*bodies.back())->setPosition({ 100, 100, 100 });
    }

    for (int g = 0; g < 60; ++g)
    {
      const Ground ground(random, g % 2 == 0 ? 0.02f : 0.12f);
      const auto mesh = scene.mesh(ground.geometry);
      for (size_t k = 0; k < kinds.size(); ++k)
      {
        for (int i = 0; i < 6; ++i)
        {
          checkOnePose(*bodies[k], kinds[k], ground, *mesh, moving, random, faults);
        }
        transformOf(*bodies[k])->setPosition({ 100, 100, 100 });
      }
    }

    EXPECT_EQ(faults.uncovered.count, 0) << faults.uncovered.first;
    // A face's depth is to its plane, which beside a fold is a little more than to the ground.
    EXPECT_LE(faults.tooDeep.count, 15) << faults.tooDeep.first;
    EXPECT_LE(faults.offSurface.count, 10) << faults.offSurface.first;
    EXPECT_EQ(faults.torque.count, 0) << faults.torque.first;
    EXPECT_EQ(faults.doubled.count, 0) << faults.doubled.first;
  }
}

TEST(MeshOracle, AClosedBoxMeshAnswersAsABoxCollider)
{
  for (const int cuts : { 1, 4 })
  {
    Scene scene;
    const auto solid = fixtures::addBoxCollider(fixtures::addObject(scene.scene, "Solid", { 0, 0, 0 }, boxHalf));
    expectAsTheSolid(boxMesh(cuts), solid, scene, glm::vec3(1.8f, 1.3f, 1.6f), "cut " + std::to_string(cuts));
  }
}

TEST(MeshOracle, AClosedPrismMeshAnswersAsAHullCollider)
{
  Scene scene;
  const auto object = fixtures::addObject(scene.scene, "Solid");
  const auto solid = std::make_shared<ConvexMeshCollider>();
  ASSERT_TRUE(solid->setHull(*buildConvexHull(prismPoints())));
  object->addComponent(solid);

  expectAsTheSolid(prismMesh(), solid, scene, glm::vec3(1.8f, 1.3f, 1.8f), "prism");
}

TEST(MeshOracle, ContactsOverBumpyGroundsCoverAndDoNotOverreach)
{
  expectSoundOver(false, 3);
}

TEST(MeshOracle, ContactsOfAMovingBodyOverBumpyGroundsAreOnIt)
{
  expectSoundOver(true, 9);
}

TEST(MeshOracle, CuttingTheSameShapeFinerGivesTheSameContacts)
{
  Scene scene;
  const auto coarse = scene.mesh(boxMesh(1));
  const auto fine = scene.mesh(boxMesh(5));
  Random random(13);
  for (const Kind kind : kinds)
  {
    const auto body = scene.body(kind);
    int poses = 0;
    int differ = 0;
    std::string first;
    for (int i = 0; i < 4000 && poses < 200; ++i)
    {
      random.pose(*body, random.within({ 1.8f, 1.3f, 1.6f }));
      const auto a = collisions::findMeshContacts(*body, *coarse, glm::vec3(0));
      if (std::ranges::none_of(a, [](const auto& c) { return c.overlap() > 0.0f && c.overlap() < 0.04f; }))
      {
        continue;
      }
      const auto b = collisions::findMeshContacts(*body, *fine, glm::vec3(0));
      ++poses;
      // A finer mesh has more edges to meet, each adding shallower contacts; the deepest is the same.
      const auto deepestOf = [](const std::vector<collisions::Contact>& these)
      {
        return *std::ranges::max_element(these, {}, &collisions::Contact::overlap);
      };
      const bool same = !b.empty() && glm::dot(deepestOf(a).normal(), deepestOf(b).normal()) > 0.98f &&
                        std::abs(deepestOf(a).overlap() - deepestOf(b).overlap()) < 5e-3f;
      if (!same && ++differ == 1)
      {
        first = describe(*body, kind) + ": " + std::to_string(a.size()) + " against " + std::to_string(b.size());
      }
    }
    EXPECT_GT(poses, 30) << names[static_cast<size_t>(kind)];
    EXPECT_LE(differ, poses / 7) << names[static_cast<size_t>(kind)] << " of " << poses << " " << first;
    transformOf(*body)->setPosition({ 100, 100, 100 });
  }
}
