#include "ParticleEmitterEditor.h"
#include "AssetSlot.h"
#include "PlayerVisibilityRows.h"
#include "../AssetDisplay.h"
#include "../AssetDragDrop.h"
#include "../ComponentEditor.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include <objects/components/ParticleEmitter.h>
#include <imgui.h>
#include <memory>
#include <utility>

void registerParticleEmitterEditor(ComponentEditor& componentEditor,
                                   std::shared_ptr<GpuAssetCache> assetCache,
                                   const AssetRegistry* assetRegistry)
{
  componentEditor.registerHandler("Particle Emitter",
    [cache = std::move(assetCache), registry = assetRegistry](const std::shared_ptr<Component>& component,
                                                               const MixedFields& mixed) -> bool {
    const auto emitter = std::dynamic_pointer_cast<ParticleEmitter>(component);
    if (!emitter)
    {
      return false;
    }

    bool edited = false;

    if (ComponentEditor::displayHeader(component))
    {
      uuids::uuid dropped;
      const AssetSlotStyle effectSlot{ "effectSlot", "Effect", assetDragDrop::particleEffect, false,
                                       assetDisplay::icon(AssetType::ParticleEffect),
                                       assetDisplay::color(AssetType::ParticleEffect) };
      if (drawAssetSlot(cache, registry, effectSlot, emitter->getEffect(), dropped, mixed.contains("effect")))
      {
        emitter->setEffect(dropped);
        edited = mixed.edited("effect");
      }

      ImGui::BeginDisabled(emitter->getEffect().is_nil() && !mixed.contains("effect"));
      if (ImGui::SmallButton("Clear##effect"))
      {
        emitter->setEffect(uuids::uuid{});
        edited = mixed.edited("effect");
      }
      ImGui::EndDisabled();

      ImGui::Spacing();

      bool playOnStart = emitter->getPlayOnStart();
      if (gc::accentCheckbox("Play On Start", &playOnStart, mixed.contains("playOnStart")))
      {
        emitter->setPlayOnStart(playOnStart);
        edited = mixed.edited("playOnStart");
      }

      // Read-only: playing is live runtime state whose authored value must follow Play On Start (an edit while
      // stopped would make the object start paused, contrary to the file), and serialize-based undo records and
      // multi-select deltas do not see it.
      bool playing = emitter->getPlaying();
      ImGui::BeginDisabled();
      gc::accentCheckbox("Playing", &playing);
      ImGui::EndDisabled();

      float speed = emitter->getSpeed();
      if (gc::accentSlider("Speed", &speed, ParticleEmitter::minSpeed, ParticleEmitter::maxSpeed,
                           mixed.contains("speed")))
      {
        emitter->setSpeed(speed);
        edited = mixed.edited("speed");
      }

      bool destroyWhenFinished = emitter->getDestroyWhenFinished();
      if (gc::accentCheckbox("Destroy When Finished", &destroyWhenFinished, mixed.contains("destroyWhenFinished")))
      {
        emitter->setDestroyWhenFinished(destroyWhenFinished);
        edited = mixed.edited("destroyWhenFinished");
      }

      auto visibility = emitter->getVisibility();
      const bool visibilityEdited = drawPlayerVisibilityRows(visibility, mixed);
      if (visibilityEdited)
      {
        emitter->setVisibility(visibility);
      }
      edited |= visibilityEdited;
    }

    return edited;
  });
}
