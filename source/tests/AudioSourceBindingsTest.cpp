#include <gtest/gtest.h>

#include "TestScene.h"
#include "bindings/AudioSourceBindings.h"
#include "bindings/BindingContext.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/AudioSource.h"

#include <NewUuid.h>
#include <Protocol.h>
#include <Replication.h>
#include <StructuralChanges.h>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <uuid.h>
#include <vector>

namespace {
  class AudioSourceBindingsTest : public testing::Test {
  protected:
    void SetUp() override
    {
      m_scene = fixtures::makeScene();
      m_object = fixtures::addObject(m_scene, "Radio");
      m_source = std::make_shared<AudioSource>();
      m_object->addComponent(m_source);

      m_clipUUID = newUuid();
      m_textureUUID = newUuid();
      m_registry.registerAsset({ m_clipUUID, AssetType::Audio, "audio/a.wav", "", "", "" });
      m_registry.registerAsset({ m_textureUUID, AssetType::Texture, "textures/a.png", "", "", "" });
      ASSERT_NE(m_registry.getByUUIDOfType(m_clipUUID, AssetType::Audio), nullptr);

      BindingContext::setObjectManager(m_scene.objectManager.get());
      BindingContext::setAssetRegistry(&m_registry);
      m_bindings = AudioSourceBindingsProvider::getBindings();
      m_id = uuids::to_string(m_object->getUUID());
    }

    void TearDown() override
    {
      BindingContext::setObjectManager(nullptr);
      BindingContext::setAssetRegistry(nullptr);
      static_cast<void>(BindingContext::takeComponentEdits());
    }

    fixtures::Scene m_scene;
    AssetRegistry m_registry;
    std::shared_ptr<Object> m_object;
    std::shared_ptr<AudioSource> m_source;
    AudioSourceBindings m_bindings{};
    std::string m_id;
    uuids::uuid m_clipUUID;
    uuids::uuid m_textureUUID;
  };

  [[nodiscard]] std::size_t editCount()
  {
    return BindingContext::takeComponentEdits().size();
  }
}

TEST_F(AudioSourceBindingsTest, HasIsTrueOnlyForAnObjectCarryingASource)
{
  const auto bare = fixtures::addObject(m_scene, "Bare");

  EXPECT_TRUE(m_bindings.has(m_id.c_str()));
  EXPECT_FALSE(m_bindings.has(uuids::to_string(bare->getUUID()).c_str()));
  EXPECT_FALSE(m_bindings.has("not-a-uuid"));
  EXPECT_FALSE(m_bindings.has(nullptr));
}

TEST_F(AudioSourceBindingsTest, AMissingSourceReadsNeutralAndIgnoresWrites)
{
  const auto missing = uuids::to_string(newUuid());
  const char* id = missing.c_str();

  EXPECT_STREQ(m_bindings.getClipUUID(id), "");
  EXPECT_EQ(m_bindings.getGroup(id), 0u);
  EXPECT_FALSE(m_bindings.getLoop(id));
  EXPECT_FALSE(m_bindings.getSpatial(id));
  EXPECT_FALSE(m_bindings.getPlayOnStart(id));
  EXPECT_FALSE(m_bindings.getPlaying(id));
  EXPECT_FLOAT_EQ(m_bindings.getVolume(id), 0.0f);
  EXPECT_FLOAT_EQ(m_bindings.getPitch(id), 0.0f);
  EXPECT_FLOAT_EQ(m_bindings.getMinDistance(id), 0.0f);
  EXPECT_FLOAT_EQ(m_bindings.getMaxDistance(id), 0.0f);
  EXPECT_EQ(m_bindings.getRestartSequence(id), 0u);

  m_bindings.setVolume(id, 0.5f);
  m_bindings.setGroup(id, 2);
  m_bindings.restart(id);
  EXPECT_FALSE(m_bindings.setClipUUID(id, uuids::to_string(m_clipUUID).c_str()));
  EXPECT_EQ(editCount(), 0u);

  // Positive control: the same calls reach the real source.
  EXPECT_TRUE(m_bindings.getPlaying(m_id.c_str()));
  m_bindings.restart(m_id.c_str());
  EXPECT_EQ(editCount(), 1u);
}

TEST_F(AudioSourceBindingsTest, EveryFieldSetsReadsBackAndRecordsOnlyAChange)
{
  const char* id = m_id.c_str();
  const auto expectRecordedOnce = [](const auto& set)
  {
    set();
    EXPECT_EQ(editCount(), 1u);
    set();
    EXPECT_EQ(editCount(), 0u);
  };

  expectRecordedOnce([&] { m_bindings.setGroup(id, 2); });
  expectRecordedOnce([&] { m_bindings.setLoop(id, true); });
  expectRecordedOnce([&] { m_bindings.setVolume(id, 0.25f); });
  expectRecordedOnce([&] { m_bindings.setPitch(id, 1.5f); });
  expectRecordedOnce([&] { m_bindings.setSpatial(id, false); });
  expectRecordedOnce([&] { m_bindings.setMinDistance(id, 3.0f); });
  expectRecordedOnce([&] { m_bindings.setMaxDistance(id, 700.0f); });
  expectRecordedOnce([&] { m_bindings.setPlaying(id, false); });
  expectRecordedOnce([&] { m_bindings.setPlayOnStart(id, false); });

  EXPECT_EQ(m_source->getGroup(), AudioGroup::voice);
  EXPECT_EQ(m_bindings.getGroup(id), 2u);
  EXPECT_TRUE(m_bindings.getLoop(id));
  EXPECT_FLOAT_EQ(m_bindings.getVolume(id), 0.25f);
  EXPECT_FLOAT_EQ(m_bindings.getPitch(id), 1.5f);
  EXPECT_FALSE(m_bindings.getSpatial(id));
  EXPECT_FLOAT_EQ(m_bindings.getMinDistance(id), 3.0f);
  EXPECT_FLOAT_EQ(m_bindings.getMaxDistance(id), 700.0f);
  EXPECT_FALSE(m_bindings.getPlaying(id));
  EXPECT_FALSE(m_bindings.getPlayOnStart(id));
}

TEST_F(AudioSourceBindingsTest, RestartRecordsAnEditEachCall)
{
  m_bindings.restart(m_id.c_str());
  EXPECT_EQ(editCount(), 1u);
  m_bindings.restart(m_id.c_str());
  EXPECT_EQ(editCount(), 1u);
  EXPECT_EQ(m_bindings.getRestartSequence(m_id.c_str()), 2u);
}

TEST_F(AudioSourceBindingsTest, NumbersAreClampedAsTheComponentClampsThem)
{
  const char* id = m_id.c_str();

  m_bindings.setVolume(id, -1.0f);
  m_bindings.setPitch(id, 100.0f);
  m_bindings.setMinDistance(id, 0.0f);
  m_bindings.setMaxDistance(id, std::numeric_limits<float>::max());

  EXPECT_FLOAT_EQ(m_source->getVolume(), AudioSource::minVolume);
  EXPECT_FLOAT_EQ(m_source->getPitch(), AudioSource::maxPitch);
  EXPECT_FLOAT_EQ(m_source->getMinDistance(), AudioSource::shortestDistance);
  EXPECT_FLOAT_EQ(m_source->getMaxDistance(), AudioSource::longestDistance);
}

TEST_F(AudioSourceBindingsTest, AMaxBelowTheMinIsRecordedOnceTheMinDropsBelowIt)
{
  const char* id = m_id.c_str();
  m_bindings.setMaxDistance(id, 80.0f);
  m_bindings.setMinDistance(id, 80.0f);
  static_cast<void>(editCount());

  m_bindings.setMaxDistance(id, 5.0f);
  EXPECT_FLOAT_EQ(m_bindings.getMaxDistance(id), 80.0f);
  EXPECT_EQ(editCount(), 0u);

  m_bindings.setMinDistance(id, 1.0f);
  EXPECT_FLOAT_EQ(m_bindings.getMaxDistance(id), 5.0f);
  EXPECT_EQ(editCount(), 1u);
}

TEST_F(AudioSourceBindingsTest, BadInputIsIgnoredAndRecordsNothing)
{
  const char* id = m_id.c_str();
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float infinity = std::numeric_limits<float>::infinity();

  m_bindings.setVolume(id, nan);
  m_bindings.setPitch(id, infinity);
  m_bindings.setMinDistance(id, nan);
  m_bindings.setMaxDistance(id, -infinity);
  m_bindings.setGroup(id, static_cast<uint8_t>(audioGroupCount));
  m_bindings.setGroup(id, 255);

  EXPECT_FLOAT_EQ(m_source->getVolume(), AudioSource::maxVolume);
  EXPECT_FLOAT_EQ(m_source->getPitch(), 1.0f);
  EXPECT_FLOAT_EQ(m_source->getMinDistance(), AudioSource::defaultMinDistance);
  EXPECT_FLOAT_EQ(m_source->getMaxDistance(), AudioSource::defaultMaxDistance);
  EXPECT_EQ(m_source->getGroup(), AudioGroup::effects);
  EXPECT_EQ(editCount(), 0u);

  m_bindings.setGroup(id, 0);
  EXPECT_EQ(m_source->getGroup(), AudioGroup::music);
  EXPECT_EQ(editCount(), 1u);
}

TEST_F(AudioSourceBindingsTest, SetClipAcceptsARegisteredSoundAndClearsOnEmptyOrNil)
{
  const char* id = m_id.c_str();
  const auto clip = uuids::to_string(m_clipUUID);

  EXPECT_TRUE(m_bindings.setClipUUID(id, clip.c_str()));
  EXPECT_EQ(m_source->getClip(), m_clipUUID);
  EXPECT_EQ(std::string(m_bindings.getClipUUID(id)), clip);
  EXPECT_EQ(editCount(), 1u);

  EXPECT_TRUE(m_bindings.setClipUUID(id, clip.c_str()));
  EXPECT_EQ(editCount(), 0u);

  EXPECT_TRUE(m_bindings.setClipUUID(id, ""));
  EXPECT_TRUE(m_source->getClip().is_nil());
  EXPECT_STREQ(m_bindings.getClipUUID(id), "");
  EXPECT_EQ(editCount(), 1u);

  m_source->setClip(m_clipUUID);
  EXPECT_TRUE(m_bindings.setClipUUID(id, uuids::to_string(uuids::uuid{}).c_str()));
  EXPECT_TRUE(m_source->getClip().is_nil());
  EXPECT_EQ(editCount(), 1u);
}

TEST_F(AudioSourceBindingsTest, SetClipRefusesAnythingButARegisteredSound)
{
  const char* id = m_id.c_str();
  m_source->setClip(m_clipUUID);

  EXPECT_FALSE(m_bindings.setClipUUID(id, uuids::to_string(m_textureUUID).c_str()));
  EXPECT_FALSE(m_bindings.setClipUUID(id, uuids::to_string(newUuid()).c_str()));
  EXPECT_FALSE(m_bindings.setClipUUID(id, "not-a-uuid"));
  EXPECT_FALSE(m_bindings.setClipUUID(id, nullptr));

  BindingContext::setAssetRegistry(nullptr);
  EXPECT_FALSE(m_bindings.setClipUUID(id, uuids::to_string(m_clipUUID).c_str()));
  EXPECT_EQ(m_source->getClip(), m_clipUUID);
  EXPECT_EQ(editCount(), 0u);

  EXPECT_TRUE(m_bindings.setClipUUID(id, ""));
  EXPECT_EQ(editCount(), 1u);
}

// The path ServerApp takes after a tick: the recorded edit becomes an editComponent message a client applies.
TEST_F(AudioSourceBindingsTest, AScriptsChangeReachesAClientsCopy)
{
  const auto client = fixtures::makeScene();
  const auto copy = std::make_shared<Object>("Radio", m_object->getUUID());
  const auto received = std::make_shared<AudioSource>();
  copy->addComponent(received);
  client.objectManager->addObject(copy);

  m_source->start();
  m_bindings.setClipUUID(m_id.c_str(), uuids::to_string(m_clipUUID).c_str());
  m_bindings.setVolume(m_id.c_str(), 0.25f);
  m_bindings.setPlaying(m_id.c_str(), false);
  m_bindings.restart(m_id.c_str());

  std::vector<net::Message> sent;
  replicateStructuralChanges(
    m_scene.objectManager.get(), BindingContext::takeComponentEdits, BindingContext::takeMoves,
    BindingContext::takeSpawned,
    BindingContext::takeDestroyed, BindingContext::takeStructuralComponentChanges,
    [&sent](const net::Message& message) { sent.push_back(message); },
    [](const std::vector<uuids::uuid>&, const std::vector<uuids::uuid>&) {});

  ASSERT_EQ(sent.size(), 1u);
  EXPECT_EQ(sent[0].getType(), net::MessageType::editComponent);
  EXPECT_EQ(replication::applyComponentEdit(*client.objectManager, sent[0]), replication::ComponentEditResult::applied);
  EXPECT_EQ(received->getClip(), m_clipUUID);
  EXPECT_FLOAT_EQ(received->getVolume(), 0.25f);
  EXPECT_FALSE(received->getPlaying());
  EXPECT_EQ(received->getRestartSequence(), 1u);
}
