#include <gtest/gtest.h>

#include <ComponentEditor.h>
#include <components/HingeJointEditor.h>
#include <objects/components/HingeJoint.h>
#include <glm/vec3.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include <memory>
#include <string>
#include <vector>

// Drives the real Hinge Joint handler, typing into its axis fields.
namespace {
  class HingeJointEditorTest : public testing::Test {
  protected:
    void SetUp() override
    {
      m_context = ImGui::CreateContext();
      ImGuiIO& io = ImGui::GetIO();
      io.IniFilename = nullptr;
      io.LogFilename = nullptr;
      io.DisplaySize = ImVec2(800.0f, 800.0f);
      io.DeltaTime = 1.0f / 60.0f;
      io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;

      registerHingeJointEditor(m_editor);
      m_joint->setAxis({ 0.0f, 1.0f, 0.0f });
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
      ImGui::SetNextWindowSize(ImVec2(400.0f, 700.0f), ImGuiCond_Always);
      ImGui::Begin("Inspector");
      const MixedFields mixed({ "axis" });
      if (m_editor.displayGui("Hinge Joint", m_joint, mixed))
      {
        m_named.insert(m_named.end(), mixed.named().begin(), mixed.named().end());
      }
      ImGui::End();
      ImGui::Render();
    }

    // Ctrl+clicks the axis field of one letter, found by hovering the window for it, and enters `text`.
    void enterAxis(const char* letter, const char* text)
    {
      const ImGuiID seed = ImHashStr(letter, 0, ImHashStr("Axis", 0, ImGui::FindWindowByName("Inspector")->ID));
      const ImGuiID field = ImHashStr("##v", 0, seed);
      ASSERT_TRUE(hover(field)) << letter;

      ImGuiIO& io = ImGui::GetIO();
      io.AddKeyEvent(ImGuiMod_Ctrl, true);
      renderFrame();
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
      renderFrame();
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
      renderFrame();
      io.AddKeyEvent(ImGuiMod_Ctrl, false);
      renderFrame();
      io.AddInputCharactersUTF8(text);
      renderFrame();
      io.AddKeyEvent(ImGuiKey_Enter, true);
      renderFrame();
      io.AddKeyEvent(ImGuiKey_Enter, false);
      renderFrame();
    }

    [[nodiscard]] bool hover(const ImGuiID id)
    {
      for (float y = 0.0f; y < 700.0f; y += 8.0f)
      {
        for (float x = 4.0f; x < 400.0f; x += 16.0f)
        {
          ImGui::GetIO().AddMousePosEvent(x, y);
          renderFrame();
          renderFrame();
          if (m_context->HoveredId == id)
          {
            return true;
          }
        }
      }

      return false;
    }

    ImGuiContext* m_context = nullptr;
    ComponentEditor m_editor;
    std::shared_ptr<HingeJoint> m_joint = std::make_shared<HingeJoint>();
    std::vector<std::string> m_named;
  };
}

TEST_F(HingeJointEditorTest, ARefusedZeroAxisIsNotNamed)
{
  enterAxis("Y", "0");

  EXPECT_EQ(m_joint->getAxis(), glm::vec3(0.0f, 1.0f, 0.0f));
  EXPECT_TRUE(m_named.empty());

  enterAxis("X", "1");

  EXPECT_EQ(m_named, std::vector<std::string>{ "axis" });
}
