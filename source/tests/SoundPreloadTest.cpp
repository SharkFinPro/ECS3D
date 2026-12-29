#include "TestScene.h"

#include "BindingContext.h"
#include "StructuralChanges.h"
#include "WorldBindings.h"

#include "NewUuid.h"
#include "SoundPreload.h"
#include "assets/AssetRegistry.h"
#include "objects/ObjectManager.h"

#include <Log.h>
#include <Protocol.h>
#include <RingBufferSink.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {
  net::Message withPayload(const std::span<const uint8_t> bytes)
  {
    return { net::MessageType::preloadSounds, bytes };
  }

  void expectRefused(const net::Message& message)
  {
    EXPECT_THROW(static_cast<void>(replication::readPreloadSounds(message)), net::MessageError);
  }

  class PreloadSoundBindingTest : public ::testing::Test {
  protected:
    void SetUp() override
    {
      scene.objectManager->start();
      BindingContext::discardPreloads();
      BindingContext::setObjectManager(scene.objectManager.get());
      BindingContext::setAssetRegistry(&registry);
      m_sink = std::make_shared<RingBufferSink>(256);
      Log::addSink(m_sink);
    }

    void TearDown() override
    {
      Log::removeSink(m_sink);
      BindingContext::discardPreloads();
      BindingContext::setObjectManager(nullptr);
      BindingContext::setAssetRegistry(nullptr);
    }

    uuids::uuid addClip()
    {
      const auto clip = newUuid();
      registry.registerAsset({ .uuid = clip, .type = AssetType::Audio, .path = uuids::to_string(clip) + ".wav" });
      return clip;
    }

    bool preload(const uuids::uuid& clip)
    {
      return bindings.preloadSound(uuids::to_string(clip).c_str());
    }

    [[nodiscard]] std::size_t capWarnings() const
    {
      const auto entries = m_sink->snapshot();
      return static_cast<std::size_t>(std::ranges::count_if(entries, [](const LogEntry& entry) {
        return entry.message.find("clips in one scene run") != std::string::npos;
      }));
    }

    fixtures::Scene scene = fixtures::makeScene();
    AssetRegistry registry;
    WorldBindings bindings = WorldBindingsProvider::getBindings();
    std::shared_ptr<RingBufferSink> m_sink;
  };
}

TEST(PreloadSoundsMessage, RoundTripsTheClipsInOrder)
{
  const std::vector<uuids::uuid> clips{ newUuid(), newUuid(), newUuid() };

  EXPECT_EQ(replication::readPreloadSounds(replication::buildPreloadSounds(clips)), clips);
}

TEST(PreloadSoundsMessage, RefusesEveryTruncationAndATrailingByte)
{
  const auto whole = replication::buildPreloadSounds({ newUuid(), newUuid() });
  EXPECT_NO_THROW(static_cast<void>(replication::readPreloadSounds(withPayload(whole.bytes()))));

  for (std::size_t length = 0; length < whole.size(); ++length)
  {
    SCOPED_TRACE(length);
    expectRefused(withPayload(whole.bytes().first(length)));
  }

  std::vector<uint8_t> longer(whole.bytes().begin(), whole.bytes().end());
  longer.push_back(0);
  expectRefused(withPayload(longer));
}

TEST(PreloadSoundsMessage, RefusesNoClipsTooManyAndANilOne)
{
  std::vector<uuids::uuid> most;
  for (std::size_t i = 0; i < maxPreloadedSounds; ++i)
  {
    most.push_back(newUuid());
  }

  EXPECT_EQ(replication::readPreloadSounds(replication::buildPreloadSounds(most)).size(), maxPreloadedSounds);

  most.push_back(newUuid());
  expectRefused(replication::buildPreloadSounds(most));
  expectRefused(replication::buildPreloadSounds({}));
  expectRefused(replication::buildPreloadSounds({ newUuid(), uuids::uuid{} }));
}

TEST_F(PreloadSoundBindingTest, HandsOutEachClipOnce)
{
  const auto first = addClip();
  const auto second = addClip();

  EXPECT_TRUE(preload(first));
  EXPECT_TRUE(preload(first));
  EXPECT_EQ(BindingContext::takeNewPreloads(), (std::vector<uuids::uuid>{ first }));

  EXPECT_TRUE(preload(first));
  EXPECT_TRUE(preload(second));
  EXPECT_EQ(BindingContext::takeNewPreloads(), (std::vector<uuids::uuid>{ second }));
  EXPECT_TRUE(BindingContext::takeNewPreloads().empty());
  EXPECT_EQ(BindingContext::getPreloads(), (std::vector<uuids::uuid>{ first, second }));
}

TEST_F(PreloadSoundBindingTest, RefusesWhatIsNoAudioAssetAndAStoppedScene)
{
  const auto clip = addClip();
  const auto model = newUuid();
  registry.registerAsset({ .uuid = model, .type = AssetType::Model, .path = "a.obj" });

  EXPECT_FALSE(preload(newUuid()));
  EXPECT_FALSE(preload(model));
  EXPECT_FALSE(bindings.preloadSound("not-a-uuid"));
  EXPECT_FALSE(bindings.preloadSound(nullptr));

  scene.objectManager->stop();
  EXPECT_FALSE(preload(clip));
  EXPECT_TRUE(BindingContext::getPreloads().empty());

  scene.objectManager->start();
  EXPECT_TRUE(preload(clip));
}

TEST_F(PreloadSoundBindingTest, IsBoundedForASceneRunAndWarnsOnce)
{
  const auto first = addClip();
  EXPECT_TRUE(preload(first));
  for (std::size_t i = 1; i < maxPreloadedSounds; ++i)
  {
    EXPECT_TRUE(preload(addClip()));
  }

  const auto extra = addClip();
  EXPECT_FALSE(preload(extra));
  EXPECT_FALSE(preload(extra));
  EXPECT_TRUE(preload(first));
  EXPECT_EQ(capWarnings(), 1u);
  EXPECT_EQ(BindingContext::getPreloads().size(), maxPreloadedSounds);

  BindingContext::discardPreloads();
  EXPECT_TRUE(preload(extra));
}

TEST_F(PreloadSoundBindingTest, APreviewLeavesTheScenesPreloadsAlone)
{
  const auto live = addClip();
  const auto previewed = addClip();
  EXPECT_TRUE(preload(live));

  {
    const BindingContext::PreviewScope scope(*scene.objectManager);
    EXPECT_TRUE(preload(previewed));
  }

  EXPECT_EQ(BindingContext::takeNewPreloads(), (std::vector<uuids::uuid>{ live }));
}

TEST_F(PreloadSoundBindingTest, AJoiningViewIsSentEveryClipOfTheRun)
{
  const auto first = addClip();
  const auto second = addClip();
  std::vector<std::pair<std::vector<int32_t>, std::vector<uuids::uuid>>> sent;
  const auto send = [&sent](const std::vector<int32_t>& connections, const net::Message& message) {
    sent.emplace_back(connections, replication::readPreloadSounds(message));
  };

  replicatePreloads(BindingContext::getPreloads(), { 9 }, send);
  EXPECT_TRUE(sent.empty());

  EXPECT_TRUE(preload(first));
  replicatePreloads(BindingContext::takeNewPreloads(), {}, send);
  EXPECT_TRUE(preload(second));
  replicatePreloads(BindingContext::takeNewPreloads(), { 4 }, send);
  replicatePreloads(BindingContext::getPreloads(), { 9 }, send);

  ASSERT_EQ(sent.size(), 2u);
  EXPECT_EQ(sent[0].first, (std::vector<int32_t>{ 4 }));
  EXPECT_EQ(sent[0].second, (std::vector<uuids::uuid>{ second }));
  EXPECT_EQ(sent[1].first, (std::vector<int32_t>{ 9 }));
  EXPECT_EQ(sent[1].second, (std::vector<uuids::uuid>{ first, second }));
}
