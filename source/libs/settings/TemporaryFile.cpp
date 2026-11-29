#include "TemporaryFile.h"
#include <cstdio>
#include <random>

std::filesystem::path uniqueTemporaryPath(const std::filesystem::path& file)
{
  std::random_device device;
  char suffix[16];
  std::snprintf(suffix, sizeof(suffix), "%08x", static_cast<unsigned>(device()));

  auto temporary = file;
  temporary += ".";
  temporary += suffix;
  temporary += ".tmp";

  return temporary;
}
