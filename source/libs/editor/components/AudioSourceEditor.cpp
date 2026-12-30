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
                const MixedFields& mixed)
  {
    const bool clipMixed = mixed.contains("clip");
    bool edited = false;

    uuids::uuid dropped;
    const AssetSlotStyle clipSlot{ "clipSlot", "Clip", assetDragDrop::audio, false,
                                   assetDisplay::icon(AssetType::Audio), assetDisplay::color(AssetType::Audio) };
    if (drawAssetSlot(cache, registry, clipSlot, source.getClip(), dropped, clipMixed))
    {
      source.setClip(dropped);
      edited = mixed.edited("clip");
    }

    ImGui::BeginDisabled(source.getClip().is_nil() && !clipMixed);
    if (ImGui::SmallButton("Clear##clip"))
    {
      source.setClip(uuids::uuid{});
      edited = mixed.edited("clip");
    }
    ImGui::EndDisabled();

    return edited;
  }

  bool drawGroup(AudioSource& source, const MixedFields& mixed)
  {
    const bool groupMixed = mixed.contains("group");
    bool edited = false;

    gc::rowLabel("Group");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, groupMixed);
    const bool open = ImGui::BeginCombo("##AudioGroup", audioSourceEdits::groupPreview(source.getGroup(), groupMixed));
    ImGui::PopItemFlag();
    if (!open)
    {
      return false;
    }

    for (const AudioGroup choice : { AudioGroup::music, AudioGroup::effects, AudioGroup::ambience, AudioGroup::voice })
    {
      if (ImGui::Selectable(audioSourceEdits::groupLabel(choice), choice == source.getGroup() && !groupMixed))
      {
        edited |= mixed.picked("group", change(source, &AudioSource::getGroup, &AudioSource::setGroup, choice));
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
      edited |= mixed.picked("playOnStart",
                             change(source, &AudioSource::getPlayOnStart, &AudioSource::setPlayOnStart, playOnStart));
    }

    // Read-only, as on the Particle Emitter: it is live runtime state that undo and multi-select do not see.
    bool playing = source.getPlaying();
    ImGui::BeginDisabled();
    gc::accentCheckbox("Playing", &playing);
    ImGui::EndDisabled();

    bool loop = source.getLoop();
    if (gc::accentCheckbox("Loop", &loop, mixed.contains("loop")))
    {
      edited |= mixed.picked("loop", change(source, &AudioSource::getLoop, &AudioSource::setLoop, loop));
    }

    float volume = source.getVolume();
    if (gc::accentSlider("Volume", &volume, AudioSource::minVolume, AudioSource::maxVolume,
                         mixed.contains("volume")))
    {
      edited |= mixed.picked("volume", change(source, &AudioSource::getVolume, &AudioSource::setVolume, volume));
    }

    float pitch = source.getPitch();
    if (gc::accentSlider("Pitch", &pitch, AudioSource::minPitch, AudioSource::maxPitch, mixed.contains("pitch")))
    {
      edited |= mixed.picked("pitch", change(source, &AudioSource::getPitch, &AudioSource::setPitch, pitch));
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
      edited |= mixed.picked("spatial", change(source, &AudioSource::getSpatial, &AudioSource::setSpatial, spatial));
    }

    if (!audioSourceEdits::showsDistances(source, mixed.contains("spatial")))
    {
      return edited;
    }

    float minDistance = source.getMinDistance();
    if (drawDistance("Min Distance", minDistance, mixed.contains("minDistance")))
    {
      edited |= mixed.picked("minDistance",
                             change(source, &AudioSource::getMinDistance, &AudioSource::setMinDistance, minDistance));
    }

    float maxDistance = source.getMaxDistance();
    if (drawDistance("Max Distance", maxDistance, mixed.contains("maxDistance")))
    {
      edited |= mixed.picked("maxDistance", audioSourceEdits::changeMaxDistance(source, maxDistance));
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

    bool edited = drawClip(*source, cache, registry, mixed);

    ImGui::Spacing();
    edited |= drawGroup(*source, mixed);
    edited |= drawPlayback(*source, mixed);
    edited |= drawSpatial(*source, mixed);

    return edited;
  });
}
