#ifndef ASSETBROWSERPANEL_H
#define ASSETBROWSERPANEL_H

#include "AssetFilter.h"
#include <assets/AssetRegistry.h>
#include <imgui.h>
#include <nlohmann/json_fwd.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <uuid.h>

class AssetCreateFlow;
class AssetRegistry;
enum class ImportClashChoice;
class RigImportFlow;
class SkeletonShareDialog;
class TerrainCreateFlow;
struct GeneratedTerrain;
class GpuAssetCache;
struct ImportedFile;
class EditorSelection;

namespace edits {
  struct AssetOp;
}

// The editor's "Assets" panel: a grid of the replicated AssetRegistry records with thumbnails (the
// texture image for textures, a labeled tile otherwise). Each tile is a drag-drop source carrying its
// uuid (so component editors can accept it); scene tiles are double-clicked to switch the active scene.
class AssetBrowserPanel {
public:
  using LoadSceneCallback = std::function<void(const uuids::uuid& sceneUUID)>;
  // The built addAsset blob ({ assetType, uuid, ... }) for the EditorApp to send to the server.
  using AddAssetCallback = std::function<void(const nlohmann::json& addAsset)>;
  using ImportWarningCallback = std::function<void(const std::string& warning)>;
  // Asset changes that are applied, sent and recorded together as one undo step.
  using AssetOpsCallback = std::function<void(const std::vector<edits::AssetOp>& ops)>;
  // A generated terrain for the EditorApp to announce, upload and place in the scene. Throws to refuse it, which
  // leaves the form open with the message.
  using CreateTerrainCallback = std::function<void(GeneratedTerrain&& terrain)>;

  AssetBrowserPanel(const AssetRegistry* assetRegistry, std::shared_ptr<GpuAssetCache> assetCache);

  ~AssetBrowserPanel();

  void setLoadSceneCallback(LoadSceneCallback callback);

  void setAddAssetCallback(AddAssetCallback callback);

  // Told about each problem found in an imported model. The import still goes ahead.
  void setImportWarningCallback(ImportWarningCallback callback);

  void setAssetOpsCallback(AssetOpsCallback callback);

  void setCreateTerrainCallback(CreateTerrainCallback callback);

  // Asked before an action writes into the project folder; true means it was handled (an untitled template, or
  // no project folder) and nothing must be written.
  using BlockWritesCallback = std::function<bool()>;
  void setBlockWritesCallback(BlockWritesCallback callback);

  // The shared selection slot owned by EditorApp: a tile click selects that asset here (the same slot
  // the object tree/Inspector use), so selecting an asset deselects any object and vice versa.
  void setSelection(std::shared_ptr<EditorSelection> selection);

  // When false (the connected server isn't in edit mode), the asset grid still renders for browsing,
  // but creating assets and switching the active scene (both mutations) are disabled.
  void setEditable(bool editable);

  void displayGui();

  // Makes the asset record for an imported file, or reloads the assets when the path already has one.
  void publishImport(const ImportedFile& file);

  // Adds what has been read of imported files, and asks about a skeleton to share. Called every frame, hidden GUI or
  // not.
  void pollImports();

  // Drops the imports still pending, for a project that is gone.
  void cancelImports();

  // Whether an import is still being read, so that it has yet to change the project.
  [[nodiscard]] bool hasPendingImports() const;

  void displayMenuItems();

private:
  // Switches to the scene commitAsset just created, if it created one. Called after the create popup
  // closes, so it is outside the boundary that reports a create as having failed.
  void activateCreatedScene();

  const AssetRegistry* m_assetRegistry;

  std::shared_ptr<GpuAssetCache> m_assetCache;

  // Shared with the object tree + Inspector; a tile click writes the Asset kind here.
  std::shared_ptr<EditorSelection> m_selection;

  LoadSceneCallback m_onLoadScene;
  AddAssetCallback m_onAddAsset;
  ImportWarningCallback m_onImportWarning;
  AssetOpsCallback m_onAssetOps;
  CreateTerrainCallback m_onCreateTerrain;
  BlockWritesCallback m_blockWrites;

  AssetTypeFilter m_filter;

  char m_search[128] = {};

  std::unique_ptr<AssetCreateFlow> m_flow;

  std::unique_ptr<RigImportFlow> m_rigImports;
  std::unique_ptr<SkeletonShareDialog> m_shareDialog;

  // The tile whose import item was picked, acted on once the grid is drawn.
  mutable std::optional<uuids::uuid> m_importRequest;
  mutable std::optional<uuids::uuid> m_ragdollRequest;

  std::unique_ptr<TerrainCreateFlow> m_terrainFlow;
  char m_terrainName[128] = {};

  enum class SortType { NameAscending, NameDescending, Type };
  SortType m_sortType = SortType::NameAscending;

  // Cached sorted+filtered view of the registry. Rebuilt only when m_dirty is true.
  std::vector<std::pair<uuids::uuid, AssetRecord>> m_cachedAssets;
  size_t m_lastRegistryVersion = SIZE_MAX; // force rebuild on first frame
  bool m_dirty = true;

  // The tile a drag began on, while that drag lasts.
  mutable std::optional<uuids::uuid> m_draggedAsset;

  // False when the connected server is read-only (not in edit mode); gates create + scene switching.
  bool m_editable = true;

  void recomputeCache();

  [[nodiscard]] static const char* assetTypeLabel(AssetType type);

  [[nodiscard]] static std::string displayName(const AssetRecord& record);

  struct GridLayout {
    ImVec2 origin;
    int columns;
    float tileWidth;
    float cellHeight;
    float gap;
    float width;
  };

  void displayTiles(const GridLayout& grid, bool shown) const;

  // shown is false while the panel is hidden, so that no thumbnail is asked for.
  void displayAsset(const uuids::uuid& uuid, const AssetRecord& record, float cellSize, const std::string& name,
                    bool shown) const;

  // What a hovered skeleton or clip tile holds.
  void displaySummaryTooltip(const uuids::uuid& uuid) const;

  // "Import as rig" on a model tile; "Import clips..." and the ragdoll item on a skeleton tile.
  void displayTileMenu(const uuids::uuid& uuid, const AssetRecord& record) const;

  void displayRagdollMenuItem(const uuids::uuid& skeleton) const;

  // Creates the requested skeleton's ragdoll if it has none, and selects it.
  void openRequestedRagdoll();

  void startRequestedImport();

  // The search row ("+", search, sort) and the type filter chips above the grid.
  void displaySearchRow();

  void displayFilterChips();

  // The import/create items shared by the Assets menu, the search row's "+" popup and the grid's
  // empty-space context menu. They only record the request; displayGui opens the modal.
  void displayCreateItems();

  void displayCreateAssetPopup();

  void displayCreateButtons();

  // Validates the form and creates the asset, closing the popup unless the form has more to say.
  void confirmCreate(std::optional<ImportClashChoice> choice);

  // False when nothing was created because the import's target exists and no choice was made.
  [[nodiscard]] bool commitAsset(std::optional<ImportClashChoice> choice);

  void displayCreateTerrainPopup();

  // Validates and generates the form's terrain and hands it to the callback. False, with the reason on the form,
  // when nothing was created.
  [[nodiscard]] bool commitTerrain();
};



#endif //ASSETBROWSERPANEL_H
