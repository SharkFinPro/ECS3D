#ifndef ANIMATORBINDINGS_H
#define ANIMATORBINDINGS_H

// Animator script bindings. Every call but has starts a component that has not started, at the server's tick, and an
// edit is recorded whenever the state changes. A NaN start phase means none was given.
//
// Add new fields at the end: the managed AnimatorBindings struct must keep the same order.
struct AnimatorBindings
{
  bool(*play)(const char* uuid, const char* clipName, float blendSeconds, float startPhase);
  bool(*playClip)(const char* uuid, const char* clipUuid, float blendSeconds, float startPhase);
  void(*stop)(const char* uuid, float blendSeconds);
  void(*setSpeed)(const char* uuid, float speed);
  float(*getSpeed)(const char* uuid);
  void(*setPhase)(const char* uuid, float phase, float seconds);
  float(*getPhase)(const char* uuid);
  const char*(*getClipName)(const char* uuid);
  bool(*isFinished)(const char* uuid);
  bool(*has)(const char* uuid);
  void(*setLoop)(const char* uuid, bool loop);
  bool(*getLoop)(const char* uuid);
};

class AnimatorBindingsProvider {
public:
  [[nodiscard]] static AnimatorBindings getBindings();
};

#endif //ANIMATORBINDINGS_H
