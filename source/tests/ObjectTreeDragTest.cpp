#include <gtest/gtest.h>

#include "ObjectManagerFixtures.h"
#include <ObjectGUIManager.h>
#include <Replication.h>
#include <Selection.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <memory>
#include <string>
#include <vector>

namespace {
  constexpr float windowWidth = 300.0f;
  constexpr float windowHeight = 500.0f;
  constexpr float rowX = 120.0f;

  class ObjectTreeDragTest : public testing::Test {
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

      for (const auto* name : { "A", "B", "C" })
      {
        m_roots.push_back(objectManagerFixtures::addObject(m_scene, name));
      }

      m_selection->selectObject(m_roots[0]->getUUID());
      m_selection->addObject(m_roots[1]->getUUID());
      m_gui.setSelection(m_selection);
      m_gui.setEditable(true);
      m_gui.setSceneEditCallback([this](const nlohmann::json& edit) { m_edits.push_back(edit); });

      renderFrame();
      renderFrame();
    }

    void TearDown() override
    {
      ImGui::DestroyContext(m_context);
    }

    void renderFrame()
    {
      ImGui::NewFrame();
      ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
      ImGui::SetNextWindowSize(ImVec2(windowWidth, windowHeight), ImGuiCond_Always);
      m_gui.displayGui(m_scene.objectManager.get());
      ImGui::Render();
    }

    void moveMouse(const float y)
    {
      ImGui::GetIO().AddMousePosEvent(rowX, y);
      renderFrame();
      renderFrame();
    }

    void setMouseDown(const bool down)
    {
      ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, down);
      renderFrame();
    }

    // The ImGui id of an object's tree node, which is also what an open node seeds its children's ids with.
    [[nodiscard]] static ImGuiID rowId(const std::shared_ptr<Object>& object)
    {
      const auto parent = object->getParent();
      const ImGuiID seed = parent ? rowId(parent) : ImGui::FindWindowByName("Objects")->ID;
      return ImHashStr("##node", 0, ImHashStr(object->getUUIDCString(), 0, seed));
    }

    // The middle of a row, found by hovering down the window for the row's tree node.
    [[nodiscard]] float rowY(const std::shared_ptr<Object>& object)
    {
      const ImGuiID row = rowId(object);

      float first = -1.0f;
      float last = -1.0f;
      for (float y = 0.0f; y < windowHeight; y += 3.0f)
      {
        ImGui::GetIO().AddMousePosEvent(rowX, y);
        renderFrame();
        if (m_context->HoveredId == row)
        {
          first = first < 0.0f ? y : first;
          last = y;
        }
      }

      EXPECT_GE(first, 0.0f) << "no row for " << object->getName();
      return (first + last) * 0.5f;
    }

    ImGuiContext* m_context = nullptr;
    objectManagerFixtures::Scene m_scene = objectManagerFixtures::makeScene();
    std::vector<std::shared_ptr<Object>> m_roots;
    std::shared_ptr<EditorSelection> m_selection = std::make_shared<EditorSelection>();
    std::vector<nlohmann::json> m_edits;
    ObjectGUIManager m_gui;
  };
}

TEST_F(ObjectTreeDragTest, DraggingOneSelectedRowOntoAnotherRowMovesTheSelection)
{
  const float from = rowY(m_roots[0]);
  const float to = rowY(m_roots[2]);

  moveMouse(from);
  setMouseDown(true);
  EXPECT_EQ(m_selection->size(), 2u);
  moveMouse(to);
  setMouseDown(false);
  renderFrame();

  EXPECT_EQ(m_selection->size(), 2u);
  ASSERT_EQ(m_edits.size(), 1u);
  ASSERT_EQ(replication::applySceneEdit(*m_scene.objectManager, m_edits.front()),
            replication::SceneEditResult::applied);
  ASSERT_EQ(m_roots[2]->getChildren().size(), 2u);
  EXPECT_EQ(m_roots[2]->getChildren()[0], m_roots[0]);
  EXPECT_EQ(m_roots[2]->getChildren()[1], m_roots[1]);
}

TEST_F(ObjectTreeDragTest, ADropInsideTheMovedSubtreeSendsNothing)
{
  const auto child = objectManagerFixtures::addChildObject(m_scene, "Child", m_roots[0]);
  ImGui::FindWindowByName("Objects")->StateStorage.SetInt(rowId(m_roots[0]), 1);
  renderFrame();
  renderFrame();
  const float from = rowY(m_roots[0]);
  const float inside = rowY(child);

  moveMouse(from);
  setMouseDown(true);
  moveMouse(inside);
  setMouseDown(false);
  renderFrame();
  EXPECT_TRUE(m_edits.empty());

  // Control: the same drag onto a row outside the subtree sends an edit. Finding that row also lets enough
  // frames pass that the next press is not a double click.
  const float outside = rowY(m_roots[2]);
  moveMouse(from);
  setMouseDown(true);
  moveMouse(outside);
  setMouseDown(false);
  renderFrame();
  EXPECT_EQ(m_edits.size(), 1u);
}

TEST_F(ObjectTreeDragTest, ReleasingASelectedRowWithoutADragSelectsItAlone)
{
  moveMouse(rowY(m_roots[0]));
  setMouseDown(true);
  EXPECT_EQ(m_selection->size(), 2u);

  setMouseDown(false);

  EXPECT_EQ(m_selection->size(), 1u);
  EXPECT_EQ(m_selection->objectUUID(), m_roots[0]->getUUID());
  EXPECT_TRUE(m_edits.empty());
}

TEST_F(ObjectTreeDragTest, DraggingAnUnselectedRowLeavesTheSelection)
{
  m_selection->selectObject(m_roots[0]->getUUID());
  const float from = rowY(m_roots[1]);
  const float to = rowY(m_roots[2]);

  moveMouse(from);
  setMouseDown(true);
  EXPECT_EQ(m_selection->objectUUID(), m_roots[0]->getUUID());
  moveMouse(to);
  setMouseDown(false);
  renderFrame();

  EXPECT_EQ(m_selection->size(), 1u);
  EXPECT_EQ(m_selection->objectUUID(), m_roots[0]->getUUID());
  EXPECT_EQ(m_edits.size(), 1u);
}

TEST_F(ObjectTreeDragTest, ClickingAnUnselectedRowSelectsItOnRelease)
{
  m_selection->selectObject(m_roots[0]->getUUID());

  moveMouse(rowY(m_roots[2]));
  setMouseDown(true);
  EXPECT_EQ(m_selection->objectUUID(), m_roots[0]->getUUID());

  setMouseDown(false);

  EXPECT_EQ(m_selection->objectUUID(), m_roots[2]->getUUID());
}

TEST_F(ObjectTreeDragTest, ReleasingARowRemovedWhileHeldLeavesTheSelection)
{
  moveMouse(rowY(m_roots[2]));
  setMouseDown(true);
  m_scene.objectManager->removeSubtree(m_roots[2]);
  renderFrame();

  setMouseDown(false);

  EXPECT_EQ(m_selection->size(), 2u);

  // Control: a press on a row that stays still selects it on release.
  moveMouse(rowY(m_roots[1]));
  setMouseDown(true);
  setMouseDown(false);
  EXPECT_EQ(m_selection->size(), 1u);
  EXPECT_EQ(m_selection->objectUUID(), m_roots[1]->getUUID());
}
