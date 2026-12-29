#include <gtest/gtest.h>

#include "TestScene.h"
#include "bindings/BindingContext.h"
#include "bindings/EnvironmentBindings.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Environment.h"

#include <NewUuid.h>
#include <Protocol.h>
#include <Replication.h>
#include <StructuralChanges.h>
#include <memory>
#include <string>
#include <uuid.h>
#include <vector>

namespace {
  class EnvironmentBindingsTest : public testing::Test {
  protected:
    void SetUp() override
    {
      m_scene = fixtures::makeScene();
      m_object = fixtures::addObject(m_scene, "Sky");
      m_environment = std::make_shared<Environment>();
      m_object->addComponent(m_environment);

      BindingContext::setObjectManager(m_scene.objectManager.get());
      m_bindings = EnvironmentBindingsProvider::getBindings();
      m_id = uuids::to_string(m_object->getUUID());
    }

    void TearDown() override
    {
      BindingContext::setObjectManager(nullptr);
      static_cast<void>(BindingContext::takeComponentEdits());
    }

    fixtures::Scene m_scene;
    std::shared_ptr<Object> m_object;
    std::shared_ptr<Environment> m_environment;
    EnvironmentBindings m_bindings{};
    std::string m_id;
  };
}

TEST_F(EnvironmentBindingsTest, SetSkyReadsBackAndRecordsOnlyAChange)
{
  const char* id = m_id.c_str();
  SkySettings sky;
  ASSERT_TRUE(m_bindings.getSky(id, &sky));
  EXPECT_EQ(sky, SkySettings{});

  m_bindings.setSky(id, &sky);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  sky.starIntensity = 0.5f;
  m_bindings.setSky(id, &sky);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  SkySettings read;
  ASSERT_TRUE(m_bindings.getSky(id, &read));
  EXPECT_EQ(read, sky);
}

TEST_F(EnvironmentBindingsTest, AMissingEnvironmentReadsFalseAndIgnoresWrites)
{
  const auto missing = uuids::to_string(newUuid());
  const auto bare = uuids::to_string(fixtures::addObject(m_scene, "Bare")->getUUID());

  EXPECT_TRUE(m_bindings.has(m_id.c_str()));
  for (const char* id : { missing.c_str(), bare.c_str(), "not-a-uuid", static_cast<const char*>(nullptr) })
  {
    SkySettings sky{ .starIntensity = 3.0f };
    EXPECT_FALSE(m_bindings.has(id));
    EXPECT_FALSE(m_bindings.getSky(id, &sky));
    EXPECT_EQ(sky.starIntensity, 3.0f);
    m_bindings.setSky(id, &sky);

    FogSettings fog{ .density = 3.0f };
    EXPECT_FALSE(m_bindings.getFog(id, &fog));
    EXPECT_EQ(fog.density, 3.0f);
    m_bindings.setFog(id, &fog);
  }

  EXPECT_FALSE(m_bindings.getSky(m_id.c_str(), nullptr));
  m_bindings.setSky(m_id.c_str(), nullptr);
  EXPECT_FALSE(m_bindings.getFog(m_id.c_str(), nullptr));
  m_bindings.setFog(m_id.c_str(), nullptr);

  EXPECT_EQ(m_environment->getSky(), SkySettings{});
  EXPECT_EQ(m_environment->getFog(), FogSettings{});
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(EnvironmentBindingsTest, SetFogReadsBackAndRecordsOnlyAChange)
{
  const char* id = m_id.c_str();
  FogSettings fog;
  ASSERT_TRUE(m_bindings.getFog(id, &fog));
  EXPECT_EQ(fog, FogSettings{});

  m_bindings.setFog(id, &fog);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  fog.density = 0.5f;
  m_bindings.setFog(id, &fog);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  FogSettings read;
  ASSERT_TRUE(m_bindings.getFog(id, &read));
  EXPECT_EQ(read, fog);
}

// The path ServerApp takes after a tick: the recorded edit becomes an editComponent message a client applies.
TEST_F(EnvironmentBindingsTest, AScriptsChangeReachesAClientsCopy)
{
  const auto client = fixtures::makeScene();
  const auto copy = std::make_shared<Object>("Sky", m_object->getUUID());
  const auto received = std::make_shared<Environment>();
  copy->addComponent(received);
  client.objectManager->addObject(copy);

  const SkySettings sky{ .zenithColor = { 0.0f, 0.0f, 0.25f }, .starIntensity = 1.5f };
  const FogSettings fog{ .density = 0.25f, .baseHeight = -4.0f };
  m_bindings.setSky(m_id.c_str(), &sky);
  m_bindings.setFog(m_id.c_str(), &fog);

  std::vector<net::Message> sent;
  replicateStructuralChanges(
    m_scene.objectManager.get(), BindingContext::takeComponentEdits, BindingContext::takeMoves,
    BindingContext::takeSpawned,
    BindingContext::takeDestroyed, BindingContext::takeStructuralComponentChanges,
    [&sent](const net::Message& message) { sent.push_back(message); },
    [](const std::vector<uuids::uuid>&, const std::vector<uuids::uuid>&) {});

  ASSERT_EQ(sent.size(), 1u);
  EXPECT_EQ(replication::applyComponentEdit(*client.objectManager, sent[0]), replication::ComponentEditResult::applied);
  EXPECT_EQ(received->getSky(), sky);
  EXPECT_EQ(received->getFog(), fog);
}
