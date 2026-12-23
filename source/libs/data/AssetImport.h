#ifndef ASSETIMPORT_H
#define ASSETIMPORT_H

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <system_error>

// Copying a picked model or texture into a project's assets folder.

enum class ImportKind {
  model,
  texture
};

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

struct AssetImportPlan {
  std::filesystem::path root;
  std::filesystem::path source;
  ImportKind kind = ImportKind::model;
  std::string stem;
  std::string extension;
  // The file the import writes, relative to the root, and whether something is already there.
  std::string target;
  bool clash = false;
  std::string error;
};

struct AssetImportResult {
  // Forward slashes, relative to the project root: what the asset record stores. Empty on an error.
  std::string path;
  std::string error;
};

// Renames a file; a test replaces it to make a step fail.
using ImportMove = std::function<void(const std::filesystem::path& from, const std::filesystem::path& to,
                                      std::error_code& error)>;

// Works out the import and reports why it cannot happen, without writing anything.
[[nodiscard]] AssetImportPlan planAssetImport(const std::filesystem::path& root, const AssetImportRequest& request);

// Carries a plan out, all or nothing. A target that exists needs a choice. Never writes outside <root>/assets.
[[nodiscard]] AssetImportResult executeAssetImport(const AssetImportPlan& plan,
                                                   std::optional<ImportClashChoice> choice = std::nullopt,
                                                   const ImportMove& move = {});

#endif //ASSETIMPORT_H
