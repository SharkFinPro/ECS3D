#include "EnvironmentEditor.h"
#include "../ComponentEditor.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include <objects/components/Environment.h>
#include <glm/gtc/type_ptr.hpp>
#include <glm/vec3.hpp>
#include <imgui.h>
#include <memory>

namespace {
  bool skyColorRow(const char* label, glm::vec3& color, const bool mixed)
  {
    gc::rowLabel(label);
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixed);
    const bool edited = ImGui::ColorEdit3("##Color", value_ptr(color));
    ImGui::PopItemFlag();
    ImGui::PopID();

    return edited;
  }

  // Typical densities are thousandths and less, finer than the shared sliders and drags show.
  bool fogDensityRow(float& density, const bool mixed)
  {
    constexpr float dragSpeed = 0.0001f;
    constexpr const char* label = "Fog Density";

    gc::rowLabel(label);

    const float previous = density;
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixed);
    const bool edited = ImGui::DragFloat("##Density", &density, dragSpeed, Environment::minFogDensity,
                                         Environment::maxFogDensity, "%.5f", ImGuiSliderFlags_AlwaysClamp)
      && gc::acceptFinite(label, &density, previous);
    ImGui::PopItemFlag();
    ImGui::PopID();

    return edited;
  }

  bool drawFog(FogSettings& fog, const MixedFields& mixed)
  {
    bool edited = fogDensityRow(fog.density, mixed.contains("fogDensity"));

    if (fog.density <= 0.0f && !mixed.contains("fogDensity"))
    {
      return edited;
    }

    edited |= skyColorRow("Fog Color", fog.color, mixed.contains("fogColor"));
    edited |= gc::accentSlider("Fog Height Falloff", &fog.heightFalloff, 0.0f, 0.2f,
                               mixed.contains("fogHeightFalloff"));
    edited |= gc::labeledDrag("Fog Base Height", &fog.baseHeight, 0.5f, mixed.contains("fogBaseHeight"));
    edited |= gc::accentSlider("Sun Scatter", &fog.anisotropy, Environment::minFogAnisotropy,
                               Environment::maxFogAnisotropy, mixed.contains("fogAnisotropy"));
    edited |= gc::labeledDrag("Fog Distance", &fog.maxDistance, 5.0f, mixed.contains("fogMaxDistance"));
    edited |= gc::accentSlider("Fog Sky Light", &fog.ambientIntensity, 0.0f, 2.0f, mixed.contains("fogAmbient"));

    return edited;
  }
}

void registerEnvironmentEditor(ComponentEditor& componentEditor)
{
  componentEditor.registerHandler("Environment",
    [](const std::shared_ptr<Component>& component, const MixedFields& mixed) -> bool {
    const auto environment = std::dynamic_pointer_cast<Environment>(component);
    if (!environment || !ComponentEditor::displayHeader(component))
    {
      return false;
    }

    SkySettings sky = environment->getSky();
    FogSettings fog = environment->getFog();
    bool edited = false;

    edited |= skyColorRow("Zenith", sky.zenithColor, mixed.contains("zenithColor"));
    edited |= skyColorRow("Horizon", sky.horizonColor, mixed.contains("horizonColor"));
    edited |= skyColorRow("Ground", sky.groundColor, mixed.contains("groundColor"));
    edited |= gc::accentSlider("Horizon Falloff", &sky.horizonFalloff, 0.5f, 20.0f,
                               mixed.contains("horizonFalloff"));
    edited |= gc::accentSlider("Disc Radius", &sky.discRadius, 0.0f, 20.0f, mixed.contains("discRadius"));

    if (sky.discRadius > 0.0f || mixed.contains("discRadius"))
    {
      edited |= skyColorRow("Disc Color", sky.discColor, mixed.contains("discColor"));
      edited |= gc::xyzGuiBoxed("Disc Direction", &sky.discDirection.x, &sky.discDirection.y, &sky.discDirection.z,
                                0.01f, mixed.contains("discDirection"));
      edited |= gc::accentSlider("Disc Glow", &sky.discGlow, 0.0f, 2.0f, mixed.contains("discGlow"));
      edited |= gc::accentSlider("Disc Glow Falloff", &sky.discGlowFalloff, 1.0f, 1000.0f,
                                 mixed.contains("discGlowFalloff"));
    }

    edited |= gc::accentSlider("Star Brightness", &sky.starIntensity, 0.0f, 2.0f, mixed.contains("starIntensity"));
    edited |= gc::accentSlider("Star Density", &sky.starDensity, 0.0f, 1.0f, mixed.contains("starDensity"));
    edited |= drawFog(fog, mixed);

    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("The first Environment in the scene sets its sky and fog.");
    ImGui::PopTextWrapPos();

    if (edited)
    {
      environment->setSky(sky);
      environment->setFog(fog);
    }

    return edited;
  });
}
