#include <gtest/gtest.h>

#include "GizmoFixtures.h"
#include "TestScene.h"
#include <ViewportGizmo.h>
#include <imgui.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Transform.h>

#include <glm/gtc/quaternion.hpp>
#include <cmath>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <utility>
#include <uuid.h>
#include <vector>

namespace {
  using namespace gizmoFixtures;

  constexpr int moveFrames = 5;
  constexpr float movePixels = 10.0f;

  [[nodiscard]] gizmo::ParentFrame parentFrameFor(const std::shared_ptr<Object>& object)
  {
    gizmo::ParentFrame frame;
    const auto parent = object->getParent();
    const auto parentTransform = parent ? fixtures::transformOf(parent) : nullptr;

    if (parentTransform)
    {
      frame.position = parentTransform->getPosition();
      frame.orientation = glm::quat(glm::radians(parentTransform->getRotation()));
      frame.scale = parentTransform->getScale();
    }

    return frame;
  }

  // The input ViewportGizmo builds for this object, so the headless core can say where its handles are.
  [[nodiscard]] gizmo::Input inputFor(const std::shared_ptr<Object>& object, const gizmo::View& view)
  {
    const auto transform = fixtures::transformOf(object);

    gizmo::Input input;
    input.view = view;
    input.mouseOverView = true;
    input.local = { transform->getLocalPosition(), transform->getLocalRotation(), transform->getLocalScale() };
    input.world = { transform->getPosition(), transform->getRotation(), transform->getScale() };
    input.parent = parentFrameFor(object);

    return input;
  }

  [[nodiscard]] glm::vec2 xArrowTip(const std::shared_ptr<Object>& object, const gizmo::View& view)
  {
    gizmo::State state;
    state.mode = gizmo::Mode::translate;
    state.space = gizmo::Space::world;

    const auto frame = gizmo::update(state, inputFor(object, view));
    return *gizmo::project(view, findLine(frame, gizmo::Handle::x)->b);
  }

  struct RingGrab {
    glm::vec2 point{ 0.0f };
    glm::vec2 tangent{ 1.0f, 0.0f };
    bool found = false;
  };

  // A point on the world Y ring that no other handle claims, and the screen direction of the ring there.
  [[nodiscard]] RingGrab worldYRingGrab(const std::shared_ptr<Object>& object, const gizmo::View& view)
  {
    gizmo::State state;
    state.mode = gizmo::Mode::rotate;
    state.space = gizmo::Space::world;

    gizmo::Input input = inputFor(object, view);
    const auto frame = gizmo::update(state, input);

    // The rings are drawn as thin quads, so a triangle's centroid sits on the ring and its longest edge runs along it.
    for (const auto& triangle : frame.triangles)
    {
      if (triangle.handle != gizmo::Handle::y)
      {
        continue;
      }

      const auto a = gizmo::project(view, triangle.a);
      const auto b = gizmo::project(view, triangle.b);
      const auto c = gizmo::project(view, triangle.c);
      if (!a || !b || !c)
      {
        continue;
      }

      glm::vec2 longest = *b - *a;
      for (const glm::vec2 edge : { *c - *b, *a - *c })
      {
        if (glm::length(edge) > glm::length(longest))
        {
          longest = edge;
        }
      }

      if (glm::length(longest) < 2.0f)
      {
        continue;
      }

      const glm::vec2 centroid = (*a + *b + *c) / 3.0f;
      gizmo::State probe = state;
      input.mouse = centroid;
      if (gizmo::update(probe, input).hovered == gizmo::Handle::y)
      {
        return { centroid, glm::normalize(longest), true };
      }
    }

    return {};
  }

  class ViewportGizmoTest : public testing::Test {
  protected:
    void SetUp() override
    {
      m_context = ImGui::CreateContext();
      ImGuiIO& io = ImGui::GetIO();
      io.IniFilename = nullptr;
      io.LogFilename = nullptr;
      io.DisplaySize = ImVec2(800.0f, 600.0f);
      io.DeltaTime = 1.0f / 60.0f;

      m_gizmo.setSpace(gizmo::Space::world);
      m_gizmo.setEditCallback([this](const uuids::uuid& id, const std::shared_ptr<Component>&)
      {
        edits.push_back(id);
      });
      m_gizmo.setEditCommittedCallback([this](const uuids::uuid& id, const nlohmann::json& before,
                                              const nlohmann::json& after)
      {
        commitTargets.push_back(id);
        commits.emplace_back(before, after);
      });
      m_gizmo.setGestureEndedCallback([this]
      {
        ++gesturesEnded;
      });
    }

    void TearDown() override
    {
      ImGui::DestroyContext(m_context);
    }

    // One editor frame: ImGui's input state is read straight from GetIO(), which no NewFrame touches here.
    void step(const std::optional<uuids::uuid>& target, const glm::vec2 mouse, const bool down,
              const bool editable = true)
    {
      ImGuiIO& io = ImGui::GetIO();
      io.MousePos = ImVec2(mouse.x, mouse.y);
      io.MouseDown[0] = down;

      m_gizmo.update(m_scene.objectManager.get(), target, m_view, nullptr, editable, gizmo::Snap{}, true);
    }

    // Hover, press and move in the mouse's steps along `direction`, leaving the button down.
    void pressAndMove(const std::shared_ptr<Object>& object, const glm::vec2 start, const glm::vec2 direction,
                      const int frames)
    {
      const auto target = object->getUUID();
      step(target, start, false);
      step(target, start, true);

      for (int i = 1; i <= frames; ++i)
      {
        step(target, start + direction * static_cast<float>(i), true);
      }
    }

    void useOffAxisCamera()
    {
      m_view = makeOffAxisFixture().view;
    }

    std::shared_ptr<Object> makeParentedChild(const glm::vec3& parentScale, const glm::vec3& parentRotation)
    {
      m_parent = fixtures::addObject(m_scene, "Parent");
      const auto parentTransform = fixtures::transformOf(m_parent);
      parentTransform->setPosition(glm::vec3(3.0f, -1.0f, 2.0f));
      parentTransform->setRotation(parentRotation);
      parentTransform->setScale(parentScale);

      auto child = fixtures::addChildObject(m_scene, "Child", m_parent);
      fixtures::transformOf(child)->setPosition(glm::vec3(1.0f, 0.5f, 0.0f));

      return child;
    }

    // Drags the world X arrow of a child of a posed parent and checks the child only moved along world X.
    void expectWorldXDragStaysOnWorldX(const glm::vec3& parentScale)
    {
      m_gizmo.setMode(gizmo::Mode::translate);
      const auto child = makeParentedChild(parentScale, glm::vec3(0.0f, 90.0f, 0.0f));
      const auto transform = fixtures::transformOf(child);
      const auto target = child->getUUID();

      const glm::vec3 startPosition = transform->getPosition();
      const glm::quat startOrientation = transform->getOrientation();
      const glm::vec3 startScale = transform->getScale();
      const nlohmann::json childBefore = transform->serialize();
      const nlohmann::json parentBefore = fixtures::transformOf(m_parent)->serialize();

      const glm::vec2 tip = xArrowTip(child, m_view);
      step(target, tip, false);
      ASSERT_TRUE(m_gizmo.capturesMouseAt(tip));
      step(target, tip, true);

      float previousX = startPosition.x;
      for (int i = 1; i <= moveFrames; ++i)
      {
        step(target, tip + glm::vec2(movePixels * static_cast<float>(i), 0.0f), true);

        const glm::vec3 position = transform->getPosition();
        EXPECT_GT(position.x, startPosition.x + 0.01f) << "frame " << i;
        EXPECT_GE(position.x, previousX - 1e-6f) << "frame " << i;
        EXPECT_NEAR(position.y, startPosition.y, 1e-4f) << "frame " << i;
        EXPECT_NEAR(position.z, startPosition.z, 1e-4f) << "frame " << i;
        EXPECT_GT(std::abs(glm::dot(transform->getOrientation(), startOrientation)), 1.0f - 1e-5f) << "frame " << i;
        fixtures::expectNear(transform->getScale(), startScale, 1e-5f);
        previousX = position.x;
      }

      step(target, tip + glm::vec2(movePixels * static_cast<float>(moveFrames), 0.0f), false);

      EXPECT_GE(static_cast<int>(edits.size()), moveFrames);
      EXPECT_EQ(fixtures::transformOf(m_parent)->serialize(), parentBefore);
      ASSERT_EQ(commits.size(), 1u);
      EXPECT_EQ(commitTargets[0], target);
      EXPECT_EQ(commits[0].first, childBefore);
      EXPECT_EQ(commits[0].second, transform->serialize());
      EXPECT_EQ(gesturesEnded, 1);
    }

    fixtures::Scene m_scene;
    ViewportGizmo m_gizmo;
    gizmo::View m_view = GizmoFixture{}.view;
    std::shared_ptr<Object> m_parent;

    std::vector<uuids::uuid> edits;
    std::vector<uuids::uuid> commitTargets;
    std::vector<std::pair<nlohmann::json, nlohmann::json>> commits;
    int gesturesEnded = 0;

  private:
    ImGuiContext* m_context = nullptr;
  };
}

TEST_F(ViewportGizmoTest, AWorldXDragOnAChildOfATurnedScaledMovedParentMovesItOnlyAlongWorldX)
{
  expectWorldXDragStaysOnWorldX(glm::vec3(2.0f));
}

TEST_F(ViewportGizmoTest, AWorldXDragOnAChildOfANonUniformlyScaledTurnedParentKeepsYAndZ)
{
  expectWorldXDragStaysOnWorldX(glm::vec3(1.0f, 2.0f, 3.0f));
}

TEST_F(ViewportGizmoTest, AWorldYRingDragOnAChildOfATiltedParentTurnsItAboutWorldY)
{
  useOffAxisCamera();
  m_gizmo.setMode(gizmo::Mode::rotate);

  const auto child = makeParentedChild(glm::vec3(1.0f), glm::vec3(90.0f, 0.0f, 0.0f));
  const auto transform = fixtures::transformOf(child);
  transform->setRotation(glm::vec3(0.0f, 0.0f, 30.0f));
  const auto target = child->getUUID();

  const glm::vec3 startPosition = transform->getPosition();
  const glm::quat startOrientation = transform->getOrientation();

  const RingGrab grab = worldYRingGrab(child, m_view);
  ASSERT_TRUE(grab.found);

  step(target, grab.point, false);
  ASSERT_TRUE(m_gizmo.capturesMouseAt(grab.point));
  step(target, grab.point, true);
  for (int i = 1; i <= 6; ++i)
  {
    step(target, grab.point + grab.tangent * (8.0f * static_cast<float>(i)), true);
  }
  step(target, grab.point + grab.tangent * 48.0f, false);

  EXPECT_FALSE(edits.empty());

  const glm::quat delta = transform->getOrientation() * glm::inverse(startOrientation);
  EXPECT_GT(rotationAngleDegrees(delta), 1.0f);

  const glm::vec3 axisPart(delta.x, delta.y, delta.z);
  ASSERT_GT(glm::length(axisPart), 1e-6f);
  EXPECT_GT(std::abs(glm::dot(glm::normalize(axisPart), glm::vec3(0.0f, 1.0f, 0.0f))), 0.999f);

  fixtures::expectNear(transform->getPosition(), startPosition, 1e-4f);
  EXPECT_EQ(commits.size(), 1u);
  EXPECT_EQ(gesturesEnded, 1);
}

TEST_F(ViewportGizmoTest, LosingEditabilityMidDragCommitsTheDragOnceAndEndsTheGesture)
{
  m_gizmo.setMode(gizmo::Mode::translate);
  const auto object = fixtures::addObject(m_scene, "Object");
  const auto transform = fixtures::transformOf(object);
  const auto target = object->getUUID();

  const nlohmann::json before = transform->serialize();
  const glm::vec2 tip = xArrowTip(object, m_view);

  step(target, tip, false);
  ASSERT_TRUE(m_gizmo.capturesMouseAt(tip));

  pressAndMove(object, tip, glm::vec2(movePixels, 0.0f), 2);
  const glm::vec2 lastMouse = tip + glm::vec2(2.0f * movePixels, 0.0f);

  ASSERT_FALSE(edits.empty());
  ASSERT_GT(transform->getPosition().x, 0.01f);
  ASSERT_TRUE(commits.empty());
  const auto editsBeforeLoss = edits.size();

  step(target, lastMouse, true, false);

  ASSERT_EQ(commits.size(), 1u);
  EXPECT_EQ(commitTargets[0], target);
  EXPECT_EQ(commits[0].first, before);
  EXPECT_EQ(commits[0].second, transform->serialize());
  EXPECT_NE(commits[0].first, commits[0].second);
  EXPECT_EQ(gesturesEnded, 1);
  EXPECT_FALSE(m_gizmo.capturesMouseAt(tip));
  EXPECT_FALSE(m_gizmo.capturesMouseAt(lastMouse));
  EXPECT_FALSE(m_gizmo.capturesMouseAt(glm::vec2(10.0f, 10.0f)));

  const nlohmann::json afterLoss = transform->serialize();
  step(target, lastMouse + glm::vec2(30.0f, 0.0f), true, false);
  step(target, lastMouse + glm::vec2(30.0f, 0.0f), false, false);

  EXPECT_EQ(edits.size(), editsBeforeLoss);
  EXPECT_EQ(commits.size(), 1u);
  EXPECT_EQ(gesturesEnded, 1);
  EXPECT_EQ(transform->serialize(), afterLoss);
}

TEST_F(ViewportGizmoTest, RegainingEditabilityWithTheButtonStillHeldDoesNotResumeOrRestartTheDrag)
{
  m_gizmo.setMode(gizmo::Mode::translate);
  const auto object = fixtures::addObject(m_scene, "Object");
  const auto transform = fixtures::transformOf(object);
  const auto target = object->getUUID();

  const glm::vec2 tip = xArrowTip(object, m_view);
  pressAndMove(object, tip, glm::vec2(movePixels, 0.0f), 2);
  const glm::vec2 lastMouse = tip + glm::vec2(2.0f * movePixels, 0.0f);
  step(target, lastMouse, true, false);

  ASSERT_EQ(commits.size(), 1u);
  const auto editsAtLoss = edits.size();
  const nlohmann::json poseAtLoss = transform->serialize();

  // Hold the button with the cursor right on the moved arrow, where a fresh press would start a drag.
  const glm::vec2 heldTip = xArrowTip(object, m_view);
  step(target, heldTip, true);
  ASSERT_TRUE(m_gizmo.capturesMouseAt(heldTip));
  step(target, heldTip + glm::vec2(movePixels, 0.0f), true);

  EXPECT_EQ(edits.size(), editsAtLoss);
  EXPECT_EQ(commits.size(), 1u);
  EXPECT_EQ(gesturesEnded, 1);
  EXPECT_EQ(transform->serialize(), poseAtLoss);

  step(target, heldTip + glm::vec2(movePixels, 0.0f), false);
  EXPECT_EQ(commits.size(), 1u);
  EXPECT_EQ(gesturesEnded, 1);

  const glm::vec2 newTip = xArrowTip(object, m_view);
  pressAndMove(object, newTip, glm::vec2(movePixels, 0.0f), 2);
  EXPECT_GT(edits.size(), editsAtLoss);
  EXPECT_GT(transform->getPosition().x, 0.0f);

  step(target, newTip + glm::vec2(2.0f * movePixels, 0.0f), false);
  EXPECT_EQ(commits.size(), 2u);
  EXPECT_EQ(commits[1].first, poseAtLoss);
  EXPECT_EQ(gesturesEnded, 2);
}

TEST_F(ViewportGizmoTest, APressMadeWhileReadOnlyDoesNotStartADragWhenEditingReturns)
{
  m_gizmo.setMode(gizmo::Mode::translate);
  const auto object = fixtures::addObject(m_scene, "Object");
  const auto transform = fixtures::transformOf(object);
  const auto target = object->getUUID();

  const glm::vec2 tip = xArrowTip(object, m_view);
  const nlohmann::json poseBefore = transform->serialize();

  step(target, tip, false, false);
  step(target, tip, true, false);
  step(target, tip, true);
  step(target, tip + glm::vec2(movePixels, 0.0f), true);

  EXPECT_TRUE(edits.empty());
  EXPECT_TRUE(commits.empty());
  EXPECT_EQ(gesturesEnded, 0);
  EXPECT_EQ(transform->serialize(), poseBefore);

  step(target, tip + glm::vec2(movePixels, 0.0f), false);
  EXPECT_TRUE(commits.empty());

  pressAndMove(object, tip, glm::vec2(movePixels, 0.0f), 2);
  EXPECT_FALSE(edits.empty());
  EXPECT_GT(transform->getPosition().x, 0.0f);

  step(target, tip + glm::vec2(2.0f * movePixels, 0.0f), false);
  EXPECT_EQ(commits.size(), 1u);
  EXPECT_EQ(gesturesEnded, 1);
}

TEST_F(ViewportGizmoTest, APressMadeWithNoTargetDoesNotStartADragWhenTheTargetAppears)
{
  m_gizmo.setMode(gizmo::Mode::translate);
  const auto object = fixtures::addObject(m_scene, "Object");
  const auto transform = fixtures::transformOf(object);
  const auto target = object->getUUID();

  const glm::vec2 tip = xArrowTip(object, m_view);
  const nlohmann::json poseBefore = transform->serialize();

  step(std::nullopt, tip, false);
  step(std::nullopt, tip, true);
  step(target, tip, true);
  step(target, tip + glm::vec2(movePixels, 0.0f), true);

  EXPECT_TRUE(edits.empty());
  EXPECT_TRUE(commits.empty());
  EXPECT_EQ(gesturesEnded, 0);
  EXPECT_EQ(transform->serialize(), poseBefore);

  step(target, tip + glm::vec2(movePixels, 0.0f), false);
  pressAndMove(object, tip, glm::vec2(movePixels, 0.0f), 2);
  EXPECT_FALSE(edits.empty());
  EXPECT_GT(transform->getPosition().x, 0.0f);

  step(target, tip + glm::vec2(2.0f * movePixels, 0.0f), false);
  EXPECT_EQ(commits.size(), 1u);
  EXPECT_EQ(gesturesEnded, 1);
}

TEST_F(ViewportGizmoTest, LosingTheTargetObjectMidDragEndsTheGestureWithoutACommit)
{
  m_gizmo.setMode(gizmo::Mode::translate);
  const auto object = fixtures::addObject(m_scene, "Object");
  const auto target = object->getUUID();

  const glm::vec2 tip = xArrowTip(object, m_view);
  pressAndMove(object, tip, glm::vec2(movePixels, 0.0f), 2);
  ASSERT_FALSE(edits.empty());
  ASSERT_EQ(gesturesEnded, 0);

  m_scene.objectManager->removeSubtree(object);
  step(target, tip + glm::vec2(3.0f * movePixels, 0.0f), true);

  EXPECT_TRUE(commits.empty());
  EXPECT_EQ(gesturesEnded, 1);
  EXPECT_FALSE(m_gizmo.capturesMouseAt(tip));
}

TEST_F(ViewportGizmoTest, SelectingAnotherObjectMidDragCommitsTheFirstDragOnce)
{
  m_gizmo.setMode(gizmo::Mode::translate);
  const auto first = fixtures::addObject(m_scene, "First");
  const auto second = fixtures::addObject(m_scene, "Second", glm::vec3(0.0f, 2.0f, 0.0f));
  const nlohmann::json firstBefore = fixtures::transformOf(first)->serialize();
  const nlohmann::json secondBefore = fixtures::transformOf(second)->serialize();

  const glm::vec2 tip = xArrowTip(first, m_view);
  pressAndMove(first, tip, glm::vec2(movePixels, 0.0f), 2);
  ASSERT_FALSE(edits.empty());

  step(second->getUUID(), tip + glm::vec2(2.0f * movePixels, 0.0f), true);

  ASSERT_EQ(commits.size(), 1u);
  EXPECT_EQ(commitTargets[0], first->getUUID());
  EXPECT_EQ(commits[0].first, firstBefore);
  EXPECT_EQ(commits[0].second, fixtures::transformOf(first)->serialize());
  EXPECT_NE(commits[0].first, commits[0].second);
  EXPECT_EQ(gesturesEnded, 1);
  EXPECT_EQ(fixtures::transformOf(second)->serialize(), secondBefore);
}

// The handle is pressed where the object is drawn, and the drag carries on from the newer values.
TEST_F(ViewportGizmoTest, ADragStartsFromTheValuesTheDragStartCallbackPutsInPlace)
{
  m_gizmo.setMode(gizmo::Mode::translate);
  const auto object = fixtures::addObject(m_scene, "Moving");
  const auto transform = fixtures::transformOf(object);

  // The server has it higher than it is drawn.
  int starts = 0;
  m_gizmo.setDragStartCallback([&]
  {
    ++starts;
    transform->setPosition(glm::vec3(0.0f, 3.0f, 0.0f));
  });

  pressAndMove(object, xArrowTip(object, m_view), glm::vec2(movePixels, 0.0f), moveFrames);

  EXPECT_EQ(starts, 1);
  EXPECT_GT(transform->getPosition().x, 0.01f);
  EXPECT_NEAR(transform->getPosition().y, 3.0f, 1e-4f);
}
