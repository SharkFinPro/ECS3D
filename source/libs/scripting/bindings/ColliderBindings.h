#ifndef COLLIDERBINDINGS_H
#define COLLIDERBINDINGS_H

#include <cstdint>

// Collider script bindings: a shape-agnostic query (getShape) plus per-shape accessors, so a script can
// branch on shape without knowing every concrete type up front, and a new shape (convex mesh) can
// append its own group of fn ptrs at the end without reshaping what's here. Mirrors the
// ModelRendererBindings pattern: a C-ABI struct of function pointers, resolved against the server's
// current ObjectManager via BindingContext.
//
// getShape returns a small integer shared with the managed ColliderShape enum: 0 = none (no collider, or an
// unresolved uuid), 1 = box, 2 = sphere, 3 = capsule, 4 = convex mesh, 5 = terrain, 6 = cylinder, 7 = static mesh.
// The common get* accessors (isTrigger/layer/mask/bounciness) return a neutral default when the object has no
// collider - the same convention as ModelRendererBindings::getShouldRender.
//
// The box-only, sphere-only, capsule-only, cylinder-only, convex-mesh-only and static-mesh-only accessors fail safely when the collider is the other shape (or missing):
// a getter returns false and leaves its out params untouched, a setter returns false and changes nothing.
// A setter that returns true but whose underlying component setter can silently ignore its input (a
// non-finite offset/size/radius, a layer clamped to a value already in effect) only calls
// BindingContext::recordComponentEdit when the stored value actually changed - checked before/after
// through the same getter, not by re-deriving the ignore rule here (Collider isn't covered by the
// per-tick state delta, like ModelRenderer, so a real change still has to replicate).
struct ColliderBindings
{
  int(*getShape)(const char* uuid);

  bool(*getIsTrigger)(const char* uuid);
  bool(*setIsTrigger)(const char* uuid, bool isTrigger);

  uint32_t(*getLayer)(const char* uuid);
  bool(*setLayer)(const char* uuid, uint32_t layer);

  uint32_t(*getMask)(const char* uuid);
  bool(*setMask)(const char* uuid, uint32_t mask);

  float(*getBounciness)(const char* uuid);
  bool(*setBounciness)(const char* uuid, float bounciness);

  bool(*getBoxOffset)(const char* uuid, float* x, float* y, float* z);
  bool(*setBoxOffset)(const char* uuid, float x, float y, float z);
  bool(*getBoxSize)(const char* uuid, float* x, float* y, float* z);
  bool(*setBoxSize)(const char* uuid, float x, float y, float z);

  bool(*getSphereOffset)(const char* uuid, float* x, float* y, float* z);
  bool(*setSphereOffset)(const char* uuid, float x, float y, float z);
  bool(*getSphereRadius)(const char* uuid, float* radius);
  bool(*setSphereRadius)(const char* uuid, float radius);

  bool(*has)(const char* uuid);

  bool(*getCapsuleOffset)(const char* uuid, float* x, float* y, float* z);
  bool(*setCapsuleOffset)(const char* uuid, float x, float y, float z);
  bool(*getCapsuleRadius)(const char* uuid, float* radius);
  bool(*setCapsuleRadius)(const char* uuid, float radius);
  bool(*getCapsuleHeight)(const char* uuid, float* height);
  bool(*setCapsuleHeight)(const char* uuid, float height);

  bool(*getConvexMeshOffset)(const char* uuid, float* x, float* y, float* z);
  bool(*setConvexMeshOffset)(const char* uuid, float x, float y, float z);
  bool(*getConvexMeshVertexCount)(const char* uuid, uint32_t* count);

  bool(*getCylinderOffset)(const char* uuid, float* x, float* y, float* z);
  bool(*setCylinderOffset)(const char* uuid, float x, float y, float z);
  bool(*getCylinderRadius)(const char* uuid, float* radius);
  bool(*setCylinderRadius)(const char* uuid, float radius);
  bool(*getCylinderHeight)(const char* uuid, float* height);
  bool(*setCylinderHeight)(const char* uuid, float height);

  const char*(*getMaterial)(const char* uuid);
  bool(*setMaterial)(const char* uuid, const char* materialUUID);
  bool(*getStaticMeshOffset)(const char* uuid, float* x, float* y, float* z);
  bool(*setStaticMeshOffset)(const char* uuid, float x, float y, float z);
  bool(*getStaticMeshVertexCount)(const char* uuid, uint32_t* count);
};

class ColliderBindingsProvider {
public:
  [[nodiscard]] static ColliderBindings getBindings();

private:
  // find() resolves a uuid against the server's ObjectManager via BindingContext (set by ScriptSystem).
  static int bindGetShape(const char* uuid);

  static bool bindGetIsTrigger(const char* uuid);
  static bool bindSetIsTrigger(const char* uuid, bool isTrigger);

  static uint32_t bindGetLayer(const char* uuid);
  static bool bindSetLayer(const char* uuid, uint32_t layer);

  static uint32_t bindGetMask(const char* uuid);
  static bool bindSetMask(const char* uuid, uint32_t mask);

  // A terrain has no bounciness, so setting one there is refused.
  static float bindGetBounciness(const char* uuid);
  static bool bindSetBounciness(const char* uuid, float bounciness);

  // The physics material's asset uuid, empty for none; the string lives until the next call on this thread. Setting
  // takes a registered physics material or an empty string to clear, and is refused on a terrain.
  static const char* bindGetMaterial(const char* uuid);
  static bool bindSetMaterial(const char* uuid, const char* materialUUID);

  // Box-only: false (out params untouched / component unchanged) when the collider is missing or is a
  // different shape.
  static bool bindGetBoxOffset(const char* uuid, float* x, float* y, float* z);
  static bool bindSetBoxOffset(const char* uuid, float x, float y, float z);
  static bool bindGetBoxSize(const char* uuid, float* x, float* y, float* z);
  static bool bindSetBoxSize(const char* uuid, float x, float y, float z);

  // Sphere-only: same fail-safe rule as the box accessors above.
  static bool bindGetSphereOffset(const char* uuid, float* x, float* y, float* z);
  static bool bindSetSphereOffset(const char* uuid, float x, float y, float z);
  static bool bindGetSphereRadius(const char* uuid, float* radius);
  static bool bindSetSphereRadius(const char* uuid, float radius);

  // Capsule-only: same fail-safe rule as the box accessors above. Radius and height are the local values.
  static bool bindGetCapsuleOffset(const char* uuid, float* x, float* y, float* z);
  static bool bindSetCapsuleOffset(const char* uuid, float x, float y, float z);
  static bool bindGetCapsuleRadius(const char* uuid, float* radius);
  static bool bindSetCapsuleRadius(const char* uuid, float radius);
  static bool bindGetCapsuleHeight(const char* uuid, float* height);
  static bool bindSetCapsuleHeight(const char* uuid, float height);

  // Convex-mesh-only: same fail-safe rule as the box accessors. The hull is built from a model in the
  // editor, so scripts get its vertex count and the offset, nothing more.
  static bool bindGetConvexMeshOffset(const char* uuid, float* x, float* y, float* z);
  static bool bindSetConvexMeshOffset(const char* uuid, float x, float y, float z);
  static bool bindGetConvexMeshVertexCount(const char* uuid, uint32_t* count);

  // Cylinder-only: same fail-safe rule as the box accessors. Radius and height are the local values, and the
  // height runs the full length from cap to cap.
  static bool bindGetCylinderOffset(const char* uuid, float* x, float* y, float* z);
  static bool bindSetCylinderOffset(const char* uuid, float x, float y, float z);
  static bool bindGetCylinderRadius(const char* uuid, float* radius);
  static bool bindSetCylinderRadius(const char* uuid, float radius);
  static bool bindGetCylinderHeight(const char* uuid, float* height);
  static bool bindSetCylinderHeight(const char* uuid, float height);

  // Static-mesh-only: what the convex mesh has, under the same fail-safe rule. The vertex count is 0 without a mesh.
  static bool bindGetStaticMeshOffset(const char* uuid, float* x, float* y, float* z);
  static bool bindSetStaticMeshOffset(const char* uuid, float x, float y, float z);
  static bool bindGetStaticMeshVertexCount(const char* uuid, uint32_t* count);

  // Whether the object identified by uuid currently has a Collider of any shape (backs World.tryGetCollider).
  static bool bindHas(const char* uuid);
};



#endif //COLLIDERBINDINGS_H
