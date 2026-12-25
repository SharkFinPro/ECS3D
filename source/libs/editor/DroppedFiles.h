#ifndef DROPPEDFILES_H
#define DROPPEDFILES_H

#include <AssetImport.h>
#include <ProjectPaths.h>
#include <ProjectSerializer.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

// What a set of files dropped on the editor is, judged by type.

struct UnusedFile {
  std::filesystem::path file;
  std::string reason;
};

struct DroppedFiles {
  // Set when the drop is one project and nothing else: open it.
  std::optional<std::filesystem::path> project;
  std::vector<AssetImportRequest> imports;
  std::vector<UnusedFile> unused;
};

namespace droppedFiles {
  [[nodiscard]] inline std::string lowerExtension(const std::filesystem::path& file)
  {
    std::string extension = pathToUtf8(file.extension());
    std::ranges::transform(extension, extension.begin(), [](const char c) {
      return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    });

    return extension;
  }

  // The file picker's form of audioImportExtensions: "wav,flac,mp3".
  [[nodiscard]] inline std::string audioPickerFilter()
  {
    std::string filter;
    for (const auto extension : audioImportExtensions)
    {
      filter += (filter.empty() ? "" : ",") + std::string(extension.substr(1));
    }

    return filter;
  }

  // A project folder, a ".ecs3d" file, or a ".json" file that loads as a project.
  [[nodiscard]] inline bool isProject(const std::filesystem::path& path)
  {
    std::error_code error;
    const auto location = locateProject(path);
    if (std::filesystem::is_directory(path, error))
    {
      return std::filesystem::exists(location.projectFile, error);
    }

    if (!location.root.empty())
    {
      return true;
    }

    if (lowerExtension(path) != ".json")
    {
      return false;
    }

    std::ifstream in(path, std::ios::binary);
    return in && isProjectDocument(nlohmann::json::parse(in, nullptr, false));
  }

  [[nodiscard]] inline std::optional<ImportKind> importKind(const std::filesystem::path& file)
  {
    static constexpr std::array<std::string_view, 4> models = { ".glb", ".gltf", ".obj", ".fbx" };
    static constexpr std::array<std::string_view, 5> textures = { ".png", ".jpg", ".jpeg", ".tga", ".bmp" };

    const std::string extension = lowerExtension(file);
    if (std::ranges::find(models, extension) != models.end())
    {
      return ImportKind::model;
    }

    if (std::ranges::find(textures, extension) != textures.end())
    {
      return ImportKind::texture;
    }

    if (std::ranges::find(audioImportExtensions, extension) != audioImportExtensions.end())
    {
      return ImportKind::audio;
    }

    return std::nullopt;
  }

  [[nodiscard]] inline DroppedFiles sort(const std::vector<std::filesystem::path>& paths)
  {
    DroppedFiles dropped;
    std::vector<std::filesystem::path> projects;
    for (const auto& path : paths)
    {
      std::error_code error;
      if (isProject(path))
      {
        projects.push_back(path);
      }
      else if (const auto kind = importKind(path); kind && !std::filesystem::is_directory(path, error))
      {
        dropped.imports.push_back({ path, {}, *kind });
      }
      else
      {
        dropped.unused.push_back({ path, std::filesystem::is_directory(path, error)
          ? "not a project folder" : "not a model, texture, sound or project" });
      }
    }

    if (projects.size() == 1 && paths.size() == 1)
    {
      dropped.project = projects.front();
      return dropped;
    }

    const std::string reason = projects.size() > 1 ? "only one project can be opened at a time"
                                                   : "a project is only opened when dropped alone";
    for (const auto& project : projects)
    {
      dropped.unused.push_back({ project, reason });
    }

    return dropped;
  }

  [[nodiscard]] inline bool brings(const AssetImportPlan& plan, const std::filesystem::path& file)
  {
    return plan.error.empty() && std::ranges::any_of(plan.references, [&](const std::string& reference) {
      std::error_code error;
      return std::filesystem::equivalent(file, plan.source.parent_path() / pathFromUtf8(reference.c_str()), error);
    });
  }

  // Drops what a planned model already brings along: it is neither a texture of its own nor unused.
  inline void removeBroughtAlong(std::vector<AssetImportPlan>& plans, std::vector<UnusedFile>& unused)
  {
    // Copied first: erasing from plans moves the models being asked.
    const std::vector<AssetImportPlan> planned = plans;
    const auto isBrought = [&planned](const std::filesystem::path& file) {
      return std::ranges::any_of(planned, [&file](const AssetImportPlan& plan) { return brings(plan, file); });
    };

    std::erase_if(plans, [&isBrought](const AssetImportPlan& plan) {
      return plan.kind == ImportKind::texture && isBrought(plan.source);
    });
    std::erase_if(unused, [&isBrought](const UnusedFile& entry) { return isBrought(entry.file); });
  }
}

#endif //DROPPEDFILES_H
