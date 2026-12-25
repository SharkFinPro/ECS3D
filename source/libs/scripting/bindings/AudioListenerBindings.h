#ifndef AUDIOLISTENERBINDINGS_H
#define AUDIOLISTENERBINDINGS_H

// AudioListener script bindings, with AudioSourceBindings' rules for a missing component and for replication.
//
// Add new fields at the end: the managed AudioListenerBindings struct must keep the same order.
struct AudioListenerBindings
{
  bool(*getActive)(const char* uuid);
  void(*setActive)(const char* uuid, bool active);
  bool(*has)(const char* uuid);
};

class AudioListenerBindingsProvider {
public:
  [[nodiscard]] static AudioListenerBindings getBindings();
};

#endif //AUDIOLISTENERBINDINGS_H
