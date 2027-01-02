#include <gtest/gtest.h>

#include <components/ScriptFieldRows.h>
#include <imgui.h>
#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <vector>

namespace {
  using nlohmann::json;

  class ScriptFieldRowsTest : public testing::Test {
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
      ImGui::NewFrame();
      ImGui::SetNextWindowSize(ImVec2(200.0f, 300.0f));
      ImGui::Begin("Inspector");
    }

    void TearDown() override
    {
      ImGui::End();
      ImGui::Render();
      ImGui::DestroyContext(m_context);
    }

    ImGuiContext* m_context = nullptr;
  };

  TEST_F(ScriptFieldRowsTest, ElementButtonsStayInsideANarrowInspectorAfterAFullWidthRow)
  {
    std::optional<ScriptListAction> action;
    ImGui::Button("slot", ImVec2(ImGui::GetContentRegionAvail().x, 0.0f));

    drawScriptElementButtons(0, 2, action);

    const float edge = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x;
    EXPECT_LE(ImGui::GetItemRectMax().x, edge);
    EXPECT_FALSE(action);
  }

  TEST_F(ScriptFieldRowsTest, ElementButtonsAreSpacedByTheInnerSpacing)
  {
    std::optional<ScriptListAction> action;
    const ImGuiStyle& style = ImGui::GetStyle();
    float width = 2.0f * style.ItemInnerSpacing.x;
    for (const auto* text : { "Up", "Down", "Remove" })
    {
      width += ImGui::CalcTextSize(text).x + 2.0f * style.FramePadding.x;
    }
    const float left = ImGui::GetCursorScreenPos().x;

    drawScriptElementButtons(0, 2, action);

    ASSERT_LT(style.ItemInnerSpacing.x, style.ItemSpacing.x);
    EXPECT_FLOAT_EQ(ImGui::GetItemRectMax().x - left, width);
  }

  TEST_F(ScriptFieldRowsTest, EachShownMemberHasItsOwnIds)
  {
    const json members = { { { "name", "first" } }, { { "name", "gone" }, { "hidden", true } },
                           { { "name", "second" } } };
    std::vector<ImGuiID> popups;

    const bool edited = drawScriptMembers(members, [&popups](const json&, const std::string& name) {
      popups.push_back(ImGui::GetID("objectMenu"));
      return name == "first";
    });

    EXPECT_TRUE(edited);
    ASSERT_EQ(popups.size(), 2u);
    EXPECT_NE(popups[0], popups[1]);
  }
}
