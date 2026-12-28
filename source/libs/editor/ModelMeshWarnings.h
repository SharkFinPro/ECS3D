#ifndef MODELMESHWARNINGS_H
#define MODELMESHWARNINGS_H

#include <filesystem>
#include <string>
#include <vector>

// Reads a model file as the renderer does and returns its mesh problems, each naming the file. Empty for a
// clean model, for one over the size cap and for one that cannot be read, which the renderer reports itself.
[[nodiscard]] std::vector<std::string> modelMeshWarnings(const std::filesystem::path& file);

#endif //MODELMESHWARNINGS_H
