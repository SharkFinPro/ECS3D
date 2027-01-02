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
#include <deque>
#include <exception>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// Imports a glTF file's skeleton and clips: along with its model, for a model already in the project, or only the clips
// for a skeleton. The file is read on a worker, and a new model's record waits for it, so that model, skeleton and clips
// are added as one plan.
class RigImportFlow {
public:
  struct Actions {
    // Runs on a worker, so it must not touch the editor's state.
    std::function<RigRead(const std::filesystem::path& file, bool always)> read;
    // Hands a job to a worker, or runs it.
    std::function<void(std::function<void()> job)> submit;
  };

  struct Result {
    edits::RigPlan plan;  // its warnings name the file
  };

  struct SkeletonChoice {
    uuids::uuid skeleton;
    std::string name;
  };

  // Whether a model's rig shares one of these skeletons, which have the same bones, or gets its own.
  struct Question {
    uuids::uuid id;
    std::string file;
    std::vector<SkeletonChoice> skeletons;  // sorted by name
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

  [[nodiscard]] static bool canImportAsRig(const AssetRegistry& registry, const uuids::uuid& model)
  {
    const auto* record = registry.getByUUIDOfType(model, AssetType::Model);

    return record && reads(pathFromUtf8(record->path.c_str())) && !isRigged(registry, *record);
  }

  // path is the record's, relative to the project; file is where it is. Replaces a pending read of the same path.
  void request(const AssetRegistry& registry, const std::string& path, const std::filesystem::path& file)
  {
    const auto* held = registry.getByPath(path);
    // A model that was rigged stays rigged, whatever its file holds now.
    const bool hadRecord = held && held->type == AssetType::Model;
    start({ Kind::model, path, {}, hadRecord }, file, held && isRigged(registry, *held));
  }

  // Gives a model the project holds the rig of its file.
  void requestAsRig(const std::string& path, const std::filesystem::path& file)
  {
    start({ Kind::rig, path, {}, true }, file, true);
  }

  // Adds the clips of a file outside the project to a skeleton.
  void requestClips(const uuids::uuid& skeleton, const std::filesystem::path& file)
  {
    start({ Kind::clips, pathToUtf8(file), skeleton, false }, file, true);
  }

  // What to ask the user now; poll() settles a question that no skeleton is left for.
  [[nodiscard]] std::optional<Question> question(const AssetRegistry& registry) const
  {
    if (m_questions.empty() || m_questions.front().answered)
    {
      return std::nullopt;
    }

    const auto& held = m_questions.front();
    const auto request = m_requests.find(held.ticket);
    if (request == m_requests.end())
    {
      return std::nullopt;
    }

    auto skeletons = matchingSkeletons(registry, request->second, held.outcome.read);
    if (skeletons.empty())
    {
      return std::nullopt;
    }

    return Question{ held.ticket, fileName(request->second.path), std::move(skeletons) };
  }

  // Nothing keeps the rig separate. The next poll() plans it.
  void answer(const uuids::uuid& id, const std::optional<uuids::uuid>& skeleton)
  {
    for (auto& held : m_questions)
    {
      if (held.ticket == id)
      {
        held.shared = skeleton.value_or(uuids::uuid{});
        held.answered = true;
      }
    }
  }

  // The next settled question or finished read, planned against the registry as it is now. The plan must be applied
  // before the next call.
  [[nodiscard]] std::optional<Result> poll(const AssetRegistry& registry, const bool editable)
  {
    if (auto settled = settleQuestion(registry, editable))
    {
      return settled;
    }

    std::optional<Result> result;
    m_reads.takeFinished([&result] { return result.has_value(); },
      [&](const uuids::uuid& ticket, const std::string&, const auto& load) {
        const auto request = m_requests.find(ticket);
        if (request == m_requests.end())
        {
          return;
        }

        auto outcome = outcomeOf(load);
        if (editable && request->second.kind != Kind::clips &&
            !matchingSkeletons(registry, request->second, outcome.read).empty())
        {
          m_questions.push_back({ ticket, std::move(outcome) });
          return;
        }

        result = conclude(registry, ticket, outcome, editable, {});
      });

    return result;
  }

  // Whether an import has yet to change the project, or to turn out to change nothing.
  [[nodiscard]] bool hasPending() const
  {
    return !m_requests.empty();
  }

  // For a project that is gone: nothing pending is added to the next one.
  void cancel()
  {
    if (!m_requests.empty())
    {
      Log::warn(LogCategory::editor, "Another project was opened while " + std::to_string(m_requests.size()) +
                " file(s) were being imported, so they were not.");
    }

    m_reads.cancel();
    m_requests.clear();
    m_questions.clear();
  }

private:
  enum class Kind { model, rig, clips };

  struct Request {
    Kind kind;
    std::string path;      // the model record's, or the clip file
    uuids::uuid skeleton;  // what clips go to, nil otherwise
    bool hadRecord;        // whether the path had a model when the read was asked for
  };

  struct Outcome {
    RigRead read;
    std::optional<std::string> failure;
  };

  struct Held {
    uuids::uuid ticket;
    Outcome outcome;
    uuids::uuid shared{};
    bool answered = false;
  };

  Actions m_actions;
  BackgroundReads<RigRead> m_reads;
  // What is being read or asked about. A newer request for the same thing takes an older one out.
  std::unordered_map<uuids::uuid, Request> m_requests;
  std::deque<Held> m_questions;

  void start(Request request, const std::filesystem::path& file, const bool always)
  {
    std::erase_if(m_requests, [&request](const auto& entry) {
      return entry.second.path == request.path && entry.second.skeleton == request.skeleton;
    });
    std::erase_if(m_questions, [this](const Held& held) { return !m_requests.contains(held.ticket); });

    const auto ticket = newUuid();
    const std::string label = request.path;
    m_requests.emplace(ticket, std::move(request));
    m_reads.request(ticket, label, [read = m_actions.read, file, always] { return read(file, always); }, 1,
                    [this](auto job) { m_actions.submit(std::move(job)); });
  }

  [[nodiscard]] static bool isRigged(const AssetRegistry& registry, const AssetRecord& record)
  {
    return !record.skeleton.is_nil() || skeletonForModel(registry, record.uuid).has_value();
  }

  // Empty for a file without a rig to share, and for a model that has a skeleton already or has been removed.
  [[nodiscard]] static std::vector<SkeletonChoice> matchingSkeletons(const AssetRegistry& registry,
                                                                     const Request& request, const RigRead& read)
  {
    const auto* held = registry.getByPath(request.path);
    if (!read.rig || !read.hasMeshes || (!held && request.hadRecord) ||
        (held && (held->type != AssetType::Model || isRigged(registry, *held))))
    {
      return {};
    }

    std::vector<SkeletonChoice> found;
    for (const auto& [uuid, record] : registry.getAssets())
    {
      const auto asset = registry.skeleton(uuid);
      if (asset && bonesMatch(asset->skeleton, read.rig->skeleton))
      {
        found.push_back({ uuid, record.displayName.empty() ? animationAssetLabel(record.type, record.path)
                                                           : record.displayName });
      }
    }

    std::ranges::sort(found, [](const SkeletonChoice& a, const SkeletonChoice& b) {
      return a.name != b.name ? a.name < b.name : a.skeleton < b.skeleton;
    });

    return found;
  }

  // The oldest question, once it is answered, has no skeleton left to offer or can no longer be applied.
  [[nodiscard]] std::optional<Result> settleQuestion(const AssetRegistry& registry, const bool editable)
  {
    if (m_questions.empty())
    {
      return std::nullopt;
    }

    auto& front = m_questions.front();
    const auto found = matchingSkeletons(registry, m_requests.at(front.ticket), front.outcome.read);
    const bool offered = front.shared.is_nil() ||
                         std::ranges::find(found, front.shared, &SkeletonChoice::skeleton) != found.end();
    if (editable && !found.empty() && !(front.answered && offered))
    {
      // The chosen skeleton is gone: ask again with the others.
      front.answered = front.answered && offered;
      return std::nullopt;
    }

    const Held held = std::move(front);
    m_questions.pop_front();

    return conclude(registry, held.ticket, held.outcome, editable, offered ? held.shared : uuids::uuid{});
  }

  [[nodiscard]] Result conclude(const AssetRegistry& registry, const uuids::uuid& ticket, const Outcome& outcome,
                                const bool editable, const uuids::uuid& shared)
  {
    const auto found = m_requests.find(ticket);
    const Request request = found->second;
    m_requests.erase(found);

    Result result;
    if (!editable)
    {
      result.plan.warnings.emplace_back("Not imported: the server is no longer editable.");
    }
    else if (request.kind == Kind::clips)
    {
      result.plan = planClips(registry, request, outcome);
    }
    else
    {
      result.plan = planModel(registry, request, outcome, shared);
    }

    const std::string source = request.kind == Kind::clips ? "Clips from '" : "Model '";
    for (auto& warning : result.plan.warnings)
    {
      warning = source + fileName(request.path) + "': " + warning;
    }

    return result;
  }

  template <typename Load>
  [[nodiscard]] static Outcome outcomeOf(const Load& load)
  {
    try
    {
      return { load(), std::nullopt };
    }
    catch (const std::exception& e)
    {
      return { {}, e.what() };
    }
  }

  [[nodiscard]] static std::string fileName(const std::string& path)
  {
    return pathToUtf8(pathFromUtf8(path.c_str()).filename());
  }

  [[nodiscard]] static edits::RigPlan planModel(const AssetRegistry& registry, const Request& request,
                                                const Outcome& outcome, const uuids::uuid& shared)
  {
    const auto* held = registry.getByPath(request.path);
    // Another kind of asset has the path, which leaves the file without a record, as for any other import.
    if (held && held->type != AssetType::Model)
    {
      return {};
    }

    edits::RigPlan plan;
    if (!held && request.hadRecord)
    {
      plan.warnings.emplace_back("It was removed while its file was read, so nothing was imported.");
      return plan;
    }

    edits::RigModel model{ .uuid = held ? held->uuid : newUuid(), .path = request.path,
                           .label = pathToUtf8(pathFromUtf8(request.path.c_str()).stem()) };
    if (!shared.is_nil())
    {
      model.sharedSkeleton = shared;
    }

    const auto& [read, failure] = outcome;
    if (failure)
    {
      plan.warnings.push_back("Its skeleton and clips could not be read: " + *failure);
    }
    else if (read.rig && read.hasMeshes)
    {
      plan = planRig(registry, model, *read.rig);
    }
    else if (read.rig)
    {
      plan.warnings.emplace_back("It holds no mesh, so its skeleton and clips were not imported.");
    }

    // A rig that could not be planned must not lose the model.
    if (!held && plan.ops.empty())
    {
      plan.ops.push_back({ edits::AssetOp::Kind::add,
                           AssetCreateFlow::importedAssetJson(model.uuid, request.path, ImportKind::model) });
    }

    return plan;
  }

  [[nodiscard]] static edits::RigPlan planClips(const AssetRegistry& registry, const Request& request,
                                                const Outcome& outcome)
  {
    const auto& [read, failure] = outcome;
    if (failure || !read.rig || read.rig->clips.empty())
    {
      return { {}, { failure ? "They could not be read: " + *failure : "It has no animation clips." } };
    }

    const auto asset = registry.skeleton(request.skeleton);
    if (const auto missing = asset ? missingBones(read.rig->clips, asset->skeleton) : std::vector<std::string>{};
        !missing.empty())
    {
      return { {}, { "The skeleton lacks bones they move: " + listed(missing) + "." } };
    }

    // A skeleton that is gone is reported by the plan.
    auto plan = edits::planClipImport(registry, request.skeleton, read.rig->clips);
    plan.warnings.insert(plan.warnings.begin(), read.rig->warnings.begin(), read.rig->warnings.end());
    Log::info(LogCategory::assets, "Read '" + fileName(request.path) + "': " +
              std::to_string(read.rig->clips.size()) + " clips, " + std::to_string(plan.ops.size()) +
              " new or changed.");

    return plan;
  }

  [[nodiscard]] static std::vector<std::string> missingBones(const std::vector<AnimationClip>& clips,
                                                             const Skeleton& skeleton)
  {
    std::vector<std::string> missing;
    for (const auto& clip : clips)
    {
      for (auto& bone : bonesMissing(clip, skeleton))
      {
        if (std::ranges::find(missing, bone) == missing.end())
        {
          missing.push_back(std::move(bone));
        }
      }
    }

    return missing;
  }

  // The first few names, and how many more there are.
  [[nodiscard]] static std::string listed(const std::vector<std::string>& names)
  {
    constexpr std::size_t shown = 5;

    std::string text;
    for (std::size_t i = 0; i < std::min(names.size(), shown); ++i)
    {
      text += (i == 0 ? "" : ", ") + names[i];
    }

    return names.size() > shown ? text + " and " + std::to_string(names.size() - shown) + " more" : text;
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
