#ifndef RENDERSYSTEM_H
#define RENDERSYSTEM_H

#include "AnimationPose.h"
#include "CameraCut.h"
#include "EntryChanges.h"
#include "LiveObjectTracker.h"
#include "ParticleBridge.h"
#include "PlayerViews.h"
#include "RenderLimits.h"
#include "RenderSceneCache.h"
#include "RetainedSubmissions.h"
#include "ScenePreviewOverlay.h"
#include "SubmissionBatch.h"
#include "TerrainShadowVotes.h"
#include "TerrainSideVotes.h"
#include <VulkanEngine/components/renderingManager/ViewMask.h>
#include <VulkanEngine/components/renderingManager/renderer3D/ObjectBatch.h>
#include <VulkanEngine/components/renderingManager/renderer3D/ObjectSubmission.h>
#include <glm/mat4x4.hpp>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <uuid.h>

namespace vke {
  class DirectionalLight;
  class PointLight;
  class Renderer3D;
  class RenderObject;
  class RiggedObject;
  class SpotLight;
  class View;
  class VolumeSurface;
  class VulkanEngine;
}

namespace terrain {
  class TerrainStore;
}

class ObjectManager;
class GpuAssetCache;

// A batched submission takes a share of its render object.
struct ToBatchedSubmission {
  [[nodiscard]] vke::BatchedSubmission operator()(const vke::ObjectSubmission& submission) const;
};

class RenderSystem {
public:
  // The store whose terrain palettes the terrain surfaces are drawn with; without one every terrain uses the
  // engine's default flat colors.
  void setTerrainStore(std::shared_ptr<const terrain::TerrainStore> terrainStore);

  // The view whose camera pose and projection updateCamera drives. Without one those calls leave the pose alone.
  void setView(std::shared_ptr<vke::View> view);

  // Which scene of which project load the view shows; the app sets it before the camera calls below, which reset
  // the view's motion history when it or the driving camera changes.
  void setShownScene(const uuids::uuid& projectLoad, const uuids::uuid& scene);

  // What the particle emitters need besides the objects themselves; the app sets it before each variableUpdate.
  void setParticleFrame(const ParticleFrameContext& context);

  // The time rigged models are posed at; the app sets it before each variableUpdate.
  void setAnimationFrame(const AnimationFrame& frame);

  // One object's rig to show in another clip while stopped, from the next variableUpdate. Nothing: none.
  void setAnimationPreview(const std::optional<AnimatorPreviewPose>& preview);

  // Caps what the scene asks for, from the next variableUpdate. The isolated particle preview is not capped.
  void setLimits(const RenderLimits& limits);

  [[nodiscard]] std::optional<ParticlePreviewStatus> particlePreviewStatus(const uuids::uuid& emitter) const;

  // What a scene script preview changed, drawn in place of the replicated components. The editor fills it.
  [[nodiscard]] ScenePreviewOverlay& scenePreview();

  // The views every scene submission (models, outlines, terrain, particles, light gizmos, lights) is drawn in. The
  // default is every view; the editor masks its preview views out so the scene does not show or light there.
  void setSceneViewMask(vke::ViewMask mask);
  [[nodiscard]] vke::ViewMask sceneViewMask() const;

  // Whose view this is, which decides what PlayerVisibility hides. Without one (the editor) everything is drawn.
  void setViewer(const std::optional<PlayerViewer<vke::ViewMask>>& viewer);

  // Plays one instance of the effect at the origin, drawn only in the views viewMask includes, with no scene needed.
  // A nullopt effect releases the instance. Call it each frame before render().
  void drawIsolatedParticleEffect(GpuAssetCache& assetCache, const std::optional<uuids::uuid>& effect,
                                  const ParticlePreviewOverride& preview, vke::ViewMask viewMask);

  [[nodiscard]] std::optional<ParticlePreviewStatus> isolatedParticleStatus() const;

  // Every object in highlightUUIDs (the editor's selected objects) is outlined. The client passes none.
  void variableUpdate(const ObjectManager& objectManager, GpuAssetCache& assetCache,
                      std::span<const uuids::uuid> highlightUUIDs = {});

  // Editor-only: draws a camera-facing, constant-screen-size sprite at every light. Call it each frame after
  // the camera update (updateCamera/useFreeFlyCamera) so the sprites face this frame's view. The client never
  // calls it, so it never shows them. Every light in highlightUUIDs is outlined in the selection color, as a
  // selected model is. A pick of a sprite reports the light's uuid through requestPick. In free-fly the view is
  // the camera's pose before this frame's render() moves it, so sprites trail a moving camera by one frame (the
  // viewport transform gizmo behaves the same).
  void drawLightGizmos(const ObjectManager& objectManager, GpuAssetCache& assetCache,
                       std::span<const uuids::uuid> highlightUUIDs = {});

  // Drives the vke camera from a component Camera. Finds the active Camera object, builds a
  // view matrix from its Transform pose, disables the built-in free-fly camera, and pushes the pose into
  // the renderer. Falls back to (re-enabling) the free-fly camera when no active camera exists. The
  // client calls this each frame; the editor calls it only while its viewport is looking through a scene
  // camera, and calls useFreeFlyCamera() otherwise.
  // cameraObject optionally restricts the search to one object (a client's own player camera);
  // nullopt means "first active camera in the scene".
  void updateCamera(const ObjectManager& objectManager, GpuAssetCache& assetCache,
                    const std::optional<uuids::uuid>& cameraObject = std::nullopt);

  // Hands the viewport back to the built-in free-fly camera (the editor's default view). Idempotent, so
  // it's safe to call every frame.
  void useFreeFlyCamera(GpuAssetCache& assetCache);

  // How far the free-fly view draws, applied by the next camera call. The client never calls it.
  void setFreeFlyFarPlane(float farPlane);

  // Shows or hides the renderer's ground grid. Cheap enough to call every frame.
  static void setGridVisible(GpuAssetCache& assetCache, bool visible);

  // Asks the renderer what is under the cursor and calls onPicked once, from inside the render() that resolves it
  // (a few frames after the next render()), with the uuid of the object that owns the picked model, light sprite
  // or terrain. It receives nullopt over empty space, off the scene, or for an object that was destroyed meanwhile.
  // The renderer picks only while a request is pending, and the draws of those frames are the only ones that
  // record an owner, so an idle frame pays nothing. The result names an owner as of the picked frame: it can be
  // gone from the scene by the time the callback runs.
  void requestPick(GpuAssetCache& assetCache, std::function<void(std::optional<uuids::uuid>)> onPicked);

  // What the viewport is currently looking through: the last view matrix updateCamera pushed for a
  // component camera, or the free-fly camera's own live view matrix when no component camera is active.
  // Projection is the last values applied (or rejected) by applyProjection, else the free-fly projection -
  // the same fallback updateCamera/enableFreeFlyCamera use before the first frame. The editor's viewport
  // gizmo builds its gizmo::View from this rather than reaching into vke itself.
  struct ViewParams {
    glm::mat4 view{ 1.0f };
    float fovDegrees;
    float nearPlane;
    float farPlane;
  };

  [[nodiscard]] ViewParams viewParams(const GpuAssetCache& assetCache) const;

private:
  // Only the kind the LightRenderer currently uses is ever populated; changing its type releases the
  // old shared_ptr (and its vke light) before creating the new one.
  struct CachedLight {
    std::shared_ptr<vke::PointLight> pointLight;
    std::shared_ptr<vke::SpotLight> spotLight;
    std::shared_ptr<vke::DirectionalLight> directionalLight;
  };

  // The values last pushed to (or rejected by) View::setProjectionParameters, so a per-frame call
  // only reaches the view when the active camera's fov/near/far actually changed, and a persistently
  // invalid triple is only logged once instead of every frame.
  struct ProjectionParams {
    float fov;
    float nearPlane;
    float farPlane;

    bool operator==(const ProjectionParams&) const = default;
  };

  // Applies params to Renderer3D unless they match what was last applied or last rejected. Renderer3D
  // throws std::invalid_argument for a degenerate triple; that is caught and logged rather than crashing,
  // since it is a safety net - the Camera component's own setters already clamp to a valid range.
  void applyProjection(const ProjectionParams& params);

  void noteCamera(const std::optional<uuids::uuid>& camera);

  // Re-enables the built-in free-fly camera if it was disabled, and always applies the free-fly
  // projection - even when the camera was already enabled, so switching back from a component
  // camera still resets the projection it may have changed.
  void enableFreeFlyCamera(const std::shared_ptr<vke::VulkanEngine>& renderer);

  // Render-side state keyed by the owning object. The vke lights are stateful (created once via the
  // lighting manager, updated each frame from the LightRenderer data).
  std::unordered_map<uuids::uuid, CachedLight> m_lights;

  // Which object each drawn render object or surface belongs to, recorded only while a pick request is in flight.
  // Shared with the request callbacks, which clear it when the last one resolves.
  struct PickOwners {
    std::unordered_map<const void*, uuids::uuid> owners;
    std::size_t requestsInFlight = 0;
  };

  void notePickOwner(const void* drawn, const uuids::uuid& owner) const;

  std::shared_ptr<PickOwners> m_pickOwners = std::make_shared<PickOwners>();

  // renderVolumeSurface only makes a surface pickable when given a flag; the engine writes it, nothing reads it.
  bool m_pickSink = false;

  std::shared_ptr<vke::View> m_view;

  CameraCut m_cameraCut;

  std::optional<ProjectionParams> m_appliedProjection;
  std::optional<ProjectionParams> m_rejectedProjection;

  // Which camera viewParams() should read from: true once enableFreeFlyCamera has (re-)taken over,
  // false the frame updateCamera pushes a component camera's pose - see m_componentCameraView.
  bool m_freeFlyActive = true;
  float m_freeFlyFarPlane = 1000.0f;
  glm::mat4 m_componentCameraView{ 1.0f };

  // Holds the uuids of the scene's objects with a transform, gathered again when the scene cache rebuilds; m_lights and
  // GpuAssetCache's per-object caches are pruned of absent uuids (object deleted, scene switched, project reloaded)
  // only when that set changes.
  LiveObjectTracker m_liveObjects;
  std::optional<uint64_t> m_liveRebuildCount;

  std::vector<std::shared_ptr<vke::RenderObject>> m_selectionOutlines;

  // Refreshed by each traversal of the scene; the particle bridge reads it too.
  RenderSceneCache m_renderScene;

  // What decides how every entry is drawn, besides the highlighted objects: a change redoes them all.
  struct EntryInputs {
    const GpuAssetCache* assetCache = nullptr;
    // A reset released the render objects.
    uint64_t resetCount = 0;
    uint64_t previewRevision = 0;
    // A model became or stopped being a rig.
    uint64_t rigRevision = 0;
    std::optional<PlayerViewer<vke::ViewMask>> viewer;
    vke::ViewMask sceneViewMask;

    bool operator==(const EntryInputs&) const = default;
  };

  // By scene entry, kept between frames: only the entries in m_redo are prepared and gathered again.
  std::vector<PreparedEntry<vke::RenderObject, vke::ViewMask>> m_preparedEntries;
  SubmissionBatch<PreparedEntry<vke::RenderObject, vke::ViewMask>, vke::ObjectSubmission> m_batch;
  RetainedSubmissions<vke::ObjectSubmission, vke::ObjectBatch, ToBatchedSubmission> m_retained;
  EntryChanges m_entryChanges;
  EntryRedoList m_redo;
  EntryInputs m_entryInputs;
  std::vector<uuids::uuid> m_highlighted;
  std::vector<uuids::uuid> m_modelsToResolve;
  // An entry repeating a uuid may rebuild, and so release, a render object that is already gathered, and the renderer
  // protects released objects only from renderObjects on.
  std::vector<std::shared_ptr<vke::RenderObject>> m_keptObjects;

  // Fills m_redo: every entry, or those that changed since the last frame or never settle.
  void listEntriesToRedo(const ObjectManager& objectManager, const GpuAssetCache& assetCache,
                         std::span<const uuids::uuid> highlightUUIDs);

  // Brings m_batch up to date with the redone entries; visit is SubmissionBatch's.
  template <typename Visit>
  void gatherEntries(Visit&& visit);

  // Hands the gathered models to the renderer, kept by it where they can be.
  void submitModels(vke::Renderer3D& renderer3D);

  // Records the owners of the gathered models for a pick in flight.
  void notePickOwners() const;

  void prepareEntries(GpuAssetCache& assetCache, std::span<const uuids::uuid> highlightUUIDs);

  // Runs on the renderer's workers, one call per uuid at a time. Writes m_preparedEntries[index] and what the entry's
  // uuid owns: the cached render object, its TransformPushGate, for a rig its RigPlayback and the arrived states of its
  // Animator, which the pose takes, and the owner of its preview components (applyPreview calls setOwner). Entries
  // repeating a uuid are called after the workers.
  void prepareEntry(std::size_t index, GpuAssetCache& assetCache, RenderComponents& previewStorage,
                    std::span<const uuids::uuid> highlightUUIDs);

  // prepareEntry's model part: the views, and the cached render object or that it has to be resolved.
  void prepareModel(const RenderSceneCache::Entry& entry, const RenderComponents& components, GpuAssetCache& assetCache,
                    PreparedEntry<vke::RenderObject, vke::ViewMask>& prepared);

  void advanceAssetLoads(GpuAssetCache& assetCache);

  // The entry's render object, resolved where needed, or null; a highlighted one is also noted for its outline.
  [[nodiscard]] vke::RenderObject* resolveModel(std::size_t index, const RenderComponents& components,
                                                GpuAssetCache& assetCache);

  // A rig to submit this frame.
  struct RigDraw {
    std::shared_ptr<vke::RiggedObject> rig;
    vke::ViewMask views;
    uuids::uuid owner;
    bool highlighted = false;
  };

  void addRigDraw(std::size_t index, const std::shared_ptr<vke::RiggedObject>& rig);

  // Pushes the entry's state to its rig and poses it with rigModel, which the rig was made from. May run for
  // different rigs at once.
  void pushRigState(vke::RiggedObject& rig, RigPlayback* playback, const uuids::uuid& rigModel, bool pushesTransform,
                    const uuids::uuid& owner, const RenderComponents& components, GpuAssetCache& assetCache) const;

  // Resolves the entry's model through the asset cache and gives it the entry's state. A rig is added to the draws;
  // otherwise returns the render object, or null.
  [[nodiscard]] std::shared_ptr<vke::RenderObject> resolveDrawn(std::size_t index, const RenderComponents& components,
                                                                GpuAssetCache& assetCache);

  void submitRigs(vke::Renderer3D& renderer3D);

  // The outlines of the selected objects and rigs.
  void outlineSelected(vke::Renderer3D& renderer3D);

  std::vector<RigDraw> m_rigDraws;
  bool m_drewRigs = false;
  AnimationFrame m_animationFrame;
  std::optional<AnimatorPreviewPose> m_animationPreview;   // workers only read it

  // Releases the per-uuid resources of objects that left the scene.
  void pruneRemovedObjects(GpuAssetCache& assetCache);

  // Gives the bridge this frame's limits, with the camera they are measured from.
  void limitParticles(const GpuAssetCache& assetCache);

  RenderLimits m_limits;
  ParticleBridge m_particleBridge;
  ParticleFrameContext m_particleFrame;
  ScenePreviewOverlay m_scenePreview;
  vke::ViewMask m_sceneViewMask;
  std::optional<PlayerViewer<vke::ViewMask>> m_viewer;

  // The terrains drawn this frame; kept as a member so the set does not allocate every frame.
  std::unordered_set<uuids::uuid> m_drawnTerrains;

  // Terrain submissions wait until the loop ends so every vote for a surface's shadow flag is in first.
  struct TerrainDraw {
    std::shared_ptr<vke::VolumeSurface> surface;
    glm::mat4 model;
    uuids::uuid objectUUID;
    uuids::uuid terrainUUID;
  };

  std::vector<TerrainDraw> m_terrainDraws;
  TerrainShadowVotes m_terrainShadowVotes;
  TerrainSideVotes m_terrainSideVotes;
  std::shared_ptr<const terrain::TerrainStore> m_terrainStore;
};



#endif //RENDERSYSTEM_H
