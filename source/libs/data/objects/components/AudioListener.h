#ifndef AUDIOLISTENER_H
#define AUDIOLISTENER_H

#include "Component.h"

// Where the scene is heard from: the owner's Transform. This is data only.
class AudioListener final : public Component {
public:
  AudioListener();

  [[nodiscard]] bool isActive() const;
  void setActive(bool active);

  [[nodiscard]] nlohmann::json serialize() override;

  void loadFromJSON(const nlohmann::json& componentData) override;

  void pack(net::Message& message) const override;

  void unpack(net::MessageReader& messageReader) override;

private:
  ComponentVariable<bool> m_active{true};
};

#endif //AUDIOLISTENER_H
