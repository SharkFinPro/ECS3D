#include "AnimationAssetInspector.h"
#include "AssetDisplay.h"
#include "GuiComponents.h"
#include <assets/AssetRegistry.h>
#include <imgui.h>
#include <cstdint>
#include <cstdio>
#include <string>

namespace {
  void displayRow(const char* label, const std::string& value)
  {
    gc::rowLabel(label);
    ImGui::TextColored(theme::t2, "%s", value.c_str());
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

void AnimationAssetInspector::setAssetRegistry(const AssetRegistry* registry)
{
  m_assetRegistry = registry;
}

void AnimationAssetInspector::display(const AssetRecord& record) const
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

  displayClip(record.uuid);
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

void AnimationAssetInspector::displayClip(const uuids::uuid& uuid) const
{
  const auto asset = m_assetRegistry->animationClip(uuid);
  if (!asset)
  {
    return;
  }

  ImGui::Spacing();
  displayClipDetails(*asset);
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
