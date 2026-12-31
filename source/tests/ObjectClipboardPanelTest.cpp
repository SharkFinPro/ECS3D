#include <gtest/gtest.h>

#include "ObjectManagerFixtures.h"
#include "RingBufferSink.h"
#include <Log.h>
#include <ObjectGUIManager.h>
#include <Replication.h>
#include <Selection.h>
#include <edits/EditHistory.h>
#include <edits/RecordEdits.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
  // Row menu entries, in order; a read-only menu holds Copy alone.
  constexpr int cutItem = 1;
  constexpr int copyItem = 2;
  constexpr int pasteItem = 3;
  constexpr int pasteChildItem = 4;

  class ObjectClipboardPanelTest : public testing::Test {
  protected:
    void SetUp() override
    {
      m_context = ImGui::CreateContext();
      ImGuiIO& io = ImGui::GetIO();
      io.IniFilename = nullptr;
      io.LogFilename = nullptr;
      io.DisplaySize = ImVec2(800.0f, 600.0f);
      io.DeltaTime = 1.0f / 60.0f;
      io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;

      ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
      platform.Platform_ClipboardUserData = &m_clipboard;
      platform.Platform_SetClipboardTextFn = [](ImGuiContext*, const char* text) {
        *static_cast<std::string*>(ImGui::GetPlatformIO().Platform_ClipboardUserData) = text;
      };
      platform.Platform_GetClipboardTextFn = [](ImGuiContext*) {
        return static_cast<std::string*>(ImGui::GetPlatformIO().Platform_ClipboardUserData)->c_str();
      };

      m_gui.setSelection(m_selection);
      m_gui.setEditable(true);
      m_gui.setSceneEditCallback([this](const nlohmann::json& edit) { m_edits.push_back(edit); });

      m_alpha = objectManagerFixtures::addObject(m_scene, "Alpha");
      m_child = objectManagerFixtures::addChildObject(m_scene, "Child", m_alpha);
      m_beta = objectManagerFixtures::addObject(m_scene, "Beta");
      renderFrames();
      Log::addSink(m_sink);
    }

    void TearDown() override
    {
      Log::removeSink(m_sink);
      ImGui::DestroyContext(m_context);
    }

    [[nodiscard]] ObjectManager* objects() const
    {
      return m_scene.objectManager.get();
    }

    void renderFrame()
    {
      ImGui::NewFrame();
      ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
      ImGui::SetNextWindowSize(ImVec2(300.0f, 500.0f), ImGuiCond_Always);
      m_gui.displayGui(objects());
      ImGui::Render();
    }

    void renderFrames()
    {
      for (int i = 0; i < 3; ++i)
      {
        renderFrame();
      }
    }

    void click(const ImVec2& at, const ImGuiMouseButton button)
    {
      ImGui::GetIO().AddMousePosEvent(at.x, at.y);
      renderFrame();
      ImGui::GetIO().AddMouseButtonEvent(button, true);
      renderFrame();
      ImGui::GetIO().AddMouseButtonEvent(button, false);
      renderFrames();
    }

    void openRowMenu(const std::shared_ptr<Object>& object)
    {
      const ImGuiWindow* window = ImGui::FindWindowByName("Objects");
      const ImGuiID row = ImHashStr("##node", 0, ImHashStr(object->getUUIDCString(), 0, window->ID));
      for (float y = 0.0f; y < 500.0f; y += 4.0f)
      {
        ImGui::GetIO().AddMousePosEvent(120.0f, y);
        renderFrame();
        if (m_context->HoveredId == row)
        {
          click(ImVec2(120.0f, y + 4.0f), ImGuiMouseButton_Right);
          return;
        }
      }
      FAIL() << "No row for " << object->getName();
    }

    void chooseFromRowMenu(const std::shared_ptr<Object>& object, const int index)
    {
      openRowMenu(object);
      ASSERT_FALSE(m_context->OpenPopupStack.empty());
      const ImGuiWindow* popup = m_context->OpenPopupStack.back().Window;
      const ImGuiStyle& style = ImGui::GetStyle();
      const float rowHeight = m_context->FontSize + style.ItemSpacing.y;
      click(ImVec2(popup->Pos.x + style.WindowPadding.x + 10.0f,
                   popup->Pos.y + style.WindowPadding.y + rowHeight * static_cast<float>(index)
                     + m_context->FontSize * 0.5f),
            ImGuiMouseButton_Left);
    }

    // Types into the empty search field, then leaves it.
    void search(const char* query)
    {
      const ImGuiID field = ImGui::FindWindowByName("Objects")->GetID("##ObjectSearch");
      for (float y = 0.0f; y < 500.0f; y += 4.0f)
      {
        ImGui::GetIO().AddMousePosEvent(120.0f, y);
        renderFrame();
        if (m_context->HoveredId == field)
        {
          click(ImVec2(120.0f, y + 4.0f), ImGuiMouseButton_Left);
          ImGui::GetIO().AddInputCharactersUTF8(query);
          renderFrames();
          ImGui::ClearActiveID();
          renderFrames();
          return;
        }
      }
      FAIL() << "No search field";
    }

    // Selects Alpha and Beta, then searches so that only Beta's row is left.
    void selectBothAndHideAlpha()
    {
      m_selection->addObject(m_alpha->getUUID());
      m_selection->addObject(m_beta->getUUID());
      search("Beta");
    }

    [[nodiscard]] bool clipboardHolds(const std::shared_ptr<Object>& object) const
    {
      return m_clipboard.find(uuids::to_string(object->getUUID())) != std::string::npos;
    }

    [[nodiscard]] std::ptrdiff_t warnings() const
    {
      const auto entries = m_sink->snapshot();
      return std::ranges::count_if(entries, [](const LogEntry& entry) { return entry.level == LogLevel::warn; });
    }

    // The parent a paste edit names, empty for the scene root.
    [[nodiscard]] std::string pasteParent() const
    {
      return m_edits.back().value("parent", std::string());
    }

    ImGuiContext* m_context = nullptr;
    std::string m_clipboard;
    std::shared_ptr<RingBufferSink> m_sink = std::make_shared<RingBufferSink>();
    objectManagerFixtures::Scene m_scene = objectManagerFixtures::makeScene();
    std::shared_ptr<Object> m_alpha;
    std::shared_ptr<Object> m_child;
    std::shared_ptr<Object> m_beta;
    std::vector<nlohmann::json> m_edits;
    std::shared_ptr<EditorSelection> m_selection = std::make_shared<EditorSelection>();
    ObjectGUIManager m_gui;
  };
}

TEST_F(ObjectClipboardPanelTest, CopyThenPasteGoesBesideTheSelectedObject)
{
  m_selection->selectObject(m_child->getUUID());

  m_gui.copySelection(objects());
  ASSERT_FALSE(m_clipboard.empty());
  EXPECT_TRUE(m_edits.empty());
  m_gui.pasteClipboard(objects());

  ASSERT_EQ(m_edits.size(), 1u);
  EXPECT_EQ(m_edits[0].at("op"), "restoreObject");
  EXPECT_EQ(pasteParent(), uuids::to_string(m_alpha->getUUID()));

  m_selection->clear();
  m_gui.pasteClipboard(objects());
  EXPECT_EQ(pasteParent(), "");
  EXPECT_EQ(warnings(), 0);
}

TEST_F(ObjectClipboardPanelTest, CutRemovesTheTopmostSubtreesAndDeselectsTheirDescendants)
{
  m_selection->addObject(m_child->getUUID());
  m_selection->addObject(m_alpha->getUUID());

  m_gui.cutSelection(objects());

  ASSERT_EQ(m_edits.size(), 1u);
  EXPECT_EQ(m_edits[0].at("op"), "removeSubtree");
  EXPECT_EQ(m_edits[0].at("object"), uuids::to_string(m_alpha->getUUID()));
  EXPECT_TRUE(m_selection->empty());
  EXPECT_NE(m_clipboard.find("Child"), std::string::npos);

  m_selection->addObject(m_alpha->getUUID());
  m_selection->addObject(m_beta->getUUID());
  m_gui.cutSelection(objects());
  EXPECT_EQ(m_edits.back().at("op"), "batch");
  EXPECT_EQ(m_edits.back().at("ops").size(), 2u);
}

TEST_F(ObjectClipboardPanelTest, AReadOnlyPanelCopiesButNeitherCutsNorPastes)
{
  m_selection->selectObject(m_beta->getUUID());
  m_gui.setEditable(false);
  renderFrames();

  EXPECT_FALSE(m_gui.canCutSelection());
  EXPECT_FALSE(m_gui.canPaste(objects()));
  m_gui.cutSelection(objects());
  EXPECT_TRUE(m_clipboard.empty());
  m_gui.copySelection(objects());
  EXPECT_FALSE(m_clipboard.empty());
  m_gui.pasteClipboard(objects());

  m_clipboard.clear();
  chooseFromRowMenu(m_alpha, 0);
  EXPECT_NE(m_clipboard.find("Alpha"), std::string::npos);
  EXPECT_TRUE(m_edits.empty());
}

TEST_F(ObjectClipboardPanelTest, WithoutAnObjectSelectionTheClipboardIsLeftAlone)
{
  m_clipboard = "mine";

  m_gui.copySelection(objects());
  m_gui.cutSelection(objects());
  m_selection->selectAsset(objectManagerFixtures::unknownUUID());
  m_gui.copySelection(objects());
  m_gui.cutSelection(objects());
  m_gui.copySelection(nullptr);

  EXPECT_EQ(m_clipboard, "mine");
  EXPECT_TRUE(m_edits.empty());
}

TEST_F(ObjectClipboardPanelTest, BadClipboardTextSendsNoEditAndLogsOnce)
{
  m_clipboard = "not copied from the editor";

  m_gui.pasteClipboard(objects());

  EXPECT_TRUE(m_edits.empty());
  EXPECT_EQ(warnings(), 1);
}

TEST_F(ObjectClipboardPanelTest, ACutTheClipboardDoesNotTakeRemovesNothing)
{
  m_selection->selectObject(m_beta->getUUID());
  m_clipboard = "mine";
  ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
  const auto write = platform.Platform_SetClipboardTextFn;
  platform.Platform_SetClipboardTextFn = [](ImGuiContext*, const char*) {};

  m_gui.cutSelection(objects());

  EXPECT_TRUE(m_edits.empty());
  EXPECT_EQ(warnings(), 1);
  EXPECT_FALSE(m_selection->empty());

  platform.Platform_SetClipboardTextFn = write;
  m_gui.cutSelection(objects());
  EXPECT_EQ(m_edits.size(), 1u);
}

TEST_F(ObjectClipboardPanelTest, ACutThatCannotBeCopiedRemovesNothing)
{
  const auto unwritable = objectManagerFixtures::addObject(m_scene, "Bad \xff name");
  m_selection->selectObject(unwritable->getUUID());
  m_clipboard = "mine";

  m_gui.cutSelection(objects());

  EXPECT_TRUE(m_edits.empty());
  ASSERT_EQ(warnings(), 1);
  EXPECT_EQ(m_sink->snapshot().back().message,
            "The objects could not be copied. A name or value in them is not valid UTF-8 text.");
  EXPECT_EQ(m_clipboard, "mine");
}

TEST_F(ObjectClipboardPanelTest, CuttingSeveralObjectsIsOneUndoStep)
{
  const auto names = [this] {
    std::vector<std::string> result;
    for (const auto& object : objects()->getObjects())
    {
      result.push_back(object->serialize().dump());
    }
    return result;
  };
  const auto before = names();
  m_selection->addObject(m_alpha->getUUID());
  m_selection->addObject(m_beta->getUUID());
  m_gui.cutSelection(objects());
  ASSERT_EQ(m_edits.size(), 1u);

  edits::EditHistory history;
  auto commands = edits::commandsForSceneEdit(m_edits.front(), *objects());
  ASSERT_TRUE(commands.has_value());
  history.recordBatch(std::move(*commands));
  ASSERT_EQ(replication::applySceneEdit(*objects(), m_edits.front()), replication::SceneEditResult::applied);
  ASSERT_TRUE(objects()->getObjects().empty());
  ASSERT_EQ(history.undoDepth(), 1u);

  const auto outcome = history.undo(*objects());
  ASSERT_TRUE(outcome.ok());
  ASSERT_EQ(replication::applySceneEdit(*objects(), *outcome.jsonPayload), replication::SceneEditResult::applied);
  EXPECT_EQ(names(), before);
}

TEST_F(ObjectClipboardPanelTest, TheRowMenuCutsCopiesAndPastes)
{
  chooseFromRowMenu(m_beta, copyItem);
  EXPECT_NE(m_clipboard.find("Beta"), std::string::npos);
  EXPECT_TRUE(m_edits.empty());

  chooseFromRowMenu(m_alpha, pasteItem);
  ASSERT_EQ(m_edits.size(), 1u);
  EXPECT_EQ(pasteParent(), "");

  chooseFromRowMenu(m_alpha, pasteChildItem);
  ASSERT_EQ(m_edits.size(), 2u);
  EXPECT_EQ(pasteParent(), uuids::to_string(m_alpha->getUUID()));

  chooseFromRowMenu(m_alpha, cutItem);
  ASSERT_EQ(m_edits.size(), 3u);
  EXPECT_EQ(m_edits.back().at("op"), "removeSubtree");
  EXPECT_NE(m_clipboard.find("Alpha"), std::string::npos);
}

TEST_F(ObjectClipboardPanelTest, ARowCutDuringASearchLeavesTheHiddenSelectionAlone)
{
  ASSERT_NO_FATAL_FAILURE(selectBothAndHideAlpha());

  chooseFromRowMenu(m_beta, cutItem);

  ASSERT_EQ(m_edits.size(), 1u);
  EXPECT_EQ(m_edits[0].at("op"), "removeSubtree");
  EXPECT_EQ(m_edits[0].at("object"), uuids::to_string(m_beta->getUUID()));
  EXPECT_TRUE(clipboardHolds(m_beta));
  EXPECT_FALSE(clipboardHolds(m_alpha));
  EXPECT_TRUE(m_selection->contains(m_alpha->getUUID()));
  EXPECT_FALSE(m_selection->contains(m_beta->getUUID()));
}

TEST_F(ObjectClipboardPanelTest, ARowCopyDuringASearchTakesOnlyTheShownObjects)
{
  ASSERT_NO_FATAL_FAILURE(selectBothAndHideAlpha());

  chooseFromRowMenu(m_beta, copyItem);

  EXPECT_TRUE(clipboardHolds(m_beta));
  EXPECT_FALSE(clipboardHolds(m_alpha));
  EXPECT_TRUE(m_edits.empty());
}

TEST_F(ObjectClipboardPanelTest, TheCutShortcutDuringASearchTakesTheWholeSelection)
{
  ASSERT_NO_FATAL_FAILURE(selectBothAndHideAlpha());

  m_gui.cutSelection(objects());

  ASSERT_EQ(m_edits.size(), 1u);
  EXPECT_EQ(m_edits[0].at("op"), "batch");
  EXPECT_EQ(m_edits[0].at("ops").size(), 2u);
  EXPECT_TRUE(clipboardHolds(m_alpha));
  EXPECT_TRUE(clipboardHolds(m_beta));
}
