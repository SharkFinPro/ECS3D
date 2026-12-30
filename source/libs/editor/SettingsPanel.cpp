#include "SettingsPanel.h"
#include "EditorTheme.h"
#include "GuiComponents.h"
#include "FramePacing.h"
#include "FramePacingNotes.h"
#include "KeybindDispatcher.h"
#include "ModalPopups.h"
#include "SettingsPanelLayout.h"
#include <AudioSettings.h>
#include <EditorCameraSettings.h>
#include <EditorGizmoSettings.h>
#include <EditorScriptSettings.h>
#include <EditorViewportSettings.h>
#include <FramePacingSettings.h>
#include <InterpolationSettings.h>
#include <PostProcessingSettings.h>
#include <RenderQualityConversion.h>
#include <RenderQualitySettings.h>
#include <RenderingSettings.h>
#include <Keybinds.h>
#include <SettingsStore.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/assets/AssetManager.h>
#include <VulkanEngine/components/camera/Camera.h>
#include <VulkanEngine/components/renderingManager/RenderingManager.h>
#include <imgui.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace {
  constexpr const char* windowName = "Settings";
  constexpr const char* openKey = "panels.settings.open";
  constexpr float minNavWidth = 158.0f;

  // The cap restored when "Unlimited frame rate" is unchecked and no earlier cap is known.
  constexpr int defaultLimitedFps = 60;

  constexpr const char* appearanceLabel = "Appearance";
  constexpr const char* viewportLabel = "Viewport";
  constexpr const char* displayLabel = "Display";
  constexpr const char* soundLabel = "Sound";
  constexpr const char* keybindsLabel = "Keybinds";
  constexpr const char* scriptsLabel = "Scripts";

  // Mirrors the label's left inset in gc::menuRow when an icon is drawn.
  constexpr float navLabelInset = 34.0f;

  constexpr const char* capturePrompt = "Press a key... Esc to cancel";
  constexpr const char* rebindLabel = "Rebind";
  constexpr const char* cancelLabel = "Cancel";
  constexpr const char* unbindLabel = "Unbind";
  constexpr const char* resetLabel = "Reset";

  [[nodiscard]] float textWidth(const char* text)
  {
    return ImGui::CalcTextSize(text).x;
  }

  [[nodiscard]] float navWidth()
  {
    const float widestLabel = std::max({ textWidth(appearanceLabel), textWidth(viewportLabel),
                                         textWidth(displayLabel), textWidth(soundLabel),
                                         textWidth(keybindsLabel), textWidth(scriptsLabel) });

    return std::max(minNavWidth, navLabelInset * 2.0f + widestLabel + 2.0f * ImGui::GetStyle().WindowPadding.x);
  }

  [[nodiscard]] float bindingColumnWidth()
  {
    return textWidth(capturePrompt);
  }

  [[nodiscard]] float actionsColumnWidth()
  {
    const ImGuiStyle& style = ImGui::GetStyle();
    const std::array<float, 3> labelWidths = {
      std::max(textWidth(rebindLabel), textWidth(cancelLabel)),
      textWidth(unbindLabel),
      textWidth(resetLabel)
    };

    return buttonRowWidth(labelWidths, style.FramePadding.x, style.ItemSpacing.x);
  }

  // The narrowest window that shows the nav and a Keybinds table with nothing clipped.
  [[nodiscard]] float settingsContentWidth()
  {
    const ImGuiStyle& style = ImGui::GetStyle();

    float widestAction = 0.0f;
    for (const auto& info : editorActions())
    {
      widestAction = std::max(widestAction, textWidth(info.label));
    }

    const float tableWidth = widestAction + bindingColumnWidth() + actionsColumnWidth() +
                             4.0f * style.CellPadding.x;

    return navWidth() + style.ItemSpacing.x + tableWidth + 2.0f * style.WindowPadding.x + style.ScrollbarSize;
  }

  std::string themeKey(const char* token)
  {
    return std::string("appearance.theme.") + token;
  }

  // A stored color is four components in 0..1. A wrong length or an out-of-range component is treated as
  // absent, the way the store treats a mistyped key, so a hand-edited file cannot leave the editor
  // unreadable. Testing the range rather than clamping to it is what catches an infinity parsed from
  // something like 1e400, which would otherwise reach ImGui as a color.
  void readColor(const SettingsStore& settings, const char* token, ImVec4& color)
  {
    const auto components = settings.get<std::vector<float>>(themeKey(token), {});
    if (components.size() != 4)
    {
      return;
    }

    for (const float component : components)
    {
      if (!(component >= 0.0f && component <= 1.0f))
      {
        return;
      }
    }

    color = { components[0], components[1], components[2], components[3] };
  }

  // The helpers below return true when they changed a value.
  [[nodiscard]] bool antiAliasingControls(postProcessingSettings::PostProcessing& values)
  {
    bool changed = gc::accentCheckbox("Temporal anti-aliasing", &values.taa);

    ImGui::BeginDisabled(!values.taa);
    changed |= gc::accentSlider("New frame weight", &values.taaCurrentWeight,
                                postProcessingSettings::minTaaCurrentWeight,
                                postProcessingSettings::maxTaaCurrentWeight);
    ImGui::EndDisabled();

    return changed;
  }

  [[nodiscard]] bool exposureControls(postProcessingSettings::PostProcessing& values)
  {
    int toneMap = static_cast<int>(values.toneMap);
    gc::rowLabel("Tone mapping");
    bool changed = ImGui::Combo("##toneMap", &toneMap, postProcessing::toneMapLabels.data(),
                                static_cast<int>(postProcessing::toneMapLabels.size()));
    values.toneMap = static_cast<postProcessingSettings::ToneMap>(toneMap);

    changed |= gc::accentCheckbox("Automatic exposure", &values.autoExposure);

    // Automatic exposure adds this as compensation, so it stays enabled.
    changed |= gc::accentSlider("Exposure (EV)", &values.exposureEv, postProcessingSettings::minExposureEv,
                                postProcessingSettings::maxExposureEv);

    return changed;
  }

  [[nodiscard]] bool bloomControls(postProcessingSettings::PostProcessing& values)
  {
    bool changed = gc::accentCheckbox("Bloom", &values.bloom);

    ImGui::BeginDisabled(!values.bloom);
    changed |= gc::accentSlider("Intensity", &values.bloomIntensity, postProcessingSettings::minBloomIntensity,
                                postProcessingSettings::maxBloomIntensity);
    changed |= gc::accentSlider("Threshold", &values.bloomThreshold, postProcessingSettings::minBloomThreshold,
                                postProcessingSettings::maxBloomThreshold);
    ImGui::EndDisabled();

    return changed;
  }

  [[nodiscard]] bool levelOfDetailControls(renderQualitySettings::RenderQuality& values)
  {
    bool changed = gc::accentCheckbox("Level of detail", &values.levelOfDetail);

    ImGui::BeginDisabled(!values.levelOfDetail);
    changed |= gc::accentSlider("Allowed error (pixels)", &values.pixelError, renderQualitySettings::minPixelError,
                                renderQualitySettings::maxPixelError);

    gc::rowLabel("Model detail");
    changed |= ImGui::Combo("##modelDetail", &values.finestModelLevel,
                            "Full\0Half the triangles\0A quarter\0An eighth\0");
    ImGui::EndDisabled();

    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(theme::t2, "Model detail is the most any model gets. Those of about 2000 triangles or fewer "
                                   "stay whole.");
    ImGui::PopTextWrapPos();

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

    ImGui::PushTextWrapPos(0.0f);
    if (!canCompress)
    {
      ImGui::TextColored(theme::t2, "This device cannot compress textures.");
    }
    ImGui::TextColored(theme::t2, "Compression is used from the next start of the editor and client. It takes a "
                                   "quarter to an eighth of the memory and can tint colors slightly.");
    ImGui::PopTextWrapPos();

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

SettingsPanel::SettingsPanel(SettingsStore& settings, std::shared_ptr<vke::VulkanEngine> renderer,
                             std::shared_ptr<KeybindTable> keybindTable,
                             std::shared_ptr<KeybindDispatcher> keybindDispatcher,
                             const std::optional<bool> sessionDebugScripts)
  : m_settings(&settings), m_renderer(std::move(renderer)), m_keybindTable(std::move(keybindTable)),
    m_keybindDispatcher(std::move(keybindDispatcher)), m_rebindFlow(*m_keybindTable, settings),
    m_sessionDebugScripts(sessionDebugScripts),
    m_canCompressTextures(m_renderer->getGpuCapabilities().textureCompression),
    m_open(settings.get<bool>(openKey, false))
{}

void SettingsPanel::applyStoredTheme(const SettingsStore& settings)
{
  for (const auto& token : theme::tokens())
  {
    readColor(settings, token.key, *token.value);
  }
}

void SettingsPanel::open()
{
  setOpen(true);

  m_focusRequested = true;
}

bool SettingsPanel::isOpen() const
{
  return m_open;
}

void SettingsPanel::setOpen(const bool open)
{
  m_open = open;
  m_settings->set(openKey, open);

  if (!open)
  {
    abandonKeyCapture();
  }
}

void SettingsPanel::abandonKeyCapture()
{
  m_captureFrame.hidden();
  syncCapture(false);
}

void SettingsPanel::displayGui()
{
  drawWindow();

  // Every frame ends reconciled, so a key polled before the next frame never reaches a stale capture.
  if (m_captureFrame.endFrame(m_rebindFlow, m_keybindDispatcher->isCapturing()))
  {
    m_keybindDispatcher->cancelCapture();
  }
}

void SettingsPanel::drawWindow()
{
  // A frame that skipped the Display section abandons any edit, so the field reseeds when it returns.
  if (!m_framePacingDrawn)
  {
    m_maxFpsEditing = false;
  }
  m_framePacingDrawn = false;

  if (!m_open)
  {
    return;
  }

  if (m_focusRequested)
  {
    ImGui::SetNextWindowFocus();
    m_focusRequested = false;
  }

  // FirstUseEver, so a layout saved in the settings store wins over this default.
  const ImGuiViewport* viewport = ImGui::GetMainViewport();
  const auto defaultSize = settingsWindowDefaultSize(settingsContentWidth(), ImGui::GetFontSize(),
                                                     viewport->Size.x, viewport->Size.y);
  ImGui::SetNextWindowSize(ImVec2(defaultSize.x, defaultSize.y), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));

  // Begin's own close box, rather than a button in the panel: the window is dockable and a docked tab
  // shows that box, so anything else would be a second way to do the same thing.
  bool stayOpen = true;

  // Begin draws the window's decorations but reports a collapsed or clipped one by returning false, so
  // the contents are skipped there. The close box still has to be honored either way, which is why End
  // and the check below sit outside.
  if (ImGui::Begin(windowName, &stayOpen))
  {
    displayNav();

    ImGui::SameLine();

    ImGui::BeginChild("SettingsContent", ImVec2(0.0f, 0.0f), false);

    switch (m_section)
    {
      case Section::appearance:
        displayAppearance();
        break;

      case Section::viewport:
        displayViewport();
        break;

      case Section::display:
        displayFramePacing();
        displayMotion();
        displayRendering();
        displayModelsAndTextures();
        displayPostProcessing();
        break;

      case Section::sound:
        displaySound();
        break;

      case Section::keybinds:
        displayKeybinds();
        break;

      case Section::scripts:
        displayScripts();
        break;
    }

    ImGui::EndChild();
  }

  ImGui::End();

  if (!stayOpen)
  {
    setOpen(false);
  }
}

void SettingsPanel::displayNav()
{
  // Always drawn, so the set of sections is legible without opening one. The child's border is what
  // separates it from the content pane.
  ImGui::BeginChild("SettingsNav", ImVec2(navWidth(), 0.0f), true);

  if (gc::menuRow(appearanceLabel, gc::SecIcon::image, 34.0f, m_section == Section::appearance))
  {
    m_section = Section::appearance;
  }

  if (gc::menuRow(viewportLabel, gc::SecIcon::pan, 34.0f, m_section == Section::viewport))
  {
    m_section = Section::viewport;
  }

  if (gc::menuRow(displayLabel, gc::SecIcon::play, 34.0f, m_section == Section::display))
  {
    m_section = Section::display;
  }

  if (gc::menuRow(soundLabel, gc::SecIcon::speaker, 34.0f, m_section == Section::sound))
  {
    m_section = Section::sound;
  }

  if (gc::menuRow(keybindsLabel, gc::SecIcon::block, 34.0f, m_section == Section::keybinds))
  {
    m_section = Section::keybinds;
  }

  if (gc::menuRow(scriptsLabel, gc::SecIcon::script, 34.0f, m_section == Section::scripts))
  {
    m_section = Section::scripts;
  }

  ImGui::EndChild();
}

void SettingsPanel::displayAppearance()
{
  gc::sectionLabel("Appearance");

  ImGui::TextColored(theme::t2, "Editor theme colors. Changes apply as you make them.");

  ImGui::Spacing();

  if (ImGui::Button("Reset to defaults"))
  {
    for (const auto& token : theme::tokens())
    {
      *token.value = *token.defaultValue;

      // Cleared rather than written back: an absent key means "whatever this build ships", so a reset
      // keeps following the defaults if they change instead of pinning today's values forever.
      m_settings->clear(themeKey(token.key));
    }

    theme::applyStyle();
  }

  // A pass per group rather than a header whenever the value changes from the previous row: the order
  // of tokens() is then a readability choice rather than something the layout depends on.
  for (const auto& group : theme::groups())
  {
    ImGui::Spacing();
    gc::sectionLabel(group);

    for (const auto& token : theme::tokens())
    {
      if (std::strcmp(token.group, group) != 0)
      {
        continue;
      }

      // Keyed by the settings key rather than the label: two groups can carry the same label, and
      // ImGui would treat both rows as one widget.
      ImGui::PushID(token.key);

      if (ImGui::ColorEdit4(token.label, &token.value->x, ImGuiColorEditFlags_AlphaBar))
      {
        m_settings->set(themeKey(token.key), std::vector{ token.value->x, token.value->y,
                                                          token.value->z, token.value->w });

        // The tokens feed the global ImGuiStyle as well as the custom widgets, so the style has to be
        // rebuilt for a change to reach the plain ImGui controls.
        theme::applyStyle();
      }

      ImGui::PopID();
    }
  }
}

void SettingsPanel::displayViewport()
{
  gc::sectionLabel("Viewport");

  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextColored(theme::t2, "Speed of the editor's free-fly camera - movement, mouse-look and "
                                 "scroll zoom together. Applies as you drag.");
  ImGui::PopTextWrapPos();

  ImGui::Spacing();

  float speed = editorCameraSettings::readSpeed(*m_settings);
  if (gc::accentSlider("Camera Speed", &speed, editorCameraSettings::minSpeed, editorCameraSettings::maxSpeed))
  {
    editorCameraSettings::writeSpeed(*m_settings, speed);
    m_renderer->getCamera()->setSpeed(speed);
  }

  ImGui::Spacing();

  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextColored(theme::t2, "How far the Editor Camera draws, in world units. Looking through a scene camera "
                                 "uses that camera's Far Plane.");
  ImGui::PopTextWrapPos();

  ImGui::Spacing();

  float viewDistance = editorCameraSettings::readViewDistance(*m_settings);
  if (gc::labeledDrag("View Distance", &viewDistance, 10.0f))
  {
    editorCameraSettings::writeViewDistance(*m_settings, viewDistance);
  }

  ImGui::Spacing();

  if (ImGui::Button("Reset to default"))
  {
    editorCameraSettings::writeSpeed(*m_settings, editorCameraSettings::defaultSpeed);
    m_renderer->getCamera()->setSpeed(editorCameraSettings::defaultSpeed);
    editorCameraSettings::writeViewDistance(*m_settings, editorCameraSettings::defaultViewDistance);
  }

  ImGui::Spacing();

  bool showGrid = editorViewportSettings::readShowGrid(*m_settings);
  if (gc::accentCheckbox("Show Grid", &showGrid))
  {
    editorViewportSettings::writeShowGrid(*m_settings, showGrid);
  }

  bool statsReadout = editorViewportSettings::readStatsReadout(*m_settings);
  if (gc::accentCheckbox("Stats readout", &statsReadout))
  {
    editorViewportSettings::writeStatsReadout(*m_settings, statsReadout);
  }

  bool previewEffects = editorViewportSettings::readPreviewEffects(*m_settings);
  if (gc::accentCheckbox("Preview effects", &previewEffects))
  {
    editorViewportSettings::writePreviewEffects(*m_settings, previewEffects);
  }

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  gc::sectionLabel("Gizmo");

  bool snapEnabled = editorGizmoSettings::readSnapEnabled(*m_settings);
  if (gc::accentCheckbox("Snap", &snapEnabled))
  {
    editorGizmoSettings::writeSnapEnabled(*m_settings, snapEnabled);
  }

  ImGui::Spacing();

  float translateStep = editorGizmoSettings::readTranslateStep(*m_settings);
  if (gc::accentSlider("Translate Step", &translateStep, editorGizmoSettings::minTranslateStep,
                       editorGizmoSettings::maxTranslateStep))
  {
    editorGizmoSettings::writeTranslateStep(*m_settings, translateStep);
  }

  float rotateStep = editorGizmoSettings::readRotateStepDegrees(*m_settings);
  if (gc::accentSlider("Rotate Step (degrees)", &rotateStep, editorGizmoSettings::minRotateStepDegrees,
                       editorGizmoSettings::maxRotateStepDegrees))
  {
    editorGizmoSettings::writeRotateStepDegrees(*m_settings, rotateStep);
  }

  float scaleStep = editorGizmoSettings::readScaleStep(*m_settings);
  if (gc::accentSlider("Scale Step", &scaleStep, editorGizmoSettings::minScaleStep,
                       editorGizmoSettings::maxScaleStep))
  {
    editorGizmoSettings::writeScaleStep(*m_settings, scaleStep);
  }

  ImGui::Spacing();

  if (ImGui::Button("Reset Gizmo to defaults"))
  {
    editorGizmoSettings::writeSnapEnabled(*m_settings, editorGizmoSettings::defaultSnapEnabled);
    editorGizmoSettings::writeTranslateStep(*m_settings, editorGizmoSettings::defaultTranslateStep);
    editorGizmoSettings::writeRotateStepDegrees(*m_settings, editorGizmoSettings::defaultRotateStepDegrees);
    editorGizmoSettings::writeScaleStep(*m_settings, editorGizmoSettings::defaultScaleStep);
  }
}

void SettingsPanel::displayScripts()
{
  gc::sectionLabel("Scripts");

  bool debug = editorScriptSettings::readDebug(*m_settings);
  if (gc::accentCheckbox("Debug scripts", &debug))
  {
    editorScriptSettings::writeDebug(*m_settings, debug);
  }

  ImGui::Spacing();

  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextColored(theme::t2, "Compiles scripts without optimization, which is easier to step through in a "
                                 "debugger. Stack traces name the file and line either way, though optimized code "
                                 "can leave out a small helper. Used from the next time the editor starts.");
  ImGui::PopTextWrapPos();

  ImGui::Spacing();

  const char* session = "set by the server";
  if (m_sessionDebugScripts)
  {
    session = *m_sessionDebugScripts ? "debug" : "optimized";
  }
  ImGui::Text("This session: %s", session);
}

void SettingsPanel::displayFramePacing()
{
  const auto rendering = m_renderer->getRenderingManager();

  m_framePacingDrawn = true;

  gc::sectionLabel("Frame pacing");

  ImGui::TextColored(theme::t2, "How fast the editor draws frames. Applies as you change it.");

  ImGui::Spacing();

  bool vsync = framePacingSettings::readVsync(*m_settings, framePacingSettings::editorKeys);
  if (gc::accentCheckbox("Vertical sync", &vsync))
  {
    framePacingSettings::writeVsync(*m_settings, framePacingSettings::editorKeys, vsync);
    rendering->setPresentMode(presentModeFor(vsync));
  }

  int maxFps = framePacingSettings::readMaxFps(*m_settings, framePacingSettings::editorKeys);
  if (maxFps != framePacingSettings::unlimited)
  {
    m_lastLimitedFps = maxFps;
  }

  bool unlimited = maxFps == framePacingSettings::unlimited;
  if (gc::accentCheckbox("Unlimited frame rate", &unlimited))
  {
    maxFps = unlimited ? framePacingSettings::unlimited
                       : (m_lastLimitedFps != 0 ? m_lastLimitedFps : defaultLimitedFps);
    framePacingSettings::writeMaxFps(*m_settings, framePacingSettings::editorKeys, maxFps);
    rendering->setFrameRateLimit(static_cast<double>(maxFps));
  }

  if (maxFps != framePacingSettings::unlimited)
  {
    // Reseeded while the field is idle so it never shows a value the store no longer holds.
    if (!m_maxFpsEditing)
    {
      m_maxFpsDraft = maxFps;
    }

    ImGui::SetNextItemWidth(textWidth("00000") + 2.0f * ImGui::GetStyle().FramePadding.x);
    ImGui::InputInt("Frame rate limit", &m_maxFpsDraft, 0, 0);
    m_maxFpsEditing = ImGui::IsItemActive();

    // Committed on deactivation only: applying per keystroke would clamp "50" to 10 on the way through "5".
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
      maxFps = framePacingSettings::clampMaxFps(m_maxFpsDraft);
      framePacingSettings::writeMaxFps(*m_settings, framePacingSettings::editorKeys, maxFps);
      rendering->setFrameRateLimit(static_cast<double>(maxFps));
      m_maxFpsDraft = maxFps;
    }

    ImGui::SameLine();
    ImGui::TextColored(theme::t2, "%d - %d fps, or 0 for unlimited", framePacingSettings::minMaxFps,
                       framePacingSettings::maxMaxFps);
  }
  else
  {
    m_maxFpsEditing = false;
  }

  ImGui::Spacing();

  const vke::PresentMode activeMode = rendering->getActivePresentMode();
  const double appliedLimit = rendering->getFrameRateLimit();

  ImGui::Text("Presenting with: %s", vke::toString(activeMode));
  if (appliedLimit > 0.0)
  {
    ImGui::Text("Frame rate limit: %.0f fps", appliedLimit);
  }
  else
  {
    ImGui::TextUnformatted("Frame rate limit: none");
  }

  const auto& supportedModes = rendering->getSupportedPresentModes();
  const auto offers = [&supportedModes](const vke::PresentMode mode)
  {
    return std::find(supportedModes.begin(), supportedModes.end(), mode) != supportedModes.end();
  };

  const auto notes = framePacingNotes(vsync, offers(vke::PresentMode::immediate), offers(vke::PresentMode::mailbox),
                                      maxFps);

  ImGui::PushTextWrapPos(0.0f);
  if (notes.vsyncOffUnavailable)
  {
    ImGui::TextColored(theme::t2, "This display does not offer vsync off, so frames still wait for the display.");
  }

  if (notes.capAboveRefreshIgnored)
  {
    ImGui::TextColored(theme::t2, "While vsync is on, a limit above the display's refresh rate has no effect.");
  }
  ImGui::PopTextWrapPos();

  ImGui::Spacing();

  if (ImGui::Button("Reset to defaults"))
  {
    framePacingSettings::writeVsync(*m_settings, framePacingSettings::editorKeys,
                                    framePacingSettings::defaultVsync);
    framePacingSettings::writeMaxFps(*m_settings, framePacingSettings::editorKeys,
                                     framePacingSettings::defaultMaxFps);
    rendering->setPresentMode(presentModeFor(framePacingSettings::defaultVsync));
    rendering->setFrameRateLimit(static_cast<double>(framePacingSettings::defaultMaxFps));
  }
}

void SettingsPanel::displayMotion() const
{
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  gc::sectionLabel("Motion");

  ImGui::TextColored(theme::t2, "How far behind the server moving objects are drawn. 0 shows updates as they arrive.");

  ImGui::Spacing();

  int delay = interpolationSettings::readDelayMs(*m_settings, interpolationSettings::editorDelayKey);
  if (ImGui::SliderInt("Interpolation delay", &delay, interpolationSettings::minDelayMs,
                       interpolationSettings::maxDelayMs, "%d ms", ImGuiSliderFlags_AlwaysClamp))
  {
    interpolationSettings::writeDelayMs(*m_settings, interpolationSettings::editorDelayKey, delay);
  }

  if (ImGui::Button("Reset delay"))
  {
    m_settings->clear(interpolationSettings::editorDelayKey);
  }
}

void SettingsPanel::displayRendering()
{
  const auto rendering = m_renderer->getRenderingManager();

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  gc::sectionLabel("Rendering");

  ImGui::TextColored(theme::t2, "How the editor draws the scene. Applies as you change it.");

  ImGui::Spacing();

  const bool supported = rendering->supportsRayTracing();
  const auto type = renderingSettings::supportedType(
    renderingSettings::load(*m_settings, renderingSettings::editorKey), supported);

  // The combo lists the renderingSettings::RenderingType values in order, ray tracing last so it can be left off.
  int selected = static_cast<int>(type);
  gc::rowLabel("Rendering type");
  if (ImGui::Combo("##renderingType", &selected,
                   supported ? "Deferred\0Forward\0Ray tracing\0" : "Deferred\0Forward\0"))
  {
    renderingSettings::save(*m_settings, renderingSettings::editorKey,
                            static_cast<renderingSettings::RenderingType>(selected));
  }

  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextColored(theme::t2, "Deferred stays fast with many lights. Forward smooths edges without anti-aliasing "
                                 "and uses less memory. Ray tracing adds reflections and refraction.");
  if (!supported)
  {
    ImGui::TextColored(theme::t2, "This device cannot ray trace.");
  }
  ImGui::PopTextWrapPos();
}

void SettingsPanel::displayModelsAndTextures()
{
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  gc::sectionLabel("Models and textures");

  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextColored(theme::t2, "Applies to the editor as you change it and to the client from its next start.");
  ImGui::PopTextWrapPos();

  ImGui::Spacing();

  auto values = renderQualitySettings::load(*m_settings);

  // Not short-circuited: every control has to draw each frame.
  bool changed = levelOfDetailControls(values);
  changed |= textureControls(values, m_canCompressTextures);

  ImGui::Spacing();

  if (ImGui::Button("Reset models and textures"))
  {
    values = {};
    changed = true;
  }

  if (changed)
  {
    renderQualitySettings::save(*m_settings, values);
    applyRenderQuality(*m_renderer, values);
  }
}

void SettingsPanel::displayPostProcessing()
{
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  gc::sectionLabel("Post processing");

  ImGui::TextColored(theme::t2, "Effects on the Scene View and Particle Preview. Applies as you change it.");

  ImGui::Spacing();

  auto values = postProcessingSettings::load(*m_settings, postProcessingSettings::editorKeys);

  // Not short-circuited: every control has to draw each frame.
  bool changed = antiAliasingControls(values);
  changed |= exposureControls(values);
  changed |= bloomControls(values);

  ImGui::Spacing();

  if (ImGui::Button("Reset post processing"))
  {
    values = {};
    changed = true;
  }

  if (changed)
  {
    postProcessingSettings::save(*m_settings, postProcessingSettings::editorKeys, values);
  }
}

void SettingsPanel::displaySound()
{
  gc::sectionLabel("Sound");

  ImGui::TextColored(theme::t2, "How loud scenes play in the editor. Applies as you drag.");

  ImGui::Spacing();

  auto volumes = audioSettings::load(*m_settings, audioSettings::editorKeys);
  const auto slider = [](const char* label, float& volume) {
    return gc::accentSlider(label, &volume, audioSettings::minVolume, audioSettings::maxVolume);
  };

  // Not short-circuited: every slider has to draw each frame.
  bool changed = slider("Master", volumes.master);
  changed |= slider("Music", volumes.music);
  changed |= slider("Effects", volumes.effects);
  changed |= slider("Ambience", volumes.ambience);
  changed |= slider("Voice", volumes.voice);

  ImGui::Spacing();

  if (ImGui::Button("Reset sound"))
  {
    volumes = {};
    changed = true;
  }

  if (changed)
  {
    audioSettings::save(*m_settings, audioSettings::editorKeys, volumes);
  }
}

void SettingsPanel::displayKeybinds()
{
  m_captureFrame.drawn();

  gc::sectionLabel("Keybinds");

  ImGui::TextColored(theme::t2, "Click Rebind, then press the new key combination.");

  ImGui::Spacing();

  if (ImGui::Button("Reset all to defaults"))
  {
    m_rebindFlow.resetAll();
  }

  ImGui::Spacing();

  constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH;
  if (ImGui::BeginTable("KeybindTable", 3, flags))
  {
    ImGui::TableSetupColumn("Action");
    ImGui::TableSetupColumn("Binding", ImGuiTableColumnFlags_WidthFixed, bindingColumnWidth());
    ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed, actionsColumnWidth());
    ImGui::TableHeadersRow();

    const auto scrollTarget = m_rebindFlow.takeScrollTarget();

    for (const auto& info : editorActions())
    {
      ImGui::PushID(info.id);
      ImGui::TableNextRow();

      if (scrollTarget == info.action)
      {
        ImGui::SetScrollHereY();
      }

      ImGui::TableSetColumnIndex(0);
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(info.label);

      ImGui::TableSetColumnIndex(1);
      ImGui::AlignTextToFramePadding();
      const bool capturingThis = m_rebindFlow.capturingAction() == info.action;
      if (capturingThis)
      {
        ImGui::TextColored(theme::accent, "%s", capturePrompt);
      }
      else if (const auto chord = m_keybindTable->binding(info.action))
      {
        ImGui::TextUnformatted(formatChord(*chord).c_str());
      }
      else
      {
        ImGui::TextColored(theme::t3, "Unbound");
      }

      ImGui::TableSetColumnIndex(2);
      if (ImGui::Button(capturingThis ? cancelLabel : rebindLabel))
      {
        if (capturingThis)
        {
          m_rebindFlow.cancelCapture();
        }
        else
        {
          m_rebindFlow.beginCapture(info.action);
          armCaptureFor(info.action);
        }
      }

      ImGui::SameLine();
      ImGui::BeginDisabled(!m_keybindTable->binding(info.action));
      if (ImGui::Button(unbindLabel))
      {
        m_rebindFlow.unbind(info.action);
      }
      ImGui::EndDisabled();

      ImGui::SameLine();
      if (ImGui::Button(resetLabel))
      {
        m_rebindFlow.reset(info.action);
      }

      ImGui::PopID();
    }

    ImGui::EndTable();
  }

  displayKeybindConflictModal();

  // Still this frame, before the next key event can reach a capture the buttons above just ended.
  syncCapture(true);
}

void SettingsPanel::syncCapture(const bool visible)
{
  if (m_rebindFlow.reconcileCapture(m_keybindDispatcher->isCapturing(), visible))
  {
    m_keybindDispatcher->cancelCapture();
  }
}

void SettingsPanel::armCaptureFor(const EditorAction action)
{
  m_keybindDispatcher->beginCapture([this, action](const KeyChord& chord) {
    m_rebindFlow.captureChord(action, chord);
  });
}

void SettingsPanel::displayKeybindConflictModal()
{
  const auto& conflict = m_rebindFlow.conflict();
  if (!conflict.has_value())
  {
    return;
  }

  constexpr const char* popupName = "Keybind Conflict";

  // Captured before any button below can clear the conflict, so the second button's visibility check never
  // reads through a cleared optional.
  const bool offerChooseAnother = conflict->offerChooseAnother;

  openModalWhenClear(popupName);

  if (ImGui::BeginPopupModal(popupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
  {
    ImGui::Text("%s is already bound to", formatChord(conflict->requested).c_str());
    ImGui::SameLine();
    ImGui::TextColored(theme::accent, "%s", actionInfo(conflict->heldBy).label);
    ImGui::TextColored(theme::t3, "Choose a different key, or go there to change it first.");

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    // No reassign option: displacing the holder would leave a previously working action silently
    // unbound, and the person who caused it is the least likely to notice.
    if (ImGui::Button("Go to binding", ImVec2(150, 0)))
    {
      m_rebindFlow.goToBinding();
      ImGui::CloseCurrentPopup();
    }

    ImGui::SameLine();

    if (offerChooseAnother)
    {
      if (ImGui::Button("Choose another key", ImVec2(150, 0)))
      {
        ImGui::CloseCurrentPopup();
        if (const auto action = m_rebindFlow.chooseAnotherKey())
        {
          armCaptureFor(*action);
        }
      }
    }
    else if (ImGui::Button("Close", ImVec2(150, 0)))
    {
      m_rebindFlow.closeConflict();
      ImGui::CloseCurrentPopup();
    }

    ImGui::EndPopup();
  }
}
