#include <gtest/gtest.h>

#include "TestPrinters.h"
#include "TestScene.h"
#include "collisions/MeshBody.h"
#include "collisions/MeshFace.h"
#include "collisions/MeshTouch.h"
#include "objects/Object.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/TriangleMesh.h"

#include <glm/geometric.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <array>

namespace {
  using collisions::detail::Edge;
  using collisions::detail::Face;
  using collisions::detail::MeshBody;
  using collisions::detail::Scratch;
  using fixtures::expectNear;

  constexpr float tolerance = 2e-3f;
  const glm::vec3 up(0, 1, 0);

  // A square of floor from -2 to 2, counter-clockwise from above.
  const std::array<glm::vec3, 4> corners{ glm::vec3(-2, 0, -2), glm::vec3(-2, 0, 2), glm::vec3(2, 0, 2),
                                          glm::vec3(2, 0, -2) };
  const std::array<Edge, 4> rim{ Edge{ true }, Edge{ true }, Edge{ true }, Edge{ true } };
  const std::array<Edge, 4> seams{};

  Scratch touched(Collider& collider, const std::array<Edge, 4>& edges, const glm::vec3& sweep = glm::vec3(0))
  {
    Scratch scratch;
    auto body = MeshBody::of(collider);
    const collisions::detail::Query query{ *body, sweep, sweep, 0.1f, scratch };
    collisions::detail::collectFace(query, Face{ corners, edges, up });

    return scratch;
  }

  Scratch sphereAt(const glm::vec3& at, const std::array<Edge, 4>& edges = rim)
  {
    auto scene = fixtures::makeScene();
    const auto sphere = fixtures::addSphereCollider(fixtures::addObject(scene, "Sphere", at), 1.0f);

    return touched(*sphere, edges);
  }
}

TEST(MeshTouch, ABodyOverAFaceIsPushedAlongItsNormal)
{
  const Scratch scratch = sphereAt({ 0.3f, 0.9f, 0.4f });

  ASSERT_EQ(scratch.touches.size(), 1u);
  expectNear(scratch.touches[0].normal, up, tolerance);
  EXPECT_NEAR(scratch.touches[0].depth, 0.1f, tolerance);
  ASSERT_EQ(scratch.touches[0].count, 1u);
  expectNear(scratch.points[0].point, { 0.3f, -0.1f, 0.4f }, tolerance);
}

TEST(MeshTouch, ABodyBehindAFaceOrOutOfReachOfItIsNotTouched)
{
  EXPECT_TRUE(sphereAt({ 0, -0.5f, 0 }).touches.empty());
  EXPECT_TRUE(sphereAt({ 0, 1.2f, 0 }).touches.empty());
  EXPECT_FALSE(sphereAt({ 0, 1.05f, 0 }).touches.empty());
}

TEST(MeshTouch, ASphereWhoseMiddleCameThroughASmallFaceIsPushedBackToItsFront)
{
  auto scene = fixtures::makeScene();
  const auto sphere = fixtures::addSphereCollider(fixtures::addObject(scene, "Sphere", { 0.2f, -0.1f, 0 }), 1.0f);

  const Scratch scratch = touched(*sphere, rim, { 0, -0.3f, 0 });

  ASSERT_EQ(scratch.touches.size(), 1u);
  expectNear(scratch.touches[0].normal, up, tolerance);
  EXPECT_NEAR(scratch.touches[0].depth, 1.1f, tolerance);
}

TEST(MeshTouch, AnOpenRimGivesTheLineFromItAndASeamDoesNot)
{
  const glm::vec3 past(2.6f, 0.6f, 0);

  const Scratch open = sphereAt(past);

  ASSERT_EQ(open.touches.size(), 1u);
  expectNear(open.touches[0].normal, glm::normalize(glm::vec3(0.6f, 0.6f, 0)), tolerance);
  EXPECT_NEAR(open.touches[0].depth, 1.0f - glm::length(glm::vec2(0.6f, 0.6f)), tolerance);
  EXPECT_TRUE(sphereAt(past, seams).touches.empty());
}

TEST(MeshTouch, AnOverlappingBoxTakesTheFacesPointsUnderIt)
{
  auto scene = fixtures::makeScene();
  const auto box = fixtures::addBoxCollider(fixtures::addObject(scene, "Box", { 0, 0.9f, 0 }));

  const Scratch scratch = touched(*box, rim);

  ASSERT_EQ(scratch.touches.size(), 1u);
  expectNear(scratch.touches[0].normal, up, tolerance);
  EXPECT_NEAR(scratch.touches[0].depth, 0.1f, tolerance);
  EXPECT_EQ(scratch.touches[0].count, 4u);
}

TEST(MeshTouch, AFaceIsCutToTheBodysReach)
{
  const auto mesh = TriangleMesh::create({ { -100, 0, -100 }, { -100, 0, 100 }, { 100, 0, 0 } }, { 0, 1, 2 });
  const collisions::detail::MeshFrame frame(mesh.get(), glm::mat4(1));
  collisions::detail::FaceBuffers buffers;

  const auto face = collisions::detail::faceOf(frame, 0, { glm::dvec3(-1), glm::dvec3(1) }, buffers);

  ASSERT_TRUE(face.has_value());
  expectNear(face->normal, up, tolerance);
  ASSERT_EQ(face->corners.size(), 4u);
  for (const auto& corner : face->corners)
  {
    EXPECT_NEAR(std::abs(corner.x), 1.0f, tolerance);
    EXPECT_NEAR(std::abs(corner.z), 1.0f, tolerance);
  }
  EXPECT_FALSE(collisions::detail::faceOf(frame, 0, { glm::dvec3(150), glm::dvec3(151) }, buffers).has_value());
}
