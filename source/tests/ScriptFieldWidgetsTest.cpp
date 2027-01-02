#include <gtest/gtest.h>

#include <MixedFields.h>
#include <components/AssetSlot.h>
#include <components/ScriptEditor.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <string>

// Stands in for AssetSlot.cpp, which needs the renderer.
bool drawAssetSlot(const std::shared_ptr<GpuAssetCache>&, const AssetRegistry*, const AssetSlotStyle&,
                   const uuids::uuid&, uuids::uuid&, bool)
{
  return false;
}

namespace {
  using nlohmann::json;

  constexpr float inspectorWidth = 290.0f;

  class ScriptFieldWidgetsTest : public testing::Test {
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
    }

    void TearDown() override
    {
      ImGui::DestroyContext(m_context);
    }

    ImGuiContext* m_context = nullptr;
  };

  TEST_F(ScriptFieldWidgetsTest, AStructIsOneLineThatIsNotEditable)
  {
    json fields = { { { "name", "spawn" }, { "type", "struct" }, { "value", { { "count", 1 } } } } };
    const json before = fields;

    ImGui::NewFrame();
    ImGui::SetNextWindowSize(ImVec2(inspectorWidth, 600.0f));
    ImGui::Begin("Inspector");
    ImGui::LogToBuffer();
    const bool edited = drawScriptFieldWidgets(fields, MixedFields{}, nullptr, nullptr, nullptr);
    const std::string text = m_context->LogBuffer.c_str();
    ImGui::LogFinish();
    ImGui::End();
    ImGui::Render();

    EXPECT_FALSE(edited);
    EXPECT_EQ(fields, before);
    EXPECT_NE(text.find("(not editable)"), std::string::npos) << text;
    EXPECT_NE(text.find("spawn"), std::string::npos) << text;
  }
}
