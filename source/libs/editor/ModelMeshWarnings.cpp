#include "ModelMeshWarnings.h"
#include "MeshCheck.h"
#include <Log.h>
#include <ProjectPaths.h>
#include <VulkanEngine/components/assets/objects/ModelImport.h>
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>
#include <cstdint>
#include <exception>
#include <system_error>

namespace {
  // The file is parsed on the frame, so a larger one is not read at all.
  constexpr std::uintmax_t maxFileBytes = 32u * 1024u * 1024u;
}

std::vector<std::string> modelMeshWarnings(const std::filesystem::path& file)
{
  std::error_code ec;
  if (std::filesystem::file_size(file, ec) > maxFileBytes || ec)
  {
    return {};
  }

  std::vector<std::string> result;

  try
  {
    const auto model = vke::importModel(file.string(), glm::quat(1.0f, 0.0f, 0.0f, 0.0f));

    std::vector<glm::vec3> positions;
    positions.reserve(model.vertices.size());
    for (const auto& vertex : model.vertices)
    {
      positions.push_back(vertex.pos);
    }

    for (const auto& warning : meshCheck::warnings(meshCheck::check(positions, model.indices)))
    {
      result.push_back("Model '" + pathToUtf8(file.filename()) + "': " + warning);
    }
  }
  catch (const std::exception& e)
  {
    Log::info(LogCategory::editor, std::string("The mesh check could not read the model: ") + e.what());
  }

  return result;
}
