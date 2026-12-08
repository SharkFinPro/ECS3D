#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "ProjectPacker.h"
#include "Replication.h"
#include "assets/AssetRegistry.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneManager.h"

#include <Protocol.h>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <uuid.h>

namespace {
  const auto sceneUUID = uuids::uuid::from_string("11111111-1111-1111-1111-111111111111").value();

  struct Project {
    std::shared_ptr<ComponentRegistry> componentRegistry = std::make_shared<ComponentRegistry>();
    AssetRegistry assetRegistry;
    SceneManager sceneManager;

    Project()
    {
      registerDataComponents(*componentRegistry);
    }

    void addScene()
    {
      const auto scene = std::make_shared<SceneAsset>(sceneUUID, "Main", componentRegistry);
      sceneManager.addScene(scene);
      assetRegistry.registerAsset({ .uuid = sceneUUID, .type = AssetType::Scene, .path = "Main" });
      sceneManager.loadScene(scene);
    }
  };

  const std::filesystem::path nonAsciiRoot = std::filesystem::path(u8"C:/Users/x/Desktop/christmas \u00e9");
}

TEST(ProjectScriptRoot, ARootRoundTripsThroughAMessage)
{
  net::Message message(net::MessageType::loadProject);
  replication::appendProjectScriptRoot(message, nonAsciiRoot);

  net::MessageReader reader(message);
  const auto root = replication::readProjectScriptRoot(reader);

  ASSERT_TRUE(root.has_value());
  EXPECT_EQ(*root, nonAsciiRoot);
  EXPECT_EQ(reader.remaining(), 0u);
}

TEST(ProjectScriptRoot, AnEmptyRootReadsBackAsPresentAndEmpty)
{
  net::Message message(net::MessageType::loadProject);
  replication::appendProjectScriptRoot(message, std::filesystem::path());

  net::MessageReader reader(message);
  const auto root = replication::readProjectScriptRoot(reader);

  ASSERT_TRUE(root.has_value());
  EXPECT_TRUE(root->empty());
}

TEST(ProjectScriptRoot, AMessageWithNothingAfterTheProjectReadsNoRoot)
{
  net::Message without(net::MessageType::loadProject);
  net::MessageReader withoutReader(without);
  EXPECT_FALSE(replication::readProjectScriptRoot(withoutReader).has_value());

  net::Message with(net::MessageType::loadProject);
  replication::appendProjectScriptRoot(with, nonAsciiRoot);
  net::MessageReader withReader(with);
  EXPECT_TRUE(replication::readProjectScriptRoot(withReader).has_value());
}

TEST(ProjectScriptRoot, ARootFollowsAPackedProject)
{
  Project source;
  source.addScene();
  const ProjectPacker packer(&source.assetRegistry, &source.sceneManager, source.componentRegistry);

  net::Message message(net::MessageType::loadProject);
  packer.pack(message);
  replication::appendProjectScriptRoot(message, nonAsciiRoot);

  Project target;
  ProjectPacker targetPacker(&target.assetRegistry, &target.sceneManager, target.componentRegistry);
  net::MessageReader reader(message);
  targetPacker.unpack(reader);
  const auto root = replication::readProjectScriptRoot(reader);

  ASSERT_TRUE(root.has_value());
  EXPECT_EQ(*root, nonAsciiRoot);
  EXPECT_EQ(target.sceneManager.getScenes().size(), 1u);
  EXPECT_NE(target.sceneManager.getScene(sceneUUID), nullptr);
}

TEST(ProjectScriptRoot, ATruncatedRootThrows)
{
  net::Message message(net::MessageType::loadProject);
  message.write(static_cast<uint32_t>(64));
  message.write(static_cast<uint8_t>('x'));

  net::MessageReader reader(message);

  EXPECT_THROW((void)replication::readProjectScriptRoot(reader), std::runtime_error);
}

TEST(ProjectScriptRoot, OrIgnoreReadsATruncatedRootAsAbsent)
{
  net::Message truncated(net::MessageType::loadProject);
  truncated.write(static_cast<uint32_t>(64));
  truncated.write(static_cast<uint8_t>('x'));
  net::MessageReader truncatedReader(truncated);

  EXPECT_FALSE(replication::readProjectScriptRootOrIgnore(truncatedReader).has_value());

  net::Message whole(net::MessageType::loadProject);
  replication::appendProjectScriptRoot(whole, std::filesystem::path("proj"));
  net::MessageReader wholeReader(whole);
  const auto root = replication::readProjectScriptRootOrIgnore(wholeReader);

  ASSERT_TRUE(root.has_value());
  EXPECT_EQ(*root, std::filesystem::path("proj"));
}

TEST(ProjectScriptRoot, BuildProjectRootCarriesTheRootAsItsWholePayload)
{
  const auto message = replication::buildProjectRoot(nonAsciiRoot);

  EXPECT_EQ(message.getType(), net::MessageType::projectRoot);

  net::MessageReader reader(message);
  const auto root = replication::readProjectScriptRootOrIgnore(reader);

  ASSERT_TRUE(root.has_value());
  EXPECT_EQ(*root, nonAsciiRoot);
  EXPECT_EQ(reader.remaining(), 0u);
}

TEST(ProjectScriptRoot, BuildProjectRootRoundTripsAnEmptyRoot)
{
  const auto message = replication::buildProjectRoot(std::filesystem::path());

  net::MessageReader reader(message);
  const auto root = replication::readProjectScriptRootOrIgnore(reader);

  ASSERT_TRUE(root.has_value());
  EXPECT_TRUE(root->empty());
}

TEST(ProjectScriptRoot, ATruncatedProjectRootMessageReadsAsAbsent)
{
  net::Message truncated(net::MessageType::projectRoot);
  truncated.write(static_cast<uint32_t>(64));
  truncated.write(static_cast<uint8_t>('x'));

  net::MessageReader reader(truncated);

  EXPECT_FALSE(replication::readProjectScriptRootOrIgnore(reader).has_value());
}
