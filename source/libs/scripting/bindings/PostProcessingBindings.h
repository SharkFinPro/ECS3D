#ifndef POSTPROCESSINGBINDINGS_H
#define POSTPROCESSINGBINDINGS_H

#include <cstdint>

// PostProcessing script bindings, with AudioSourceBindings' rules for a missing component and for replication.
// Every setter goes through PostProcessing::setEffects, which clamps and refuses. toneMap crosses as the number
// of a postProcessing::ToneMap, and one that names none is ignored.
//
// Add new fields at the end: the managed PostProcessingBindings struct must keep the same order.
struct PostProcessingBindings
{
  bool(*getIsVolume)(const char* uuid);
  void(*setIsVolume)(const char* uuid, bool isVolume);
  void(*getVolumeSize)(const char* uuid, float* x, float* y, float* z);
  void(*setVolumeSize)(const char* uuid, float x, float y, float z);
  float(*getBlendDistance)(const char* uuid);
  void(*setBlendDistance)(const char* uuid, float blendDistance);
  std::int32_t(*getPriority)(const char* uuid);
  void(*setPriority)(const char* uuid, std::int32_t priority);
  int(*getToneMap)(const char* uuid);
  void(*setToneMap)(const char* uuid, int toneMap);
  bool(*getAutoExposure)(const char* uuid);
  void(*setAutoExposure)(const char* uuid, bool autoExposure);
  float(*getExposureEv)(const char* uuid);
  void(*setExposureEv)(const char* uuid, float exposureEv);
  bool(*getBloom)(const char* uuid);
  void(*setBloom)(const char* uuid, bool bloom);
  float(*getBloomIntensity)(const char* uuid);
  void(*setBloomIntensity)(const char* uuid, float bloomIntensity);
  float(*getBloomThreshold)(const char* uuid);
  void(*setBloomThreshold)(const char* uuid, float bloomThreshold);
  bool(*has)(const char* uuid);
};

class PostProcessingBindingsProvider {
public:
  [[nodiscard]] static PostProcessingBindings getBindings();
};

#endif //POSTPROCESSINGBINDINGS_H
