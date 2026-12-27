#ifndef ENVIRONMENTBINDINGS_H
#define ENVIRONMENTBINDINGS_H

struct FogSettings;
struct SkySettings;

// Environment script bindings, with AudioSourceBindings' rules for a missing component and for replication.
//
// Add new fields at the end: the managed EnvironmentBindings struct must keep the same order.
struct EnvironmentBindings
{
  bool(*getSky)(const char* uuid, SkySettings* sky);
  void(*setSky)(const char* uuid, const SkySettings* sky);
  bool(*has)(const char* uuid);
  bool(*getFog)(const char* uuid, FogSettings* fog);
  void(*setFog)(const char* uuid, const FogSettings* fog);
};

class EnvironmentBindingsProvider {
public:
  [[nodiscard]] static EnvironmentBindings getBindings();
};

#endif //ENVIRONMENTBINDINGS_H
