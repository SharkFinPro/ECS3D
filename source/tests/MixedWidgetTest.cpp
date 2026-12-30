#include <gtest/gtest.h>

#include <GuiComponents.h>
#include <components/ScriptFieldString.h>
#include <imgui.h>
#include <nlohmann/json.hpp>

#include <functional>
#include <string>

namespace {
  class MixedWidgetTest : public testing::Test {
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

    // Draws `widget` for one frame and remembers where it landed.
    void renderFrame(const std::function<bool()>& widget)
    {
      ImGui::NewFrame();
      ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
      ImGui::SetNextWindowSize(ImVec2(400.0f, 200.0f), ImGuiCond_Always);
      ImGui::Begin("Inspector");
      m_edits += widget() ? 1 : 0;
      m_min = ImGui::GetItemRectMin();
      m_max = ImGui::GetItemRectMax();
      ImGui::End();
      ImGui::Render();
    }

    void click(const float x, const std::function<bool()>& widget)
    {
      ImGui::GetIO().AddMousePosEvent(x, (m_min.y + m_max.y) * 0.5f);
      renderFrame(widget);
      renderFrame(widget);
      ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
      renderFrame(widget);
      renderFrame(widget);
      ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
      renderFrame(widget);
      renderFrame(widget);
    }

    ImGuiContext* m_context = nullptr;
    ImVec2 m_min;
    ImVec2 m_max;
    int m_edits = 0;
  };
}

TEST_F(MixedWidgetTest, APressOnAMixedSliderAtThePrimarysValueIsAnEdit)
{
  // The left end of the track reads as the minimum, which the value already is.
  float value = 0.0f;
  bool mixed = false;
  const auto slider = [&] { return gc::accentSlider("Volume", &value, 0.0f, 1.0f, mixed); };
  renderFrame(slider);

  click(m_min.x, slider);
  EXPECT_EQ(m_edits, 0);

  mixed = true;
  click(m_min.x, slider);
  EXPECT_EQ(m_edits, 1);
  EXPECT_EQ(value, 0.0f);
}

TEST_F(MixedWidgetTest, ClickingIntoAMixedStringFieldWritesNothingUntilTyped)
{
  const nlohmann::json value = "primary";
  std::string written = "untouched";
  const auto field = [&] {
    std::string text;
    const bool edited = drawScriptFieldString("Tag", value, true, text);
    if (edited)
    {
      written = text;
    }
    return edited;
  };
  renderFrame(field);

  click(m_min.x + 5.0f, field);
  renderFrame(field);
  EXPECT_EQ(m_edits, 0);
  EXPECT_EQ(written, "untouched");

  ImGui::GetIO().AddInputCharacter('x');
  renderFrame(field);
  renderFrame(field);
  EXPECT_EQ(written, "x");
}
