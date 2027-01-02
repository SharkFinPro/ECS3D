#ifndef GPUASSETCACHE_H
#define GPUASSETCACHE_H

#include "AssetLoadStatus.h"
#include "MeshGizmoCache.h"
#include "BackgroundReads.h"
#include "FailedAssetList.h"
#include "FrameBudget.h"
#include "MissingAssetFallback.h"
#include "ModelPreload.h"
#include "RigAssetCache.h"
#include <array>
#include "SharedAssetLoads.h"
#include "TerrainPaletteBinding.h"
#include "TerrainSurfacePlan.h"
#include "TransformPushGate.h"
#include <terrain/TerrainTypes.h>
#include <terrain/TerrainVolume.h>
#include <glm/vec3.hpp>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <objects/components/collisions/ConvexHull.h>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <uuid.h>

namespace vke {
  class VulkanEngine;
  class Model;
  class Texture2D;
  class RenderObject;
  class RiggedModel;
  class RiggedObject;
  class VolumeSurface;
  struct ModelFile;
  struct RiggedModelFile;
}

class AssetRegistry;
class TerrainSurfaceFeed;
class TextureThumbnails;
enum class AssetType;

// Resolves AssetRegistry uuid->path records into vke resources and caches per-owner RenderObjects
// for the RenderSystem.
class GpuAssetCache {
public:
  GpuAssetCache(std::shared_ptr<vke::VulkanEngine> renderer, const AssetRegistry* assetRegistry);

  [[nodiscard]] std::shared_ptr<vke::VulkanEngine> getRenderer() const;

  [[nodiscard]] const AssetRegistry* getAssetRegistry() const;

  // The project folder asset paths resolve against first; empty means built-in assets only. A different
  // root schedules a reset of the loaded models, textures and render objects (see requestAssetReset).
  void setProjectRoot(std::filesystem::path projectRoot);

  // Schedules the reset for a project reopened under the same root, whose asset records may differ.
  void requestAssetReset();

  [[nodiscard]] const std::filesystem::path& getProjectRoot() const;

  // Runs a scheduled reset: hands every loaded render object, model and texture to the engine's deferred
  // release, which destroys each only after the last frame that could use it has finished (a thumbnail
  // texture may still be in flight). Called before a frame's render objects are submitted (by
  // RenderSystem::variableUpdate, or a client frame that skips it); ImGui texture handles taken earlier must not be
  // reused afterward.
  void applyPendingReset();

  // Counts the resets that applied, so a holder of textures can tell when what it fetched was released.
  [[nodiscard]] std::uint64_t getResetCount() const;

  // Both return nullptr for an unknown uuid or an asset that fails to load (logged once per path).
  std::shared_ptr<vke::Model> getModel(const uuids::uuid& uuid);

  std::shared_ptr<vke::Texture2D> getTexture(const uuids::uuid& uuid);

  // The texture only if it is already loaded; never loads one. Nullptr while a reset is scheduled.
  [[nodiscard]] std::shared_ptr<vke::Texture2D> findLoadedTexture(const uuids::uuid& uuid) const;

  // The small pictures the editor's panels draw. Null unless set, so the client makes none.
  void setThumbnails(std::shared_ptr<TextureThumbnails> thumbnails);

  [[nodiscard]] TextureThumbnails* thumbnails() const;

  // The project's model and texture assets that failed to load and whose record is still registered, sorted by
  // path. Engine assets (gizmos, placeholders) are not listed. Cleared by an asset reset, which retries the loads.
  [[nodiscard]] std::vector<FailedAsset> failedAssets() const;

  // What one owner draws: a render object, or for a rigged model a rigged object.
  struct DrawnObject {
    std::shared_ptr<vke::RenderObject> renderObject;
    std::shared_ptr<vke::RiggedObject> rig;
    // The owner's, to pose the rig with; null for a rig of an outdated kind, which keeps its last pose.
    RigPlayback* playback = nullptr;
    // The model the rig was made from, which it is posed with: another than asked for while a swap is loading.
    uuids::uuid rigModel;
  };

  // Keyed by owning object, not asset triple: two objects sharing a model get distinct render
  // objects. Rebuilds when the owner's model/texture/specular UUIDs change, or its model becomes or stops being a
  // rig. A model or texture that cannot be resolved is replaced by a magenta and black placeholder (logged once per
  // asset), and the object rebuilds once the real asset resolves. While the model is still being read, or the frame's
  // load time is used up, it returns the owner's previous object, or nothing for an owner without one. Otherwise
  // returns nothing only if a needed placeholder failed to load.
  [[nodiscard]] DrawnObject getDrawnObject(const uuids::uuid& ownerUUID,
                                           const uuids::uuid& modelUUID,
                                           const uuids::uuid& textureUUID,
                                           const uuids::uuid& specularMapUUID);

  // Once per frame, before anything asks for an object: follows which models are rigs. A cached object of a model
  // that changed kind stays as it is until getDrawnObject replaces it.
  void followRigKinds();

  // Rises whenever followRigKinds outdated a cached object or took that back.
  [[nodiscard]] std::uint64_t getRigRevision() const;

  // Poses a rig getDrawnObject or findReusableRenderObject gave, with the model it was made from. Different rigs may be
  // posed at once, while nothing else uses the cache.
  void poseRig(const uuids::uuid& modelUUID, vke::RiggedObject& rig, RigPlayback& playback,
               const AnimationFrame& frame, Animator* animator);

  // Whether a loading screen covers the scene, which raises the floor of the frame's load time from the next
  // advanceLoads.
  void setSceneCovered(bool covered);

  // Once per frame, before any getDrawnObject, with the models it has yet to resolve: starts the frame's load time,
  // has the renderer's workers read the files of the new ones and uploads those already read.
  void advanceLoads(std::span<const uuids::uuid> modelUUIDs);

  // As of the last frame's advanceLoads and the loads asked for since.
  [[nodiscard]] AssetLoadStatus loadStatus() const;

  // What getDrawnObject returns where it has nothing to resolve, with the memory claimTransformPush reads: the
  // owner's cached object for these uuids, renderObject or rig set. All null where getDrawnObject has work to do.
  // Changes nothing of the cache, so it runs for different owners at once while nothing else uses the cache.
  struct ReusableRenderObject {
    const std::shared_ptr<vke::RenderObject>* renderObject = nullptr;
    const std::shared_ptr<vke::RiggedObject>* rig = nullptr;
    RigPlayback* playback = nullptr;
    TransformPushGate* transformPush = nullptr;
  };

  [[nodiscard]] ReusableRenderObject findReusableRenderObject(const uuids::uuid& ownerUUID,
                                                              const uuids::uuid& modelUUID,
                                                              const uuids::uuid& textureUUID,
                                                              const uuids::uuid& specularMapUUID);

  // True when the owner's render object needs its transform pushed this frame: the world update id differs from
  // the one last pushed, or nothing was pushed yet. The memory lives with the cached render object, so a rebuilt
  // or replaced render object is always pushed. Also true for an owner with no cached render object.
  [[nodiscard]] bool claimTransformPush(const uuids::uuid& ownerUUID, uint64_t worldUpdateID);

  // A debug render object for a collider's shape (a path-loaded cube/sphere/cylinder, white, no specular),
  // keyed per collider OWNER and part, and rebuilt if the model path changes. A shape drawn from several
  // meshes (a capsule's cylinder and two end spheres) asks for one part index per mesh; the rest use part 0.
  // The mesh and texture are loaded once and shared; returns nullptr (logged once) if either fails to load.
  // The RenderSystem outlines it when the collider's render flag is on.
  std::shared_ptr<vke::RenderObject> getColliderGizmo(const uuids::uuid& ownerUUID, const std::string& modelPath,
                                                      std::size_t part = 0);

  // A new render object of the model in the built-in white texture, for a preview that shows it alone; the caller
  // owns it and releases it. Null for a model that cannot be loaded. It does not follow an asset reset.
  [[nodiscard]] std::shared_ptr<vke::RenderObject> createPreviewObject(const uuids::uuid& modelUUID);

  // As createPreviewObject, a rigged object of a rig to be posed with poseRig. Null for a model that is no rig.
  [[nodiscard]] std::shared_ptr<vke::RiggedObject> createPreviewRig(const uuids::uuid& modelUUID);

  // Releases the owner's gizmo parts from partCount upward, and all of them for zero. Called each frame with the
  // number of parts the owner's shape drew, so a gizmo that is switched off or changes shape does not keep
  // its old render objects alive; dropping the last reference frees them, as pruneStale does.
  void trimColliderGizmo(const uuids::uuid& ownerUUID, std::size_t partCount);

  // Whether the owner has a collider or hull gizmo to draw or release. Safe to call from several threads while nothing
  // changes the gizmos.
  [[nodiscard]] bool holdsColliderGizmo(const uuids::uuid& ownerUUID) const;

  // A debug render object for a convex mesh collider's hull, built from the hull's own triangles (white, flat
  // normals), keyed per collider OWNER. It is compared with the hull it was built from on each call and rebuilt
  // (the old model released) only when the hull's content differs; comparing a few hundred vertices is cheaper
  // than adding a version counter to the collider that every hull edit and wire unpack would have to maintain.
  // Returns nullptr (logged once per hull) if the model cannot be built.
  std::shared_ptr<vke::RenderObject> getHullGizmo(const uuids::uuid& ownerUUID, const ConvexHull& hull);

  // A debug render object for a static mesh collider's triangles, keyed per collider OWNER; the model behind it is
  // built once per mesh and shared. Null (logged once per mesh) if it cannot be built.
  std::shared_ptr<vke::RenderObject> getMeshGizmo(const uuids::uuid& ownerUUID,
                                                  const std::shared_ptr<const TriangleMesh>& mesh);

  // Releases the owner's mesh gizmo, if any. Called for an owner that is not drawing one this frame.
  void dropMeshGizmo(const uuids::uuid& ownerUUID);

  // The editor's light sprite (a double-sided unit quad textured with the light icon), keyed per light
  // OWNER since each render object carries its own transform. The RenderSystem draws it as a billboard.
  std::shared_ptr<vke::RenderObject> getLightGizmo(const uuids::uuid& ownerUUID);

  // Releases the owner's hull gizmo, if any. Called for an owner that is not drawing one this frame.
  void dropHullGizmo(const uuids::uuid& ownerUUID);

  // Drops the per-owner render object / collider gizmo / hull gizmo / light gizmo for any uuid not in
  // liveUUIDs. RenderSystem::variableUpdate calls it with the set of objects it just walked whenever that set
  // changes, so a deleted object's GPU resources are released instead of accumulating for the life of the process. Shared
  // assets (m_models/m_textures, keyed by asset uuid rather than owner) are left alone.
  void pruneStale(const std::unordered_set<uuids::uuid>& liveUUIDs);

  // The surface drawing a terrain, keyed by terrain uuid (objects naming the same terrain share it). Follows the
  // volume: changed chunks are published to the surfaces once per call, a terrain that outgrows its surface gets a
  // larger one built behind it, and a new voxel size or open sides starts over. openSides is a mask of
  // terrain::TerrainSide bits: the surface is left open on those sides (see Terrain::getOpenSides). Null when there
  // is no volume, nothing is held yet, or the terrain is too spread out (logged once per terrain).
  // The palette's first maxTerrainPaletteMaterials entries become the surface's materials (see
  // resolveTerrainPalette) and are handed to its surfaces only when they differ from what each was last given;
  // an empty palette draws the engine's default flat colors.
  std::shared_ptr<vke::VolumeSurface> getTerrainSurface(const uuids::uuid& terrainUUID,
                                                        const std::shared_ptr<const terrain::TerrainVolume>& volume,
                                                        uint8_t openSides,
                                                        std::span<const terrain::TerrainMaterial> palette);

  // A read for the inspector; reflects the last frame's getTerrainSurface.
  [[nodiscard]] terrain::TerrainSurfaceStatus terrainSurfaceStatus(const uuids::uuid& terrainUUID) const;

  // A SurfacePendingQuery (SceneLoading.h) of the drawn surface, as of the last getTerrainSurface. 1 while there is
  // no surface there yet; 0 for a terrain that will not get one.
  [[nodiscard]] float terrainPendingNear(const uuids::uuid& terrainUUID, const terrain::SampleBox& held,
                                         glm::vec3 localPoint, float radius) const;

  // Releases the surfaces of every terrain not in drawnTerrains. RenderSystem calls it once per frame.
  void trimTerrainSurfaces(const std::unordered_set<uuids::uuid>& drawnTerrains);

private:
  struct CachedTerrainSurface {
    std::shared_ptr<TerrainSurfaceFeed> feed;
    std::shared_ptr<const terrain::TerrainVolume::ChunkMap> snapshot;
    float voxelSize = 0.0f;
    uint8_t openSides = 0;
    uint64_t revision = 0;
    // desiredSurfaceBounds of the occupied box, recomputed only when the revision changes (occupiedBounds walks every
    // chunk).
    terrain::SampleBox desired;
    std::shared_ptr<vke::VolumeSurface> current;
    terrain::SampleBox currentBounds;
    std::shared_ptr<vke::VolumeSurface> replacement;
    terrain::SampleBox replacementBounds;
    bool loggedTooLarge = false;
    // The desired bounds a failed creation was tried for, so it is not retried (and logged) every frame.
    std::optional<terrain::SampleBox> failedFor;
    TerrainPaletteApplication<vke::Texture2D> currentPalette;
    TerrainPaletteApplication<vke::Texture2D> replacementPalette;
    TerrainPaletteInputMemory paletteInput;
    TerrainPaletteHandles<vke::Texture2D> resolvedPalette;
    bool loggedPaletteTruncated = false;
    bool loggedPaletteFailure = false;
  };

  void applyTerrainPalette(const uuids::uuid& terrainUUID, CachedTerrainSurface& cached,
                           std::span<const terrain::TerrainMaterial> palette);

  void releaseTerrainSurfaces(CachedTerrainSurface& cached);

  void createTerrainSurface(const uuids::uuid& terrainUUID, CachedTerrainSurface& cached,
                            const terrain::SampleBox& bounds, bool asReplacement);

  using GpuRenderAssets = RenderAssets<vke::Model, vke::Texture2D>;

  // A rig takes the model's place: the model slot stays null.
  struct Resolution {
    GpuRenderAssets assets;
    std::shared_ptr<vke::RiggedModel> rig;

    [[nodiscard]] bool hasModel() const { return assets.model || rig; }
    [[nodiscard]] bool complete() const { return hasModel() && assets.texture && assets.specularMap; }
  };

  struct CachedRenderObject {
    // One of the two is set.
    std::shared_ptr<vke::RenderObject> renderObject;
    std::shared_ptr<vke::RiggedObject> rig;
    // Made with the first rig and kept across rebuilds, so that a swap of models does not restart what plays.
    std::unique_ptr<RigPlayback> playback;
    uuids::uuid modelUUID;
    uuids::uuid textureUUID;
    uuids::uuid specularMapUUID;
    bool usedPlaceholder = false;
    // What the uuids resolved to, before placeholders, so a placeholder entry notices a real asset arriving.
    Resolution resolved;
    TransformPushGate transformPush;
    // Its model changed between rig and not, so it only draws until its replacement is ready.
    bool outdated = false;
  };

  [[nodiscard]] std::shared_ptr<vke::Texture2D> whiteTexture();

  // Empty when the model is still being read, or the frame's load time is used up before or between the loads.
  [[nodiscard]] std::optional<Resolution> resolveRenderAssets(const uuids::uuid& modelUUID,
                                                              const uuids::uuid& textureUUID,
                                                              const uuids::uuid& specularMapUUID);

  [[nodiscard]] std::shared_ptr<vke::RiggedModel> getRiggedModel(const uuids::uuid& uuid);

  // A file read for one of the two kinds of model, or what reading it threw.
  struct ModelRead {
    bool asRig = false;
    std::shared_ptr<vke::ModelFile> model;
    std::shared_ptr<vke::RiggedModelFile> rig;
    std::exception_ptr failure;
  };

  [[nodiscard]] static ModelRead readModel(const std::filesystem::path& projectRoot, const std::string& recordPath,
                                           bool rig);

  void requestModelReads(std::span<const uuids::uuid> modelUUIDs);

  // Reads the model's file as its kind, unless that is loaded or pending.
  void requestModelRead(const ModelToRead& model);

  void takeModelRead(const uuids::uuid& uuid, const std::string& label, ModelRead read);

  // False when the frame's load time ran out before every texture of the palette was asked for.
  [[nodiscard]] bool loadPaletteTextures(std::span<const terrain::TerrainMaterial> palette);

  [[nodiscard]] std::string describeAsset(const uuids::uuid& uuid, AssetType type) const;

  void reportMissingAssets(const Resolution& resolved, const uuids::uuid& modelUUID,
                           const uuids::uuid& textureUUID, const uuids::uuid& specularMapUUID);

  [[nodiscard]] static bool hasUUIDs(const CachedRenderObject& cached, const uuids::uuid& modelUUID,
                                     const uuids::uuid& textureUUID, const uuids::uuid& specularMapUUID);

  [[nodiscard]] static bool resolvesAsBefore(const CachedRenderObject& cached, const Resolution& resolution);

  // Empty for no entry.
  [[nodiscard]] static DrawnObject keptObject(const std::pair<const uuids::uuid, CachedRenderObject>* found);

  [[nodiscard]] static DrawnObject drawnOf(const CachedRenderObject& cached);

  // uuids is {model, texture, specular map}. Replaces and releases any previous entry for the owner.
  [[nodiscard]] DrawnObject storeRenderObject(const uuids::uuid& ownerUUID, const std::array<uuids::uuid, 3>& uuids,
                                              const Resolution& drawn, const Resolution& resolved);

  void releaseObject(CachedRenderObject& cached);

  [[nodiscard]] Resolution withMissingPlaceholders(const Resolution& resolved);

  // The path to load for a registry record: the project folder's copy, else the built-in one. Throws for a
  // path that leaves the project folder, which the caller's shared load logs once and turns into null.
  [[nodiscard]] std::string resolveRecordPath(const std::string& recordPath) const;

  // Loads the shared quad model and icon once. A missing or invalid file is logged once and remembered, so
  // it is not retried every frame.
  void loadLightGizmoAssets();

  struct CachedGizmo {
    std::shared_ptr<vke::RenderObject> renderObject;
    std::string path;
  };

  struct CachedHullGizmo {
    std::shared_ptr<vke::RenderObject> renderObject;
    std::shared_ptr<vke::Model> model;
    ConvexHull hull;
  };

  void releaseHullGizmo(CachedHullGizmo& cached);

  [[nodiscard]] std::shared_ptr<vke::Model> buildMeshGizmoModel(const TriangleMesh& mesh);

  std::shared_ptr<vke::VulkanEngine> m_renderer;

  std::shared_ptr<TextureThumbnails> m_thumbnails;

  const AssetRegistry* m_assetRegistry;

  std::filesystem::path m_projectRoot;

  bool m_resetPending = false;
  bool m_sceneCovered = false;
  std::uint64_t m_resetCount = 0;

  FrameBudget m_budget;
  RigAssetCache m_rigs;
  std::uint64_t m_rigRevision = 0;
  // When advanceLoads was last called; the time since is the frame the budget follows.
  std::optional<double> m_lastAdvance;
  BackgroundReads<ModelRead> m_modelReads;
  // Every model a read was considered for since the last reset.
  std::unordered_set<uuids::uuid> m_requestedModels;
  bool m_loadsDeferred = false;

  // Keyed by asset uuid, so a record removed and re-added gets a fresh load; a failing asset is logged once
  // and not retried.
  SharedAssetLoads<vke::Model> m_models;
  SharedAssetLoads<vke::Texture2D> m_textures;
  std::unordered_map<uuids::uuid, CachedRenderObject> m_renderObjects;
  // The entry getDrawnObject found last, for the claimTransformPush that follows it; null once the map changes.
  std::pair<const uuids::uuid, CachedRenderObject>* m_lastFound = nullptr;
  std::unordered_map<uuids::uuid, std::vector<CachedGizmo>> m_colliderGizmos;
  std::unordered_map<uuids::uuid, CachedHullGizmo> m_hullGizmos;

  MeshGizmoCache<vke::Model, vke::RenderObject> m_meshGizmos;
  std::unordered_map<uuids::uuid, std::shared_ptr<vke::RenderObject>> m_lightGizmos;
  std::unordered_map<uuids::uuid, CachedTerrainSurface> m_terrainSurfaces;
  std::shared_ptr<vke::Model> m_lightGizmoModel;
  std::shared_ptr<vke::Texture2D> m_lightGizmoIcon;
  bool m_lightGizmoAssetsTried = false;

  // Built-in files, loaded once and kept across project resets like the collider gizmo's white texture.
  SharedAssetLoads<vke::Model> m_gizmoModels;
  SharedAssetLoads<vke::Texture2D> m_gizmoTextures;

  MissingAssetLog m_missingAssets;
};



#endif //GPUASSETCACHE_H
