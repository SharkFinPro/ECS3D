#ifndef FILEREPLACEMENT_H
#define FILEREPLACEMENT_H

#include <filesystem>
#include <functional>
#include <ios>
#include <iosfwd>
#include <string>

inline constexpr const char* temporaryFileSuffix = ".tmp";

// Replaces file with what write produces: it goes to <file>.tmp first, which is renamed onto file once it is flushed
// and closed. On failure file is untouched, the temporary file is removed and error names the file concerned. The new
// file keeps the old one's permissions, and a read-only file is refused. A symbolic link stays a link and its target
// is replaced. One writer per file: the temporary name is fixed.
[[nodiscard]] bool replaceFile(const std::filesystem::path& file, const std::function<void(std::ostream&)>& write,
                               std::string& error, std::ios::openmode mode = std::ios::binary);

#endif //FILEREPLACEMENT_H
