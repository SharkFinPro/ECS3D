#include "AudioSourceBindings.h"
#include "BindingContext.h"
#include <assets/AssetRegistry.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/AudioSource.h>
#include <objects/components/Component.h>
#include <memory>
#include <string>
#include <tuple>
#include <utility>

namespace {
  // The managed caller marshals the string to a C# string before its next call.
  thread_local std::string s_returnBuffer;

  const char* store(std::string value)
  {
    s_returnBuffer = std::move(value);
    return s_returnBuffer.c_str();
  }

  std::shared_ptr<AudioSource> find(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
  {
    const auto objectManager = BindingContext::getObjectManager();
    if (!objectManager || !uuid)
    {
      return nullptr;
    }

    const auto parsed = uuids::uuid::from_string(std::string(uuid));
    if (!parsed.has_value())
    {
      return nullptr;
    }

    const auto object = objectManager->getObjectByUUID(parsed.value());
    if (!object)
    {
      return nullptr;
    }

    const auto source = object->getComponent<AudioSource>(ComponentType::audioSource);
    if (source && outObjectUUID)
    {
      *outObjectUUID = parsed.value();
    }

    return source;
  }

  // Every replicated field, so a setter with a side effect on another one still counts as a change.
  auto snapshot(const AudioSource& source)
  {
    return std::make_tuple(source.getClip(), source.getGroup(), source.getLoop(), source.getVolume(),
                           source.getPitch(), source.getSpatial(), source.getMinDistance(), source.getMaxDistance(),
                           source.getPlayOnStart(), source.getPlaying(), source.getRestartSequence());
  }

  template <typename Apply>
  void applyAndRecordIfChanged(const char* uuid, Apply apply)
  {
    uuids::uuid objectUUID;
    const auto source = find(uuid, &objectUUID);
    if (!source)
    {
      return;
    }

    const auto before = snapshot(*source);
    apply(*source);

    if (before != snapshot(*source))
    {
      BindingContext::recordComponentEdit(objectUUID, source);
    }
  }

  template <typename Value, Value (AudioSource::*getter)() const>
  Value read(const char* uuid)
  {
    const auto source = find(uuid);
    return source ? (source.get()->*getter)() : Value{};
  }

  template <typename Value, void (AudioSource::*setter)(Value)>
  void write(const char* uuid, const Value value)
  {
    applyAndRecordIfChanged(uuid, [value](AudioSource& source) { (source.*setter)(value); });
  }

  const char* getClipUUID(const char* uuid)
  {
    const auto source = find(uuid);
    if (!source)
    {
      return store("");
    }

    const auto clip = source->getClip();
    return store(clip.is_nil() ? "" : uuids::to_string(clip));
  }

  bool setClipUUID(const char* uuid, const char* clipUUID)
  {
    if (!find(uuid) || !clipUUID)
    {
      return false;
    }

    const std::string text(clipUUID);
    uuids::uuid clip;

    if (!text.empty())
    {
      const auto parsed = uuids::uuid::from_string(text);
      if (!parsed.has_value())
      {
        return false;
      }

      // A nil uuid clears the clip like an empty string; anything else has to be a registered sound.
      if (!parsed->is_nil())
      {
        const auto assetRegistry = BindingContext::getAssetRegistry();
        if (!assetRegistry || !assetRegistry->getByUUIDOfType(*parsed, AssetType::Audio))
        {
          return false;
        }

        clip = *parsed;
      }
    }

    applyAndRecordIfChanged(uuid, [&clip](AudioSource& source) { source.setClip(clip); });

    return true;
  }

  uint8_t getGroup(const char* uuid)
  {
    const auto source = find(uuid);
    return source ? static_cast<uint8_t>(source->getGroup()) : uint8_t{0};
  }

  void setGroup(const char* uuid, const uint8_t group)
  {
    applyAndRecordIfChanged(uuid, [group](AudioSource& source) { source.setGroup(static_cast<AudioGroup>(group)); });
  }

  void restart(const char* uuid)
  {
    applyAndRecordIfChanged(uuid, [](AudioSource& source) { source.restart(); });
  }

  bool has(const char* uuid)
  {
    return find(uuid) != nullptr;
  }
}

AudioSourceBindings AudioSourceBindingsProvider::getBindings()
{
  return AudioSourceBindings {
    .getClipUUID = &getClipUUID,
    .setClipUUID = &setClipUUID,
    .getGroup = &getGroup,
    .setGroup = &setGroup,
    .getLoop = &read<bool, &AudioSource::getLoop>,
    .setLoop = &write<bool, &AudioSource::setLoop>,
    .getVolume = &read<float, &AudioSource::getVolume>,
    .setVolume = &write<float, &AudioSource::setVolume>,
    .getPitch = &read<float, &AudioSource::getPitch>,
    .setPitch = &write<float, &AudioSource::setPitch>,
    .getSpatial = &read<bool, &AudioSource::getSpatial>,
    .setSpatial = &write<bool, &AudioSource::setSpatial>,
    .getMinDistance = &read<float, &AudioSource::getMinDistance>,
    .setMinDistance = &write<float, &AudioSource::setMinDistance>,
    .getMaxDistance = &read<float, &AudioSource::getMaxDistance>,
    .setMaxDistance = &write<float, &AudioSource::setMaxDistance>,
    .getPlayOnStart = &read<bool, &AudioSource::getPlayOnStart>,
    .setPlayOnStart = &write<bool, &AudioSource::setPlayOnStart>,
    .getPlaying = &read<bool, &AudioSource::getPlaying>,
    .setPlaying = &write<bool, &AudioSource::setPlaying>,
    .restart = &restart,
    .getRestartSequence = &read<std::uint32_t, &AudioSource::getRestartSequence>,
    .has = &has
  };
}
