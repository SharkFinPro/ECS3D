#include <gtest/gtest.h>

#include "OrbitCamera.h"

#include <glm/geometric.hpp>
#include <glm/matrix.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <limits>

namespace {
  constexpr float tolerance = 1e-3f;

  glm::vec3 viewSpace(const OrbitCamera& camera, const glm::vec3& point)
  {
    return glm::vec3(camera.viewMatrix() * glm::vec4(point, 1.0f));
  }
}

TEST(OrbitCameraTest, DefaultPositionIsTheDistanceFromTheTarget)
{
  const OrbitCamera camera;

  EXPECT_NEAR(glm::length(camera.position() - camera.target()), camera.distance(), tolerance);
  EXPECT_GT(camera.position().y, camera.target().y);
}

TEST(OrbitCameraTest, OrbitTurnsByDegreesPerPixel)
{
  OrbitCamera camera;
  const float yaw = camera.yawDegrees();
  const float pitch = camera.pitchDegrees();

  camera.orbit(10.0f, 20.0f);

  EXPECT_NEAR(camera.yawDegrees(), yaw - 10.0f * OrbitCamera::degreesPerPixel, tolerance);
  EXPECT_NEAR(camera.pitchDegrees(), pitch + 20.0f * OrbitCamera::degreesPerPixel, tolerance);
  EXPECT_NEAR(glm::length(camera.position() - camera.target()), camera.distance(), tolerance);
}

TEST(OrbitCameraTest, DraggingRightMovesTheCameraLeft)
{
  OrbitCamera camera;
  const glm::vec3 before = camera.position();
  const glm::vec3 right = glm::vec3(glm::transpose(camera.viewMatrix())[0]);

  camera.orbit(20.0f, 0.0f);

  EXPECT_LT(glm::dot(camera.position() - before, right), 0.0f);

  camera.orbit(-40.0f, 0.0f);

  EXPECT_GT(glm::dot(camera.position() - before, right), 0.0f);
}

TEST(OrbitCameraTest, PitchClampsAtBothLimits)
{
  OrbitCamera camera;

  camera.orbit(0.0f, 10.0f);
  EXPECT_NEAR(camera.pitchDegrees(), 25.0f + 10.0f * OrbitCamera::degreesPerPixel, tolerance);

  camera.orbit(0.0f, 100000.0f);
  EXPECT_NEAR(camera.pitchDegrees(), OrbitCamera::maxPitchDegrees, tolerance);

  camera.orbit(0.0f, -1000000.0f);
  EXPECT_NEAR(camera.pitchDegrees(), OrbitCamera::minPitchDegrees, tolerance);
}

TEST(OrbitCameraTest, YawWrapsIntoOneTurn)
{
  OrbitCamera camera;

  camera.orbit(200.0f, 0.0f);
  EXPECT_NEAR(camera.yawDegrees(), 345.0f, tolerance);

  camera.orbit(-200.0f, 0.0f);
  EXPECT_NEAR(camera.yawDegrees(), 45.0f, tolerance);

  camera.orbit(-1100.0f, 0.0f);
  EXPECT_NEAR(camera.yawDegrees(), 15.0f, tolerance);
  EXPECT_GE(camera.yawDegrees(), 0.0f);
  EXPECT_LT(camera.yawDegrees(), 360.0f);
}

TEST(OrbitCameraTest, ZoomMultipliesTheDistanceAndClamps)
{
  OrbitCamera camera;
  const float distance = camera.distance();

  camera.zoom(1.0f);
  EXPECT_NEAR(camera.distance(), distance * OrbitCamera::zoomPerStep, tolerance);

  camera.zoom(-1.0f);
  EXPECT_NEAR(camera.distance(), distance, tolerance);

  camera.zoom(1000.0f);
  EXPECT_NEAR(camera.distance(), OrbitCamera::minDistance, tolerance);

  camera.zoom(-1000.0f);
  EXPECT_NEAR(camera.distance(), OrbitCamera::maxDistance, tolerance);
}

TEST(OrbitCameraTest, NonFiniteInputChangesNothing)
{
  OrbitCamera camera;
  constexpr float nan = std::numeric_limits<float>::quiet_NaN();
  constexpr float inf = std::numeric_limits<float>::infinity();

  camera.orbit(nan, 1.0f);
  camera.orbit(1.0f, inf);
  camera.zoom(nan);
  camera.zoom(-inf);

  EXPECT_NEAR(camera.yawDegrees(), 45.0f, tolerance);
  EXPECT_NEAR(camera.pitchDegrees(), 25.0f, tolerance);
  EXPECT_NEAR(camera.distance(), 8.0f, tolerance);

  camera.orbit(1.0f, 1.0f);
  camera.zoom(1.0f);

  EXPECT_NE(camera.yawDegrees(), 45.0f);
  EXPECT_NE(camera.pitchDegrees(), 25.0f);
  EXPECT_NE(camera.distance(), 8.0f);
}

TEST(OrbitCameraTest, ViewMatrixPutsTheTargetAheadAndThePositionAtTheOrigin)
{
  OrbitCamera camera;
  camera.setTarget(glm::vec3(1.0f, 2.0f, -3.0f));
  camera.orbit(30.0f, -15.0f);
  camera.zoom(2.0f);

  const glm::vec3 target = viewSpace(camera, camera.target());
  EXPECT_NEAR(target.x, 0.0f, tolerance);
  EXPECT_NEAR(target.y, 0.0f, tolerance);
  EXPECT_NEAR(target.z, -camera.distance(), tolerance);

  const glm::vec3 position = viewSpace(camera, camera.position());
  EXPECT_NEAR(position.x, 0.0f, tolerance);
  EXPECT_NEAR(position.y, 0.0f, tolerance);
  EXPECT_NEAR(position.z, 0.0f, tolerance);
}

TEST(OrbitCameraTest, AMovedTargetMovesThePositionByTheSameOffset)
{
  OrbitCamera camera;
  const glm::vec3 before = camera.position();
  const glm::vec3 offset(4.0f, -1.0f, 2.5f);

  camera.setTarget(camera.target() + offset);

  const glm::vec3 moved = camera.position() - before;
  EXPECT_NEAR(moved.x, offset.x, tolerance);
  EXPECT_NEAR(moved.y, offset.y, tolerance);
  EXPECT_NEAR(moved.z, offset.z, tolerance);
}

TEST(OrbitCameraTest, DistanceLimitsClampTheDistanceAndTheZoom)
{
  OrbitCamera camera;

  camera.setDistanceLimits(2.0f, 4.0f);
  EXPECT_NEAR(camera.distance(), 4.0f, tolerance);

  camera.zoom(1000.0f);
  EXPECT_NEAR(camera.distance(), 2.0f, tolerance);

  camera.zoom(-1000.0f);
  EXPECT_NEAR(camera.distance(), 4.0f, tolerance);

  camera.setDistance(3.0f);
  EXPECT_NEAR(camera.distance(), 3.0f, tolerance);

  camera.setDistance(100.0f);
  EXPECT_NEAR(camera.distance(), 4.0f, tolerance);

  camera.setDistance(0.1f);
  EXPECT_NEAR(camera.distance(), 2.0f, tolerance);
}

TEST(OrbitCameraTest, UnusableDistancesAndLimitsChangeNothing)
{
  OrbitCamera camera;
  constexpr float nan = std::numeric_limits<float>::quiet_NaN();
  constexpr float inf = std::numeric_limits<float>::infinity();

  camera.setDistance(nan);
  camera.setDistance(inf);
  camera.setDistanceLimits(nan, 4.0f);
  camera.setDistanceLimits(2.0f, inf);
  camera.setDistanceLimits(4.0f, 2.0f);
  camera.setDistanceLimits(0.0f, 2.0f);
  EXPECT_NEAR(camera.distance(), 8.0f, tolerance);

  camera.zoom(1000.0f);
  EXPECT_NEAR(camera.distance(), OrbitCamera::minDistance, tolerance);

  camera.setDistance(20.0f);
  EXPECT_NEAR(camera.distance(), 20.0f, tolerance);
}

TEST(OrbitCameraTest, ResetAnglesRestoresTheAnglesAndKeepsTheDistance)
{
  OrbitCamera camera;

  camera.orbit(50.0f, 40.0f);
  camera.zoom(2.0f);
  const float distance = camera.distance();
  EXPECT_NE(camera.yawDegrees(), OrbitCamera::defaultYawDegrees);

  camera.resetAngles();

  EXPECT_NEAR(camera.yawDegrees(), 45.0f, tolerance);
  EXPECT_NEAR(camera.pitchDegrees(), 25.0f, tolerance);
  EXPECT_NEAR(camera.distance(), distance, tolerance);
}
