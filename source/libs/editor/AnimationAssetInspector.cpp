#include "AnimationAssetInspector.h"
#include "AssetDisplay.h"
#include "GuiComponents.h"
#include "ModelPreview.h"
#include <GpuAssetCache.h>
#include <assets/AssetRegistry.h>
#include <imgui.h>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>

namespace {
  void displayRow(const char* label, const std::string& value)
  {
    gc::rowLabel(label);
    ImGui::TextColored(theme::t2, "%s", value.c_str());
  }

  void displayNote(const char* text)
  {
    ImGui::PushStyleColor(ImGuiCol_Text, theme::t3);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
  }

  void displayBone(const Skeleton& skeleton, const animationAssetDetails::BoneTree& tree, const std::size_t bone,
                   const ImGuiTreeNodeFlags rootFlags)
  {
    const auto& children = tree.children[bone];
    const auto leafFlags = ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    const auto flags = rootFlags | (children.empty() ? leafFlags : ImGuiTreeNodeFlags_None);
    const bool open = ImGui::TreeNodeEx(reinterpret_cast<const void*>(static_cast<std::intptr_t>(bone)), flags, "%s",
                                        skeleton.getBones()[bone].name.c_str());

    if (!open || children.empty())
    {
      return;
    }

    for (const auto child : children)
    {
      displayBone(skeleton, tree, child, ImGuiTreeNodeFlags_None);
    }

    ImGui::TreePop();
  }
}

AnimationAssetInspector::AnimationAssetInspector(std::shared_ptr<GpuAssetCache> assetCache)
  : m_assetCache(std::move(assetCache))
{}

void AnimationAssetInspector::setAssetRegistry(const AssetRegistry* registry)
{
  m_assetRegistry = registry;
}

void AnimationAssetInspector::setModelPreview(std::shared_ptr<ModelPreview> preview)
{
  m_modelPreview = std::move(preview);
}

void AnimationAssetInspector::setSelectedAsset(const std::optional<uuids::uuid>& asset)
{
  m_clipClock.select(asset);
}

void AnimationAssetInspector::display(const AssetRecord& record, const bool shown)
{
  if (!m_assetRegistry)
  {
    return;
  }

  if (record.type == AssetType::Skeleton)
  {
    displaySkeleton(record.uuid);
    return;
  }

  displayClip(record.uuid, shown);
}

void AnimationAssetInspector::displaySkeleton(const uuids::uuid& uuid) const
{
  const auto asset = m_assetRegistry->skeleton(uuid);
  if (!asset)
  {
    return;
  }

  ImGui::Spacing();
  displayRow("Bones", std::to_string(asset->skeleton.getBones().size()));
  displayRow("Model", assetName(asset->model));

  ImGui::Spacing();
  displayBoneTree(uuid, asset->skeleton);
}

void AnimationAssetInspector::displayBoneTree(const uuids::uuid& uuid, const Skeleton& skeleton) const
{
  if (!ImGui::CollapsingHeader("Bone tree", ImGuiTreeNodeFlags_DefaultOpen))
  {
    return;
  }

  const auto tree = animationAssetDetails::boneTree(skeleton);

  ImGui::PushID(uuids::to_string(uuid).c_str());
  for (const auto root : tree.roots)
  {
    displayBone(skeleton, tree, root, ImGuiTreeNodeFlags_DefaultOpen);
  }
  ImGui::PopID();
}

void AnimationAssetInspector::displayClip(const uuids::uuid& uuid, const bool shown)
{
  const auto asset = m_assetRegistry->animationClip(uuid);
  if (!asset)
  {
    return;
  }

  ImGui::Spacing();
  gc::sectionLabel("Preview");
  ImGui::Spacing();

  if (const auto model = m_previewedModel.ofSkeleton(*m_assetRegistry, asset->skeleton))
  {
    displayClipView(uuid, asset->clip.duration, *model, shown);
  }
  else
  {
    displayNote("No model to show this clip on");
  }

  ImGui::Spacing();
  displayClipDetails(*asset);
}

void AnimationAssetInspector::displayClipView(const uuids::uuid& uuid, const float duration, const uuids::uuid& model,
                                              const bool shown)
{
  auto& clock = m_clipClock.clock();
  clock.setDuration(duration);

  if (shown)
  {
    clock.advance(ImGui::GetIO().DeltaTime);
  }

  auto* const preview = shown ? m_modelPreview.get() : nullptr;
  const bool live = drawModelViewBox(preview, *m_assetCache, model, AssetType::AnimationClip,
                                     ClipPreview{ .clip = uuid, .phase = clock.phase() });

  // The controls would move nothing.
  if (preview && !live)
  {
    displayNote("This clip cannot be shown on its model");
    return;
  }

  displayClipControls();
}

void AnimationAssetInspector::displayClipControls()
{
  auto& clock = m_clipClock.clock();

  if (ImGui::Button(clock.playing() ? "Pause" : "Play"))
  {
    clock.toggle();
  }

  ImGui::SameLine();

  bool loop = clock.loop();
  if (ImGui::Checkbox("Loop", &loop))
  {
    clock.setLoop(loop);
  }

  float seconds = clock.seconds();
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  if (ImGui::SliderFloat("##clipTime", &seconds, 0.0f, clock.duration(), "%.2f s", ImGuiSliderFlags_AlwaysClamp))
  {
    clock.scrub(seconds);
  }
}

void AnimationAssetInspector::displayClipDetails(const AnimationClipAsset& clip) const
{
  const auto skeleton = m_assetRegistry->skeleton(clip.skeleton);
  const auto animated = skeleton ? animationAssetDetails::animatedBoneCount(skeleton->skeleton, clip.clip) : 0;

  char rate[32];
  std::snprintf(rate, sizeof(rate), "%g Hz", static_cast<double>(clip.clip.sampleRate));

  displayRow("Length", animationAssetDetails::lengthText(clip.clip.duration));
  displayRow("Sample rate", rate);
  displayRow("Animated bones", std::to_string(animated));
  displayRow("Skeleton", assetName(clip.skeleton));
}

std::string AnimationAssetInspector::assetName(const uuids::uuid& uuid) const
{
  const auto* record = m_assetRegistry->getByUUID(uuid);

  return record ? assetDisplay::name(*record) : "-";
}
