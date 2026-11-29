#ifndef PROJECTERRORLIST_H
#define PROJECTERRORLIST_H

#include <string>
#include <vector>

// What the Project Errors panel lists: assets that are failing right now, then the logged messages. The asset
// failures are derived from the renderer's cache each frame, so clearing the messages never hides one.
namespace projectErrorList {
  struct AssetFailure {
    std::string typeName;
    std::string name;
    std::string reason;
  };

  [[nodiscard]] inline std::string describe(const AssetFailure& failure)
  {
    return "[Error] " + failure.typeName + " '" + failure.name + "' failed to load: " + failure.reason;
  }

  [[nodiscard]] inline std::vector<std::string> lines(const std::vector<AssetFailure>& failures,
                                                      const std::vector<std::string>& messages)
  {
    std::vector<std::string> result;
    result.reserve(failures.size() + messages.size());

    for (const auto& failure : failures)
    {
      result.push_back(describe(failure));
    }

    result.insert(result.end(), messages.begin(), messages.end());

    return result;
  }
}

#endif //PROJECTERRORLIST_H
