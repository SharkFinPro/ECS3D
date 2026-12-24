#include <gtest/gtest.h>

#include <ModalPopups.h>
#include <imgui.h>

namespace {
  // The unsaved-changes prompt, submitted first each frame as the editor does, and a delete confirmation from a
  // panel drawn after it.
  class ModalPopupsTest : public testing::Test {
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

      // The windows exist before any popup does, so their first focus closes none.
      frames(2);
    }

    void TearDown() override
    {
      ImGui::DestroyContext(m_context);
    }

    void frame()
    {
      m_promptShown = false;
      m_deleteShown = false;

      ImGui::NewFrame();
      drawPrompt();
      drawDelete();
      ImGui::Render();
    }

    void frames(const int count)
    {
      for (int i = 0; i < count; ++i)
      {
        frame();
      }
    }

    void drawPrompt()
    {
      ImGui::Begin("Host");
      if (m_promptWanted)
      {
        ImGui::OpenPopup("Unsaved Changes");
        if (ImGui::BeginPopupModal("Unsaved Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
          m_promptShown = true;
          m_promptAppearing = ImGui::IsWindowAppearing();

          const bool cancel = ImGui::Button("Cancel", ImVec2(100.0f, 0.0f));
          const ImVec2 min = ImGui::GetItemRectMin();
          const ImVec2 max = ImGui::GetItemRectMax();
          m_cancelCenter = ImVec2((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);

          if (cancel || ImGui::IsKeyPressed(ImGuiKey_Enter, false))
          {
            m_promptWanted = false;
            ImGui::CloseCurrentPopup();
          }

          ImGui::EndPopup();
        }
      }
      ImGui::End();
    }

    void drawDelete()
    {
      ImGui::Begin("Inspector");
      if (m_deleteWanted)
      {
        if (m_deleteWaits)
        {
          openModalWhenClear("Delete Asset?");
        }
        else
        {
          ImGui::OpenPopup("Delete Asset?");
        }

        if (ImGui::BeginPopupModal("Delete Asset?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
          m_deleteShown = true;
          ImGui::TextUnformatted("Delete?");

          if (modalConfirmKeyPressed())
          {
            ++m_deletions;
            m_deleteWanted = false;
            ImGui::CloseCurrentPopup();
          }

          ImGui::EndPopup();
        }
      }
      ImGui::End();
    }

    void clickCancel()
    {
      ImGuiIO& io = ImGui::GetIO();
      io.AddMousePosEvent(m_cancelCenter.x, m_cancelCenter.y);
      frames(2);
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
      frame();
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
      frame();
    }

    void setEnter(const bool down)
    {
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, down);
      frame();
    }

    ImGuiContext* m_context = nullptr;
    ImVec2 m_cancelCenter;
    bool m_promptWanted = false;
    bool m_deleteWanted = false;
    bool m_deleteWaits = true;
    bool m_promptShown = false;
    bool m_promptAppearing = false;
    bool m_deleteShown = false;
    int m_deletions = 0;
  };
}

TEST_F(ModalPopupsTest, AModalThatDoesNotWaitKeepsReplacingThePrompt)
{
  m_deleteWaits = false;
  m_deleteWanted = true;
  frames(3);
  m_promptWanted = true;

  for (int i = 0; i < 4; ++i)
  {
    frame();

    EXPECT_TRUE(m_promptAppearing);
  }

  clickCancel();

  EXPECT_TRUE(m_promptWanted);
}

TEST_F(ModalPopupsTest, ThePromptWinsOverAWaitingModalWhichReturnsAfterwards)
{
  m_deleteWanted = true;
  frames(3);
  ASSERT_TRUE(m_deleteShown);
  m_promptWanted = true;
  frames(4);

  EXPECT_TRUE(m_promptShown);
  EXPECT_FALSE(m_promptAppearing);
  EXPECT_FALSE(m_deleteShown);

  clickCancel();
  frames(2);

  EXPECT_FALSE(m_promptWanted);
  EXPECT_TRUE(m_deleteShown);
  EXPECT_EQ(m_deletions, 0);
}

TEST_F(ModalPopupsTest, TheEnterThatAnswersThePromptDoesNotConfirmTheWaitingModal)
{
  m_deleteWanted = true;
  frames(3);
  m_promptWanted = true;
  frames(3);

  setEnter(true);
  ASSERT_FALSE(m_promptWanted);
  ASSERT_TRUE(m_deleteShown);
  frames(60);

  EXPECT_EQ(m_deletions, 0);

  setEnter(false);
  setEnter(true);

  EXPECT_EQ(m_deletions, 1);
}
