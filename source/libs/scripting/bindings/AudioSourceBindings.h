#ifndef AUDIOSOURCEBINDINGS_H
#define AUDIOSOURCEBINDINGS_H

#include <cstdint>

// AudioSource script bindings, with ParticleEmitterBindings' rules: a missing source reads as false, 0 or "" and
// ignores writes, every setter goes through the component's own setter, and a set is replicated through
// BindingContext::recordComponentEdit only when it changed the component.
//
// getClipUUID returns a pointer into a thread-local buffer, valid until the next AudioSourceBindings call on the
// same thread. setClipUUID takes an AssetType::Audio uuid, or an empty string or nil uuid to clear the clip, and
// returns false without changing anything otherwise. A group is passed as AudioGroup's byte value.
//
// Add new fields at the end: the managed AudioSourceBindings struct must keep the same order.
struct AudioSourceBindings
{
  const char*(*getClipUUID)(const char* uuid);
  bool(*setClipUUID)(const char* uuid, const char* clipUUID);
  uint8_t(*getGroup)(const char* uuid);
  void(*setGroup)(const char* uuid, uint8_t group);
  bool(*getLoop)(const char* uuid);
  void(*setLoop)(const char* uuid, bool loop);
  float(*getVolume)(const char* uuid);
  void(*setVolume)(const char* uuid, float volume);
  float(*getPitch)(const char* uuid);
  void(*setPitch)(const char* uuid, float pitch);
  bool(*getSpatial)(const char* uuid);
  void(*setSpatial)(const char* uuid, bool spatial);
  float(*getMinDistance)(const char* uuid);
  void(*setMinDistance)(const char* uuid, float minDistance);
  float(*getMaxDistance)(const char* uuid);
  void(*setMaxDistance)(const char* uuid, float maxDistance);
  bool(*getPlayOnStart)(const char* uuid);
  void(*setPlayOnStart)(const char* uuid, bool playOnStart);
  bool(*getPlaying)(const char* uuid);
  void(*setPlaying)(const char* uuid, bool playing);
  void(*restart)(const char* uuid);
  uint32_t(*getRestartSequence)(const char* uuid);
  bool(*has)(const char* uuid);
};

class AudioSourceBindingsProvider {
public:
  [[nodiscard]] static AudioSourceBindings getBindings();
};

#endif //AUDIOSOURCEBINDINGS_H
