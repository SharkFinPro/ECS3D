#ifndef DROPFLOW_H
#define DROPFLOW_H

#include "DroppedFiles.h"
#include "ImportBatch.h"
#include <algorithm>
#include <exception>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The decisions behind a file drop: what it does, and what the "Dropped Files" dialog holds. The dialog only draws.
class DropFlow {
public:
  struct Actions {
    std::function<void(const std::filesystem::path& project)> openProject;
    // True when the project cannot take files yet; the callee has said why and started Save As.
    std::function<bool()> blockWrites;
    std::function<std::filesystem::path()> projectRoot;
    // Makes the asset record for an imported file.
    std::function<void(const ImportedFile& file)> publish;
    // The paths the project's records name; a drop onto one asks first.
    RecordedPath recorded;
  };

  static constexpr const char* readOnlyMessage =
    "Connect to a server in edit mode to open a project or import files.";

  explicit DropFlow(Actions actions)
    : m_actions(std::move(actions))
  {}

  // Takes the UTF-8 paths of one drop. Returns why it was refused when a dialog is already open.
  [[nodiscard]] std::optional<std::string> receive(const std::vector<std::string>& paths, const bool editable,
                                                   const bool modalOpen)
  {
    if (paths.empty())
    {
      return std::nullopt;
    }

    if (modalOpen || m_showing)
    {
      return "Finish with the open dialog, then drop the files again.";
    }

    if (!editable)
    {
      show(readOnlyMessage);
      return std::nullopt;
    }

    std::vector<std::filesystem::path> files;
    for (const auto& path : paths)
    {
      files.push_back(pathFromUtf8(path.c_str()));
    }

    auto dropped = droppedFiles::sort(files);
    if (dropped.project)
    {
      m_actions.openProject(*dropped.project);
    }
    else if (dropped.imports.empty() || !m_actions.blockWrites())
    {
      m_requests = std::move(dropped.imports);
      m_unused = std::move(dropped.unused);
      m_message.clear();
      m_showing = true;
      replan();
    }

    return std::nullopt;
  }

  // Imports what the dialog lists. Plans again first, and keeps asking while a taken name has no answer.
  void confirm(const std::optional<ImportClashChoice> choice, const bool editable)
  {
    if (!editable)
    {
      show(readOnlyMessage);
      return;
    }

    if (m_actions.blockWrites())
    {
      dismiss();
      return;
    }

    replan();
    if (importBatch::needsChoice(m_plans) && !choice)
    {
      return;
    }

    auto outcome = importBatch::run(m_plans, choice);
    publish(outcome);
    dismiss();

    if (!outcome.failures.empty())
    {
      std::string message = "Not imported:";
      for (const auto& failure : outcome.failures)
      {
        message += "\n" + failure;
      }
      show(message);
    }
  }

  void dismiss()
  {
    m_showing = false;
    m_message.clear();
    m_requests.clear();
    m_plans.clear();
    m_unused.clear();
  }

  [[nodiscard]] bool isShowing() const
  {
    return m_showing;
  }

  [[nodiscard]] const std::string& message() const
  {
    return m_message;
  }

  [[nodiscard]] const std::vector<AssetImportPlan>& plans() const
  {
    return m_plans;
  }

  [[nodiscard]] const std::vector<UnusedFile>& unused() const
  {
    return m_unused;
  }

  [[nodiscard]] bool canImport() const
  {
    return std::ranges::any_of(m_plans, [](const AssetImportPlan& plan) { return plan.error.empty(); });
  }

private:
  Actions m_actions;
  bool m_showing = false;
  std::string m_message;
  std::vector<AssetImportRequest> m_requests;
  std::vector<AssetImportPlan> m_plans;
  std::vector<UnusedFile> m_unused;

  // A dialog holding only a message.
  void show(std::string message)
  {
    dismiss();
    m_message = std::move(message);
    m_showing = true;
  }

  void replan()
  {
    m_plans = importBatch::plan(m_actions.projectRoot(), m_requests, m_actions.recorded);
    droppedFiles::removeBroughtAlong(m_plans, m_unused);
  }

  void publish(ImportOutcome& outcome) const
  {
    for (const auto& file : outcome.imported)
    {
      try
      {
        m_actions.publish(file);
      }
      catch (const std::exception& e)
      {
        outcome.failures.push_back(file.path + ": " + e.what());
      }
    }
  }
};

#endif //DROPFLOW_H
