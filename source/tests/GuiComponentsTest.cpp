#include <gtest/gtest.h>

#include <GuiComponents.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <string>
#include <vector>

namespace {
  class GuiComponentsTest : public testing::Test {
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
      theme::applyStyle();
    }

    void TearDown() override
    {
      ImGui::DestroyContext(m_context);
    }

    // Runs `draw` in a window of the given width for long enough that the window has settled.
    template <typename Draw>
    static void inWindow(const float width, Draw&& draw)
    {
      for (int i = 0; i < 3; ++i)
      {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(width, 500.0f));
        ImGui::Begin("Inspector");
        draw();
        ImGui::End();
        ImGui::Render();
      }
    }

    // The colors of the vertices `draw` adds, leaving out the transparent anti-aliasing fringe.
    template <typename Draw>
    static std::vector<ImU32> colorsOf(Draw&& draw)
    {
      std::vector<ImU32> colors;
      inWindow(300.0f, [&]()
      {
        const ImDrawList* list = ImGui::GetWindowDrawList();
        const int first = list->VtxBuffer.Size;
        draw();

        colors.clear();
        for (int i = first; i < list->VtxBuffer.Size; ++i)
        {
          if ((list->VtxBuffer[i].col & IM_COL32_A_MASK) != 0)
          {
            colors.push_back(list->VtxBuffer[i].col);
          }
        }
      });
      return colors;
    }

    static unsigned int maxAlpha(const std::vector<ImU32>& colors)
    {
      unsigned int alpha = 0;
      for (const ImU32 color : colors)
      {
        alpha = std::max(alpha, static_cast<unsigned int>((color >> IM_COL32_A_SHIFT) & 0xFF));
      }
      return alpha;
    }

    static bool contains(const std::vector<ImU32>& colors, const ImVec4& color)
    {
      return std::ranges::find(colors, theme::u32(color)) != colors.end();
    }

    struct SliderPlacement
    {
      float rowTop = 0.0f;
      float rowLeft = 0.0f;
      ImVec2 trackMin;
      ImVec2 trackMax;
    };

    static SliderPlacement placeSlider(const float windowWidth, const char* label)
    {
      SliderPlacement placement;
      inWindow(windowWidth, [&]()
      {
        const ImVec2 cursor = ImGui::GetCursorScreenPos();
        float value = 0.0f;
        gc::accentSlider(label, &value, 0.0f, 1.0f);
        placement = { cursor.y, cursor.x, ImGui::GetItemRectMin(), ImGui::GetItemRectMax() };
      });
      return placement;
    }

    ImGuiContext* m_context = nullptr;
  };

  TEST_F(GuiComponentsTest, ALongSliderLabelTakesItsOwnLineInANarrowPanel)
  {
    const SliderPlacement narrow = placeSlider(277.0f, "Index of refraction");

    EXPECT_GE(narrow.trackMin.y, narrow.rowTop + ImGui::GetStyle().ItemSpacing.y);
    EXPECT_NEAR(narrow.trackMin.x, narrow.rowLeft, 0.5f);
    EXPECT_GE(narrow.trackMax.x - narrow.trackMin.x, sliderMinimumTrack);

    const SliderPlacement wide = placeSlider(600.0f, "Index of refraction");

    EXPECT_NEAR(wide.trackMin.y, wide.rowTop, 0.5f);
    EXPECT_GT(wide.trackMin.x, wide.rowLeft);
  }

  TEST_F(GuiComponentsTest, TheSliderThumbClearsItsLabel)
  {
    for (const char* label : { "Reflectivity", "Refractivity" })
    {
      const SliderPlacement placement = placeSlider(277.0f, label);
      const float labelRight = placement.rowLeft + ImGui::GetFont()->CalcTextSizeA(
        ImGui::GetStyle().FontSizeBase, 10000.0f, 0.0f, label).x;

      EXPECT_NEAR(placement.trackMin.y, placement.rowTop, 0.5f) << label;
      EXPECT_GE(placement.trackMin.x - labelRight, sliderLabelGap - 1.0f) << label;
    }
  }

  TEST_F(GuiComponentsTest, WrappedTextStaysInsideANarrowPanel)
  {
    const char* text = "Mixed values: clip, group, nearDistance, farDistance, playOnStart, loop";
    float right = 0.0f;
    float height = 0.0f;
    float limit = 0.0f;
    inWindow(200.0f, [&]()
    {
      limit = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
      gc::textWrappedColored(theme::t3, text);
      right = ImGui::GetItemRectMax().x;
      height = ImGui::GetItemRectSize().y;
    });

    EXPECT_LE(right, limit + 0.5f);
    EXPECT_GT(height, ImGui::GetStyle().FontSizeBase * 1.5f);
  }

  TEST_F(GuiComponentsTest, DisabledCheckboxesAreDimmed)
  {
    for (const bool compact : { false, true })
    {
      const auto draw = [compact]()
      {
        bool value = true;
        compact ? gc::accentCheckboxCompact("Playing", &value) : gc::accentCheckbox("Playing", &value);
      };
      const auto enabled = colorsOf(draw);
      const auto disabled = colorsOf([&draw]()
      {
        ImGui::BeginDisabled();
        draw();
        ImGui::EndDisabled();
      });

      EXPECT_TRUE(contains(enabled, theme::accent));
      EXPECT_TRUE(contains(enabled, theme::onAcc));
      EXPECT_TRUE(contains(enabled, theme::t1));
      ASSERT_EQ(disabled.size(), enabled.size());
      EXPECT_LT(maxAlpha(disabled), maxAlpha(enabled));
      for (std::size_t i = 0; i < enabled.size(); ++i)
      {
        EXPECT_LT((disabled[i] >> IM_COL32_A_SHIFT) & 0xFF, (enabled[i] >> IM_COL32_A_SHIFT) & 0xFF);
      }
    }
  }

  TEST_F(GuiComponentsTest, ALongSectionTitleEndsBeforeTheRemoveButton)
  {
    float right = 0.0f;
    float titleRight = 0.0f;
    inWindow(230.0f, [&]()
    {
      right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
      const ImDrawList* list = ImGui::GetWindowDrawList();
      const int first = list->VtxBuffer.Size;
      bool removed = false;
      gc::sectionHeader("Convex Mesh Collider", true, &removed, gc::SecIcon::collider);

      titleRight = 0.0f;
      for (int i = first; i < list->VtxBuffer.Size; ++i)
      {
        if (list->VtxBuffer[i].col == theme::u32(theme::t1))
        {
          titleRight = std::max(titleRight, list->VtxBuffer[i].pos.x);
        }
      }
    });

    EXPECT_GT(titleRight, 0.0f);
    EXPECT_LE(titleRight, right - gc::sectionHeaderButtonSize - gc::sectionHeaderEdge);
  }

  TEST_F(GuiComponentsTest, ACutSectionTitleShowsInATooltipAndTheRemoveButtonStillClicks)
  {
    ImVec2 pos;
    float width = 0.0f;
    int removals = 0;
    const auto frames = [&](const char* title)
    {
      inWindow(230.0f, [&]()
      {
        pos = ImGui::GetCursorScreenPos();
        width = ImGui::GetContentRegionAvail().x;
        bool removed = false;
        gc::sectionHeader(title, true, &removed);
        removals += removed ? 1 : 0;
      });
    };
    const auto tooltipShown = []()
    {
      const ImGuiWindow* tooltip = ImGui::FindWindowByName("##Tooltip_00");
      return tooltip && tooltip->WasActive;
    };

    frames("Rigid Body");
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(pos.x + 60.0f, pos.y + gc::sectionHeaderHeight * 0.5f);
    frames("Rigid Body");
    EXPECT_FALSE(tooltipShown());
    frames("Convex Mesh Collider");
    EXPECT_TRUE(tooltipShown());

    io.AddMousePosEvent(pos.x + width - gc::sectionHeaderEdge - gc::sectionHeaderButtonSize * 0.5f,
                        pos.y + gc::sectionHeaderHeight * 0.5f);
    frames("Convex Mesh Collider");
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frames("Convex Mesh Collider");
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frames("Convex Mesh Collider");
    EXPECT_EQ(removals, 1);
  }
}
