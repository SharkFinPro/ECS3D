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
