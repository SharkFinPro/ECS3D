#include <gtest/gtest.h>

#include <GuiComponents.h>
#include <components/ScriptFieldSlider.h>
#include <components/ScriptFieldString.h>
#include <imgui.h>
#include <nlohmann/json.hpp>

#include <functional>
#include <string>
#include <utility>
#include <vector>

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

TEST_F(MixedWidgetTest, ARangedSliderStaysInARangeItsRoundingWouldLeave)
{
  float value = 0.5f;
  const auto slider = [&] { return drawScriptFieldSlider("##v", value, { 0.0001f, 1.0f }, false); };
  renderFrame(slider);

  click(m_min.x, slider);

  EXPECT_EQ(m_edits, 1);
  EXPECT_FLOAT_EQ(value, 0.0001f);
}

TEST_F(MixedWidgetTest, ARangeFarBelowOneStillHasValuesToPick)
{
  float value = 0.0f;
  const auto slider = [&] { return drawScriptFieldSlider("##v", value, { 0.0f, 0.0004f }, false); };
  renderFrame(slider);

  click((m_min.x + m_max.x) * 0.5f, slider);

  EXPECT_GT(value, 0.0001f);
  EXPECT_LT(value, 0.0003f);
}

TEST_F(MixedWidgetTest, APressOnAMixedRangedSliderAtThePrimarysValueIsOneEdit)
{
  float number = 0.0f;
  int count = 0;
  bool mixed = false;
  const auto floats = [&] { return drawScriptFieldSlider("##v", number, { 0.0f, 1.0f }, mixed); };
  const auto ints = [&] { return drawScriptFieldSlider("##v", count, { 0, 10 }, mixed); };

  renderFrame(floats);
  click(m_min.x, floats);
  click(m_min.x, ints);
  EXPECT_EQ(m_edits, 0);

  mixed = true;
  click(m_min.x, floats);
  EXPECT_EQ(m_edits, 1);
  click(m_min.x, ints);
  EXPECT_EQ(m_edits, 2);
}

TEST_F(MixedWidgetTest, CtrlClickingAMixedRangedSliderEditsOnlyWhatIsTyped)
{
  // Otherwise macOS swaps the injected Ctrl for Super.
  ImGui::GetIO().ConfigMacOSXBehaviors = false;
  int count = 0;
  const auto slider = [&] { return drawScriptFieldSlider("##v", count, { 0, 10 }, true); };
  renderFrame(slider);

  ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
  click(m_min.x, slider);
  ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
  renderFrame(slider);
  EXPECT_EQ(m_edits, 0);

  ImGui::GetIO().AddInputCharacter('7');
  renderFrame(slider);
  ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
  renderFrame(slider);
  ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
  renderFrame(slider);

  EXPECT_EQ(m_edits, 1);
  EXPECT_EQ(count, 7);
}

// The string box as the script handler drives it: the value is what the primary object holds, and each result
// is counted by what the user did.
class MixedStringTest : public MixedWidgetTest {
protected:
  nlohmann::json m_value = "primary";
  bool m_mixed = true;
  int m_typed = 0;
  int m_reverted = 0;
  std::string m_written = "untouched";

  [[nodiscard]] std::function<bool()> field()
  {
    return [this] {
      std::string text;
      const auto change = drawScriptFieldString("Tag", m_value, m_mixed, text);
      m_typed += change == ScriptStringEdit::typed ? 1 : 0;
      m_reverted += change == ScriptStringEdit::reverted ? 1 : 0;
      if (change != ScriptStringEdit::none)
      {
        m_written = text;
      }
      return change != ScriptStringEdit::none;
    };
  }

  void renderFrames()
  {
    for (int i = 0; i < 4; ++i)
    {
      renderFrame(field());
    }
  }

  void clickIntoField()
  {
    renderFrame(field());
    click(m_min.x + 5.0f, field());
  }

  void type(const char character)
  {
    ImGui::GetIO().AddInputCharacter(static_cast<unsigned>(character));
    renderFrames();
  }

  void press(const ImGuiKey key)
  {
    ImGui::GetIO().AddKeyEvent(key, true);
    renderFrame(field());
    ImGui::GetIO().AddKeyEvent(key, false);
    renderFrames();
  }
};

TEST_F(MixedStringTest, ClickingIntoAMixedFieldWritesNothingUntilTyped)
{
  clickIntoField();
  EXPECT_EQ(m_edits, 0);

  type('x');
  EXPECT_EQ(m_written, "x");
}

TEST_F(MixedStringTest, AFieldThatStaysMixedReportsOnlyWhatIsTyped)
{
  clickIntoField();

  type('x');
  EXPECT_EQ(m_typed, 1);
  EXPECT_EQ(m_written, "x");

  press(ImGuiKey_Backspace);
  EXPECT_EQ(m_typed, 2);
  EXPECT_EQ(m_written, "");
}

TEST_F(MixedStringTest, EscapeAfterTypingIsReportedAsARevert)
{
  clickIntoField();
  type('x');

  // The selection took the typed text, so the field is no longer mixed.
  m_value = "x";
  m_mixed = false;
  renderFrames();
  press(ImGuiKey_Escape);

  EXPECT_EQ(m_reverted, 1);
  EXPECT_EQ(m_typed, 1);
}

TEST_F(MixedStringTest, EscapeWhileStillMixedIsReportedAsARevert)
{
  clickIntoField();
  type('x');
  press(ImGuiKey_Escape);

  EXPECT_EQ(m_reverted, 1);
  EXPECT_EQ(m_typed, 1);
}

TEST_F(MixedStringTest, EscapeWithoutTypingReportsNothing)
{
  clickIntoField();
  press(ImGuiKey_Escape);

  EXPECT_EQ(m_edits, 0);
}

// ImGui reports confirming a mixed drag field's own value as an edit, which is what applies it to the selection.
class MixedDragTest : public MixedWidgetTest {
protected:
  // Ctrl+click opens the first field of the last item for text entry.
  void openTextEntry(const std::function<bool()>& widget)
  {
    renderFrame(widget);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    click(m_min.x + 3.0f, widget);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    renderFrame(widget);
  }

  void confirm(const std::function<bool()>& widget)
  {
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
    renderFrame(widget);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
    renderFrame(widget);
  }
};

TEST_F(MixedDragTest, ConfirmingTheShownValueIsAnEditOnlyWhenMixed)
{
  float value[3] = { 1.0f, 2.0f, 3.0f };
  int layer = 4;
  bool mixed = false;
  const auto mixedItem = [&](const auto& draw) {
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixed);
    const bool edited = draw();
    ImGui::PopItemFlag();
    return edited;
  };
  const std::vector<std::pair<const char*, std::function<bool()>>> widgets{
    { "labeledDrag", [&] { return gc::labeledDrag("Mass", &value[0], 0.1f, mixed); } },
    { "xyzGuiBoxed", [&] { return gc::xyzGuiBoxed("Position", &value[0], &value[1], &value[2], 0.1f, mixed); } },
    { "DragInt", [&] { return mixedItem([&] { return ImGui::DragInt("##layer", &layer); }); } },
    { "DragFloat3", [&] { return mixedItem([&] { return ImGui::DragFloat3("##vector", value); }); } },
    { "ColorEdit3", [&] { return mixedItem([&] { return ImGui::ColorEdit3("##color", value); }); } }
  };

  for (const auto& [name, widget] : widgets)
  {
    mixed = false;
    m_edits = 0;
    openTextEntry(widget);
    confirm(widget);
    EXPECT_EQ(m_edits, 0) << name;

    mixed = true;
    openTextEntry(widget);
    EXPECT_EQ(m_edits, 0) << name << " wrote before the value was confirmed";
    confirm(widget);
    EXPECT_EQ(m_edits, 1) << name;
  }
}
