#include "SkeletonShareDialog.h"
#include "GuiComponents.h"
#include "ModalPopups.h"
#include <imgui.h>
#include <algorithm>

namespace {
  constexpr const char* popupName = "Share Skeleton?";
}

std::optional<SkeletonShareDialog::Answer> SkeletonShareDialog::display(
  const std::optional<RigImportFlow::Question>& question)
{
  if (question)
  {
    openModalWhenClear(popupName);
  }

  if (!ImGui::BeginPopupModal(popupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
  {
    return std::nullopt;
  }

  std::optional<Answer> answer;
  if (question)
  {
    // Read before the list is drawn: the press that closes it is still down on that frame.
    const bool listWasOpen = m_listOpen;
    displaySkeletons(*question);

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    answer = displayButtons(*question, !listWasOpen && !m_listOpen);
  }

  if (!question || answer)
  {
    ImGui::CloseCurrentPopup();
  }

  ImGui::EndPopup();

  return answer;
}

void SkeletonShareDialog::displaySkeletons(const RigImportFlow::Question& question)
{
  const auto& skeletons = question.skeletons;
  auto picked = std::ranges::find(skeletons, m_skeleton, &RigImportFlow::SkeletonChoice::skeleton);
  if (picked == skeletons.end())
  {
    picked = skeletons.begin();
    m_skeleton = picked->skeleton;
  }

  const float width = ImGui::GetFontSize() * 28.0f;
  ImGui::Dummy(ImVec2(width, 0.0f));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);

  m_listOpen = false;
  if (skeletons.size() == 1)
  {
    ImGui::TextColored(theme::t1, "'%s' has the same bones as '%s'.", question.file.c_str(), picked->name.c_str());
  }
  else
  {
    ImGui::TextColored(theme::t1, "'%s' has the same bones as these skeletons:", question.file.c_str());
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo("##skeleton", picked->name.c_str()))
    {
      m_listOpen = true;
      for (const auto& choice : skeletons)
      {
        ImGui::PushID(uuids::to_string(choice.skeleton).c_str());
        if (ImGui::Selectable(choice.name.c_str(), choice.skeleton == m_skeleton))
        {
          m_skeleton = choice.skeleton;
        }
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
  }

  ImGui::TextColored(theme::t3,
                     "Sharing makes the models share every clip, and adds only the clips the skeleton lacks.");
  ImGui::PopTextWrapPos();
}

std::optional<SkeletonShareDialog::Answer> SkeletonShareDialog::displayButtons(
  const RigImportFlow::Question& question, const bool keysFree) const
{
  const bool keys = keysFree && ImGui::IsWindowFocused();

  if (ImGui::Button("Share skeleton", ImVec2(140, 0)) || (keys && modalConfirmKeyPressed()))
  {
    return Answer{ question.id, m_skeleton };
  }

  ImGui::SameLine();
  if (ImGui::Button("Keep separate", ImVec2(140, 0)) || (keys && ImGui::IsKeyPressed(ImGuiKey_Escape)))
  {
    return Answer{ question.id, std::nullopt };
  }

  return std::nullopt;
}
