#include "FileDropDialog.h"
#include "GuiComponents.h"
#include "ModalPopups.h"
#include <Log.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <utility>

namespace {
  constexpr const char* popupName = "Dropped Files";

  // Lines shown before the list scrolls.
  constexpr std::size_t visibleLines = 12;

  void wrappedLine(const ImVec4& color, const std::string& text)
  {
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::PopStyleColor();
  }

  [[nodiscard]] std::string describe(const AssetImportPlan& plan)
  {
    const std::string name = pathToUtf8(plan.source.filename());
    if (!plan.error.empty())
    {
      return name + ": " + plan.error;
    }

    if (!plan.clash)
    {
      return name;
    }

    return name + ": " + plan.target + " already exists" +
      (plan.replaceable ? "" : " and cannot be replaced, so both are kept");
  }
}

FileDropDialog::FileDropDialog(DropFlow::Actions actions)
  : m_flow(std::move(actions))
{}

void FileDropDialog::display(const std::vector<std::string>& droppedPaths, const bool editable)
{
  const bool modalOpen = ImGui::GetTopMostPopupModal() != nullptr;
  if (const auto refusal = m_flow.receive(droppedPaths, editable, modalOpen))
  {
    Log::warn(LogCategory::editor, *refusal);
  }

  if (!m_flow.isShowing())
  {
    return;
  }

  openModalWhenClear(popupName);
  if (!ImGui::BeginPopupModal(popupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
  {
    return;
  }

  displayFiles();

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  displayButtons(editable);

  if (!m_flow.isShowing())
  {
    ImGui::CloseCurrentPopup();
  }

  ImGui::EndPopup();
}

void FileDropDialog::displayFiles() const
{
  const float width = ImGui::GetFontSize() * 32.0f;
  ImGui::Dummy(ImVec2(width, 0.0f));

  if (!m_flow.message().empty())
  {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
    ImGui::TextColored(theme::t1, "%s", m_flow.message().c_str());
    ImGui::PopTextWrapPos();
  }

  const std::size_t lines = m_flow.plans().size() + m_flow.unused().size();
  if (lines == 0)
  {
    return;
  }

  const float height =
    static_cast<float>(std::min(lines, visibleLines)) * ImGui::GetTextLineHeightWithSpacing() * 1.5f;
  ImGui::BeginChild("##droppedFiles", ImVec2(width, height));
  for (const auto& plan : m_flow.plans())
  {
    wrappedLine(plan.error.empty() ? theme::t1 : theme::danger, describe(plan));
  }
  for (const auto& entry : m_flow.unused())
  {
    wrappedLine(theme::t3, "Not used, " + entry.reason + ": " + pathToUtf8(entry.file.filename()));
  }
  ImGui::EndChild();

  if (importBatch::needsChoice(m_flow.plans()))
  {
    ImGui::TextColored(theme::t3, "A replaced file cannot be brought back with undo.");
  }
}

void FileDropDialog::displayButtons(const bool editable)
{
  const bool canImport = m_flow.canImport();
  const bool clash = importBatch::needsChoice(m_flow.plans());

  if (canImport && !clash && (ImGui::Button("Import", ImVec2(120, 0)) || modalConfirmKeyPressed()))
  {
    m_flow.confirm(std::nullopt, editable);
    return;
  }

  if (clash)
  {
    if (importBatch::canReplace(m_flow.plans()))
    {
      if (ImGui::Button("Replace", ImVec2(120, 0)))
      {
        m_flow.confirm(ImportClashChoice::replace, editable);
        return;
      }
      ImGui::SameLine();
    }

    if (ImGui::Button("Keep both", ImVec2(120, 0)))
    {
      m_flow.confirm(ImportClashChoice::keepBoth, editable);
      return;
    }
  }

  if (canImport)
  {
    ImGui::SameLine();
  }

  if (ImGui::Button(canImport ? "Cancel" : "Close", ImVec2(120, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
  {
    m_flow.dismiss();
  }
}
