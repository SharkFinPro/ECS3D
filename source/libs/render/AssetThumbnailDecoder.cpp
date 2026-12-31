#include "AssetThumbnailDecoder.h"
#include "ModelThumbnail.h"
#include "TextureThumbnail.h"
#include <ProjectPaths.h>
#include <VulkanEngine/components/assets/objects/ModelImport.h>
#include <glm/gtc/quaternion.hpp>
#include <vector>

namespace
{
  std::optional<thumbnail::RgbaImage> drawModelFile(const std::filesystem::path& file)
  {
    const auto model = vke::importModel(pathToUtf8(file), glm::quat(1.0f, 0.0f, 0.0f, 0.0f));

    std::vector<glm::vec3> positions;
    std::vector<glm::vec3> normals;
    positions.reserve(model.vertices.size());
    normals.reserve(model.vertices.size());
    for (const auto& vertex : model.vertices)
    {
      positions.push_back(vertex.pos);
      normals.push_back(vertex.normal);
    }

    return thumbnail::drawModelThumbnail(positions, normals, model.indices);
  }
}

ThumbnailStore::Decoder makeAssetThumbnailDecoder()
{
  return [](const std::filesystem::path& source,
            const std::span<const std::uint8_t> bytes) -> std::optional<thumbnail::RgbaImage> {
    if (!thumbnail::isModelFile(source))
    {
      return thumbnail::decodeThumbnail(bytes);
    }

    return bytes.size() > thumbnail::maxModelFileBytes ? std::nullopt : drawModelFile(source);
  };
}
