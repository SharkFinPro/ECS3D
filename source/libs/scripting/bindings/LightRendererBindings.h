#ifndef LIGHTRENDERERBINDINGS_H
#define LIGHTRENDERERBINDINGS_H

// LightRenderer script bindings: read/change how an object lights the scene (color, the three light
// strengths, whether it is a spot light, its spot direction/cone angle, its type (0 point, 1 spot, 2
// directional), range, shadow distance, whether it casts shadows and how soft their edges are).
// Setting the spot flag false demotes a spot light to a point light and leaves a point or directional light
// alone; a type outside 0..2 is ignored. Mirrors the
// TransformBindings/ModelRendererBindings pattern: a C-ABI struct of function pointers, resolved against
// the server's current ObjectManager via BindingContext.
//
// vec3 getters use float* out-params the same way TransformBindings::getPosition does; vec3 setters take
// three floats the same way TransformBindings::setScale does.
//
// Every setter goes through the component's own setter, so its rules still apply here: a non-finite
// color/strength/direction is ignored, and coneAngle is clamped to [minConeAngleDegrees,
// maxConeAngleDegrees], and range, shadow distance and shadow softness take the component's clamps. A set is only
// replicated when it actually changed the component's value (read back through the matching getter) - a
// rejected non-finite input and a set to the value already there both leave nothing to replicate, so
// neither records an edit on BindingContext (LightRenderer isn't covered by the per-tick state delta,
// unlike Transform, so replication is opt-in per edit).
struct LightRendererBindings
{
  bool(*getIsSpotLight)(const char* uuid);
  void(*getColor)(const char* uuid, float* r, float* g, float* b);
  float(*getAmbient)(const char* uuid);
  float(*getDiffuse)(const char* uuid);
  float(*getSpecular)(const char* uuid);
  void(*getDirection)(const char* uuid, float* x, float* y, float* z);
  float(*getConeAngle)(const char* uuid);
  void(*setSpotLight)(const char* uuid, bool isSpotLight);
  void(*setColor)(const char* uuid, float r, float g, float b);
  void(*setAmbient)(const char* uuid, float ambient);
  void(*setDiffuse)(const char* uuid, float diffuse);
  void(*setSpecular)(const char* uuid, float specular);
  void(*setDirection)(const char* uuid, float x, float y, float z);
  void(*setConeAngle)(const char* uuid, float coneAngle);
  bool(*has)(const char* uuid);
  int(*getLightType)(const char* uuid);
  void(*setLightType)(const char* uuid, int type);
  float(*getRange)(const char* uuid);
  void(*setRange)(const char* uuid, float range);
  float(*getShadowDistance)(const char* uuid);
  void(*setShadowDistance)(const char* uuid, float distance);
  bool(*getCastsShadows)(const char* uuid);
  void(*setCastsShadows)(const char* uuid, bool castsShadows);
  float(*getShadowSoftness)(const char* uuid);
  void(*setShadowSoftness)(const char* uuid, float softness);
};

class LightRendererBindingsProvider {
public:
  [[nodiscard]] static LightRendererBindings getBindings();

private:
  // find() resolves a uuid against the server's ObjectManager via BindingContext (set by ScriptSystem).
  static bool bindGetIsSpotLight(const char* uuid);
  static void bindGetColor(const char* uuid, float* r, float* g, float* b);
  static float bindGetAmbient(const char* uuid);
  static float bindGetDiffuse(const char* uuid);
  static float bindGetSpecular(const char* uuid);
  static void bindGetDirection(const char* uuid, float* x, float* y, float* z);
  static float bindGetConeAngle(const char* uuid);
  static int bindGetLightType(const char* uuid);
  static float bindGetRange(const char* uuid);
  static float bindGetShadowDistance(const char* uuid);
  static bool bindGetCastsShadows(const char* uuid);
  static float bindGetShadowSoftness(const char* uuid);

  // Each setter defers its validation to the component's own setter (non-finite input, cone angle
  // clamping) and records the edit on BindingContext for replication when the component was found.
  static void bindSetSpotLight(const char* uuid, bool isSpotLight);
  static void bindSetColor(const char* uuid, float r, float g, float b);
  static void bindSetAmbient(const char* uuid, float ambient);
  static void bindSetDiffuse(const char* uuid, float diffuse);
  static void bindSetSpecular(const char* uuid, float specular);
  static void bindSetDirection(const char* uuid, float x, float y, float z);
  static void bindSetConeAngle(const char* uuid, float coneAngle);
  static void bindSetLightType(const char* uuid, int type);
  static void bindSetRange(const char* uuid, float range);
  static void bindSetShadowDistance(const char* uuid, float distance);
  static void bindSetCastsShadows(const char* uuid, bool castsShadows);
  static void bindSetShadowSoftness(const char* uuid, float softness);

  // Whether the object identified by uuid currently has a LightRenderer (backs World.tryGetLightRenderer).
  static bool bindHas(const char* uuid);
};



#endif //LIGHTRENDERERBINDINGS_H
