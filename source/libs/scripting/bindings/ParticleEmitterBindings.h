#ifndef PARTICLEEMITTERBINDINGS_H
#define PARTICLEEMITTERBINDINGS_H

#include <cstdint>

// ParticleEmitter script bindings: read/change which effect an object plays and how (playing, play on start,
// speed, destroy when finished), and restart it. Same pattern as LightRendererBindings: a C-ABI struct of
// function pointers resolved against the server's ObjectManager via BindingContext.
//
// getEffectUUID returns a pointer into a thread-local buffer owned by the native side (empty string for no
// effect), valid until the next ParticleEmitterBindings call on the same thread; the managed caller marshals it
// immediately. setEffectUUID takes an effect uuid, or an empty string to clear it, and returns false without
// changing anything unless it clears the effect or names an AssetType::ParticleEffect record in the injected
// AssetRegistry.
//
// Every setter goes through the component's own setter, so its rules still apply (speed is clamped, a non-finite
// speed is ignored). A set is replicated only when it changed the component (a set to the value already there
// records nothing); restart always changes the restart sequence, so it always records. ParticleEmitter is not
// covered by the per-tick state delta, so each recorded edit rides BindingContext::recordComponentEdit.
//
// Add new fields at the end: the managed ParticleEmitterBindings struct must keep the same order.
struct ParticleEmitterBindings
{
  const char*(*getEffectUUID)(const char* uuid);
  bool(*setEffectUUID)(const char* uuid, const char* effectUUID);
  bool(*getPlaying)(const char* uuid);
  void(*setPlaying)(const char* uuid, bool playing);
  void(*restart)(const char* uuid);
  uint32_t(*getRestartSequence)(const char* uuid);
  float(*getSpeed)(const char* uuid);
  void(*setSpeed)(const char* uuid, float speed);
  bool(*getPlayOnStart)(const char* uuid);
  void(*setPlayOnStart)(const char* uuid, bool playOnStart);
  bool(*getDestroyWhenFinished)(const char* uuid);
  void(*setDestroyWhenFinished)(const char* uuid, bool destroyWhenFinished);
  bool(*has)(const char* uuid);
  bool(*getHiddenFromOwnCamera)(const char* uuid);
  void(*setHiddenFromOwnCamera)(const char* uuid, bool hidden);
  uint64_t(*getVisibleToPlayers)(const char* uuid);
  void(*setVisibleToPlayers)(const char* uuid, uint64_t players);
};

class ParticleEmitterBindingsProvider {
public:
  [[nodiscard]] static ParticleEmitterBindings getBindings();

private:
  static const char* bindGetEffectUUID(const char* uuid);
  static bool bindSetEffectUUID(const char* uuid, const char* effectUUID);
  static bool bindGetPlaying(const char* uuid);
  static void bindSetPlaying(const char* uuid, bool playing);
  static void bindRestart(const char* uuid);
  static uint32_t bindGetRestartSequence(const char* uuid);
  static float bindGetSpeed(const char* uuid);
  static void bindSetSpeed(const char* uuid, float speed);
  static bool bindGetPlayOnStart(const char* uuid);
  static void bindSetPlayOnStart(const char* uuid, bool playOnStart);
  static bool bindGetDestroyWhenFinished(const char* uuid);
  static void bindSetDestroyWhenFinished(const char* uuid, bool destroyWhenFinished);

  // Whether the object identified by uuid currently has a ParticleEmitter (backs World.tryGetParticleEmitter).
  static bool bindHas(const char* uuid);

  static bool bindGetHiddenFromOwnCamera(const char* uuid);
  static void bindSetHiddenFromOwnCamera(const char* uuid, bool hidden);
  static uint64_t bindGetVisibleToPlayers(const char* uuid);
  static void bindSetVisibleToPlayers(const char* uuid, uint64_t players);
};

#endif //PARTICLEEMITTERBINDINGS_H
