#include <gtest/gtest.h>

#include "TestScene.h"
#include "bindings/BindingContext.h"
#include "bindings/ConstantMotionBindings.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/ConstantMotion.h"

#include <NewUuid.h>
#include <glm/vec3.hpp>
#include <limits>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <uuid.h>

namespace {
  class ConstantMotionBindingsTest : public testing::Test {
  protected:
    void SetUp() override
    {
      m_scene = fixtures::makeScene();
      m_object = fixtures::addObject(m_scene, "Wheel");
      m_component = std::make_shared<ConstantMotion>();
      m_object->addComponent(m_component);

      BindingContext::setObjectManager(m_scene.objectManager.get());
      m_bindings = ConstantMotionBindingsProvider::getBindings();
      m_id = uuids::to_string(m_object->getUUID());
    }

    void TearDown() override
    {
      BindingContext::setObjectManager(nullptr);
      static_cast<void>(BindingContext::takeComponentEdits());
    }

    void setEveryField() const
    {
      const char* id = m_id.c_str();
      m_bindings.setSpin(id, 1.0f, 2.0f, 3.0f);
      m_bindings.setVelocity(id, 4.0f, 5.0f, 6.0f);
      m_bindings.setPeriod(id, 7.0f);
      m_bindings.setRepeat(id, static_cast<int>(MotionRepeat::backAndForth));
    }

    [[nodiscard]] static MotionSpec everyField()
    {
      return { { 1, 2, 3 }, { 4, 5, 6 }, 7.0f, MotionRepeat::backAndForth };
    }

    fixtures::Scene m_scene;
    std::shared_ptr<Object> m_object;
    std::shared_ptr<ConstantMotion> m_component;
    ConstantMotionBindings m_bindings{};
    std::string m_id;
  };
}

TEST_F(ConstantMotionBindingsTest, EverySetterRecordsOneEditForAChangeAndNoneForTheSameValue)
{
  setEveryField();

  EXPECT_EQ(m_component->getMotion(), everyField());
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  setEveryField();
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  // One at a time, since the edits of one object are recorded together.
  const char* id = m_id.c_str();
  const auto expectOneEdit = [](const char* what) {
    EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u) << what;
  };
  m_bindings.setSpin(id, 1.0f, 2.0f, 4.0f);
  expectOneEdit("spin");
  m_bindings.setVelocity(id, 4.0f, 5.0f, 7.0f);
  expectOneEdit("velocity");
  m_bindings.setPeriod(id, 8.0f);
  expectOneEdit("period");
  m_bindings.setRepeat(id, static_cast<int>(MotionRepeat::restart));
  expectOneEdit("repeat");
}

TEST_F(ConstantMotionBindingsTest, EveryGetterReadsTheHeldValue)
{
  const char* id = m_id.c_str();
  EXPECT_FALSE(m_bindings.isMoving(id));
  setEveryField();

  glm::vec3 spin(0);
  glm::vec3 velocity(0);
  m_bindings.getSpin(id, &spin.x, &spin.y, &spin.z);
  m_bindings.getVelocity(id, &velocity.x, &velocity.y, &velocity.z);

  EXPECT_EQ(spin, everyField().spin);
  EXPECT_EQ(velocity, everyField().velocity);
  EXPECT_EQ(m_bindings.getPeriod(id), 7.0f);
  EXPECT_EQ(m_bindings.getRepeat(id), static_cast<int>(MotionRepeat::backAndForth));
  EXPECT_TRUE(m_bindings.isMoving(id));
}

TEST_F(ConstantMotionBindingsTest, RefusedAndClampedValuesRecordOnlyARealChange)
{
  const char* id = m_id.c_str();
  setEveryField();
  ASSERT_EQ(BindingContext::takeComponentEdits().size(), 1u);
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float infinity = std::numeric_limits<float>::infinity();

  m_bindings.setSpin(id, nan, 0.0f, 0.0f);
  m_bindings.setVelocity(id, 0.0f, infinity, 0.0f);
  m_bindings.setPeriod(id, nan);
  // 256 and 257 would cast to real values.
  for (const int unknown : { -1, 2, 256, 257 })
  {
    m_bindings.setRepeat(id, unknown);
  }

  EXPECT_EQ(m_component->getMotion(), everyField());
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  m_bindings.setPeriod(id, -5.0f);
  EXPECT_EQ(m_bindings.getPeriod(id), 0.0f);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  m_bindings.setPeriod(id, -6.0f);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(ConstantMotionBindingsTest, AMissingComponentReadsZeroAndIgnoresWrites)
{
  const auto missing = uuids::to_string(newUuid());
  const auto bare = uuids::to_string(fixtures::addObject(m_scene, "Bare")->getUUID());
  setEveryField();
  static_cast<void>(BindingContext::takeComponentEdits());

  EXPECT_TRUE(m_bindings.has(m_id.c_str()));
  for (const char* id : { missing.c_str(), bare.c_str(), "not-a-uuid", static_cast<const char*>(nullptr) })
  {
    EXPECT_FALSE(m_bindings.has(id));
    EXPECT_FALSE(m_bindings.isMoving(id));
    EXPECT_EQ(m_bindings.getPeriod(id), 0.0f);
    EXPECT_EQ(m_bindings.getRepeat(id), 0);
    m_bindings.setSpin(id, 9.0f, 9.0f, 9.0f);
    m_bindings.setVelocity(id, 9.0f, 9.0f, 9.0f);
    m_bindings.setPeriod(id, 9.0f);
    m_bindings.setRepeat(id, 0);
  }

  EXPECT_EQ(m_component->getMotion(), everyField());
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(ConstantMotionBindingsTest, WhatAScriptChangesWhilePlayingIsDiscardedAtStop)
{
  const auto authored = m_component->serialize();
  m_scene.objectManager->start();

  setEveryField();
  ASSERT_EQ(m_component->getMotion(), everyField());
  EXPECT_EQ(m_component->serialize(), authored);

  m_scene.objectManager->stop();

  EXPECT_EQ(m_component->getMotion(), MotionSpec{});
}
