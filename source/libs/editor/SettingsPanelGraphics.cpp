#include "SettingsPanel.h"
#include "EditorTheme.h"
#include "GuiComponents.h"
#include <GraphicsQualitySettings.h>
#include <RenderQualityConversion.h>
#include <RenderQualitySettings.h>
#include <SettingsStore.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/assets/AssetManager.h>
#include <VulkanEngine/components/renderingManager/RenderingManager.h>
#include <imgui.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>

namespace {
  namespace graphics = graphicsQualitySettings;
  using graphics::GraphicsQuality;

  // Restored when a distance limit is turned on.
  constexpr float defaultShadowDistance = 120.0f;
  constexpr float defaultParticleDistance = 100.0f;

  void hint(const char* text)
  {
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(theme::t2, "%s", text);
    ImGui::PopTextWrapPos();
  }

  void groupHeading(const char* text)
  {
    ImGui::Spacing();
    ImGui::SeparatorText(text);
  }

  // The helpers below return true when they changed a value.
  template<typename Choice>
  [[nodiscard]] bool choiceCombo(const char* label, Choice& value, const char* items)
  {
    int selected = static_cast<int>(value);

    gc::rowLabel(label);
    ImGui::PushID(label);
    const bool changed = ImGui::Combo("##choice", &selected, items);
    ImGui::PopID();

    if (changed)
    {
      value = static_cast<Choice>(selected);
    }

    return changed;
  }

  // items names the entries of values in order.
  [[nodiscard]] bool numberCombo(const char* label, int& value, const std::span<const int> values, const char* items)
  {
    int selected = static_cast<int>(std::ranges::find(values, value) - values.begin());

    gc::rowLabel(label);
    ImGui::PushID(label);
    const bool changed = ImGui::Combo("##number", &selected, items);
    ImGui::PopID();

    if (changed)
    {
      value = values[static_cast<std::size_t>(selected)];
    }

    return changed;
  }

  [[nodiscard]] bool intSlider(const char* label, int& value, const int low, const int high, const char* format,
                               const ImGuiSliderFlags flags = ImGuiSliderFlags_None)
  {
    gc::rowLabel(label);
    ImGui::PushID(label);
    const bool changed = ImGui::SliderInt("##value", &value, low, high, format, flags | ImGuiSliderFlags_AlwaysClamp);
    ImGui::PopID();

    return changed;
  }

  // 0 is no limit, so the slider shows only while the limit is on.
  [[nodiscard]] bool distanceLimit(const char* toggle, float& distance, const float fallback)
  {
    bool limited = distance > 0.0f;
    bool changed = gc::accentCheckbox(toggle, &limited);
    if (changed)
    {
      distance = limited ? fallback : 0.0f;
    }

    if (!limited)
    {
      return changed;
    }

    int units = static_cast<int>(std::lround(distance));
    ImGui::PushID(toggle);
    if (intSlider("Distance", units, static_cast<int>(graphics::minDistance),
                  static_cast<int>(graphics::maxDistance), "%d", ImGuiSliderFlags_Logarithmic))
    {
      distance = static_cast<float>(units);
      changed = true;
    }
    ImGui::PopID();

    return changed;
  }

  // Custom is what the values amount to when they are no preset's, so it is shown but cannot be chosen.
  [[nodiscard]] bool presetControl(graphics::Quality& quality, const bool canCompress)
  {
    constexpr std::array<const char*, 5> names { "Minimal", "Low", "Medium", "High", "Custom" };
    const auto current = graphics::presetOf(quality, canCompress);
    bool changed = false;

    gc::rowLabel("Preset");
    if (ImGui::BeginCombo("##preset", names[static_cast<std::size_t>(current)]))
    {
      for (const auto preset : { graphics::Preset::minimal, graphics::Preset::low, graphics::Preset::medium,
                                 graphics::Preset::high })
      {
        if (ImGui::Selectable(names[static_cast<std::size_t>(preset)], preset == current))
        {
          quality = graphics::presetValues(preset);
          changed = true;
        }
      }

      ImGui::EndCombo();
    }

    return changed;
  }

  [[nodiscard]] bool resolutionControls(GraphicsQuality& values)
  {
    groupHeading("Resolution");

    bool changed = choiceCombo("Render at", values.resolutionMode, "A percentage\0A target height\0");

    if (values.resolutionMode == graphics::ResolutionMode::scale)
    {
      int percent = values.renderScale;
      if (intSlider("Percentage", percent, graphics::minRenderScale, graphics::maxRenderScale, "%d%%"))
      {
        const int snapped = graphics::snapRenderScale(percent);
        changed |= snapped != values.renderScale;
        values.renderScale = snapped;
      }
    }
    else
    {
      changed |= numberCombo("Height", values.targetHeight, graphics::targetHeights,
                             "720\0" "900\0" "1080\0" "1440\0");
    }

    hint("The scene is drawn at this size and stretched to fit. Never above the window's size.");

    return changed;
  }

  [[nodiscard]] bool antiAliasingQualityControls(GraphicsQuality& values)
  {
    groupHeading("Anti-aliasing");

    bool changed = choiceCombo("MSAA", values.multisampling, "Automatic\0Off\0" "2x\0" "4x\0" "8x\0");
    hint("Multisampling smooths edges in forward rendering. Automatic uses it only there.");
    changed |= gc::accentCheckbox("Allow temporal anti-aliasing", &values.temporalAntiAliasing);
    hint("Temporal anti-aliasing itself is turned on under Post processing.");

    return changed;
  }

  [[nodiscard]] bool shadowMapControls(GraphicsQuality& values)
  {
    bool changed = numberCombo("Map size", values.shadowMapSize, graphics::shadowMapSizes,
                               "512\0" "1024\0" "2048\0");
    constexpr std::array<int, 4> cascadeCounts { 1, 2, 3, 4 };
    static_assert(cascadeCounts.front() == graphics::minCascades && cascadeCounts.back() == graphics::maxCascades);
    changed |= numberCombo("Cascades", values.cascades, cascadeCounts, "1\0" "2\0" "3\0" "4\0");
    changed |= distanceLimit("Limit shadow distance", values.maxShadowDistance, defaultShadowDistance);

    ImGui::BeginDisabled(values.shadows != graphics::Shadows::all);
    changed |= intSlider("Shadowed lights", values.maxShadowedLights, 0, graphics::maxShadowedLightCount, "%d");
    ImGui::EndDisabled();

    changed |= numberCombo("Filter samples", values.shadowSamples, graphics::shadowSampleCounts,
                           "1\0" "4\0" "16\0");
    changed |= gc::accentCheckbox("Shadows of small objects", &values.smallShadows);

    return changed;
  }

  [[nodiscard]] bool shadowControls(GraphicsQuality& values, const bool rayTraced)
  {
    groupHeading("Shadows");

    bool changed = choiceCombo("Cast by", values.shadows, "Nothing\0Directional lights\0All lights\0");

    ImGui::BeginDisabled(values.shadows == graphics::Shadows::off);
    changed |= shadowMapControls(values);
    ImGui::EndDisabled();

    hint("Shadowed lights counts point lights and spot lights each. Their maps stop at 1024.");

    if (rayTraced)
    {
      hint("Ray traced shadows use no maps: only \"Cast by\" changes them. The rest reach the fog's shadows alone.");
    }

    return changed;
  }

  [[nodiscard]] bool effectControls(GraphicsQuality& values)
  {
    groupHeading("Lighting");
    bool changed = gc::accentCheckbox("Specular highlights", &values.specular);

    groupHeading("Fog");
    changed |= choiceCombo("Fog quality", values.fog, "Off\0Low\0Full\0");

    groupHeading("Bloom");
    changed |= gc::accentCheckbox("Allow bloom", &values.bloom);
    hint("Bloom itself is turned on under Post processing or by the scene.");

    return changed;
  }

  [[nodiscard]] bool particleControls(GraphicsQuality& values)
  {
    groupHeading("Particles");

    bool changed = numberCombo("Amount", values.particleAmount, graphics::particleAmounts,
                               "Off\0" "25%\0" "50%\0" "100%\0");

    ImGui::BeginDisabled(values.particleAmount == 0);
    changed |= distanceLimit("Limit particle distance", values.particleDistance, defaultParticleDistance);
    changed |= gc::accentCheckbox("Sort particles", &values.sortParticles);
    ImGui::EndDisabled();

    return changed;
  }

  [[nodiscard]] bool graphicsControls(GraphicsQuality& values, const bool rayTraced)
  {
    // Not short-circuited: every control has to draw each frame.
    bool changed = resolutionControls(values);
    changed |= antiAliasingQualityControls(values);
    changed |= shadowControls(values, rayTraced);
    changed |= effectControls(values);
    changed |= particleControls(values);

    return changed;
  }

  [[nodiscard]] bool levelOfDetailControls(renderQualitySettings::RenderQuality& values)
  {
    bool changed = gc::accentCheckbox("Level of detail", &values.levelOfDetail);

    ImGui::BeginDisabled(!values.levelOfDetail);
    float pixelError = values.pixelError;
    if (gc::accentSlider("Allowed error (pixels)", &pixelError, renderQualitySettings::minPixelError,
                         renderQualitySettings::maxPixelError))
    {
      values.pixelError = renderQualitySettings::snapPixelError(pixelError);
      changed = true;
    }

    gc::rowLabel("Model detail");
    changed |= ImGui::Combo("##modelDetail", &values.finestModelLevel,
                            "Full\0Half the triangles\0A quarter\0An eighth\0");
    ImGui::EndDisabled();

    hint("Model detail is the most any model gets. Those of about 2000 triangles or fewer stay whole.");

    return changed;
  }

  [[nodiscard]] bool textureControls(renderQualitySettings::RenderQuality& values, const bool canCompress)
  {
    const auto& sizes = renderQualitySettings::textureSizes;
    int selected = static_cast<int>(std::ranges::find(sizes, values.maxTextureSize) - sizes.begin());

    gc::rowLabel("Largest texture");
    bool changed = ImGui::Combo("##largestTexture", &selected, "No limit\0" "4096\0" "2048\0" "1024\0");
    if (changed)
    {
      values.maxTextureSize = sizes[static_cast<std::size_t>(selected)];
    }

    ImGui::BeginDisabled(!canCompress);
    changed |= gc::accentCheckbox("Compress textures", &values.compressTextures);
    ImGui::EndDisabled();

    if (!canCompress)
    {
      hint("This device cannot compress textures.");
    }
    hint("Compression is used from the next start of the editor and client. It takes a quarter to an eighth of the "
         "memory and can tint colors slightly.");

    return changed;
  }

  [[nodiscard]] bool modelAndTextureControls(renderQualitySettings::RenderQuality& values, const bool canCompress)
  {
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    gc::sectionLabel("Models and textures");
    ImGui::Spacing();

    bool changed = levelOfDetailControls(values);
    changed |= textureControls(values, canCompress);

    ImGui::Spacing();

    if (ImGui::Button("Reset models and textures"))
    {
      values = {};
      changed = true;
    }

    return changed;
  }

  // The setters walk every asset, so each is called only when its value differs from the renderer's.
  void applyRenderQuality(const vke::VulkanEngine& renderer, const renderQualitySettings::RenderQuality& values)
  {
    const auto rendering = renderer.getRenderingManager();
    if (const auto levelOfDetail = toLevelOfDetail(values); levelOfDetail != rendering->getLevelOfDetail())
    {
      rendering->setLevelOfDetail(levelOfDetail);
    }

    const auto assets = renderer.getAssetManager();
    if (const auto dimension = toMaxTextureDimension(values); dimension != assets->getMaxTextureDimension())
    {
      assets->setMaxTextureDimension(dimension);
    }

    if (const auto level = toFinestModelLod(values); level != assets->getFinestModelLod())
    {
      assets->setFinestModelLod(level);
    }
  }
}

// The engine and view settings among these are applied by EditorApp, which reads the preferences every frame.
void SettingsPanel::displayGraphicsQuality()
{
  gc::sectionLabel("Graphics quality");

  hint("Caps what scenes ask for without changing them. Applies to the editor as you change it and to the client "
       "from its next start.");

  ImGui::Spacing();

  auto quality = graphics::loadQuality(*m_settings);
  bool changed = presetControl(quality, m_canCompressTextures);
  hint("Presets leave vertical sync, the frame rate limit, the rendering type and the Post processing settings as "
       "they are.");

  // Not short-circuited: every control has to draw each frame.
  changed |= graphicsControls(quality.graphics, m_renderer->getRenderingManager()->isRayTracingEnabled());
  changed |= modelAndTextureControls(quality.models, m_canCompressTextures);

  ImGui::Spacing();

  if (ImGui::Button("Reset graphics quality"))
  {
    quality = graphics::presetValues(graphics::Preset::high);
    changed = true;
  }

  if (changed)
  {
    graphics::save(*m_settings, quality);
    applyRenderQuality(*m_renderer, quality.models);
  }
}
