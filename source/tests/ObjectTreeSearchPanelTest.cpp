#include <gtest/gtest.h>

#include "ObjectManagerFixtures.h"
#include <ObjectGUIManager.h>
#include <Selection.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {
  constexpr float windowWidth = 300.0f;
  constexpr float windowHeight = 360.0f;
  constexpr float rowX = 120.0f;
  constexpr int fillerCount = 30;

  // Thirty roots, then Alpha > Beta > Needle far below the window, then Gamma.
  class ObjectTreeSearchPanelTest : public testing::Test {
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
      // On macOS ImGui swaps Ctrl and Cmd by default, so a posted Ctrl would arrive as Super.
      io.ConfigMacOSXBehaviors = false;

      m_gui.setSelection(m_selection);
      m_gui.setEditable(true);
      m_gui.setSceneEditCallback([this](const nlohmann::json& edit) { m_edits.push_back(edit.dump()); });
      renderFrames();
    }

    void TearDown() override
    {
      ImGui::DestroyContext(m_context);
    }

    void addFillers()
    {
      for (int i = 0; i < fillerCount; ++i)
      {
        m_fillers.push_back(objectManagerFixtures::addObject(m_scene, "Filler " + std::to_string(i)));
      }
    }

    void addNested()
    {
      m_alpha = objectManagerFixtures::addObject(m_scene, "Alpha");
      m_beta = objectManagerFixtures::addChildObject(m_scene, "Beta", m_alpha);
      m_needle = objectManagerFixtures::addChildObject(m_scene, "Needle", m_beta);
      m_gamma = objectManagerFixtures::addObject(m_scene, "Gamma");
      renderFrames();
    }

    void renderFrame()
    {
      ImGui::NewFrame();
      ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
      ImGui::SetNextWindowSize(ImVec2(windowWidth, windowHeight), ImGuiCond_Always);
      m_gui.displayGui(m_scene.objectManager.get());
      ImGui::Render();
    }

    void renderFrames()
    {
      for (int i = 0; i < 3; ++i)
      {
        renderFrame();
      }
    }

    [[nodiscard]] static ImGuiWindow* window()
    {
      return ImGui::FindWindowByName("Objects");
    }

    [[nodiscard]] static ImGuiID seedOf(const std::shared_ptr<Object>& object)
    {
      const auto parent = object->getParent();
      const ImGuiID seed = parent ? rowId(parent) : window()->ID;
      return ImHashStr(object->getUUIDCString(), 0, seed);
    }

    [[nodiscard]] static ImGuiID rowId(const std::shared_ptr<Object>& object)
    {
      return ImHashStr("##node", 0, seedOf(object));
    }

    static void setOpen(const std::shared_ptr<Object>& object, const bool open, const char* storage = "##node")
    {
      window()->StateStorage.SetInt(ImHashStr(storage, 0, seedOf(object)), open ? 1 : 0);
    }

    // The height at which the pointer is over the item, found by hovering down the window.
    [[nodiscard]] std::optional<float> hoverY(const ImGuiID id, const float x = rowX)
    {
      std::optional<float> found;
      for (float y = 0.0f; y < windowHeight && !found; y += 4.0f)
      {
        ImGui::GetIO().AddMousePosEvent(x, y);
        renderFrame();
        if (m_context->HoveredId == id)
        {
          found = y;
        }
      }

      ImGui::GetIO().AddMousePosEvent(-1.0f, -1.0f);
      renderFrame();
      return found;
    }

    [[nodiscard]] bool visible(const std::shared_ptr<Object>& object)
    {
      return hoverY(rowId(object)).has_value();
    }

    void click(const float y, const float x = rowX)
    {
      ImGui::GetIO().AddMousePosEvent(x, y);
      renderFrame();
      ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
      renderFrame();
      ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
      renderFrame();
    }

    void press(const ImGuiKey key, const bool ctrl = false)
    {
      ImGuiIO& io = ImGui::GetIO();
      io.AddKeyEvent(ImGuiMod_Ctrl, ctrl);
      io.AddKeyEvent(key, true);
      renderFrame();
      io.AddKeyEvent(key, false);
      io.AddKeyEvent(ImGuiMod_Ctrl, false);
      renderFrame();
    }

    void type(const char* text)
    {
      ImGui::GetIO().AddInputCharactersUTF8(text);
      renderFrames();
    }

    // Replaces the search field's text and leaves the field focused.
    void editQuery(const char* text)
    {
      window()->Scroll.y = 0.0f;
      renderFrames();
      const auto field = hoverY(window()->GetID("##ObjectSearch"));
      ASSERT_TRUE(field.has_value());
      click(*field + 4.0f);
      press(ImGuiKey_A, true);
      press(ImGuiKey_Backspace);
      type(text);
    }

    void search(const char* text)
    {
      editQuery(text);
      ImGui::ClearActiveID();
      renderFrames();
    }

    void clickDeleteButton(const std::shared_ptr<Object>& object)
    {
      // The minus button sits at the row's right end, and shows because the row is selected.
      const float x = windowWidth - 24.0f;
      const auto button = hoverY(ImHashStr("##b", 0, ImHashStr("deleteObject", 0, seedOf(object))), x);
      ASSERT_TRUE(button.has_value());
      click(*button + 4.0f, x);
    }

    [[nodiscard]] bool removes(const std::shared_ptr<Object>& object) const
    {
      return m_edits.size() == 1 && m_edits.front().find(object->getUUIDCString()) != std::string::npos;
    }

    void selectAll()
    {
      ImGui::SetWindowFocus("Objects");
      renderFrame();
      press(ImGuiKey_A, true);
    }

    void reveal(const std::shared_ptr<Object>& object)
    {
      m_gui.revealObject(object->getUUID());
      renderFrames();
    }

    ImGuiContext* m_context = nullptr;
    objectManagerFixtures::Scene m_scene = objectManagerFixtures::makeScene();
    std::vector<std::shared_ptr<Object>> m_fillers;
    std::shared_ptr<Object> m_alpha;
    std::shared_ptr<Object> m_beta;
    std::shared_ptr<Object> m_needle;
    std::shared_ptr<Object> m_gamma;
    std::vector<std::string> m_edits;
    std::shared_ptr<EditorSelection> m_selection = std::make_shared<EditorSelection>();
    ObjectGUIManager m_gui;
  };
}

TEST_F(ObjectTreeSearchPanelTest, ASearchShowsAMatchUnderCollapsedParents)
{
  addNested();
  ASSERT_TRUE(visible(m_alpha));
  ASSERT_FALSE(visible(m_needle));

  search("needle");

  EXPECT_TRUE(visible(m_alpha));
  EXPECT_TRUE(visible(m_beta));
  EXPECT_TRUE(visible(m_needle));
  EXPECT_FALSE(visible(m_gamma));
}

TEST_F(ObjectTreeSearchPanelTest, ClearingASearchRestoresWhatWasCollapsed)
{
  addNested();
  search("needle");
  ASSERT_TRUE(visible(m_needle));

  search("");

  EXPECT_TRUE(visible(m_gamma));
  EXPECT_FALSE(visible(m_beta));
}

TEST_F(ObjectTreeSearchPanelTest, ASearchLeavesTheUsersOpenStateAlone)
{
  addNested();
  setOpen(m_alpha, true);
  renderFrames();
  ASSERT_TRUE(visible(m_beta));

  search("needle");
  search("");

  EXPECT_TRUE(visible(m_beta));
  EXPECT_FALSE(visible(m_needle));
}

TEST_F(ObjectTreeSearchPanelTest, ANewQueryOpensARowCollapsedUnderTheLastOne)
{
  addNested();
  search("needl");
  setOpen(m_alpha, false, "##searchNode");
  renderFrames();
  ASSERT_FALSE(visible(m_needle));

  search("needle");

  EXPECT_TRUE(visible(m_needle));
}

TEST_F(ObjectTreeSearchPanelTest, SelectAllWhileSearchingTakesOnlyTheMatches)
{
  addNested();
  selectAll();
  ASSERT_EQ(m_selection->size(), 4u);
  m_selection->clear();

  search("eta");
  selectAll();

  EXPECT_EQ(m_selection->size(), 1u);
  EXPECT_EQ(m_selection->objectUUID(), std::optional(m_beta->getUUID()));
}

TEST_F(ObjectTreeSearchPanelTest, SelectAllWithNoMatchSelectsNothing)
{
  addNested();
  m_selection->selectObject(m_gamma->getUUID());

  search("castle");
  selectAll();

  EXPECT_EQ(m_selection->size(), 1u);
  EXPECT_EQ(m_selection->objectUUID(), std::optional(m_gamma->getUUID()));
  EXPECT_FALSE(visible(m_gamma));
}

TEST_F(ObjectTreeSearchPanelTest, ARevealOpensTheAncestorsAndScrollsToTheRow)
{
  addFillers();
  addNested();
  m_selection->selectObject(m_needle->getUUID());
  ASSERT_FALSE(visible(m_needle));

  reveal(m_needle);

  EXPECT_GT(window()->Scroll.y, 0.0f);
  EXPECT_TRUE(visible(m_needle));

  // Applied once: collapsing afterwards sticks.
  setOpen(m_alpha, false);
  renderFrames();
  EXPECT_FALSE(visible(m_needle));
}

TEST_F(ObjectTreeSearchPanelTest, ARevealOfAVisibleRowDoesNotScroll)
{
  addFillers();
  addNested();
  m_selection->selectObject(m_fillers[1]->getUUID());
  ASSERT_TRUE(visible(m_fillers[1]));

  reveal(m_fillers[1]);

  EXPECT_FLOAT_EQ(window()->Scroll.y, 0.0f);

  // Control: a row out of view does scroll.
  m_selection->selectObject(m_gamma->getUUID());
  reveal(m_gamma);
  EXPECT_GT(window()->Scroll.y, 0.0f);
}

TEST_F(ObjectTreeSearchPanelTest, ARevealOfAnUnselectedObjectDoesNothing)
{
  addFillers();
  addNested();

  reveal(m_needle);
  m_selection->selectObject(m_needle->getUUID());
  renderFrames();

  EXPECT_FLOAT_EQ(window()->Scroll.y, 0.0f);
  EXPECT_FALSE(visible(m_needle));

  reveal(m_needle);
  EXPECT_TRUE(visible(m_needle));
}

TEST_F(ObjectTreeSearchPanelTest, ARevealOfAShownObjectKeepsTheSearch)
{
  addNested();
  search("needle");
  m_selection->selectObject(m_needle->getUUID());

  reveal(m_needle);

  EXPECT_TRUE(visible(m_needle));
  EXPECT_FALSE(visible(m_gamma));
}

TEST_F(ObjectTreeSearchPanelTest, ARevealOfAHiddenObjectClearsTheSearch)
{
  addNested();
  search("gamma");
  m_selection->selectObject(m_needle->getUUID());
  ASSERT_FALSE(visible(m_alpha));

  reveal(m_needle);

  EXPECT_TRUE(visible(m_needle));
  EXPECT_TRUE(visible(m_gamma));
}

TEST_F(ObjectTreeSearchPanelTest, AFocusedSearchFieldIsClearedByARevealToo)
{
  addNested();
  editQuery("gamma");
  m_selection->selectObject(m_needle->getUUID());

  reveal(m_needle);
  type("lph");

  EXPECT_TRUE(visible(m_alpha));
  EXPECT_FALSE(visible(m_gamma));
}

TEST_F(ObjectTreeSearchPanelTest, ClearingASearchScrollsToTheSelectedObject)
{
  addFillers();
  addNested();
  m_selection->selectObject(m_needle->getUUID());
  search("needle");
  ASSERT_FLOAT_EQ(window()->Scroll.y, 0.0f);

  search("");

  EXPECT_GT(window()->Scroll.y, 0.0f);
  EXPECT_TRUE(visible(m_needle));
}

TEST_F(ObjectTreeSearchPanelTest, ARevealWaitsForACollapsedWindowToOpen)
{
  addFillers();
  addNested();
  m_selection->selectObject(m_needle->getUUID());
  ImGui::SetWindowCollapsed("Objects", true);
  renderFrames();

  reveal(m_needle);
  ImGui::SetWindowCollapsed("Objects", false);
  renderFrames();

  EXPECT_GT(window()->Scroll.y, 0.0f);
  EXPECT_TRUE(visible(m_needle));
}

TEST_F(ObjectTreeSearchPanelTest, ClickingARowDoesNotScroll)
{
  addFillers();
  renderFrames();
  window()->Scroll.y = 100.0f;
  renderFrames();

  std::shared_ptr<Object> lowest;
  float lowestY = 0.0f;
  for (const auto& filler : m_fillers)
  {
    if (const auto y = hoverY(rowId(filler)); y && *y > lowestY)
    {
      lowest = filler;
      lowestY = *y;
    }
  }
  ASSERT_NE(lowest, nullptr);

  // Move that row so the window's bottom edge cuts it off, where a reveal would scroll it.
  const float edge = windowHeight - 14.0f;
  window()->Scroll.y -= edge - lowestY;
  renderFrames();
  const float scroll = window()->Scroll.y;
  ASSERT_GT(scroll, 0.0f);

  click(edge + 4.0f);
  renderFrames();

  EXPECT_EQ(m_selection->objectUUID(), std::optional(lowest->getUUID()));
  EXPECT_FLOAT_EQ(window()->Scroll.y, scroll);
}

TEST_F(ObjectTreeSearchPanelTest, ARowDeleteSparesSelectedObjectsTheSearchHides)
{
  addNested();
  selectAll();
  ASSERT_EQ(m_selection->size(), 4u);
  search("beta");

  clickDeleteButton(m_beta);

  EXPECT_TRUE(removes(m_alpha));
  EXPECT_TRUE(removes(m_beta));
  EXPECT_FALSE(removes(m_needle));
  EXPECT_FALSE(removes(m_gamma));
}

TEST_F(ObjectTreeSearchPanelTest, ARowDeleteWithoutASearchTakesTheWholeSelection)
{
  addNested();
  selectAll();
  ASSERT_EQ(m_selection->size(), 4u);

  clickDeleteButton(m_alpha);

  EXPECT_TRUE(removes(m_alpha));
  EXPECT_TRUE(removes(m_beta));
  EXPECT_TRUE(removes(m_needle));
  EXPECT_TRUE(removes(m_gamma));
}

TEST_F(ObjectTreeSearchPanelTest, EmptyingTheQueryRevealsOnceTheFieldIsLeft)
{
  addFillers();
  addNested();
  m_selection->selectObject(m_needle->getUUID());
  editQuery("needle");

  editQuery("");

  EXPECT_FLOAT_EQ(window()->Scroll.y, 0.0f);

  ImGui::ClearActiveID();
  renderFrames();

  EXPECT_GT(window()->Scroll.y, 0.0f);
  EXPECT_TRUE(visible(m_needle));
}

TEST_F(ObjectTreeSearchPanelTest, ANewQueryDropsTheRevealOfTheEmptiedOne)
{
  addFillers();
  addNested();
  m_selection->selectObject(m_needle->getUUID());
  editQuery("needle");
  editQuery("");

  type("a");
  ImGui::ClearActiveID();
  renderFrames();

  EXPECT_FLOAT_EQ(window()->Scroll.y, 0.0f);
  EXPECT_FALSE(visible(m_fillers[0]));
}

TEST_F(ObjectTreeSearchPanelTest, LeavingTheEmptiedFieldByClickingARowDoesNotScroll)
{
  addFillers();
  addNested();
  m_selection->selectObject(m_needle->getUUID());
  editQuery("needle");
  editQuery("");
  const auto row = hoverY(rowId(m_fillers[0]));
  ASSERT_TRUE(row.has_value());

  click(*row + 4.0f);
  renderFrames();

  EXPECT_EQ(m_selection->objectUUID(), std::optional(m_fillers[0]->getUUID()));
  EXPECT_FLOAT_EQ(window()->Scroll.y, 0.0f);
}

TEST_F(ObjectTreeSearchPanelTest, CreatingAnObjectClearsTheSearch)
{
  addNested();
  search("needle");
  ASSERT_FALSE(visible(m_gamma));
  const auto button = hoverY(window()->GetID("New Object"));
  ASSERT_TRUE(button.has_value());

  click(*button + 4.0f);
  renderFrames();

  EXPECT_EQ(m_edits.size(), 1u);
  EXPECT_TRUE(visible(m_gamma));
}
