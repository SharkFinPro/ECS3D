#include <gtest/gtest.h>

#include "EditHistoryFixtures.h"
#include "Replication.h"
#include "edits/EditCommand.h"
#include "edits/EditHistory.h"
#include "edits/RecordEdits.h"

#include <ObjectNameField.h>
#include <scenes/SceneManager.h>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace {
  using namespace editHistoryFixtures;

  // Plays the part of ImGui, the asset inspector and EditorApp: a sent rename is recorded from the pre-edit
  // registry and applied before the next frame, then the field's hold is released.
  class AssetNameDriver
  {
  public:
    AssetNameDriver()
    {
      addTexture(rockUUID(), "textures/rock.png", "Rock");
      addTexture(mossUUID(), "textures/moss.png", "Moss");
      show(rockUUID());
    }

    [[nodiscard]] static uuids::uuid rockUUID() { return anotherUUID(); }

    [[nodiscard]] static uuids::uuid mossUUID() { return someOtherUUID(); }

    void show(const uuids::uuid& assetUUID)
    {
      m_shown = assetUUID;
      idleFrame();
    }

    void type(const std::string& text)
    {
      for (const char c : text)
      {
        run([&](std::string& buffer) {
          buffer += c;
          return ObjectNameField::Report{ true, true, false };
        });
      }
    }

    void clear()
    {
      run([](std::string& buffer) {
        buffer.clear();
        return ObjectNameField::Report{ true, true, false };
      });
    }

    // Escape puts back the text the field held on activation and reports a finished edit.
    void escape(const std::string& textOnActivation)
    {
      run([&](std::string& buffer) {
        buffer = textOnActivation;
        return ObjectNameField::Report{ true, false, true };
      });
    }

    void leaveField()
    {
      run([](std::string&) { return ObjectNameField::Report{ false, false, true }; });
    }

    void idleFrame()
    {
      run([](std::string&) { return ObjectNameField::Report{}; });
    }

    void outsideRename(const std::string& name) { m_scene.assetRegistry.renameAsset(m_shown, name); }

    void refuseRenames() { m_refuse = true; }

    void undo()
    {
      const auto outcome = m_history.undo(*m_scene.objectManager, &m_scene.assetRegistry);
      ASSERT_TRUE(outcome.ok());
      ASSERT_TRUE(outcome.messagePayload.has_value());
      ASSERT_TRUE(replication::applyRenameAsset(m_scene.assetRegistry, m_sceneManager,
                                                replication::unpackRenameAsset(*outcome.messagePayload)));
    }

    [[nodiscard]] std::string displayName(const uuids::uuid& assetUUID) const
    {
      return m_scene.assetRegistry.getByUUID(assetUUID)->displayName;
    }

    [[nodiscard]] const std::string& buffer() const { return m_buffer; }

    [[nodiscard]] const std::vector<ObjectNameField::Rename>& sent() const { return m_sent; }

    [[nodiscard]] std::size_t undoDepth() const { return m_history.undoDepth(); }

  private:
    AssetScene m_scene;
    SceneManager m_sceneManager;
    edits::EditHistory m_history;
    ObjectNameField m_field;
    uuids::uuid m_shown;
    std::string m_buffer;
    bool m_refuse = false;
    std::vector<ObjectNameField::Rename> m_sent;

    void addTexture(const uuids::uuid& assetUUID, const std::string& path, const std::string& name)
    {
      m_scene.assetRegistry.registerAsset({ .uuid = assetUUID, .type = AssetType::Texture, .path = path });
      m_scene.assetRegistry.renameAsset(assetUUID, name);
    }

    // The inspector shows the override, or the file-based name without one.
    [[nodiscard]] std::string shownName() const
    {
      const auto* record = m_scene.assetRegistry.getByUUID(m_shown);

      return record->displayName.empty() ? record->path : record->displayName;
    }

    void send(const ObjectNameField::Rename& rename)
    {
      m_sent.push_back(rename);

      if (m_refuse)
      {
        return;
      }

      const auto op = replication::buildRenameAsset(rename.objectUUID, rename.name);
      auto command = edits::commandForRenameAsset(op, m_scene.assetRegistry);
      ASSERT_TRUE(command.has_value());
      ASSERT_TRUE(replication::applyRenameAsset(m_scene.assetRegistry, m_sceneManager, op));
      m_history.record(std::move(*command));
    }

    template <typename DrawFn>
    void run(DrawFn&& draw)
    {
      for (const auto& rename : m_field.frame(m_shown, shownName(), m_buffer, true, std::forward<DrawFn>(draw)))
      {
        send(rename);
      }

      m_field.releaseSent();
    }
  };
}

TEST(AssetNameField, ANameTypedOverManyFramesIsOneRenameAndOneUndoStep)
{
  AssetNameDriver driver;

  driver.type(" Wall");
  EXPECT_TRUE(driver.sent().empty());

  driver.leaveField();
  driver.idleFrame();

  ASSERT_EQ(driver.sent().size(), 1u);
  EXPECT_EQ(driver.displayName(AssetNameDriver::rockUUID()), "Rock Wall");
  EXPECT_EQ(driver.undoDepth(), 1u);

  driver.undo();
  driver.idleFrame();

  EXPECT_EQ(driver.displayName(AssetNameDriver::rockUUID()), "Rock");
  EXPECT_EQ(driver.buffer(), "Rock");
  EXPECT_EQ(driver.sent().size(), 1u);
}

TEST(AssetNameField, EscapeSendsNothing)
{
  AssetNameDriver driver;

  driver.type(" Wall");
  driver.escape("Rock");
  driver.idleFrame();

  EXPECT_TRUE(driver.sent().empty());
  EXPECT_EQ(driver.buffer(), "Rock");

  // Positive control: the same typing without Escape sends.
  driver.type(" Wall");
  driver.leaveField();
  EXPECT_EQ(driver.sent().size(), 1u);
}

TEST(AssetNameField, SelectingAnotherAssetMidEditRenamesTheFirstOneOnce)
{
  AssetNameDriver driver;

  driver.type(" Wall");
  driver.show(AssetNameDriver::mossUUID());
  driver.idleFrame();

  ASSERT_EQ(driver.sent().size(), 1u);
  EXPECT_EQ(driver.sent().front(), (ObjectNameField::Rename{ AssetNameDriver::rockUUID(), "Rock Wall" }));
  EXPECT_EQ(driver.displayName(AssetNameDriver::mossUUID()), "Moss");
  EXPECT_EQ(driver.buffer(), "Moss");
}

TEST(AssetNameField, ARefusedRenameShowsTheRealNameOnTheNextFrame)
{
  AssetNameDriver driver;

  driver.refuseRenames();
  driver.type(" Wall");
  driver.leaveField();
  driver.idleFrame();

  EXPECT_EQ(driver.sent().size(), 1u);
  EXPECT_EQ(driver.buffer(), "Rock");
}

TEST(AssetNameField, AnEmptiedNameShowsTheFileNameAgain)
{
  AssetNameDriver driver;

  driver.clear();
  driver.leaveField();
  driver.idleFrame();

  EXPECT_EQ(driver.displayName(AssetNameDriver::rockUUID()), "");
  EXPECT_EQ(driver.buffer(), "textures/rock.png");
}

TEST(AssetNameField, AnOutsideRenameShowsInAnIdleField)
{
  AssetNameDriver driver;

  driver.outsideRename("Granite");
  driver.idleFrame();

  EXPECT_EQ(driver.buffer(), "Granite");
  EXPECT_TRUE(driver.sent().empty());
}
