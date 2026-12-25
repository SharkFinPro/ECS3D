#include "AssetImport.h"
#include "ModelFileReferences.h"
#include "ProjectPaths.h"
#include "assets/AssetRegistry.h"
#include <algorithm>
#include <cstddef>
#include <exception>
#include <random>
#include <stdexcept>
#include <utility>

namespace
{
  constexpr std::size_t namedMissingFiles = 5;

  std::string assetsFolder(const ImportKind kind)
  {
    switch (kind)
    {
      case ImportKind::model: return "assets/models";
      case ImportKind::texture: return "assets/textures";
      case ImportKind::audio: return "assets/audio";
    }

    return {};
  }

  std::string targetPath(const AssetImportPlan& plan, const std::string& stem)
  {
    return assetsFolder(plan.kind) + "/" + stem + (plan.references.empty() ? plan.extension : std::string());
  }

  // The model's own file name; a record's spelling of it can differ in case from its folder's.
  std::string modelFile(const AssetImportPlan& plan, const std::string& stem)
  {
    return stem == plan.stem && !plan.recordedFile.empty() ? plan.recordedFile : stem + plan.extension;
  }

  std::string recordPath(const AssetImportPlan& plan, const std::string& stem)
  {
    const std::string file = modelFile(plan, stem);

    return assetsFolder(plan.kind) + "/" + (plan.references.empty() ? file : stem + "/" + file);
  }

  std::filesystem::path under(const std::filesystem::path& folder, const std::string& relative)
  {
    return folder / pathFromUtf8(relative.c_str());
  }

  std::string importStem(const AssetImportRequest& request)
  {
    const auto typed = pathFromUtf8(request.name.c_str()).filename();
    std::string stem = typed == "." || typed == ".." ? std::string() : pathToUtf8(typed);

    // Windows drops trailing dots and spaces from a folder name, which would leave the record naming another one.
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

  std::string missingFiles(const AssetImportPlan& plan)
  {
    std::string names;
    std::size_t count = 0;
    for (const auto& reference : plan.references)
    {
      std::error_code error;
      if (std::filesystem::is_regular_file(under(plan.source.parent_path(), reference), error))
      {
        continue;
      }

      if (++count <= namedMissingFiles)
      {
        names += (names.empty() ? "" : ", ") + reference;
      }
    }

    if (count > namedMissingFiles)
    {
      names += " and " + std::to_string(count - namedMissingFiles) + " more";
    }

    return names;
  }

  bool sameIgnoringCase(const std::string& left, const std::string& right)
  {
    const auto lower = [](const char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };

    return std::ranges::equal(left, right, {}, lower, lower);
  }

  std::vector<std::string> recordsAt(const AssetImportPlan& plan, const std::string& path)
  {
    return plan.recorded ? plan.recorded(path) : std::vector<std::string>();
  }

  // The recorded path that is this one, else one that differs only in case, else one inside it.
  std::optional<std::string> recordedSpelling(const AssetImportPlan& plan, const std::string& path)
  {
    const auto records = recordsAt(plan, path);
    for (const auto& matches : { +[](const std::string& a, const std::string& b) { return a == b; },
                                 &sameIgnoringCase })
    {
      const auto found = std::ranges::find_if(records, [&](const auto& record) { return matches(record, path); });
      if (found != records.end())
      {
        return *found;
      }
    }

    return records.empty() ? std::nullopt : std::optional(records.front());
  }

  bool isTaken(const AssetImportPlan& plan, const std::string& path)
  {
    return std::filesystem::exists(under(plan.root, path)) || recordedSpelling(plan, path).has_value();
  }

  void refuseReferenceOnModel(const AssetImportPlan& plan, const std::string& stem)
  {
    for (const auto& reference : plan.references)
    {
      if (sameIgnoringCase(reference, modelFile(plan, stem)))
      {
        throw std::runtime_error("The model also names a file called " + reference + ". Pick another name.");
      }
    }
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
    std::filesystem::create_directories(to.parent_path(), error);
    if (!error)
    {
      std::filesystem::copy_file(from, to, error);
    }

    if (error)
    {
      throw std::runtime_error("Could not copy " + pathToUtf8(from.filename()) + ": " + error.message());
    }
  }

  void stage(const AssetImportPlan& plan, const std::string& stem, const std::filesystem::path& staged)
  {
    if (plan.references.empty())
    {
      copyFile(plan.source, staged);
      return;
    }

    const auto model = under(staged, modelFile(plan, stem));
    copyFile(plan.source, model);
    for (const auto& reference : plan.references)
    {
      const auto from = under(plan.source.parent_path(), reference);
      const auto to = under(staged, reference);
      // Two names the file system takes for one, which is fine only when both mean the same source file.
      if (std::filesystem::exists(to))
      {
        const auto& first = std::filesystem::equivalent(to, model) ? plan.source : to;
        if (first != to && std::filesystem::equivalent(from, first))
        {
          continue;
        }

        throw std::runtime_error("The model names " + reference + ", which would overwrite another of its files.");
      }

      copyFile(from, to);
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
    for (int suffix = 1; isTaken(plan, targetPath(plan, stem)) && suffix < 100000; ++suffix)
    {
      stem = plan.stem + "-" + std::to_string(suffix);
    }

    return stem;
  }

  std::vector<std::string> modelReferences(const std::filesystem::path& source)
  {
    auto references = findModelFileReferences(source);
    if (!references.error.empty())
    {
      throw std::runtime_error(references.error);
    }

    return std::move(references.files);
  }

  // Whether the import writes the file that is at this entry of the folder it replaces.
  bool isRewritten(const AssetImportPlan& plan, const std::filesystem::path& folder, const std::filesystem::path& entry)
  {
    std::error_code error;
    if (std::filesystem::equivalent(under(folder, modelFile(plan, plan.stem)), entry, error))
    {
      return true;
    }

    return std::ranges::any_of(plan.references, [&](const auto& reference) {
      std::error_code referenceError;
      return std::filesystem::equivalent(under(folder, reference), entry, referenceError);
    });
  }

  // False when what is at target holds more than this file or model.
  bool canReplace(const AssetImportPlan& plan, const std::filesystem::path& target)
  {
    if (!std::filesystem::exists(target))
    {
      return true;
    }

    if (plan.references.empty())
    {
      return std::filesystem::is_regular_file(target);
    }

    if (!std::filesystem::is_regular_file(under(target, modelFile(plan, plan.stem))))
    {
      return false;
    }

    return std::ranges::all_of(std::filesystem::recursive_directory_iterator(target), [&](const auto& entry) {
      return std::filesystem::is_directory(entry.symlink_status()) || isRewritten(plan, target, entry.path());
    });
  }

  // False when a record other than this model's lies in its folder.
  bool onlyItsRecord(const AssetImportPlan& plan)
  {
    if (plan.references.empty())
    {
      return true;
    }

    const std::string own = recordPath(plan, plan.stem);

    return std::ranges::all_of(recordsAt(plan, targetPath(plan, plan.stem)),
                               [&](const auto& record) { return record == own; });
  }

  // Finds what already has the target and takes its spelling. A record's wins, since only its exact path keeps it.
  void adoptTakenName(AssetImportPlan& plan)
  {
    const std::string path = targetPath(plan, plan.stem);
    const auto target = under(plan.root, path);
    const bool onDisk = std::filesystem::exists(target);
    if (onDisk && plan.references.empty() && !std::filesystem::is_regular_file(target))
    {
      throw std::runtime_error(path + " is in the way and is not a file.");
    }

    const auto record = recordedSpelling(plan, recordPath(plan, plan.stem));
    plan.clash = onDisk || recordedSpelling(plan, path).has_value();
    if (!plan.clash)
    {
      return;
    }

    if (!record && !onDisk)
    {
      // Only the records of other models lie there.
      plan.replaceable = false;
      return;
    }

    const auto existing = record ? pathFromUtf8(record->c_str()) : pathFromUtf8(nameOnDisk(target).c_str());
    // A model's folder on disk carries the stem alone, dots included.
    const bool folderName = !record && !plan.references.empty();
    plan.stem = pathToUtf8(folderName ? existing : existing.stem());
    if (!folderName)
    {
      plan.extension = pathToUtf8(existing.extension());
    }

    if (record && !plan.references.empty())
    {
      plan.stem = pathToUtf8(existing.parent_path().filename());
      plan.recordedFile = pathToUtf8(existing.filename());
    }

    plan.replaceable = canReplace(plan, under(plan.root, targetPath(plan, plan.stem))) && onlyItsRecord(plan);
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

    if (plan.kind == ImportKind::model)
    {
      plan.references = modelReferences(plan.source);
    }

    if (const std::string missing = missingFiles(plan); !missing.empty())
    {
      throw std::runtime_error("Files the model names are missing: " + missing);
    }

    plan.stem = importStem(request);
    plan.extension = pathToUtf8(plan.source.extension());
    adoptTakenName(plan);

    refuseReferenceOnModel(plan, plan.stem);
    plan.target = targetPath(plan, plan.stem);
  }
}

RecordedPath recordedAssetPaths(const AssetRegistry& registry)
{
  return [&registry](const std::string& path) {
    const std::string folder = path + "/";
    std::vector<std::string> found;
    for (const auto& [uuid, record] : registry.getAssets())
    {
      if (sameIgnoringCase(record.path, path) || sameIgnoringCase(record.path.substr(0, folder.size()), folder))
      {
        found.push_back(record.path);
      }
    }

    return found;
  };
}

AssetImportPlan planAssetImport(const std::filesystem::path& root, const AssetImportRequest& request,
                                RecordedPath recorded)
{
  AssetImportPlan plan;
  plan.recorded = std::move(recorded);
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
    if (isTaken(plan, targetPath(plan, stem)))
    {
      if (!choice)
      {
        return { {}, targetPath(plan, stem) + " already exists." };
      }

      // Looked at again, since the target may have changed after the plan was made.
      if (*choice == ImportClashChoice::replace &&
          (!plan.replaceable || !canReplace(plan, under(plan.root, targetPath(plan, stem)))))
      {
        return { {}, targetPath(plan, stem) + " holds something else, so it cannot be replaced." };
      }

      stem = *choice == ImportClashChoice::keepBoth ? freeStem(plan) : stem;
    }

    refuseReferenceOnModel(plan, stem);

    StagingFolder staging(plan.root, plan.kind);
    stage(plan, stem, staging.path() / "new");
    putInPlace(staging, under(plan.root, targetPath(plan, stem)), move ? move : renameEntry);

    return { recordPath(plan, stem), {} };
  }
  catch (const std::exception& e)
  {
    return { {}, e.what() };
  }
}
