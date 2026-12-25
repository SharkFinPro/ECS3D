#include "AudioListener.h"
#include "ComponentFieldReader.h"
#include "WireTypes.h"
#include <nlohmann/json.hpp>
#include <Protocol.h>

AudioListener::AudioListener()
  : Component(ComponentType::audioListener)
{
  loadVariable(m_active);
}

bool AudioListener::isActive() const
{
  return m_active.get();
}

void AudioListener::setActive(const bool active)
{
  m_active.set(active);
}

nlohmann::json AudioListener::serialize()
{
  return {
    { "type", "AudioListener" },
    { "active", m_active.getInitialValue() }
  };
}

void AudioListener::loadFromJSON(const nlohmann::json& componentData)
{
  if (const auto active = componentField::readBool("AudioListener", componentData, "active"))
  {
    setActive(*active);
  }
}

void AudioListener::pack(net::Message& message) const
{
  message.write(ComponentType::audioListener);

  message.write(m_active.get());
}

void AudioListener::unpack(net::MessageReader& messageReader)
{
  setActive(messageReader.read<bool>());
}
