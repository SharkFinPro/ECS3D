#ifndef TEMPORARYFILE_H
#define TEMPORARYFILE_H

#include <filesystem>

// <file>.<8 hex>.tmp, unique per call so that separate programs writing one file never share a staging file.
[[nodiscard]] std::filesystem::path uniqueTemporaryPath(const std::filesystem::path& file);

#endif //TEMPORARYFILE_H
