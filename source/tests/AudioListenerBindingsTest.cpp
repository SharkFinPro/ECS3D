#include <gtest/gtest.h>

#include "TestScene.h"
#include "bindings/AudioListenerBindings.h"
#include "bindings/BindingContext.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/AudioListener.h"

#include <NewUuid.h>
#include <Protocol.h>
#include <Replication.h>
#include <StructuralChanges.h>
#include <memory>
#include <string>
#include <uuid.h>
#include <vector>

namespace {
  class AudioListenerBindingsTest : public testing::Test {
  protected:
    void SetUp() override
    {
      m_scene = fixtures::makeScene();
      m_object = fixtures::addObject(m_scene, "Ears");
      m_listener = std::make_shared<AudioListener>();
      m_object->addComponent(m_listener);

      BindingContext::setObjectManager(m_scene.objectManager.get());
      m_bindings = AudioListenerBindingsProvider::getBindings();
      m_id = uuids::to_string(m_object->getUUID());
    }

    void TearDown() override
    {
      BindingContext::setObjectManager(nullptr);
      static_cast<void>(BindingContext::takeComponentEdits());
    }

    fixtures::Scene m_scene;
    std::shared_ptr<Object> m_object;
    std::shared_ptr<AudioListener> m_listener;
    AudioListenerBindings m_bindings{};
    std::string m_id;
  };
}

TEST_F(AudioListenerBindingsTest, SetActiveReadsBackAndRecordsOnlyAChange)
{
  const char* id = m_id.c_str();
  ASSERT_TRUE(m_bindings.getActive(id));

  m_bindings.setActive(id, true);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  m_bindings.setActive(id, false);
  EXPECT_FALSE(m_bindings.getActive(id));
  EXPECT_FALSE(m_listener->isActive());
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  m_bindings.setActive(id, true);
  EXPECT_TRUE(m_bindings.getActive(id));
  EXPECT_TRUE(m_listener->isActive());
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);
}

TEST_F(AudioListenerBindingsTest, AMissingListenerReadsFalseAndIgnoresWrites)
{
  const auto missing = uuids::to_string(newUuid());
  const auto bare = uuids::to_string(fixtures::addObject(m_scene, "Bare")->getUUID());

  EXPECT_TRUE(m_bindings.has(m_id.c_str()));
  for (const char* id : { missing.c_str(), bare.c_str(), "not-a-uuid", static_cast<const char*>(nullptr) })
  {
    EXPECT_FALSE(m_bindings.has(id));
    EXPECT_FALSE(m_bindings.getActive(id));
    m_bindings.setActive(id, false);
  }

  EXPECT_TRUE(m_listener->isActive());
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(AudioListenerBindingsTest, WithoutASceneNothingIsFoundOrChanged)
{
  BindingContext::setObjectManager(nullptr);

  EXPECT_FALSE(m_bindings.has(m_id.c_str()));
  EXPECT_FALSE(m_bindings.getActive(m_id.c_str()));
  m_bindings.setActive(m_id.c_str(), false);

  EXPECT_TRUE(m_listener->isActive());
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

// The path ServerApp takes after a tick: the recorded edit becomes an editComponent message a client applies.
TEST_F(AudioListenerBindingsTest, AScriptsChangeReachesAClientsCopy)
{
  const auto client = fixtures::makeScene();
  const auto copy = std::make_shared<Object>("Ears", m_object->getUUID());
  const auto received = std::make_shared<AudioListener>();
  copy->addComponent(received);
  client.objectManager->addObject(copy);
  ASSERT_TRUE(received->isActive());

  m_bindings.setActive(m_id.c_str(), false);

  std::vector<net::Message> sent;
  replicateStructuralChanges(
    m_scene.objectManager.get(), BindingContext::takeComponentEdits, BindingContext::takeMoves,
    BindingContext::takeSpawned,
    BindingContext::takeDestroyed, BindingContext::takeStructuralComponentChanges,
    [&sent](const net::Message& message) { sent.push_back(message); },
    [](const std::vector<uuids::uuid>&, const std::vector<uuids::uuid>&) {});

  ASSERT_EQ(sent.size(), 1u);
  EXPECT_EQ(replication::applyComponentEdit(*client.objectManager, sent[0]), replication::ComponentEditResult::applied);
  EXPECT_FALSE(received->isActive());
}
