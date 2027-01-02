#include "AnimatorPreviewControls.h"
#include "../AnimatorPreview.h"
#include "../GuiComponents.h"
#include <objects/Object.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>

namespace {
  bool showsTarget(const AnimatorPreview& preview, const Object* owner, const std::vector<uuids::uuid>& selected)
  {
    const auto& target = preview.target();

    // A prefab body has no manager, and may carry the uuid of the object it was made from.
    if (!target || !owner || !owner->getManager())
    {
      return false;
    }

    return selected.empty() ? *target == owner->getUUID() : std::ranges::find(selected, *target) != selected.end();
  }

  void drawControls(AnimatorPreview& preview)
  {
    if (ImGui::SmallButton(preview.playing() ? "Pause###previewPlay" : "Play###previewPlay"))
    {
      preview.toggle();
    }

    ImGui::SameLine();
    if (ImGui::SmallButton("Stop###previewStop"))
    {
      preview.stop();
    }

    float seconds = preview.seconds();
    // A slider from 0 to 0 would divide by zero.
    const float end = preview.duration() > 0.0f ? preview.duration() : 1.0f;
    // A press on the value it already has is a scrub too: that is how the first frame is shown.
    if (gc::accentSlider("Preview Time", &seconds, 0.0f, end) || ImGui::IsItemActivated())
    {
      preview.scrub(seconds);
    }
  }
}

void drawAnimatorPreviewControls(AnimatorPreview& preview, const Object* owner,
                                 const std::vector<uuids::uuid>& selected)
{
  if (!showsTarget(preview, owner, selected))
  {
    return;
  }

  // The controls edit nothing, so a read-only Inspector does not disable them.
  const bool readOnly = (ImGui::GetCurrentContext()->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
  if (readOnly)
  {
    ImGui::BeginDisabledOverrideReenable();
  }

  const char* reason = preview.blockedReason();

  ImGui::Spacing();
  ImGui::BeginDisabled(reason != nullptr);
  drawControls(preview);
  ImGui::EndDisabled();

  if (reason)
  {
    gc::textWrappedColored(theme::t3, reason);
  }

  if (readOnly)
  {
    ImGui::EndDisabledOverrideReenable();
  }
}
