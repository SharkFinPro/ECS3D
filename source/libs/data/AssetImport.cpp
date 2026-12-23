#include "AssetImport.h"
#include "ProjectPaths.h"
#include <exception>
#include <random>
#include <stdexcept>
#include <vector>

namespace
{
  std::string assetsFolder(const ImportKind kind)
  {
    return kind == ImportKind::model ? "assets/models" : "assets/textures";
  }

  std::string targetPath(const AssetImportPlan& plan, const std::string& stem)
  {
    return assetsFolder(plan.kind) + "/" + stem + plan.extension;
  }

  std::filesystem::path under(const std::filesystem::path& folder, const std::string& relative)
  {
    return folder / pathFromUtf8(relative.c_str());
  }

  std::string importStem(const AssetImportRequest& request)
  {
    const auto typed = pathFromUtf8(request.name.c_str()).filename();
    std::string stem = typed == "." || typed == ".." ? std::string() : pathToUtf8(typed);

    // Windows drops trailing dots and spaces from a file name, which would leave the record naming another one.
    const auto last = stem.find_last_not_of(". ");
    stem.erase(last == std::string::npos ? 0 : last + 1);

    return stem.empty() ? pathToUtf8(request.source.stem()) : stem;
  }

  // A case-insensitive file system finds the entry under another spelling too; the record holds only one.
  std::string nameOnDisk(const std::filesystem::path& entryPath)
  {
    std::string found = pathToUtf8(entryPath.filename());
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(entryPath.parent_path(), error))
    {
      if (entry.path().filename() == entryPath.filename())
      {
        return pathToUtf8(entryPath.filename());
      }

      if (std::filesystem::equivalent(entry.path(), entryPath, error))
      {
        found = pathToUtf8(entry.path().filename());
      }
    }

    return found;
  }

  // A uniquely named folder under <root>/assets, removed with whatever is left in it, along with the folders
  // made for an import that did not happen.
  class StagingFolder {
  public:
    StagingFolder(const std::filesystem::path& root, const ImportKind kind)
    {
      const auto folder = under(root, assetsFolder(kind));
      std::error_code error;
      for (const auto& made : { folder, folder.parent_path() })
      {
        if (!std::filesystem::exists(made, error))
        {
          m_made.push_back(made);
        }
      }

      std::filesystem::create_directories(folder);

      std::random_device device;
      do
      {
        m_path = folder.parent_path() / (".import-" + std::to_string(device()));
      } while (!std::filesystem::create_directory(m_path));
    }

    StagingFolder(const StagingFolder&) = delete;
    StagingFolder& operator=(const StagingFolder&) = delete;

    ~StagingFolder()
    {
      std::error_code error;
      if (!m_keep)
      {
        std::filesystem::remove_all(m_path, error);
      }

      // remove() leaves a folder that holds anything.
      for (const auto& made : m_made)
      {
        std::filesystem::remove(made, error);
      }
    }

    void keep()
    {
      m_keep = true;
    }

    [[nodiscard]] const std::filesystem::path& path() const
    {
      return m_path;
    }

  private:
    std::filesystem::path m_path;
    std::vector<std::filesystem::path> m_made;
    bool m_keep = false;
  };

  void copyFile(const std::filesystem::path& from, const std::filesystem::path& to)
  {
    std::error_code error;
    std::filesystem::copy_file(from, to, error);
    if (error)
    {
      throw std::runtime_error("Could not copy " + pathToUtf8(from.filename()) + ": " + error.message());
    }
  }

  // Moves what is at target aside, moves the staged copy in, and puts the old one back if that fails.
  void putInPlace(StagingFolder& staging, const std::filesystem::path& target, const ImportMove& moveEntry)
  {
    const auto aside = staging.path() / "old";
    const bool replacing = std::filesystem::exists(target);
    std::error_code error;
    if (replacing)
    {
      moveEntry(target, aside, error);
      if (error)
      {
        throw std::runtime_error("Could not replace " + pathToUtf8(target.filename()) + ": " + error.message());
      }
    }

    moveEntry(staging.path() / "new", target, error);
    if (!error)
    {
      return;
    }

    std::string message = "Could not put " + pathToUtf8(target.filename()) + " in place: " + error.message();
    if (replacing)
    {
      std::error_code restoreError;
      moveEntry(aside, target, restoreError);
      if (restoreError)
      {
        staging.keep();
        message += ". The previous content is at " + pathToUtf8(aside);
      }
    }

    throw std::runtime_error(message);
  }

  std::string freeStem(const AssetImportPlan& plan)
  {
    std::string stem = plan.stem;
    for (int suffix = 1; std::filesystem::exists(under(plan.root, targetPath(plan, stem))) && suffix < 100000;
         ++suffix)
    {
      stem = plan.stem + "-" + std::to_string(suffix);
    }

    return stem;
  }

  void adoptExistingName(AssetImportPlan& plan, const std::filesystem::path& target)
  {
    const auto existing = pathFromUtf8(nameOnDisk(target).c_str());
    plan.stem = pathToUtf8(existing.stem());
    plan.extension = pathToUtf8(existing.extension());
  }

  void fillPlan(AssetImportPlan& plan, const AssetImportRequest& request)
  {
    if (plan.root.empty())
    {
      throw std::runtime_error("The project has no folder. Save it to one first.");
    }

    if (!std::filesystem::is_regular_file(plan.source))
    {
      throw std::runtime_error("The file could not be read.");
    }

    plan.stem = importStem(request);
    plan.extension = pathToUtf8(plan.source.extension());
    const auto target = under(plan.root, targetPath(plan, plan.stem));
    plan.clash = std::filesystem::exists(target);
    if (plan.clash)
    {
      adoptExistingName(plan, target);
    }

    plan.target = targetPath(plan, plan.stem);
  }
}

AssetImportPlan planAssetImport(const std::filesystem::path& root, const AssetImportRequest& request)
{
  AssetImportPlan plan;
  plan.root = root;
  plan.source = request.source;
  plan.kind = request.kind;

  try
  {
    fillPlan(plan, request);
  }
  catch (const std::exception& e)
  {
    plan.error = e.what();
  }

  return plan;
}

AssetImportResult executeAssetImport(const AssetImportPlan& plan, const std::optional<ImportClashChoice> choice,
                                     const ImportMove& move)
{
  if (!plan.error.empty())
  {
    return { {}, plan.error };
  }

  const ImportMove renameEntry = [](const std::filesystem::path& from, const std::filesystem::path& to,
                                      std::error_code& error) { std::filesystem::rename(from, to, error); };

  try
  {
    std::string stem = plan.stem;
    if (std::filesystem::exists(under(plan.root, targetPath(plan, stem))))
    {
      if (!choice)
      {
        return { {}, targetPath(plan, stem) + " already exists." };
      }

      stem = *choice == ImportClashChoice::keepBoth ? freeStem(plan) : stem;
    }

    StagingFolder staging(plan.root, plan.kind);
    copyFile(plan.source, staging.path() / "new");
    putInPlace(staging, under(plan.root, targetPath(plan, stem)), move ? move : renameEntry);

    return { targetPath(plan, stem), {} };
  }
  catch (const std::exception& e)
  {
    return { {}, e.what() };
  }
}
