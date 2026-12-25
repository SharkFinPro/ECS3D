#ifndef ASSETIMPORT_H
#define ASSETIMPORT_H

#include <array>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

// Copying a picked model, texture or sound, with every file a model names, into a project's assets folder.

class AssetRegistry;

enum class ImportKind {
  model,
  texture,
  audio
};

// The sound formats that can be imported, lower case.
inline constexpr std::array<std::string_view, 3> audioImportExtensions = { ".wav", ".flac", ".mp3" };

struct AssetImportRequest {
  std::filesystem::path source;
  // UTF-8. Only its last component is used; empty takes the source's own stem.
  std::string name;
  ImportKind kind = ImportKind::model;
};

enum class ImportClashChoice {
  replace,
  keepBoth
};

// The recorded paths that are this project-relative one or lie inside it, ignoring case, in the records' spelling.
using RecordedPath = std::function<std::vector<std::string>(const std::string& path)>;

// The paths the registry's records name, whether or not the project holds a file there.
[[nodiscard]] RecordedPath recordedAssetPaths(const AssetRegistry& registry);

struct AssetImportPlan {
  std::filesystem::path root;
  std::filesystem::path source;
  ImportKind kind = ImportKind::model;
  // What the model names, relative to its folder. With any, the model gets a folder of its own.
  std::vector<std::string> references;
  std::string stem;
  std::string extension;
  // The model file's name as a record spells it, when a record names the model in its own folder.
  std::string recordedFile;
  // The file or folder the import writes, relative to the root, and whether a file or a record already has it.
  std::string target;
  bool clash = false;
  // False when replacing what is there would delete a file the import does not write, or strand another record.
  bool replaceable = true;
  RecordedPath recorded;
  std::string error;
};

struct AssetImportResult {
  // Forward slashes, relative to the project root: what the asset record stores. Empty on an error.
  std::string path;
  std::string error;
};

// Renames a file or folder; a test replaces it to make a step fail.
using ImportMove = std::function<void(const std::filesystem::path& from, const std::filesystem::path& to,
                                      std::error_code& error)>;

// Works out the import and reports why it cannot happen, without writing anything.
[[nodiscard]] AssetImportPlan planAssetImport(const std::filesystem::path& root, const AssetImportRequest& request,
                                              RecordedPath recorded = {});

// Carries a plan out, all or nothing. A target that is taken needs a choice, and replace only a replaceable one. Never
// writes outside <root>/assets.
[[nodiscard]] AssetImportResult executeAssetImport(const AssetImportPlan& plan,
                                                   std::optional<ImportClashChoice> choice = std::nullopt,
                                                   const ImportMove& move = {});

#endif //ASSETIMPORT_H
