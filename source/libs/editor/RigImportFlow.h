#ifndef RIGIMPORTFLOW_H
#define RIGIMPORTFLOW_H

#include "AssetCreateFlow.h"
#include "RigReading.h"
#include <BackgroundReads.h>
#include <Log.h>
#include <NewUuid.h>
#include <ProjectPaths.h>
#include <animation/SkeletonMatch.h>
#include <assets/AssetRegistry.h>
#include <edits/RigEdits.h>
#include <algorithm>
#include <cctype>
#include <exception>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// Imports a glTF model's skeleton and clips along with it. The file is read on a worker, and the model record waits
// for it, so that model, skeleton and clips are added as one plan.
class RigImportFlow {
public:
  struct Actions {
    // Runs on a worker, so it must not touch the editor's state.
    std::function<RigRead(const std::filesystem::path& file, bool always)> read;
    // Hands a job to a worker, or runs it.
    std::function<void(std::function<void()> job)> submit;
  };

  struct Result {
    edits::RigPlan plan;  // its warnings name the model
  };

  explicit RigImportFlow(Actions actions)
    : m_actions(std::move(actions))
  {}

  [[nodiscard]] static bool reads(const std::filesystem::path& file)
  {
    std::string extension = pathToUtf8(file.extension());
    std::ranges::transform(extension, extension.begin(), [](const unsigned char c) { return std::tolower(c); });

    return extension == ".glb" || extension == ".gltf";
  }

  // path is the record's, relative to the project; file is where it is. Replaces a pending read of the same path.
  void request(const AssetRegistry& registry, const std::string& path, const std::filesystem::path& file)
  {
    const auto* held = registry.getByPath(path);
    // A model that was rigged stays rigged, whatever its file holds now.
    const bool always = held && (!held->skeleton.is_nil() || skeletonForModel(registry, held->uuid).has_value());

    const auto ticket = newUuid();
    m_newest[path] = { ticket, held && held->type == AssetType::Model };
    m_reads.request(ticket, path, [read = m_actions.read, file, always] { return read(file, always); }, 1,
                    [this](auto job) { m_actions.submit(std::move(job)); });
  }

  // The next finished read, planned against the registry as it is now. The plan must be applied before the next call.
  [[nodiscard]] std::optional<Result> poll(const AssetRegistry& registry, const bool editable)
  {
    std::optional<Result> result;
    m_reads.takeFinished([&result] { return result.has_value(); },
      [&](const uuids::uuid& ticket, const std::string& path, const auto& load) {
        const auto newest = m_newest.find(path);
        if (newest == m_newest.end() || newest->second.ticket != ticket)
        {
          return;
        }

        const bool hadRecord = newest->second.hadRecord;
        m_newest.erase(newest);
        result = editable ? finish(registry, path, hadRecord, load) : dropped(path);
      });

    return result;
  }

  // Whether an import has yet to change the project, or to turn out to change nothing.
  [[nodiscard]] bool hasPending() const
  {
    return !m_newest.empty();
  }

  // For a project that is gone: nothing pending is added to the next one.
  void cancel()
  {
    if (!m_newest.empty())
    {
      Log::warn(LogCategory::editor, "Another project was opened while " + std::to_string(m_newest.size()) +
                " model(s) were being read, so they were not added.");
    }

    m_reads.cancel();
    m_newest.clear();
  }

private:
  struct Pending {
    uuids::uuid ticket;
    bool hadRecord;  // whether the path had a model when the read was asked for
  };

  Actions m_actions;
  BackgroundReads<RigRead> m_reads;
  // By path, so that an earlier read of a file imported again is not published.
  std::unordered_map<std::string, Pending> m_newest;

  [[nodiscard]] static std::string fileName(const std::string& path)
  {
    return pathToUtf8(pathFromUtf8(path.c_str()).filename());
  }

  static void nameWarnings(const std::string& path, std::vector<std::string>& warnings)
  {
    for (auto& warning : warnings)
    {
      warning = "Model '" + fileName(path) + "': " + warning;
    }
  }

  [[nodiscard]] static Result dropped(const std::string& path)
  {
    Result result{ { {}, { "Not added: the server is no longer editable." } } };
    nameWarnings(path, result.plan.warnings);

    return result;
  }

  template <typename Load>
  [[nodiscard]] static Result finish(const AssetRegistry& registry, const std::string& path, const bool hadRecord,
                                     const Load& load)
  {
    const auto* held = registry.getByPath(path);
    // Another kind of asset has the path, which leaves the file without a record, as for any other import.
    if (held && held->type != AssetType::Model)
    {
      return {};
    }

    if (hadRecord && !held)
    {
      Result removed{ { {}, { "It was removed while its file was read, so nothing was imported." } } };
      nameWarnings(path, removed.plan.warnings);

      return removed;
    }

    edits::RigModel model{ .uuid = held ? held->uuid : newUuid(), .path = path,
                           .label = pathToUtf8(pathFromUtf8(path.c_str()).stem()) };
    Result result;

    try
    {
      const RigRead read = load();
      if (read.rig && read.hasMeshes)
      {
        result.plan = planRig(registry, model, *read.rig);
      }
      else if (read.rig)
      {
        result.plan.warnings.emplace_back("It holds no mesh, so its skeleton and clips were not imported.");
      }
    }
    catch (const std::exception& e)
    {
      result.plan.warnings.push_back("Its skeleton and clips could not be read: " + std::string(e.what()));
    }

    // A rig that could not be planned must not lose the model.
    if (!held && result.plan.ops.empty())
    {
      result.plan.ops.push_back({ edits::AssetOp::Kind::add,
                                  AssetCreateFlow::importedAssetJson(model.uuid, path, ImportKind::model) });
    }

    nameWarnings(path, result.plan.warnings);

    return result;
  }

  // Keeps the shared skeleton a model names only while the file's bones still fit it.
  [[nodiscard]] static edits::RigPlan planRig(const AssetRegistry& registry, edits::RigModel& model,
                                              const ImportedRig& rig)
  {
    const auto* held = registry.getByUUID(model.uuid);
    bool unshared = false;
    if (held && !held->skeleton.is_nil() && held->skeleton != animationAssetId(model.uuid, "skeleton"))
    {
      const auto shared = registry.skeleton(held->skeleton);
      unshared = !shared || !bonesMatch(shared->skeleton, rig.skeleton);
      if (!unshared)
      {
        model.sharedSkeleton = held->skeleton;
      }
    }

    auto plan = edits::planRigImport(registry, model, rig.skeleton, rig.clips);
    if (unshared && !plan.ops.empty())
    {
      plan.warnings.emplace_back("Its bones no longer fit the shared skeleton, so it has its own now.");
    }

    plan.warnings.insert(plan.warnings.begin(), rig.warnings.begin(), rig.warnings.end());
    Log::info(LogCategory::assets, "Read the rig of '" + fileName(model.path) + "': " +
              std::to_string(rig.skeleton.getBones().size()) + " bones, " + std::to_string(rig.clips.size()) +
              " clips.");

    return plan;
  }
};

#endif //RIGIMPORTFLOW_H
