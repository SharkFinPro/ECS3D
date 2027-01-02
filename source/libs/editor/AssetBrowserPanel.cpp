#include "AssetBrowserPanel.h"
#include "AnimationAssetDetails.h"
#include "ConsolePanelLayout.h"
#include "AssetCreateFlow.h"
#include "AssetDisplay.h"
#include "AssetDragDrop.h"
#include "AssetGridRows.h"
#include "AssetNaming.h"
#include "DroppedFiles.h"
#include "GuiComponents.h"
#include "ImportBatch.h"
#include "ModelMeshWarnings.h"
#include "RagdollEdits.h"
#include "RigImportFlow.h"
#include "Selection.h"
#include "SkeletonShareDialog.h"
#include "TerrainCreateFlow.h"
#include <AssetImport.h>
#include <GpuAssetCache.h>
#include <Log.h>
#include <NewUuid.h>
#include <ProjectPaths.h>
#include <TextureThumbnails.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/assets/AssetManager.h>
#include <VulkanEngine/components/window/Window.h>
#include <VulkanEngine/utilities/JobPool.h>
#include <nfd.h>
#include <nlohmann/json.hpp>
#include <imgui.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>

namespace {
  constexpr std::array<std::pair<AssetType, const char*>, 13> kAssetTypeLabels {{
    { AssetType::Model,   "Model"   },
    { AssetType::Texture, "Texture" },
    { AssetType::Audio,   "Audio"   },
    { AssetType::Scene,   "Scene"   },
    { AssetType::Script,  "Script"  },
    { AssetType::Prefab,  "Prefab"  },
    { AssetType::Terrain, "Terrain" },
    { AssetType::ParticleEffect, "Particle Effect" },
    { AssetType::PhysicsMaterial, "Physics Material" },
    { AssetType::Skeleton, "Skeleton" },
    { AssetType::AnimationClip, "Animation Clip" },
    { AssetType::Ragdoll, "Ragdoll" },
    { AssetType::BlendSpace, "Blend Space" },
  }};

  // Pick a single existing file through the OS dialog. filters = { { label, "ext1,ext2" }, ... }.
  std::optional<std::string> pickFile(const std::vector<nfdu8filteritem_t>& filters)
  {
    if (NFD_Init() != NFD_OKAY)
    {
      return std::nullopt;
    }

    nfdu8char_t* outPath = nullptr;
    const nfdopendialogu8args_t args {
      .filterList = filters.data(),
      .filterCount = static_cast<nfdfiltersize_t>(filters.size())
    };

    std::optional<std::string> result;
    if (NFD_OpenDialogU8_With(&outPath, &args) == NFD_OKAY)
    {
      result = std::string(outPath);
      NFD_FreePathU8(outPath);
    }

    NFD_Quit();
    return result;
  }

  [[nodiscard]] bool scriptFileExists(const std::filesystem::path& projectRoot, const std::string& name)
  {
    if (projectRoot.empty())
    {
      return false;
    }

    std::error_code ec;
    const bool exists = std::filesystem::exists(AssetCreateFlow::scriptDirectory(projectRoot) / (name + ".cs"), ec);
    return !ec && exists;
  }

  // Without a job pool the job runs here.
  [[nodiscard]] RigImportFlow::Actions rigReading(std::shared_ptr<GpuAssetCache> cache)
  {
    return {
      .read = readRig,
      .submit = [cache = std::move(cache)](std::function<void()> job) {
        if (const auto pool = cache->getRenderer()->getAssetManager()->getJobPool())
        {
          pool->submit(std::move(job));
        }
        else
        {
          job();
        }
      }
    };
  }
}

AssetBrowserPanel::AssetBrowserPanel(const AssetRegistry* assetRegistry, std::shared_ptr<GpuAssetCache> assetCache)
  : m_assetRegistry(assetRegistry),
    m_assetCache(std::move(assetCache)),
    m_flow(std::make_unique<AssetCreateFlow>()),
    m_rigImports(std::make_unique<RigImportFlow>(rigReading(m_assetCache))),
    m_shareDialog(std::make_unique<SkeletonShareDialog>()),
    m_terrainFlow(std::make_unique<TerrainCreateFlow>())
{}

AssetBrowserPanel::~AssetBrowserPanel() = default;

void AssetBrowserPanel::setLoadSceneCallback(LoadSceneCallback callback)
{
  m_onLoadScene = std::move(callback);
}

void AssetBrowserPanel::setAddAssetCallback(AddAssetCallback callback)
{
  m_onAddAsset = std::move(callback);
}

void AssetBrowserPanel::setImportWarningCallback(ImportWarningCallback callback)
{
  m_onImportWarning = std::move(callback);
}

void AssetBrowserPanel::setAssetOpsCallback(AssetOpsCallback callback)
{
  m_onAssetOps = std::move(callback);
}

void AssetBrowserPanel::setCreateTerrainCallback(CreateTerrainCallback callback)
{
  m_onCreateTerrain = std::move(callback);
}

void AssetBrowserPanel::setBlockWritesCallback(BlockWritesCallback callback)
{
  m_blockWrites = std::move(callback);
}

void AssetBrowserPanel::setSelection(std::shared_ptr<EditorSelection> selection)
{
  m_selection = std::move(selection);
}

void AssetBrowserPanel::setEditable(const bool editable)
{
  m_editable = editable;
}

void AssetBrowserPanel::recomputeCache()
{
  const std::string query = [this] {
    std::string q = m_search;
    std::ranges::transform(q, q.begin(), [](const unsigned char c) { return std::tolower(c); });
    return q;
  }();

  m_cachedAssets.clear();

  for (const auto& [uuid, record] : m_assetRegistry->getAssets())
  {
    if (!m_filter.matches(record.type))
    {
      continue;
    }

    if (!query.empty())
    {
      std::string lowered = displayName(record);
      std::ranges::transform(lowered, lowered.begin(), [](const unsigned char c) { return std::tolower(c); });

      if (lowered.find(query) == std::string::npos)
      {
        continue;
      }
    }

    m_cachedAssets.emplace_back(uuid, record);
  }

  const auto ciNameLess = [](const std::string& l, const std::string& r) {
    return std::ranges::lexicographical_compare(l, r, [](const char x, const char y) {
      return std::tolower(static_cast<unsigned char>(x)) < std::tolower(static_cast<unsigned char>(y));
    });
  };

  std::ranges::sort(m_cachedAssets, [this, &ciNameLess](const auto& a, const auto& b) {
    const std::string nameA = displayName(a.second);
    const std::string nameB = displayName(b.second);

    switch (m_sortType)
    {
      case SortType::NameDescending:
        return ciNameLess(nameB, nameA);
      case SortType::Type:
      {
        // Group by type label, then by name within each type.
        const std::string typeA = assetTypeLabel(a.second.type);
        const std::string typeB = assetTypeLabel(b.second.type);
        return typeA != typeB ? ciNameLess(typeA, typeB) : ciNameLess(nameA, nameB);
      }
      case SortType::NameAscending:
      default:
        return ciNameLess(nameA, nameB);
    }
  });

  m_lastRegistryVersion = m_assetRegistry->getVersion();
  m_dirty = false;
}

const char* AssetBrowserPanel::assetTypeLabel(const AssetType type)
{
  return assetDisplay::typeLabel(type);
}

std::string AssetBrowserPanel::displayName(const AssetRecord& record)
{
  return assetDisplay::name(record);
}

void AssetBrowserPanel::displayGui()
{
  const bool shown = ImGui::Begin("Assets");

  displaySearchRow();

  displayFilterChips();

  ImGui::Separator();

  // Dirty from registry changes or filter/sort/search changes.
  if (m_assetRegistry->getVersion() != m_lastRegistryVersion)
  {
    m_dirty = true;
  }

  if (m_dirty)
  {
    recomputeCache();
  }

  // Grid: manual wrapping (auto-fill columns with a min tile width, stretched to fill) with even
  // gutters both directions, matching the mockup's CSS grid. Tiles are placed at absolute positions so
  // the card->label spacing stays independent of the inter-tile gap.
  const float contentScale = m_assetCache->getRenderer()->getWindow()->getContentScale();
  const float gap = 14.0f * contentScale;
  const float minTile = 132.0f * contentScale;
  const float available = ImGui::GetContentRegionAvail().x;

  const int columns = std::max(1, static_cast<int>((available + gap) / (minTile + gap)));
  const float tileWidth = (available - gap * static_cast<float>(columns - 1)) / static_cast<float>(columns);
  const float cellHeight = tileWidth + ImGui::GetStyle().ItemSpacing.y + ImGui::GetTextLineHeight();

  const ImVec2 origin = ImGui::GetCursorScreenPos();

  displayTiles({ origin, columns, tileWidth, cellHeight, gap, available }, shown);

  startRequestedImport();
  openRequestedRagdoll();

  if (!ImGui::GetDragDropPayload())
  {
    m_draggedAsset.reset();
  }

  const int index = static_cast<int>(m_cachedAssets.size());

  // Reserve the full grid extent so scrolling + the window content region are correct.
  if (index > 0)
  {
    const int rows = (index + columns - 1) / columns;
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy(ImVec2(available, static_cast<float>(rows) * cellHeight + static_cast<float>(rows - 1) * gap));
  }

  if (ImGui::BeginPopupContextWindow("##AssetGridMenu",
                                     ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems))
  {
    displayCreateItems();
    ImGui::EndPopup();
  }

  ImGui::End();

  // Open + draw the create-asset modal at the top level (the menu only flags it). Opening it from
  // inside a title bar menu is unreliable.
  if (m_flow->takeOpenRequest())
  {
    ImGui::OpenPopup("Create Asset");
  }

  displayCreateAssetPopup();

  if (m_terrainFlow->takeOpenRequest())
  {
    ImGui::OpenPopup("Create Terrain");
  }

  displayCreateTerrainPopup();
}

void AssetBrowserPanel::displayTiles(const GridLayout& grid, const bool shown) const
{
  const float rowPitch = grid.cellHeight + grid.gap;
  const auto* drawList = ImGui::GetWindowDrawList();
  const ImVec2 clipMin = drawList->GetClipRectMin();
  const ImVec2 clipMax = drawList->GetClipRectMax();

  // A tile outside the clip rectangle would draw and take input nowhere, so only the rows in it are drawn.
  AssetGridRows rows;
  if (shown && grid.origin.x < clipMax.x && grid.origin.x + grid.width > clipMin.x)
  {
    rows = assetGridRowsInView(static_cast<int>(m_cachedAssets.size()), grid.columns, rowPitch, grid.cellHeight,
                               grid.origin.y, clipMin.y, clipMax.y);
  }

  int index = -1;
  for (const auto& [uuid, record] : m_cachedAssets)
  {
    ++index;

    const int row = index / grid.columns;
    const int col = index % grid.columns;

    // The tile being dragged stays, or scrolling it away would drop its drag preview.
    if (!rows.contains(row) && !(m_draggedAsset && *m_draggedAsset == uuid))
    {
      continue;
    }

    ImGui::SetCursorScreenPos(ImVec2(grid.origin.x + static_cast<float>(col) * (grid.tileWidth + grid.gap),
                                     grid.origin.y + static_cast<float>(row) * rowPitch));

    ImGui::PushID(uuids::to_string(uuid).c_str());
    ImGui::BeginGroup();
    displayAsset(uuid, record, grid.tileWidth, displayName(record), shown);
    ImGui::EndGroup();
    ImGui::PopID();
  }
}

void AssetBrowserPanel::displaySearchRow()
{
  // "+", the search box and the sort combo share a row: the search box fills it.
  constexpr float sortWidth = 200.0f;
  constexpr float gap = 10.0f;
  const float createButtonWidth = ImGui::GetFrameHeight();
  const float searchWidth =
    std::max(120.0f, ImGui::GetContentRegionAvail().x - sortWidth - createButtonWidth - 2.0f * gap);

  ImGui::BeginDisabled(!m_editable);
  if (ImGui::Button("+", ImVec2(createButtonWidth, 0.0f)))
  {
    ImGui::OpenPopup("##CreateAssetMenu");
  }
  ImGui::EndDisabled();

  if (ImGui::BeginPopup("##CreateAssetMenu"))
  {
    displayCreateItems();
    ImGui::EndPopup();
  }

  ImGui::SameLine(0.0f, gap);
  if (gc::searchField("##Search", m_search, sizeof(m_search), "Search assets", searchWidth))
  {
    m_dirty = true;
  }

  ImGui::SameLine(0.0f, gap);
  ImGui::SetNextItemWidth(sortWidth);
  const char* sortLabel = m_sortType == SortType::NameAscending  ? "Name (A-Z)"
                        : m_sortType == SortType::NameDescending ? "Name (Z-A)"
                                                                 : "Type";
  if (ImGui::BeginCombo("##Sort", sortLabel))
  {
    if (ImGui::Selectable("Name (A-Z)", m_sortType == SortType::NameAscending))
    {
      m_sortType = SortType::NameAscending;
      m_dirty = true;
    }
    if (ImGui::Selectable("Name (Z-A)", m_sortType == SortType::NameDescending))
    {
      m_sortType = SortType::NameDescending;
      m_dirty = true;
    }
    if (ImGui::Selectable("Type", m_sortType == SortType::Type))
    {
      m_sortType = SortType::Type;
      m_dirty = true;
    }
    ImGui::EndCombo();
  }
}

void AssetBrowserPanel::displayFilterChips()
{
  constexpr float gap = 16.0f;
  const float availWidth = ImGui::GetContentRegionAvail().x;

  // The label sits inline with its chips, which wrap at the panel's edge.
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::t2, "Filter");
  float usedWidth = ImGui::CalcTextSize("Filter").x;

  const auto chip = [&](const char* label, bool& selected)
  {
    const auto placement = placeOnLine(usedWidth, gap, gc::accentCheckboxCompactWidth(label), availWidth);
    if (placement.sameLine)
    {
      ImGui::SameLine(0.0f, gap);
    }
    usedWidth = placement.usedWidth;

    return gc::accentCheckboxCompact(label, &selected);
  };

  bool allSelected = m_filter.empty();
  if (chip("All", allSelected))
  {
    m_filter.clear();
    m_dirty = true;
  }

  for (const auto& [type, label] : kAssetTypeLabels)
  {
    bool selected = m_filter.isActive(type);
    if (chip(label, selected))
    {
      m_filter.set(type, selected);
      m_dirty = true;
    }
  }
}

void AssetBrowserPanel::displayAsset(const uuids::uuid& uuid, const AssetRecord& record, const float cellSize,
                                     const std::string& name, const bool shown) const
{
  // Per-type icon + accent color for the card (textures and models instead show their thumbnail once it is ready).
  const gc::SecIcon icon = assetDisplay::icon(record.type);
  const ImVec4 iconCol = assetDisplay::color(record.type);

  std::optional<TextureThumbnails::Tile> ready;
  auto* thumbnails = m_assetCache->thumbnails();
  if (thumbnails && assetDisplay::hasThumbnail(record.type) && shown &&
      ImGui::IsRectVisible(ImVec2(cellSize, cellSize)))
  {
    ready = thumbnails->tile(uuids::to_string(uuid), record.path);
  }
  const TextureThumbnails::Tile image = ready.value_or(TextureThumbnails::Tile{});
  const gc::ThumbRegion region{ ImVec2(image.uv.u0, image.uv.v0), ImVec2(image.uv.u1, image.uv.v1), image.aspect };

  // Selecting an asset is a view action (not a mutation), so it stays available on a read-only server.
  const bool selected = m_selection && m_selection->assetUUID() == uuid;
  if (gc::assetCard(cellSize, static_cast<ImTextureID>(image.texture), icon, iconCol, assetTypeLabel(record.type),
                    iconCol, selected, region) &&
      m_selection)
  {
    // Writes the shared selection slot: this deselects any object (and clears any other asset), since
    // there is a single selection at a time.
    m_selection->selectAsset(uuid);
  }

  displaySummaryTooltip(uuid);

  // Double-click a scene tile to make it the active scene. Switching the active scene is a server-side
  // mutation, so it's only available when the server is editable (a read-only viewer follows the
  // server's current scene).
  if (m_editable && record.type == AssetType::Scene && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
  {
    if (m_onLoadScene)
    {
      m_onLoadScene(uuid);
    }
  }

  displayTileMenu(uuid, record);

  // Drag source for every type with a payload id, tagged by type so only the right drop target accepts it. Only
  // when editable: assigning an asset to a component is a mutation, and ImGui::BeginDisabled does not
  // block drag-drop targets, so suppressing the source here is what actually makes those slots read-only.
  if (const char* payloadId = m_editable ? assetDragDrop::payloadId(record.type) : nullptr)
  {
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID))
    {
      const std::string uuidStr = uuids::to_string(uuid);
      ImGui::SetDragDropPayload(payloadId, uuidStr.c_str(), uuidStr.size());
      m_draggedAsset = uuid;
      ImGui::TextUnformatted(name.c_str());
      ImGui::EndDragDropSource();
    }
  }

  gc::assetCardLabel(name.c_str(), cellSize);
}

void AssetBrowserPanel::displaySummaryTooltip(const uuids::uuid& uuid) const
{
  if (!ImGui::IsItemHovered() || ImGui::GetDragDropPayload() || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup))
  {
    return;
  }

  if (const auto summary = animationAssetDetails::tileSummary(*m_assetRegistry, uuid); !summary.empty())
  {
    ImGui::SetTooltip("%s", summary.c_str());
  }
}

void AssetBrowserPanel::displayTileMenu(const uuids::uuid& uuid, const AssetRecord& record) const
{
  constexpr const char* menu = "##assetTileMenu";
  // Asked only of the tile it concerns: telling whether a model is rigged hashes its uuid.
  if (!ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup) && !ImGui::IsPopupOpen(menu))
  {
    return;
  }

  const bool skeleton = record.type == AssetType::Skeleton;
  if (!skeleton && !(m_editable && RigImportFlow::canImportAsRig(*m_assetRegistry, uuid)))
  {
    return;
  }

  if (ImGui::BeginPopupContextItem(menu))
  {
    if (ImGui::MenuItem(skeleton ? "Import clips..." : "Import as rig", nullptr, false, m_editable))
    {
      m_importRequest = uuid;
    }
    if (skeleton)
    {
      displayRagdollMenuItem(uuid);
    }
    ImGui::EndPopup();
  }
}

void AssetBrowserPanel::displayRagdollMenuItem(const uuids::uuid& skeleton) const
{
  const bool exists = ragdollForSkeleton(*m_assetRegistry, skeleton).has_value();

  // Looking at a ragdoll changes nothing, so a read-only view may.
  if (ImGui::MenuItem(exists ? "Edit ragdoll" : "Create ragdoll", nullptr, false, exists || m_editable))
  {
    m_ragdollRequest = skeleton;
  }
}

void AssetBrowserPanel::openRequestedRagdoll()
{
  const auto uuid = std::exchange(m_ragdollRequest, std::nullopt);
  const auto skeleton = uuid ? m_assetRegistry->skeleton(*uuid) : nullptr;
  if (!skeleton)
  {
    return;
  }

  auto ragdoll = ragdollForSkeleton(*m_assetRegistry, *uuid);
  if (!ragdoll && m_editable && m_onAddAsset)
  {
    m_onAddAsset(newRagdollAsset(skeleton->model, skeleton->skeleton));
    ragdoll = ragdollForSkeleton(*m_assetRegistry, *uuid);
  }

  if (ragdoll && m_selection)
  {
    m_selection->selectAsset(*ragdoll);
  }
}

void AssetBrowserPanel::startRequestedImport()
{
  const auto uuid = std::exchange(m_importRequest, std::nullopt);
  const auto* record = uuid ? m_assetRegistry->getByUUID(*uuid) : nullptr;
  if (!record)
  {
    return;
  }

  if (record->type == AssetType::Skeleton)
  {
    if (const auto picked = pickFile({ { "glTF Models", "glb,gltf" } }))
    {
      m_rigImports->requestClips(*uuid, pathFromUtf8(picked->c_str()));
    }
  }
  else if (const auto file = resolveAssetPath(m_assetCache->getProjectRoot(), record->path))
  {
    m_rigImports->requestAsRig(record->path, *file);
  }
  else if (m_onImportWarning)
  {
    m_onImportWarning("Model '" + displayName(*record) + "': its path leaves the project folder.");
  }
}

void AssetBrowserPanel::displayMenuItems()
{
  // The popup itself is opened/drawn from displayGui at the top level (not here, inside the menu), where
  // ImGui popups behave reliably - the items only record the request.
  displayCreateItems();
}

void AssetBrowserPanel::displayCreateItems()
{
  const auto beginCreate = [this](const AssetCreateFlow::Type type, const std::string& source,
                                  const std::string& defaultName) {
    m_flow->begin(type, source, defaultName);
  };

  auto labeledSeparator = [](const char* label)
  {
    ImGui::Spacing();
    ImGui::TextColored(theme::t3, "%s", label);
    ImGui::Separator();
    ImGui::Spacing();
  };

  labeledSeparator("Import");

  // Creating assets adds them to the authoritative project, so it's disabled on a read-only server.
  ImGui::BeginDisabled(!m_editable);

  if (ImGui::MenuItem("Import Model"))
  {
    if (const auto picked = pickFile({ { "3D Models", "glb,gltf,obj,fbx" } }))
    {
      beginCreate(AssetCreateFlow::Type::Model, *picked, std::filesystem::path(*picked).stem().string());
    }
  }

  if (ImGui::MenuItem("Import Texture"))
  {
    if (const auto picked = pickFile({ { "Images", "png,jpg,jpeg,tga,bmp" } }))
    {
      beginCreate(AssetCreateFlow::Type::Texture, *picked, std::filesystem::path(*picked).stem().string());
    }
  }

  if (ImGui::MenuItem("Import Audio"))
  {
    const std::string extensions = droppedFiles::audioPickerFilter();
    if (const auto picked = pickFile({ { "Sounds", extensions.c_str() } }))
    {
      beginCreate(AssetCreateFlow::Type::Audio, *picked, std::filesystem::path(*picked).stem().string());
    }
  }

  labeledSeparator("Create");

  if (ImGui::MenuItem("New Scene"))
  {
    beginCreate(AssetCreateFlow::Type::Scene, "", assetNaming::uniqueSceneName(*m_assetRegistry, "New Scene"));
  }

  if (ImGui::MenuItem("New Prefab"))
  {
    beginCreate(AssetCreateFlow::Type::Prefab, "", assetNaming::uniquePrefabName(*m_assetRegistry, "New Prefab"));
  }

  if (ImGui::MenuItem("New Particle Effect"))
  {
    beginCreate(AssetCreateFlow::Type::ParticleEffect, "",
                assetNaming::uniqueParticleEffectName(*m_assetRegistry, "New Particle Effect"));
  }

  if (ImGui::MenuItem("New Physics Material"))
  {
    beginCreate(AssetCreateFlow::Type::PhysicsMaterial, "",
                assetNaming::uniquePhysicsMaterialName(*m_assetRegistry, "New Physics Material"));
  }

  if (ImGui::MenuItem("New Script"))
  {
    beginCreate(AssetCreateFlow::Type::Script, "",
                assetNaming::uniqueScriptName(*m_assetRegistry, "NewScript", [this](const std::string& name) {
                  return scriptFileExists(m_assetCache->getProjectRoot(), name);
                }));
  }

  ImGui::BeginDisabled(!m_onCreateTerrain);
  if (ImGui::MenuItem("New Terrain"))
  {
    // A template is never written, so its terrain would have nowhere to be saved: ask for Save As first.
    const bool writesBlocked = m_blockWrites && m_blockWrites();
    if (TerrainCreateFlow::gate(writesBlocked) == TerrainCreateGate::proceed)
    {
      m_terrainFlow->begin(*m_assetRegistry);
      std::strncpy(m_terrainName, m_terrainFlow->request().name.c_str(), sizeof(m_terrainName) - 1);
    }
  }
  ImGui::EndDisabled();

  ImGui::EndDisabled();
}

void AssetBrowserPanel::displayCreateAssetPopup()
{
  if (!ImGui::BeginPopupModal("Create Asset", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
  {
    return;
  }

  // Reserve a consistent width so the auto-resized popup doesn't jump between sources/names.
  ImGui::Dummy(ImVec2(320.0f, 0.0f));

  auto& pending = m_flow->pending();

  if (!pending.sourcePath.empty())
  {
    gc::rowLabel("Source");
    ImGui::TextColored(theme::t1, "%s", std::filesystem::path(pending.sourcePath).filename().string().c_str());
  }

  gc::rowLabel("Name");
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  if (ImGui::IsWindowAppearing())
  {
    ImGui::SetKeyboardFocusHere();
  }
  ImGui::InputText("##name", pending.name, sizeof(pending.name), ImGuiInputTextFlags_AutoSelectAll);

  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 320.0f);
  if (!m_flow->error().empty())
  {
    ImGui::TextColored(theme::danger, "%s", m_flow->error().c_str());
  }
  if (const std::string target = m_flow->clashTarget(); !target.empty())
  {
    ImGui::TextColored(theme::t1, "%s already exists. %s", target.c_str(),
                       m_flow->clashReplaceable()
                         ? "A replaced file cannot be brought back with undo."
                         : "It holds something else, so it cannot be replaced.");
  }
  ImGui::PopTextWrapPos();

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  displayCreateButtons();

  ImGui::EndPopup();
}

void AssetBrowserPanel::displayCreateButtons()
{
  const bool clash = !m_flow->clashTarget().empty();

  // Accent confirm; neutral cancel (mirrors the Scene Status Start button).
  ImGui::PushStyleColor(ImGuiCol_Button, theme::accent);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::v4(60, 200, 224));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::v4(60, 200, 224));
  ImGui::PushStyleColor(ImGuiCol_Text, theme::onAcc);
  // Enter never answers the clash question.
  if (!clash && (ImGui::Button("Create", ImVec2(120, 0)) || ImGui::IsKeyPressed(ImGuiKey_Enter, false)))
  {
    confirmCreate(std::nullopt);
  }
  if (clash && m_flow->clashReplaceable() && ImGui::Button("Replace", ImVec2(120, 0)))
  {
    confirmCreate(ImportClashChoice::replace);
  }
  ImGui::PopStyleColor(4);

  if (clash)
  {
    if (m_flow->clashReplaceable())
    {
      ImGui::SameLine();
    }
    if (ImGui::Button("Keep both", ImVec2(120, 0)))
    {
      confirmCreate(ImportClashChoice::keepBoth);
    }
  }

  ImGui::SameLine();
  if (ImGui::Button("Cancel", ImVec2(120, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
  {
    m_flow->cancel();
    ImGui::CloseCurrentPopup();
  }
}

void AssetBrowserPanel::confirmCreate(const std::optional<ImportClashChoice> choice)
{
  const auto fileExists = [this](const std::string& name) {
    return scriptFileExists(m_assetCache->getProjectRoot(), name);
  };

  if (!m_flow->validateSource())
  {
    Log::warn(LogCategory::editor,
              "Import refused '" + m_flow->pending().sourcePath + "': " + m_flow->error());
    return;
  }

  if (!m_flow->validate(*m_assetRegistry, fileExists))
  {
    return;
  }

  try
  {
    if (!commitAsset(choice))
    {
      return;
    }

    ImGui::CloseCurrentPopup();
  }
  catch (const std::exception& e)
  {
    Log::warn(LogCategory::editor, std::string("Could not create the asset: ") + e.what());
    m_flow->commitFailed(e.what());
  }

  // Outside the boundary: the asset is created and sent by now, so a failure here is not a failed
  // create and must not reopen the form.
  activateCreatedScene();
}

bool AssetBrowserPanel::commitAsset(const std::optional<ImportClashChoice> choice)
{
  if (!m_onAddAsset)
  {
    return true;
  }

  const auto type = m_flow->pending().type;
  if (AssetCreateFlow::writesFiles(type) && m_blockWrites && m_blockWrites())
  {
    m_flow->cancel();
    return true;
  }

  if (type == AssetCreateFlow::Type::None)
  {
    return true;
  }

  const std::string name = m_flow->pending().name;
  const auto assetUUID = newUuid();
  const auto& root = m_assetCache->getProjectRoot();

  switch (type)
  {
    case AssetCreateFlow::Type::Model:
    case AssetCreateFlow::Type::Texture:
    case AssetCreateFlow::Type::Audio:
    {
      const auto kind = AssetCreateFlow::importKindOf(type);
      const auto plans =
        importBatch::plan(root, { { pathFromUtf8(m_flow->pending().sourcePath.c_str()), name, kind } },
                          recordedAssetPaths(*m_assetRegistry));
      const auto& plan = plans.front();
      if (!plan.error.empty())
      {
        throw std::runtime_error(plan.error);
      }

      if (importBatch::mustAsk(plan, choice))
      {
        m_flow->holdClash(plan.target, plan.replaceable);
        return false;
      }

      const auto outcome = importBatch::run(plans, choice);
      if (!outcome.failures.empty())
      {
        throw std::runtime_error(outcome.failures.front());
      }

      publishImport(outcome.imported.front());
      m_flow->committed(assetUUID);
      return true;
    }
    case AssetCreateFlow::Type::Script:
    {
      if (root.empty())
      {
        throw std::runtime_error("The project has no folder. Save it to one first.");
      }

      const auto directory = AssetCreateFlow::scriptDirectory(root);
      std::filesystem::create_directories(directory);

      std::ofstream out(directory / (name + ".cs"));
      out <<
        "using System;\n"
        "using System.Numerics;\n"
        "using ScriptBridge;\n\n"
        "public class " << name << " : ScriptBase\n"
        "{\n"
        "    public override void start() {}\n"
        "    public override void fixedUpdate(float dt) {}\n"
        "    public override void variableUpdate() {}\n"
        "    public override void stop() {}\n"
        "}\n";
      break;
    }
    default:
      break;
  }

  m_onAddAsset(m_flow->addAssetJson(assetUUID, "", uuids::to_string(newUuid())));
  m_flow->committed(assetUUID);
  return true;
}

void AssetBrowserPanel::publishImport(const ImportedFile& file)
{
  if (file.kind == ImportKind::model && m_onImportWarning)
  {
    for (const auto& warning : modelMeshWarnings(file.source))
    {
      m_onImportWarning(warning);
    }
  }

  const bool kept = AssetCreateFlow::keepsRecord(*m_assetRegistry, file.path);
  if (kept)
  {
    m_assetCache->requestAssetReset();
  }

  if (file.kind == ImportKind::model && RigImportFlow::reads(pathFromUtf8(file.path.c_str())))
  {
    m_rigImports->request(*m_assetRegistry, file.path,
                          m_assetCache->getProjectRoot() / pathFromUtf8(file.path.c_str()));
  }
  else if (!kept && m_onAddAsset)
  {
    m_onAddAsset(AssetCreateFlow::importedAssetJson(newUuid(), file.path, file.kind));
  }
}

void AssetBrowserPanel::pollImports()
{
  while (const auto result = m_rigImports->poll(*m_assetRegistry, m_editable))
  {
    for (const auto& warning : result->plan.warnings)
    {
      if (m_onImportWarning)
      {
        m_onImportWarning(warning);
      }
    }

    if (!result->plan.ops.empty() && m_onAssetOps)
    {
      m_onAssetOps(result->plan.ops);
    }
  }

  if (const auto answer = m_shareDialog->display(m_rigImports->question(*m_assetRegistry)))
  {
    m_rigImports->answer(answer->question, answer->skeleton);
  }
}

void AssetBrowserPanel::cancelImports()
{
  m_rigImports->cancel();
}

bool AssetBrowserPanel::hasPendingImports() const
{
  return m_rigImports->hasPending();
}

void AssetBrowserPanel::activateCreatedScene()
{
  const auto scene = m_flow->takeSceneToActivate();
  if (!scene.has_value())
  {
    return;
  }

  const auto sceneUUID = scene.value();

  // Registering a scene only makes it appear in the browser, so without this "New Scene" left the
  // previous scene loaded - its objects still in the hierarchy and still rendered - and reaching the
  // empty one meant finding its tile and double-clicking it. The load is sent after the registration,
  // so the server has the scene by the time it is asked to switch.
  if (m_onLoadScene)
  {
    m_onLoadScene(sceneUUID);
  }

  // Matches what the double-click path leaves behind: it selects the scene tile on the way in, so the
  // outgoing scene's object selection does not survive the switch.
  if (m_selection)
  {
    m_selection->selectAsset(sceneUUID);
  }
}

void AssetBrowserPanel::displayCreateTerrainPopup()
{
  if (!ImGui::BeginPopupModal("Create Terrain", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
  {
    return;
  }

  ImGui::Dummy(ImVec2(360.0f, 0.0f));

  // Enter and Escape also end a text entry in a numeric field, so they only act on the form when no field is being
  // edited or the name field is the one that is.
  const bool anyItemActive = ImGui::IsAnyItemActive();

  auto& request = m_terrainFlow->request();

  gc::rowLabel("Name");
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  if (ImGui::IsWindowAppearing())
  {
    ImGui::SetKeyboardFocusHere();
  }
  ImGui::InputText("##terrainName", m_terrainName, sizeof(m_terrainName), ImGuiInputTextFlags_AutoSelectAll);
  const bool formKeys = !anyItemActive || ImGui::IsItemActive();

  gc::rowLabel("Shape");
  if (ImGui::RadioButton("Flat", !request.fromHeightmap))
  {
    request.fromHeightmap = false;
  }
  ImGui::SameLine();
  if (ImGui::RadioButton("Heightmap", request.fromHeightmap))
  {
    request.fromHeightmap = true;
  }

  gc::labeledDrag("Voxel size (m)", &request.voxelSizeMeters, 0.05f);

  if (request.fromHeightmap)
  {
    gc::rowLabel("Image");
    if (ImGui::Button("Choose..."))
    {
      if (const auto picked = pickFile({ { "Images", "png,jpg,jpeg,tga,bmp" } }))
      {
        request.heightmapPath = *picked;
      }
    }
    ImGui::SameLine();
    const std::string imageName =
      request.heightmapPath.empty() ? "None" : pathToUtf8(pathFromUtf8(request.heightmapPath.c_str()).filename());
    ImGui::TextColored(theme::t1, "%s", imageName.c_str());

    gc::labeledDrag("Height scale (m)", &request.heightScaleMeters, 0.5f);
    ImGui::TextColored(theme::t3, "The footprint follows the image: its size in pixels times the voxel size.");
  }
  else
  {
    gc::labeledDrag("Footprint (m)", &request.footprintMeters, 1.0f);
  }

  if (const std::string estimate = terrainCreate::estimateText(request); !estimate.empty())
  {
    ImGui::TextColored(theme::t3, "%s", estimate.c_str());
  }

  if (!m_terrainFlow->error().empty())
  {
    ImGui::TextColored(theme::danger, "%s", m_terrainFlow->error().c_str());
  }

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  ImGui::PushStyleColor(ImGuiCol_Button, theme::accent);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::v4(60, 200, 224));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::v4(60, 200, 224));
  ImGui::PushStyleColor(ImGuiCol_Text, theme::onAcc);
  if (ImGui::Button("Create", ImVec2(120, 0)) || (formKeys && ImGui::IsKeyPressed(ImGuiKey_Enter, false)))
  {
    if (commitTerrain())
    {
      ImGui::CloseCurrentPopup();
    }
  }
  ImGui::PopStyleColor(4);

  ImGui::SameLine();
  if (ImGui::Button("Cancel", ImVec2(120, 0)) || (formKeys && ImGui::IsKeyPressed(ImGuiKey_Escape)))
  {
    m_terrainFlow->cancel();
    ImGui::CloseCurrentPopup();
  }

  ImGui::EndPopup();
}

bool AssetBrowserPanel::commitTerrain()
{
  if (!m_onCreateTerrain)
  {
    return false;
  }

  if (!m_editable)
  {
    m_terrainFlow->fail("The server is not editable right now, so a terrain cannot be created.");
    return false;
  }

  auto& request = m_terrainFlow->request();
  request.name = m_terrainName;

  auto result = terrainCreate::generateTerrain(request, *m_assetRegistry, newUuid());
  if (!result.terrain)
  {
    m_terrainFlow->fail(result.error);
    return false;
  }

  try
  {
    m_onCreateTerrain(std::move(*result.terrain));
  }
  catch (const std::exception& e)
  {
    m_terrainFlow->fail(e.what());
    return false;
  }

  m_terrainFlow->cancel();
  return true;
}
