#include <gtest/gtest.h>

#include "TestScene.h"
#include "bindings/BindingContext.h"
#include "bindings/WorldBindings.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"

#include <Log.h>
#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <uuid.h>

namespace {
  const auto levelUUID = uuids::uuid::from_string("11111111-1111-1111-1111-111111111111").value();
  const auto lobbyUUID = uuids::uuid::from_string("22222222-2222-2222-2222-222222222222").value();
  const std::string unknownUUID = "99999999-9999-9999-9999-999999999999";

  class CapturingSink final : public LogSink {
  public:
    std::vector<LogEntry> entries;

    void write(const LogEntry& entry) override
    {
      entries.push_back(entry);
    }

    [[nodiscard]] std::ptrdiff_t count(const LogLevel level, const std::string& text) const
    {
      return std::ranges::count_if(entries, [&](const LogEntry& entry) {
        return entry.level == level && entry.message.find(text) != std::string::npos;
      });
    }
  };

  class WorldSceneBindingsTest : public ::testing::Test {
  protected:
    fixtures::Scene scene = fixtures::makeScene();
    std::shared_ptr<CapturingSink> sink = std::make_shared<CapturingSink>();
    WorldBindings bindings = WorldBindingsProvider::getBindings();

    void SetUp() override
    {
      Log::addSink(sink);
      BindingContext::setObjectManager(scene.objectManager.get());
      BindingContext::setSceneQuery([](const std::string& name) -> std::optional<uuids::uuid> {
        if (name == "Level")
        {
          return levelUUID;
        }
        if (name == "Lobby")
        {
          return lobbyUUID;
        }
        return std::nullopt;
      });
      scene.objectManager->start();
    }

    void TearDown() override
    {
      static_cast<void>(BindingContext::takeSceneChange());
      BindingContext::setSceneQuery(nullptr);
      BindingContext::setObjectManager(nullptr);
      Log::removeSink(sink);
    }
  };
}

TEST_F(WorldSceneBindingsTest, TheLastRequestWins)
{
  const auto traveler = fixtures::addObject(scene, "Traveler");
  const std::string id = uuids::to_string(traveler->getUUID());

  ASSERT_TRUE(bindings.loadScene("Level", ""));
  ASSERT_TRUE(bindings.loadScene("Lobby", id.c_str()));

  EXPECT_TRUE(BindingContext::isSceneChangeRequested());
  const auto change = BindingContext::takeSceneChange();
  ASSERT_TRUE(change.has_value());
  EXPECT_EQ(change->scene, lobbyUUID);
  EXPECT_EQ(change->carried, std::vector{ traveler->getUUID() });
  EXPECT_FALSE(BindingContext::isSceneChangeRequested());
}

TEST_F(WorldSceneBindingsTest, AnUnknownNameLogsAnErrorAndKeepsTheEarlierRequest)
{
  ASSERT_TRUE(bindings.loadScene("Level", ""));

  EXPECT_FALSE(bindings.loadScene("Nowhere", ""));

  EXPECT_EQ(sink->count(LogLevel::error, "no scene is named 'Nowhere'"), 1);
  const auto change = BindingContext::takeSceneChange();
  ASSERT_TRUE(change.has_value());
  EXPECT_EQ(change->scene, levelUUID);
}

TEST_F(WorldSceneBindingsTest, AStoppedSceneIsRefused)
{
  scene.objectManager->stop();

  EXPECT_FALSE(bindings.loadScene("Level", ""));

  EXPECT_FALSE(BindingContext::isSceneChangeRequested());
  EXPECT_EQ(sink->count(LogLevel::warn, "not running"), 1);
}

TEST_F(WorldSceneBindingsTest, ACarriedUuidThatNamesNoLiveObjectIsLeftOut)
{
  const auto traveler = fixtures::addObject(scene, "Traveler");
  const auto doomed = fixtures::addObject(scene, "Doomed");
  scene.objectManager->removeObject(doomed);
  const std::string list = "nonsense," + unknownUUID + "," + uuids::to_string(doomed->getUUID()) + ",,"
    + uuids::to_string(traveler->getUUID());

  ASSERT_TRUE(bindings.loadScene("Level", list.c_str()));

  EXPECT_EQ(sink->count(LogLevel::warn, "is not a live object"), 4);
  const auto change = BindingContext::takeSceneChange();
  ASSERT_TRUE(change.has_value());
  EXPECT_EQ(change->carried, std::vector{ traveler->getUUID() });
}

TEST_F(WorldSceneBindingsTest, APreviewNeitherSeesNorKeepsARequest)
{
  ASSERT_TRUE(bindings.loadScene("Level", ""));

  {
    const BindingContext::PreviewScope preview(*scene.objectManager);
    EXPECT_FALSE(BindingContext::isSceneChangeRequested());
    BindingContext::requestSceneChange({ lobbyUUID, {} });
  }

  const auto change = BindingContext::takeSceneChange();
  ASSERT_TRUE(change.has_value());
  EXPECT_EQ(change->scene, levelUUID);
}

TEST_F(WorldSceneBindingsTest, ClearingCursorLocksKeepsTheNamedWishes)
{
  const auto kept = fixtures::addObject(scene, "Kept");
  const auto dropped = fixtures::addObject(scene, "Dropped");
  BindingContext::setCursorLockWanted(kept->getUUID(), true);
  BindingContext::setCursorLockWanted(dropped->getUUID(), true);

  BindingContext::clearCursorLocks({ kept->getUUID() });

  EXPECT_TRUE(BindingContext::isCursorLockWanted(kept->getUUID()));
  EXPECT_FALSE(BindingContext::isCursorLockWanted(dropped->getUUID()));
  BindingContext::clearCursorLocks();
}
