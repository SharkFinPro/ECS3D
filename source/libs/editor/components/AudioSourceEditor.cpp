#include "AudioSourceEditor.h"
#include "AssetSlot.h"
#include "../AssetDisplay.h"
#include "../AssetDragDrop.h"
#include "../AudioSourceEdits.h"
#include "../ComponentEditor.h"
#include "../GuiComponents.h"
#include "../MixedFields.h"
#include <objects/components/AudioSource.h>
#include <WorldUnits.h>
#include <imgui.h>
#include <memory>
#include <utility>

namespace {
  using audioSourceEdits::change;

  bool drawClip(AudioSource& source, const std::shared_ptr<GpuAssetCache>& cache, const AssetRegistry* registry,
                const bool mixed)
  {
    bool edited = false;

    uuids::uuid dropped;
    const AssetSlotStyle clipSlot{ "clipSlot", "Clip", assetDragDrop::audio, false,
                                   assetDisplay::icon(AssetType::Audio), assetDisplay::color(AssetType::Audio) };
    if (drawAssetSlot(cache, registry, clipSlot, source.getClip(), dropped, mixed))
    {
      source.setClip(dropped);
      edited = true;
    }

    ImGui::BeginDisabled(source.getClip().is_nil() && !mixed);
    if (ImGui::SmallButton("Clear##clip"))
    {
      source.setClip(uuids::uuid{});
      edited = true;
    }
    ImGui::EndDisabled();

    return edited;
  }

  bool drawGroup(AudioSource& source, const bool mixed)
  {
    bool edited = false;

    gc::rowLabel("Group");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixed);
    const bool open = ImGui::BeginCombo("##AudioGroup", audioSourceEdits::groupPreview(source.getGroup(), mixed));
    ImGui::PopItemFlag();
    if (!open)
    {
      return false;
    }

    for (const AudioGroup choice : { AudioGroup::music, AudioGroup::effects, AudioGroup::ambience, AudioGroup::voice })
    {
      if (ImGui::Selectable(audioSourceEdits::groupLabel(choice), choice == source.getGroup() && !mixed))
      {
        edited |= change(source, &AudioSource::getGroup, &AudioSource::setGroup, choice);
      }
    }

    ImGui::EndCombo();

    return edited;
  }

  bool drawPlayback(AudioSource& source, const MixedFields& mixed)
  {
    bool edited = false;

    bool playOnStart = source.getPlayOnStart();
    if (gc::accentCheckbox("Play On Start", &playOnStart, mixed.contains("playOnStart")))
    {
      edited |= change(source, &AudioSource::getPlayOnStart, &AudioSource::setPlayOnStart, playOnStart);
    }

    // Read-only, as on the Particle Emitter: it is live runtime state that undo and multi-select do not see.
    bool playing = source.getPlaying();
    ImGui::BeginDisabled();
    gc::accentCheckbox("Playing", &playing);
    ImGui::EndDisabled();

    bool loop = source.getLoop();
    if (gc::accentCheckbox("Loop", &loop, mixed.contains("loop")))
    {
      edited |= change(source, &AudioSource::getLoop, &AudioSource::setLoop, loop);
    }

    float volume = source.getVolume();
    if (gc::accentSlider("Volume", &volume, AudioSource::minVolume, AudioSource::maxVolume,
                         mixed.contains("volume")))
    {
      edited |= change(source, &AudioSource::getVolume, &AudioSource::setVolume, volume);
    }

    float pitch = source.getPitch();
    if (gc::accentSlider("Pitch", &pitch, AudioSource::minPitch, AudioSource::maxPitch, mixed.contains("pitch")))
    {
      edited |= change(source, &AudioSource::getPitch, &AudioSource::setPitch, pitch);
    }

    return edited;
  }

  // World units, like the Transform and the collider sizes.
  bool drawDistance(const char* label, float& value, const bool mixed)
  {
    constexpr float dragSpeed = 0.5f;

    const bool edited = gc::labeledDrag(label, &value, dragSpeed, mixed);
    if (ImGui::IsItemHovered())
    {
      ImGui::SetTooltip("In world units (%g per meter).", worldUnitsPerMeter);
    }

    return edited;
  }

  bool drawSpatial(AudioSource& source, const MixedFields& mixed)
  {
    bool edited = false;

    bool spatial = source.getSpatial();
    if (gc::accentCheckbox("Spatial", &spatial, mixed.contains("spatial")))
    {
      edited |= change(source, &AudioSource::getSpatial, &AudioSource::setSpatial, spatial);
    }

    if (!audioSourceEdits::showsDistances(source, mixed.contains("spatial")))
    {
      return edited;
    }

    float minDistance = source.getMinDistance();
    if (drawDistance("Min Distance", minDistance, mixed.contains("minDistance")))
    {
      edited |= change(source, &AudioSource::getMinDistance, &AudioSource::setMinDistance, minDistance);
    }

    float maxDistance = source.getMaxDistance();
    if (drawDistance("Max Distance", maxDistance, mixed.contains("maxDistance")))
    {
      edited |= audioSourceEdits::changeMaxDistance(source, maxDistance);
    }

    return edited;
  }
}

void registerAudioSourceEditor(ComponentEditor& componentEditor,
                               std::shared_ptr<GpuAssetCache> assetCache,
                               const AssetRegistry* assetRegistry)
{
  componentEditor.registerHandler("Audio Source",
    [cache = std::move(assetCache), registry = assetRegistry](const std::shared_ptr<Component>& component,
                                                               const MixedFields& mixed) -> bool {
    const auto source = std::dynamic_pointer_cast<AudioSource>(component);
    if (!source || !ComponentEditor::displayHeader(component))
    {
      return false;
    }

    bool edited = drawClip(*source, cache, registry, mixed.contains("clip"));

    ImGui::Spacing();
    edited |= drawGroup(*source, mixed.contains("group"));
    edited |= drawPlayback(*source, mixed);
    edited |= drawSpatial(*source, mixed);

    return edited;
  });
}
