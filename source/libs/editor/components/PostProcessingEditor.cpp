#include "PostProcessingEditor.h"
#include "../ComponentEditor.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include <objects/components/PostProcessing.h>
#include <imgui.h>
#include <memory>

namespace {
  bool drawVolume(PostEffects& effects, const MixedFields& mixed)
  {
    bool edited = mixed.edited("isVolume", gc::accentCheckbox("Volume", &effects.isVolume, mixed.contains("isVolume")));

    if (effects.isVolume || mixed.contains("isVolume"))
    {
      edited |= mixed.edited("volumeSize",
                             gc::xyzGuiBoxed("Volume Size", &effects.volumeSize.x, &effects.volumeSize.y,
                                             &effects.volumeSize.z, 0.1f, mixed.contains("volumeSize")));
      edited |= mixed.edited("blendDistance",
                             gc::labeledDrag("Blend Distance", &effects.blendDistance, 0.1f,
                                             mixed.contains("blendDistance")));
    }

    gc::rowLabel("Priority");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixed.contains("priority"));
    edited |= mixed.edited("priority", ImGui::DragInt("##Priority", &effects.priority, 0.1f));
    ImGui::PopItemFlag();

    return edited;
  }

  // Not ImGui::Combo, which does not report picking the item the primary object already holds.
  bool drawToneMap(PostEffects& effects, const MixedFields& mixed)
  {
    const bool toneMapMixed = mixed.contains("toneMap");
    const auto current = static_cast<int>(effects.toneMap);
    bool edited = false;

    gc::rowLabel("Tone Mapping");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, toneMapMixed);
    const bool open = ImGui::BeginCombo("##ToneMap", postProcessing::toneMapLabels[current]);
    ImGui::PopItemFlag();
    if (!open)
    {
      return false;
    }

    for (int i = 0; i < static_cast<int>(postProcessing::toneMapLabels.size()); ++i)
    {
      if (ImGui::Selectable(postProcessing::toneMapLabels[i], i == current && !toneMapMixed))
      {
        effects.toneMap = static_cast<postProcessing::ToneMap>(i);
        edited |= mixed.picked("toneMap", i != current);
      }
    }

    ImGui::EndCombo();

    return edited;
  }

  bool drawExposure(PostEffects& effects, const MixedFields& mixed)
  {
    bool edited = drawToneMap(effects, mixed);
    edited |= mixed.edited("autoExposure",
                           gc::accentCheckbox("Automatic Exposure", &effects.autoExposure,
                                              mixed.contains("autoExposure")));
    edited |= mixed.edited("exposureEv",
                           gc::accentSlider("Exposure (EV)", &effects.exposureEv, postProcessing::minExposureEv,
                                            postProcessing::maxExposureEv, mixed.contains("exposureEv")));

    return edited;
  }

  bool drawBloom(PostEffects& effects, const MixedFields& mixed)
  {
    bool edited = mixed.edited("bloom", gc::accentCheckbox("Bloom", &effects.bloom, mixed.contains("bloom")));

    ImGui::BeginDisabled(!effects.bloom && !mixed.contains("bloom"));
    edited |= mixed.edited("bloomIntensity",
                           gc::accentSlider("Bloom Intensity", &effects.bloomIntensity,
                                            postProcessing::minBloomIntensity, postProcessing::maxBloomIntensity,
                                            mixed.contains("bloomIntensity")));
    edited |= mixed.edited("bloomThreshold",
                           gc::accentSlider("Bloom Threshold", &effects.bloomThreshold,
                                            postProcessing::minBloomThreshold, postProcessing::maxBloomThreshold,
                                            mixed.contains("bloomThreshold")));
    ImGui::EndDisabled();

    return edited;
  }
}

void registerPostProcessingEditor(ComponentEditor& componentEditor)
{
  componentEditor.registerHandler("Post Processing",
    [](const std::shared_ptr<Component>& component, const MixedFields& mixed) -> bool {
    const auto postProcessingComponent = std::dynamic_pointer_cast<PostProcessing>(component);
    if (!postProcessingComponent || !ComponentEditor::displayHeader(component))
    {
      return false;
    }

    PostEffects effects = postProcessingComponent->getEffects();

    bool edited = drawVolume(effects, mixed);
    edited |= drawExposure(effects, mixed);
    edited |= drawBloom(effects, mixed);

    if (edited)
    {
      postProcessingComponent->setEffects(effects);
    }

    return edited;
  });
}
