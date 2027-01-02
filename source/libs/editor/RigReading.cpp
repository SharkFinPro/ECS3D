#include "RigReading.h"
#include <ProjectPaths.h>
#include <VulkanEngine/components/assets/objects/RiggedModelFile.h>
#include <glm/gtc/quaternion.hpp>

RigRead readRig(const std::filesystem::path& file, const bool always)
{
  const std::string path = pathToUtf8(file);
  if (!always && !vke::modelFileHasRig(path.c_str()))
  {
    return {};
  }

  const auto rigged = vke::readRiggedModelFile(path.c_str(), glm::quat(1.0f, 0.0f, 0.0f, 0.0f));

  // A file of clips alone reads as bones without a single part.
  return { convertRig(rigged.bones, rigged.clips, rigged.warnings), !rigged.parts.empty() };
}
