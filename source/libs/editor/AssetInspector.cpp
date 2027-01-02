#include "AssetInspector.h"
#include "AnimationAssetInspector.h"
#include "AssetDisplay.h"
#include "AssetNaming.h"
#include "AssetRemovalNote.h"
#include "GuiComponents.h"
#include "ModalPopups.h"
#include "ModelPreview.h"
#include "NameInput.h"
#include "ObjectInspector.h"
#include "components/ModelShapeFromCache.h"
#include "ParticleEffectInspector.h"
#include "PrefabBodyEdits.h"
#include "RagdollInspector.h"
#include "components/AssetSlot.h"
#include <GpuAssetCache.h>
#include <ProjectPaths.h>
#include <Replication.h>
#include <TexturePreview.h>
#include <ThumbnailPageLoader.h>
#include <assets/AssetRegistry.h>
#include <assets/ScriptClassAssets.h>
#include <objects/Object.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/window/Window.h>
#include <VulkanEngine/components/assets/textures/Texture2D.h>
#include <VulkanEngine/components/assets/objects/Model.h>
#include <stb_image.h>
#include <nlohmann/json.hpp>
#include <imgui.h>
#include <algorithm>
#include <exception>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>

AssetInspector::AssetInspector(std::shared_ptr<GpuAssetCache> assetCache,
                               std::shared_ptr<ComponentRegistry> componentRegistry,
                               std::shared_ptr<ComponentEditor> componentEditor)
  : m_assetCache(std::move(assetCache)),
    m_componentRegistry(std::move(componentRegistry)),
    m_prefabEdits(std::make_unique<PrefabBodyEdits>(m_componentRegistry)),
    m_prefabInspector(std::make_unique<ObjectInspector>(std::move(componentEditor))),
    m_particleEffectInspector(std::make_unique<ParticleEffectInspector>(m_assetCache)),
    m_animationInspector(std::make_unique<AnimationAssetInspector>()),
    m_ragdollInspector(std::make_unique<RagdollInspector>()),
    // The thumbnails' page loader, which loads any image file and releases it through the engine.
    m_texturePreview(std::make_unique<TexturePreview>(makeThumbnailPageLoader(m_assetCache->getRenderer())))
{
  // The reused inspector edits a detached object, so its edits must apply locally rather than travel to the
  // server. A value edit already mutated the component in place - just mark the body dirty. A structural
  // edit is queued and applied after display() returns (applying it now would mutate the component map
  // mid-iteration). Neither sends immediately; displayPrefabBody coalesces the send (see PrefabBodyEdits).
  m_prefabInspector->setEditCallback([this](const uuids::uuid&, const std::shared_ptr<Component>&) {
    m_prefabEdits->markValueEdit();
  });
  m_prefabInspector->setSceneEditCallback([this](const nlohmann::json& edit) {
    m_prefabEdits->queueStructuralEdit(edit);
  });

  m_prefabEdits->setCommitCallback([this] {
    m_prefabInspector->commitPendingEdit();
  });

  m_prefabInspector->setModelShapeReader(modelShapeReader(m_assetCache));

  // No viewport highlight for a detached prefab body.
  m_prefabInspector->setShowHighlightToggle(false);
}

// Defined here (not defaulted in the header) so the inspector/body unique_ptrs see their complete types.
AssetInspector::~AssetInspector() = default;

void AssetInspector::setLoadSceneCallback(LoadSceneCallback callback)
{
  m_onLoadScene = std::move(callback);
}

void AssetInspector::setRenameCallback(RenameCallback callback)
{
  m_onRename = std::move(callback);
}

void AssetInspector::setRemoveCallback(RemoveCallback callback)
{
  m_onRemove = std::move(callback);
}

void AssetInspector::setReferenceCountCallback(ReferenceCountCallback callback)
{
  m_onReferenceCount = std::move(callback);
}

void AssetInspector::setUpdatePrefabBodyCallback(UpdatePrefabBodyCallback callback)
{
  m_prefabEdits->setSendCallback(std::move(callback));
}

void AssetInspector::setModelPreview(std::shared_ptr<ModelPreview> preview)
{
  m_modelPreview = std::move(preview);
}

bool AssetInspector::hasUnsentEdit() const
{
  return m_particleEffectInspector->hasPendingEdit() || m_physicsMaterialEdits.hasPendingChange() ||
         m_ragdollInspector->hasPendingEdit();
}

void AssetInspector::setParticleEffectCallbacks(PreviewParticleEffectCallback preview,
                                                CommitParticleEffectCallback commit)
{
  m_particleEffectInspector->setPreviewCallback(std::move(preview));
  m_particleEffectInspector->setCommitCallback(std::move(commit));
}

void AssetInspector::setAssetBodyCallback(const AssetBodyCallback& callback)
{
  const auto ofType = [&callback](const AssetType type) {
    return [callback, type](const uuids::uuid& assetUUID, const std::string& name, const std::string& body) {
      callback(type, assetUUID, name, body);
    };
  };

  m_physicsMaterialEdits.setCommitCallback(ofType(AssetType::PhysicsMaterial));
  m_ragdollInspector->setCommitCallback(ofType(AssetType::Ragdoll));
}

void AssetInspector::setAssetRegistry(const AssetRegistry* registry)
{
  m_assetRegistry = registry;
  m_particleEffectInspector->setAssetRegistry(registry);
  m_ragdollInspector->setAssetRegistry(registry);
  m_animationInspector->setAssetRegistry(registry);
  m_prefabInspector->setAssetRegistry(registry);
}

namespace {
  // Whether the asset is a flat file asset (or prefab) the registry owns, so it takes a display-name
  // override and can be deleted from here. A Scene record is regenerated from the SceneManager on every
  // snapshot, so a scene rename changes the scene's real name instead (displaySceneNameField).
  bool isRenamable(const AssetType type)
  {
    return type == AssetType::Model || type == AssetType::Texture || type == AssetType::Script
        || type == AssetType::Audio || carriesBody(type);
  }

  bool isDeletable(const AssetType type)
  {
    return isRenamable(type) || type == AssetType::Scene;
  }
}

void AssetInspector::setEditable(const bool editable)
{
  m_editable = editable;
  m_prefabInspector->setEditable(editable);
  m_particleEffectInspector->setEditable(editable);
  m_ragdollInspector->setEditable(editable);
}

void AssetInspector::setSceneStopped(const bool stopped)
{
  m_sceneStopped = stopped;
}

void AssetInspector::displayTypeChip(const AssetRecord& record) const
{
  const char* label = assetDisplay::typeLabel(record.type);
  ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - gc::iconPillWidth(label));
  gc::iconPill(assetDisplay::icon(record.type), label, assetDisplay::color(record.type));
}

void AssetInspector::display(const AssetRecord& record, const std::optional<uuids::uuid>& activeSceneUUID)
{
  flushPendingSceneName(record.uuid);

  if (!isRenamable(record.type))
  {
    leaveAssetNameField();
  }

  if (record.type != AssetType::Prefab)
  {
    m_prefabEdits->settle();
  }

  if (record.type != AssetType::ParticleEffect)
  {
    m_particleEffectInspector->settle();
  }

  if (record.type != AssetType::PhysicsMaterial)
  {
    m_physicsMaterialEdits.settle();
  }

  if (record.type != AssetType::Ragdoll)
  {
    m_ragdollInspector->settle();
  }

  // Recompute the file metadata only when the selection changes, not every frame.
  if (!m_metaLoaded || m_metaUUID != record.uuid)
  {
    m_metaUUID = record.uuid;
    m_metaLoaded = true;
    refreshMeta(record);
  }

  displayHeader(record);

  switch (record.type)
  {
    case AssetType::Texture: displayTextureBody(record); break;
    case AssetType::Model:   displayModelBody(record);   break;
    case AssetType::Script:  displayScriptBody();         break;
    case AssetType::Scene:   displaySceneBody(record, activeSceneUUID); break;
    case AssetType::Prefab:  displayPrefabBody(record);   break;
    case AssetType::ParticleEffect: m_particleEffectInspector->display(record); break;
    case AssetType::PhysicsMaterial: displayPhysicsMaterialBody(record); break;
    case AssetType::Terrain: break;
    case AssetType::Ragdoll: m_ragdollInspector->display(record); break;
    case AssetType::Skeleton:
    case AssetType::AnimationClip: m_animationInspector->display(record); break;
    case AssetType::Audio: displayAudioBody(); break;
    default: break;
  }

  // Delete lives at the foot of the panel. The modal is drawn every frame the button is armed.
  displayDeleteButton(record, activeSceneUUID);
  displayDeleteConfirmationModal(record);

  sendQueuedRenames();
}

void AssetInspector::displayHeader(const AssetRecord& record)
{
  if (record.type == AssetType::Scene)
  {
    if (m_nameEditUUID != record.uuid)
    {
      m_nameEditUUID = record.uuid;
      const auto name = assetDisplay::name(record);
      const auto len = std::min(name.size(), m_nameEditBuffer.size() - 1);
      name.copy(m_nameEditBuffer.data(), len);
      m_nameEditBuffer[len] = '\0';
    }

    displaySceneNameField(record);
  }
  else
  {
    m_nameEditUUID.reset();

    if (isRenamable(record.type))
    {
      displayAssetNameField(record);
    }
    else
    {
      ImGui::TextColored(theme::t1, "%s", assetDisplay::name(record).c_str());
    }
  }

  ImGui::Spacing();

  gc::rowLabel("UUID");
  ImGui::PushStyleColor(ImGuiCol_Text, theme::t3);
  ImGui::TextWrapped("%s", uuids::to_string(record.uuid).c_str());
  ImGui::PopStyleColor();

  // Scenes and the body-carrying types have no file on disk (their `path` is a key), so only the file-backed
  // types show a source path.
  if (record.type != AssetType::Scene && record.type != AssetType::Terrain && !carriesBody(record.type)
      && !record.path.empty())
  {
    gc::rowLabel("Path");
    ImGui::TextColored(theme::t2, "%s", record.path.c_str());
  }
}

void AssetInspector::displayAssetNameField(const AssetRecord& record)
{
  ImGui::BeginDisabled(!m_editable);
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  auto renames = m_assetNameField.frame(record.uuid, assetDisplay::name(record), m_assetNameText, canRenameAsset(),
    [&](std::string& text) { return drawNameInput("##assetName" + uuids::to_string(record.uuid), text); });
  ImGui::EndDisabled();

  for (auto& [assetUUID, name] : renames)
  {
    m_queuedRenames.emplace_back(assetUUID, std::move(name));
  }
}

void AssetInspector::leaveAssetNameField()
{
  if (auto rename = m_assetNameField.leave(m_assetNameText, canRenameAsset()))
  {
    m_queuedRenames.emplace_back(rename->objectUUID, std::move(rename->name));
  }
}

void AssetInspector::displaySceneNameField(const AssetRecord& record)
{
  ImGui::BeginDisabled(!m_editable);
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  ImGui::InputText(("##assetName" + uuids::to_string(record.uuid)).c_str(),
                   m_nameEditBuffer.data(), m_nameEditBuffer.size());
  const bool active = ImGui::IsItemActive();
  const bool committed = ImGui::IsItemDeactivatedAfterEdit();
  ImGui::EndDisabled();

  const std::string name = m_nameEditBuffer.data();
  const auto decision = assetNaming::decideSceneNameField(record.path, name, active, committed,
                                                          isSceneNameAvailable(record.uuid, name));

  if (decision.action == assetNaming::SceneNameAction::commit)
  {
    queueSceneRename(record.uuid, name);
  }
  else if (decision.action == assetNaming::SceneNameAction::reseed)
  {
    const auto len = std::min(record.path.size(), m_nameEditBuffer.size() - 1);
    record.path.copy(m_nameEditBuffer.data(), len);
    m_nameEditBuffer[len] = '\0';
  }

  if (active && !committed && name != record.path)
  {
    m_pendingSceneName = PendingSceneName{ record.uuid, name, ImGui::GetFrameCount() };
  }
  else
  {
    m_pendingSceneName.reset();
  }

  if (decision.warning != assetNaming::SceneNameWarning::none)
  {
    ImGui::TextColored(theme::scriptAmber, "%s",
                       decision.warning == assetNaming::SceneNameWarning::blank
                         ? "A scene needs a name." : "That name is already in use.");
  }
}

bool AssetInspector::isSceneNameAvailable(const uuids::uuid& sceneUUID, const std::string& name) const
{
  return !m_assetRegistry || replication::isSceneNameAvailable(*m_assetRegistry, nullptr, sceneUUID, name);
}

void AssetInspector::queueSceneRename(const uuids::uuid& sceneUUID, const std::string& name)
{
  const auto* current = m_assetRegistry ? m_assetRegistry->getByUUID(sceneUUID) : nullptr;
  if (!current || current->type != AssetType::Scene
      || !assetNaming::shouldCommitSceneName(current->path, name, isSceneNameAvailable(sceneUUID, name)))
  {
    return;
  }

  m_queuedRenames.emplace_back(sceneUUID, name);
}

void AssetInspector::flushPendingSceneName(const uuids::uuid& shownUUID)
{
  if (m_pendingSceneName
      && assetNaming::shouldFlushPendingSceneName(m_pendingSceneName->uuid, m_pendingSceneName->frame, shownUUID,
                                                  ImGui::GetFrameCount()))
  {
    queueSceneRename(m_pendingSceneName->uuid, m_pendingSceneName->name);
    m_pendingSceneName.reset();
  }
}

void AssetInspector::sendQueuedRenames()
{
  // Applying a scene rename re-keys its registry record, so the record being drawn must not be used after it.
  auto renames = std::move(m_queuedRenames);
  m_queuedRenames.clear();

  for (const auto& [assetUUID, name] : renames)
  {
    // An asset deleted while its name was being typed has nothing left to rename.
    if (m_onRename && (!m_assetRegistry || m_assetRegistry->getByUUID(assetUUID)))
    {
      m_onRename(assetUUID, name);
    }
  }

  // The rename callback applies locally before it returns.
  m_assetNameField.releaseSent();
}

void AssetInspector::refreshMeta(const AssetRecord& record)
{
  m_fileSize.clear();
  m_haveImageSize = false;
  m_imageWidth = 0;
  m_imageHeight = 0;
  m_haveMeshStats = false;
  m_vertexCount = 0;
  m_indexCount = 0;
  m_haveScriptSource = false;
  m_scriptSource.clear();

  // Only file-backed types have a path on disk; scenes and the body-carrying types keep a key there.
  if (record.type == AssetType::Scene || record.type == AssetType::Terrain || carriesBody(record.type)
      || record.path.empty())
  {
    return;
  }

  const auto resolved = resolveAssetPath(m_assetCache->getProjectRoot(), record.path);
  if (!resolved)
  {
    return;
  }

  if (const auto size = assetDisplay::fileSize(*resolved))
  {
    m_fileSize = *size;
  }

  // The GPU texture doesn't expose its extent, so read the dimensions straight from the file header
  // (stbi_info decodes no pixels). Degrades gracefully when the file isn't reachable editor-side.
  if (record.type == AssetType::Texture)
  {
    int comp = 0;
    m_haveImageSize = stbi_info(resolved->string().c_str(), &m_imageWidth, &m_imageHeight, &comp) != 0;
  }

  // Mesh stats come from the loaded vke::Model. The engine may have to read a large model's arrays again, so this is
  // done once per selection.
  if (record.type == AssetType::Model)
  {
    try
    {
      if (const auto model = m_assetCache->getModel(record.uuid))
      {
        m_vertexCount = model->getVertices().size();
        m_indexCount = model->getIndices().size();
        m_haveMeshStats = true;
      }
    }
    catch (const std::exception&)
    {
      // The model file may be unreachable editor-side; leave the stats unshown.
    }
  }

  // Read the script source from disk (the editor side has the .cs file). Degrades to "not available"
  // when the file isn't reachable - e.g. attached to a server that shares no filesystem.
  if (record.type == AssetType::Script)
  {
    if (std::ifstream in(*resolved, std::ios::binary); in)
    {
      std::ostringstream ss;
      ss << in.rdbuf();
      m_scriptSource = ss.str();
      m_haveScriptSource = true;

      // Guard against a pathologically large file dragging the panel down.
      constexpr size_t maxBytes = 256 * 1024;
      if (m_scriptSource.size() > maxBytes)
      {
        m_scriptSource.resize(maxBytes);
        m_scriptSource += "\n\n... (truncated)";
      }
    }
  }
}

void AssetInspector::endFrame()
{
  m_texturePreview->endFrame();
}

std::uint64_t AssetInspector::previewTexture(const AssetRecord& record)
{
  const auto file = resolveAssetPath(m_assetCache->getProjectRoot(), record.path);
  if (!m_shown || !file)
  {
    return 0;
  }

  std::uint64_t sceneTexture = 0;
  try
  {
    if (const auto loaded = m_assetCache->findLoadedTexture(record.uuid))
    {
      sceneTexture = static_cast<std::uint64_t>(loaded->getImGuiTexture());
    }
  }
  catch (const std::exception&)
  {
    // a copy, the thumbnail or the type icon stands in
  }

  return m_texturePreview->show({ uuids::to_string(record.uuid), *file, m_assetCache->getProjectRoot(),
                                  m_assetCache->getResetCount() }, sceneTexture);
}

void AssetInspector::displayTextureBody(const AssetRecord& record)
{
  ImGui::Spacing();
  gc::sectionLabel("Preview");
  ImGui::Spacing();

  // The full-size texture, else the thumbnail, else (0) the type icon.
  SlotThumbnail thumb{ static_cast<ImTextureID>(previewTexture(record)) };
  if (thumb.texture == 0)
  {
    thumb = textureThumbnail(m_assetCache, record.uuid);
  }

  // Fit the preview inside the panel width and a scaled max height, preserving the image aspect ratio
  // when the dimensions are known (square otherwise).
  const float scale = m_assetCache->getRenderer()->getWindow()->getContentScale();
  const float maxW = ImGui::GetContentRegionAvail().x;
  const float maxH = 260.0f * scale;

  float boxW = maxW;
  float boxH = maxW;
  if ((m_haveImageSize && m_imageWidth > 0 && m_imageHeight > 0) || thumb.texture != 0)
  {
    const float aspect = m_haveImageSize && m_imageHeight > 0
                           ? static_cast<float>(m_imageWidth) / static_cast<float>(m_imageHeight)
                           : thumb.region.aspect;
    boxH = boxW / aspect;
    if (boxH > maxH)
    {
      boxH = maxH;
      boxW = boxH * aspect;
    }
  }

  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const ImVec2 p1(p0.x + boxW, p0.y + boxH);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p0, p1, theme::u32(theme::inset), 8.0f);
  // The box already has the picture's shape, so it fills it.
  thumb.region.aspect = 1.0f;
  gc::drawThumb(dl, p0, p1, thumb.texture, assetDisplay::icon(record.type), assetDisplay::color(record.type), 8.0f,
                thumb.region);
  dl->AddRect(p0, p1, theme::u32(theme::line), 8.0f);
  ImGui::Dummy(ImVec2(boxW, boxH));

  ImGui::Spacing();

  if (m_haveImageSize)
  {
    gc::rowLabel("Dimensions");
    ImGui::TextColored(theme::t2, "%d x %d", m_imageWidth, m_imageHeight);
  }

  if (!m_fileSize.empty())
  {
    gc::rowLabel("Size");
    ImGui::TextColored(theme::t2, "%s", m_fileSize.c_str());
  }
}

void AssetInspector::displayModelBody(const AssetRecord& record)
{
  ImGui::Spacing();
  gc::sectionLabel("Preview");
  ImGui::Spacing();

  displayModelView(record);

  ImGui::Spacing();

  std::string ext = std::filesystem::path(record.path).extension().string();
  if (!ext.empty() && ext.front() == '.')
  {
    ext.erase(0, 1); // drop the leading dot for the "Format" row
  }
  gc::rowLabel("Format");
  ImGui::TextColored(theme::t2, "%s", ext.empty() ? "-" : ext.c_str());

  if (!m_fileSize.empty())
  {
    gc::rowLabel("Size");
    ImGui::TextColored(theme::t2, "%s", m_fileSize.c_str());
  }

  if (m_haveMeshStats)
  {
    gc::rowLabel("Vertices");
    ImGui::TextColored(theme::t2, "%zu", m_vertexCount);

    gc::rowLabel("Triangles");
    ImGui::TextColored(theme::t2, "%zu", m_indexCount / 3);
  }
}

void AssetInspector::displayModelView(const AssetRecord& record)
{
  const float scale = m_assetCache->getRenderer()->getWindow()->getContentScale();
  const float boxW = ImGui::GetContentRegionAvail().x;
  const float boxH = std::min(boxW, 200.0f * scale);

  if (m_shown && m_modelPreview && m_modelPreview->show(record.uuid, boxW, boxH))
  {
    ImGui::PushStyleColor(ImGuiCol_Text, theme::t3);
    ImGui::TextWrapped("Drag to orbit, scroll to zoom, double-click to reset");
    ImGui::PopStyleColor();
    return;
  }

  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const ImVec2 p1(p0.x + boxW, p0.y + boxH);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p0, p1, theme::u32(theme::inset), 8.0f);
  gc::drawThumb(dl, p0, p1, 0, assetDisplay::icon(record.type), assetDisplay::color(record.type), 8.0f);
  dl->AddRect(p0, p1, theme::u32(theme::line), 8.0f);
  ImGui::Dummy(ImVec2(boxW, boxH));
}

void AssetInspector::displayAudioBody() const
{
  if (!m_fileSize.empty())
  {
    ImGui::Spacing();
    gc::rowLabel("Size");
    ImGui::TextColored(theme::t2, "%s", m_fileSize.c_str());
  }
}

void AssetInspector::displayScriptBody()
{
  ImGui::Spacing();
  gc::sectionLabel("Source");
  ImGui::Spacing();

  if (!m_haveScriptSource)
  {
    gc::dashedBox("Source not available");
    return;
  }

  // A read-only multiline box: selectable/copyable and scrollable, filling the rest of the panel. The
  // buffer is the cached source (null-terminated via data()); ReadOnly keeps ImGui from writing to it.
  const ImVec2 size(ImGui::GetContentRegionAvail().x, ImGui::GetContentRegionAvail().y);
  ImGui::InputTextMultiline("##scriptSource", m_scriptSource.data(), m_scriptSource.size() + 1,
                            size, ImGuiInputTextFlags_ReadOnly);
}

void AssetInspector::displaySceneBody(const AssetRecord& record, const std::optional<uuids::uuid>& activeSceneUUID)
{
  ImGui::Spacing();

  const bool isActive = activeSceneUUID.has_value() && activeSceneUUID.value() == record.uuid;

  // Status row: a green dot + "Active" when this is the loaded scene, else a muted "Inactive".
  gc::rowLabel("Status");
  {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float cy = p.y + ImGui::GetFrameHeight() * 0.5f;
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + 5.0f, cy), 4.0f,
                                                theme::u32(isActive ? theme::sceneGreen : theme::t3));
    ImGui::SetCursorScreenPos(ImVec2(p.x + 16.0f, p.y));
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(isActive ? theme::sceneGreen : theme::t3, isActive ? "Active" : "Inactive");
  }

  ImGui::Spacing();

  // Load Scene: the same server-side active-scene switch as the browser's double-click, so gated on
  // editable. Also disabled when this scene is already active (a reload would be a no-op round-trip).
  ImGui::BeginDisabled(!m_editable || isActive);
  if (gc::accentButton("Load Scene", gc::SecIcon::scene) && m_onLoadScene)
  {
    m_onLoadScene(record.uuid);
  }
  ImGui::EndDisabled();
}

void AssetInspector::displayPhysicsMaterialBody(const AssetRecord& record)
{
  m_physicsMaterialEdits.select(record.uuid, record.path, record.body);

  ImGui::Spacing();

  const PhysicsMaterial* current = m_physicsMaterialEdits.material();
  if (!current)
  {
    ImGui::TextColored(theme::t2, "This material's data could not be read.");
    return;
  }

  PhysicsMaterial material = *current;

  ImGui::BeginDisabled(!m_editable);

  if (gc::labeledDrag("Friction", &material.friction, 0.01f))
  {
    m_physicsMaterialEdits.edited(material);
  }

  if (gc::accentSlider("Bounciness", &material.bounciness, 0.0f, 1.0f))
  {
    m_physicsMaterialEdits.edited(material);
  }

  ImGui::EndDisabled();

  m_physicsMaterialEdits.endFrame(ImGui::IsAnyItemActive());
}

void AssetInspector::displayPrefabBody(const AssetRecord& record)
{
  ImGui::Spacing();
  gc::sectionLabel("Contents");
  ImGui::Spacing();

  // (Re)build the detached object when the body changed under us (a different prefab selected, or an
  // external snapshot); an edit still pending for the previous prefab is sent first.
  m_prefabEdits->select(record.uuid, record.path, record.body);

  const auto& object = m_prefabEdits->object();
  if (!object)
  {
    // Empty/malformed body (an older or hand-edited record) - nothing to deserialize.
    gc::dashedBox("Prefab body unavailable");
    return;
  }

  // Draw the body with the same component editors an object uses. Apply the queued structural edits after
  // display() returns, so they don't mutate the component map ObjectInspector::display is iterating.
  m_prefabEdits->clearQueuedEdits();

  m_prefabInspector->display(object);

  // Hold the send until the user isn't dragging/typing. The detached object already reflects the edit, so
  // local feedback stays instant.
  m_prefabEdits->endFrame(ImGui::IsAnyItemActive());
}

void AssetInspector::commitPendingEdit()
{
  leaveAssetNameField();
  sendQueuedRenames();

  m_prefabEdits->settle();
  m_particleEffectInspector->settle();
  m_physicsMaterialEdits.settle();
  m_ragdollInspector->settle();
}

size_t AssetInspector::sceneCount() const
{
  size_t count = 0;

  if (m_assetRegistry)
  {
    for (const auto& [uuid, record] : m_assetRegistry->getAssets())
    {
      if (record.type == AssetType::Scene)
      {
        ++count;
      }
    }
  }

  return count;
}

void AssetInspector::displayDeleteButton(const AssetRecord& record,
                                         const std::optional<uuids::uuid>& activeSceneUUID)
{
  if (!isDeletable(record.type))
  {
    return;
  }

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  if (record.type == AssetType::Scene)
  {
    // The server refuses both, so the button is replaced rather than offered and then ignored.
    if (activeSceneUUID.has_value() && activeSceneUUID.value() == record.uuid)
    {
      gc::dashedBox("The active scene can't be deleted. Load another scene first.");
      return;
    }

    if (sceneCount() < 2)
    {
      gc::dashedBox("A project needs at least one scene.");
      return;
    }

    if (!m_sceneStopped)
    {
      gc::dashedBox("Stop the scene to delete it.");
      return;
    }
  }
  else if (!canDeleteAsset(record))
  {
    gc::dashedBox(record.path.empty() ? "Comes from a compiled script; remove its .cs file instead"
                                      : "Its class still compiles; remove the class from its .cs file first");
    return;
  }

  ImGui::BeginDisabled(!m_editable);

  // Danger-red full-width button (same palette as the modal's confirm).
  ImGui::PushStyleColor(ImGuiCol_Button, theme::danger);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::v4(240, 110, 114));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::v4(210, 70, 75));
  ImGui::PushStyleColor(ImGuiCol_Text, theme::v4(255, 255, 255));
  if (ImGui::Button("Delete Asset", ImVec2(ImGui::GetContentRegionAvail().x, 34.0f)))
  {
    // Arm the modal and compute the reference count once, now, rather than every frame.
    m_assetPendingDeletion = record.uuid;
    m_pendingRefCount = m_onReferenceCount && record.type != AssetType::Scene ? m_onReferenceCount(record.uuid) : 0;
    m_pendingRemovalNote = m_assetRegistry ? assetRemovalNote(*m_assetRegistry, record.uuid) : std::string{};
  }
  ImGui::PopStyleColor(4);

  ImGui::EndDisabled();
}

void AssetInspector::displayDeleteConfirmationModal(const AssetRecord& record)
{
  // Armed only for the currently-shown asset. If the selection changed out from under an armed prompt
  // (the modal is normally blocking, but be defensive), drop it rather than confirm a stale delete.
  if (m_assetPendingDeletion != record.uuid)
  {
    m_assetPendingDeletion.reset();
    return;
  }

  openModalWhenClear("Delete Asset?");

  bool shouldDelete = false;

  if (ImGui::BeginPopupModal("Delete Asset?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
  {
    ImGui::TextUnformatted("Are you sure you want to delete");
    ImGui::SameLine();
    ImGui::TextColored(theme::accent, "%s", assetDisplay::name(record).c_str());
    ImGui::SameLine();
    ImGui::TextUnformatted("?");

    if (record.type == AssetType::Scene)
    {
      ImGui::TextColored(theme::scriptAmber, "The scene's objects and scene scripts are deleted with it.");
      ImGui::TextColored(theme::t3, "Edit > Undo restores the whole scene.");
    }
    // References are kept and then name a missing asset - warn how many objects hold one.
    else if (m_pendingRefCount > 0)
    {
      ImGui::TextColored(theme::scriptAmber, "Referenced by %d object%s - the references stay and will point at a "
                         "missing asset.",
                         m_pendingRefCount, m_pendingRefCount == 1 ? "" : "s");
    }

    if (!m_pendingRemovalNote.empty())
    {
      ImGui::TextColored(theme::scriptAmber, "%s", m_pendingRemovalNote.c_str());
    }

    if (record.type != AssetType::Scene)
    {
      ImGui::TextColored(theme::t3, "You can undo this with Edit > Undo.");
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    // Danger-red confirm; neutral cancel.
    ImGui::PushStyleColor(ImGuiCol_Button, theme::danger);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::v4(240, 110, 114));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::v4(210, 70, 75));
    ImGui::PushStyleColor(ImGuiCol_Text, theme::v4(255, 255, 255));
    if (ImGui::Button("Delete", ImVec2(120, 0)) || modalConfirmKeyPressed())
    {
      shouldDelete = true;
      ImGui::CloseCurrentPopup();
    }
    ImGui::PopStyleColor(4);

    ImGui::SameLine();

    if (ImGui::Button("Cancel", ImVec2(120, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
    {
      m_assetPendingDeletion.reset();
      ImGui::CloseCurrentPopup();
    }

    ImGui::EndPopup();
  }

  if (shouldDelete)
  {
    if (m_onRemove)
    {
      m_onRemove(record.uuid);
    }

    // The selection is cleared by InspectorPanel next frame: the local apply drops the uuid from the
    // registry, and the panel's stale-asset check clears the slot (the same path a fresh snapshot uses).
    m_assetPendingDeletion.reset();
  }
}
