#include "AnimatorEditor.h"
#include "AnimatorPreviewControls.h"
#include "AssetSlot.h"
#include "../AnimatorClipChoices.h"
#include "../AssetDisplay.h"
#include "../AssetDragDrop.h"
#include "../ComponentEditor.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include <objects/components/Animator.h>
#include <imgui.h>
#include <memory>
#include <utility>

namespace {
  using animatorClipChoices::Outcome;
  using animatorClipChoices::Target;

  constexpr const char* clipPopup = "animatorClips";

  const char* skeletonWarning(const Outcome outcome, const bool severalObjects)
  {
    switch (outcome)
    {
      case Outcome::noModel:
        return severalObjects ? "A selected object has no model to animate." : "This object has no model to animate.";
      case Outcome::noSkeleton:
        return severalObjects ? "A selected object's model has no skeleton, so it cannot play a clip."
                              : "This object's model has no skeleton, so it cannot play a clip.";
      case Outcome::differentSkeletons:
        return "The selected objects' models have different skeletons, so no one clip fits them all.";
      default: return nullptr;
    }
  }

  bool pickClip(Animator& animator, const MixedFields& mixed, const uuids::uuid& clip)
  {
    const bool changed = animator.getClip() != clip;
    animator.setClip(clip);

    return mixed.picked("clip", changed);
  }

  bool drawClipSlot(Animator& animator, const std::shared_ptr<GpuAssetCache>& cache, const AssetRegistry* registry,
                    const MixedFields& mixed, const Target& target)
  {
    const AssetSlotStyle slot{ "animatorClipSlot", "Clip", assetDragDrop::animationClip, false,
                               assetDisplay::icon(AssetType::AnimationClip),
                               assetDisplay::color(AssetType::AnimationClip), "Missing clip",
                               [registry, &target](const uuids::uuid& clip) {
                                 return registry && animatorClipChoices::accepts(*registry, target.skeleton, clip);
                               } };

    uuids::uuid dropped;

    return drawAssetSlot(cache, registry, slot, animator.getClip(), dropped, mixed.contains("clip"))
           && pickClip(animator, mixed, dropped);
  }

  bool drawClipList(Animator& animator, const AssetRegistry& registry, const MixedFields& mixed,
                    const uuids::uuid& skeleton)
  {
    const auto choices = animatorClipChoices::clipChoices(registry, skeleton);
    if (choices.empty())
    {
      ImGui::TextDisabled("No clips");
    }

    bool edited = false;
    for (const auto& [clip, name] : choices)
    {
      ImGui::PushID(uuids::to_string(clip).c_str());
      if (ImGui::Selectable(name.c_str(), clip == animator.getClip() && !mixed.contains("clip")))
      {
        edited |= pickClip(animator, mixed, clip);
      }
      ImGui::PopID();
    }

    return edited;
  }

  bool drawClipButtons(Animator& animator, const AssetRegistry* registry, const MixedFields& mixed,
                       const Target& target)
  {
    const bool choosable = registry && target.outcome == Outcome::skeleton;
    bool edited = false;

    ImGui::BeginDisabled(!choosable);
    if (ImGui::SmallButton("Choose...##clip"))
    {
      ImGui::OpenPopup(clipPopup);
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::BeginDisabled(animator.getClip().is_nil() && !mixed.contains("clip"));
    if (ImGui::SmallButton("Clear##clip"))
    {
      edited |= pickClip(animator, mixed, uuids::uuid{});
    }
    ImGui::EndDisabled();

    if (ImGui::BeginPopup(clipPopup))
    {
      if (choosable)
      {
        edited |= drawClipList(animator, *registry, mixed, target.skeleton);
      }
      else
      {
        ImGui::CloseCurrentPopup();
      }

      ImGui::EndPopup();
    }

    return edited;
  }

  bool drawPlayback(Animator& animator, const MixedFields& mixed)
  {
    bool edited = false;

    bool playOnStart = animator.getPlayOnStart();
    if (gc::accentCheckbox("Play On Start", &playOnStart, mixed.contains("playOnStart")))
    {
      animator.setPlayOnStart(playOnStart);
      edited |= mixed.edited("playOnStart");
    }

    bool loop = animator.getLoop();
    if (gc::accentCheckbox("Loop", &loop, mixed.contains("loop")))
    {
      animator.setLoop(loop);
      edited |= mixed.edited("loop");
    }

    float speed = animator.getSpeed();
    if (gc::accentSlider("Speed", &speed, Animator::minSpeed, Animator::maxSpeed, mixed.contains("speed")))
    {
      animator.setSpeed(speed);
      edited |= mixed.edited("speed");
    }

    return edited;
  }

  bool drawAnimator(Animator& animator, const std::shared_ptr<GpuAssetCache>& cache, const AssetRegistry* registry,
                    const MixedFields& mixed)
  {
    const Target target = registry
      ? animatorClipChoices::targetSkeleton(*registry, animator.getOwner(), mixed.selected())
      : Target{};

    bool edited = drawClipSlot(animator, cache, registry, mixed, target);
    edited |= drawClipButtons(animator, registry, mixed, target);

    if (const char* warning = skeletonWarning(target.outcome, !mixed.selected().empty()))
    {
      gc::textWrappedColored(theme::scriptAmber, warning);
    }

    ImGui::Spacing();
    edited |= drawPlayback(animator, mixed);

    return edited;
  }
}

void registerAnimatorEditor(ComponentEditor& componentEditor,
                            std::shared_ptr<GpuAssetCache> assetCache,
                            const AssetRegistry* assetRegistry,
                            AnimatorPreview* preview)
{
  componentEditor.registerHandler("Animator",
    [cache = std::move(assetCache), registry = assetRegistry, preview](const std::shared_ptr<Component>& component,
                                                                       const MixedFields& mixed) -> bool {
    const auto animator = std::dynamic_pointer_cast<Animator>(component);
    if (!animator || !ComponentEditor::displayHeader(component))
    {
      return false;
    }

    const bool edited = drawAnimator(*animator, cache, registry, mixed);

    if (preview)
    {
      drawAnimatorPreviewControls(*preview, animator->getOwner(), mixed.selected());
    }

    return edited;
  });
}
