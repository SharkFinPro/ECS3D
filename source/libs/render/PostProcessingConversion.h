#ifndef POSTPROCESSINGCONVERSION_H
#define POSTPROCESSINGCONVERSION_H

#include <PostProcessingSettings.h>
#include <VulkanEngine/components/renderingManager/PostProcess.h>

// Included only by the apps: ECS3DRender itself does not depend on ECS3DSettings.
[[nodiscard]] inline vke::PostProcessSettings toPostProcessSettings(const postProcessingSettings::PostProcessing& values)
{
  const auto clamped = postProcessingSettings::clamp(values);

  vke::PostProcessSettings settings;

  switch (clamped.toneMap)
  {
    case postProcessingSettings::ToneMap::clamp:
      settings.tonemap = vke::TonemapOperator::clamp;
      break;

    case postProcessingSettings::ToneMap::reinhard:
      settings.tonemap = vke::TonemapOperator::reinhard;
      break;

    case postProcessingSettings::ToneMap::acesFitted:
      settings.tonemap = vke::TonemapOperator::acesFitted;
      break;

    case postProcessingSettings::ToneMap::khronosPbrNeutral:
      settings.tonemap = vke::TonemapOperator::khronosPbrNeutral;
      break;
  }

  settings.exposure.mode = clamped.autoExposure ? vke::ExposureMode::automatic : vke::ExposureMode::manual;
  settings.exposure.exposureEv = clamped.exposureEv;

  settings.bloom.enabled = clamped.bloom;
  settings.bloom.intensity = clamped.bloomIntensity;
  settings.bloom.threshold = clamped.bloomThreshold;

  settings.taa.enabled = clamped.taa;
  settings.taa.currentWeight = clamped.taaCurrentWeight;

  return settings;
}

#endif  // POSTPROCESSINGCONVERSION_H
