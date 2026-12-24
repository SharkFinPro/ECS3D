#ifndef MODELFILEREFERENCES_H
#define MODELFILEREFERENCES_H

#include <filesystem>
#include <string>
#include <vector>

struct ModelFileReferences {
  // UTF-8, forward slashes, relative to the model's folder, without "." or ".." and without repeats.
  std::vector<std::string> files;
  // Why the model cannot be brought into a project with its files; empty when it can.
  std::string error;
};

// The other files a model names: the buffer and image uris of a .gltf or .glb, and the material libraries of an
// .obj with their texture maps. A named file need not exist. Other formats name none. A name that could reach
// outside the model's folder, directly or through a link, or that is not UTF-8, is an error.
[[nodiscard]] ModelFileReferences findModelFileReferences(const std::filesystem::path& model);

#endif //MODELFILEREFERENCES_H
