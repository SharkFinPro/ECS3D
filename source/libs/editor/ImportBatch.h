#ifndef IMPORTBATCH_H
#define IMPORTBATCH_H

#include "ModelImportCheck.h"
#include <AssetImport.h>
#include <ProjectPaths.h>
#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// The one import step behind the Assets panel's import and dropped files: plan every file, ask once about the
// names that are taken, then carry the plans out.

struct ImportedFile {
  std::string path;
  ImportKind kind = ImportKind::model;
  std::filesystem::path source;
};

struct ImportOutcome {
  std::vector<ImportedFile> imported;
  // "<file>: <why>" for each file that could not be imported.
  std::vector<std::string> failures;
};

namespace importBatch {
  [[nodiscard]] inline std::vector<AssetImportPlan> plan(const std::filesystem::path& root,
                                                         const std::vector<AssetImportRequest>& requests,
                                                         const RecordedPath& recorded = {})
  {
    std::vector<AssetImportPlan> plans;
    for (const auto& request : requests)
    {
      plans.push_back(planAssetImport(root, request, recorded));
      if (request.kind == ImportKind::model)
      {
        if (const auto refusal = modelImportCheck::refusalReason(request.source))
        {
          plans.back().error = *refusal;
        }
      }
    }

    return plans;
  }

  [[nodiscard]] inline bool needsChoice(const std::vector<AssetImportPlan>& plans)
  {
    return std::ranges::any_of(plans, [](const AssetImportPlan& p) { return p.error.empty() && p.clash; });
  }

  // Whether this choice, or none, still leaves the plan's taken name to be asked about.
  [[nodiscard]] inline bool mustAsk(const AssetImportPlan& plan, const std::optional<ImportClashChoice> choice)
  {
    return plan.clash && (!choice || (*choice == ImportClashChoice::replace && !plan.replaceable));
  }

  // Whether Replace would replace anything.
  [[nodiscard]] inline bool canReplace(const std::vector<AssetImportPlan>& plans)
  {
    return std::ranges::any_of(plans, [](const AssetImportPlan& p) {
      return p.error.empty() && p.clash && p.replaceable;
    });
  }

  // Refused plans are skipped, and one failure does not stop the rest. The choice answers for names the project
  // already had. A name an earlier file of this batch took, and a target that cannot be replaced, keep both.
  [[nodiscard]] inline ImportOutcome run(const std::vector<AssetImportPlan>& plans,
                                         const std::optional<ImportClashChoice> choice, const ImportMove& move = {})
  {
    ImportOutcome outcome;
    std::vector<std::string> taken;
    for (const auto& planned : plans)
    {
      if (!planned.error.empty())
      {
        continue;
      }

      std::string target = planned.target;
      std::ranges::transform(target, target.begin(), [](const char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
      });

      const bool answers = planned.clash && std::ranges::find(taken, target) == taken.end();
      auto wanted = answers ? choice : std::optional(ImportClashChoice::keepBoth);
      if (wanted == ImportClashChoice::replace && !planned.replaceable)
      {
        wanted = ImportClashChoice::keepBoth;
      }

      const auto result = executeAssetImport(planned, wanted, move);
      if (!result.error.empty())
      {
        outcome.failures.push_back(pathToUtf8(planned.source.filename()) + ": " + result.error);
        continue;
      }

      taken.push_back(target);
      outcome.imported.push_back({ result.path, planned.kind, planned.source });
    }

    return outcome;
  }
}

#endif //IMPORTBATCH_H
