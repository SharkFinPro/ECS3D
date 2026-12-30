#include "PlayerVisibilityRows.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include <objects/components/PlayerVisibility.h>
#include <imgui.h>
#include <cstdint>
#include <string>

namespace {
  bool drawSlotGrid(uint64_t& players)
  {
    constexpr int32_t slotsPerRow = 8;
    bool edited = false;

    for (int32_t slot = 0; slot < PlayerVisibility::maskSlots; ++slot)
    {
      if (slot % slotsPerRow != 0)
      {
        ImGui::SameLine();
      }

      const uint64_t bit = uint64_t{1} << slot;
      bool visible = (players & bit) != 0;

      if (gc::accentCheckboxCompact(std::to_string(slot).c_str(), &visible))
      {
        players ^= bit;
        edited = true;
      }
    }

    return edited;
  }
}

bool drawPlayerVisibilityRows(PlayerVisibility& visibility, const MixedFields& mixed)
{
  bool edited = gc::accentCheckbox("Hidden From Own Camera", &visibility.hiddenFromOwnCamera,
                                   mixed.contains("hiddenFromOwnCamera"));

  const char* label = mixed.contains("visibleToPlayers") ? "Visible To Players (mixed)###visibleToPlayers"
                                                         : "Visible To Players###visibleToPlayers";

  if (ImGui::TreeNode(label))
  {
    if (ImGui::SmallButton("Everyone"))
    {
      visibility.visibleToPlayers = PlayerVisibility::everyPlayer;
      edited = true;
    }

    ImGui::SameLine();

    if (ImGui::SmallButton("No One"))
    {
      visibility.visibleToPlayers = 0;
      edited = true;
    }

    edited |= drawSlotGrid(visibility.visibleToPlayers);
    ImGui::TextDisabled("Slots 64 and up see it only when every box is ticked.");
    ImGui::TreePop();
  }

  return edited;
}
