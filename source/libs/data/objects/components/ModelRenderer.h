#ifndef MODELRENDERER_H
#define MODELRENDERER_H

#include "Component.h"
#include "PlayerVisibility.h"
#include <glm/vec2.hpp>
#include <uuid.h>

class ModelRenderer final : public Component {
public:
  ModelRenderer();

  [[nodiscard]] bool getShouldRender() const;
  void setShouldRender(bool shouldRender);

  [[nodiscard]] float getReflectivity() const;
  void setReflectivity(float reflectivity);

  // Both show only while ray tracing. The setters clamp to [0, 1] and [minimum, maximum]IndexOfRefraction.
  static constexpr float minimumIndexOfRefraction = 1.0f;
  static constexpr float maximumIndexOfRefraction = 3.0f;

  [[nodiscard]] float getRefractivity() const;
  void setRefractivity(float refractivity);

  [[nodiscard]] float getIndexOfRefraction() const;
  void setIndexOfRefraction(float indexOfRefraction);

  [[nodiscard]] bool getTwoSided() const;
  void setTwoSided(bool twoSided);

  // In texture coordinates: sampled = model uv * scale + offset. The scroll speed is in repeats per second, and each
  // view accumulates the distance itself.
  [[nodiscard]] glm::vec2 getTextureOffset() const;
  void setTextureOffset(const glm::vec2& offset);

  [[nodiscard]] glm::vec2 getTextureScale() const;
  void setTextureScale(const glm::vec2& scale);

  [[nodiscard]] glm::vec2 getTextureScrollSpeed() const;
  void setTextureScrollSpeed(const glm::vec2& speed);

  // Texels of the texture with less alpha are cut out; 0 is off. The setter clamps to [0, 1].
  [[nodiscard]] float getAlphaCutoff() const;
  void setAlphaCutoff(float alphaCutoff);

  [[nodiscard]] const PlayerVisibility& getVisibility() const;
  void setVisibility(const PlayerVisibility& visibility);

  [[nodiscard]] uuids::uuid getModelUUID() const;
  void setModelUUID(const uuids::uuid& modelUUID);

  [[nodiscard]] uuids::uuid getTextureUUID() const;
  void setTextureUUID(const uuids::uuid& textureUUID);

  [[nodiscard]] uuids::uuid getSpecularMapUUID() const;
  void setSpecularMapUUID(const uuids::uuid& specularMapUUID);

  [[nodiscard]] bool canRender() const;

  [[nodiscard]] nlohmann::json serialize() override;

  void loadFromJSON(const nlohmann::json& componentData) override;

  void pack(net::Message& message) const override;

  void unpack(net::MessageReader& messageReader) override;

private:
  template <typename T>
  void assign(T& held, const T& value);

  void loadSurfaceFromJSON(const nlohmann::json& componentData);
  [[nodiscard]] glm::vec2 readSurfaceVector(const nlohmann::json& componentData, const char* key,
                                            const glm::vec2& current, const glm::vec2& absent) const;

  bool m_shouldRender = false;

  float m_reflectivity = 0.0f;
  float m_refractivity = 0.0f;
  float m_indexOfRefraction = minimumIndexOfRefraction;

  bool m_twoSided = false;
  float m_alphaCutoff = 0.0f;
  glm::vec2 m_textureOffset{0.0f, 0.0f};
  glm::vec2 m_textureScale{1.0f, 1.0f};
  glm::vec2 m_textureScrollSpeed{0.0f, 0.0f};
  PlayerVisibility m_visibility;

  uuids::uuid m_modelUUID;
  uuids::uuid m_textureUUID;
  uuids::uuid m_specularMapUUID;
};



#endif //MODELRENDERER_H
