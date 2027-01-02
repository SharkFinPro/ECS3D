#ifndef RIGREADING_H
#define RIGREADING_H

#include <RigImport.h>
#include <filesystem>
#include <optional>

struct RigRead {
  std::optional<ImportedRig> rig;  // empty for a file without animations or a skin, unless always was set
  bool hasMeshes = true;
};

// Reads a model file's skeleton and clips, turned as the flattened model is loaded. Throws when the file cannot be
// read or its bones cannot make a skeleton.
[[nodiscard]] RigRead readRig(const std::filesystem::path& file, bool always);

#endif //RIGREADING_H
