#include "ProjectSchema.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <numeric>

namespace {
  [[nodiscard]] std::string lowered(std::string text)
  {
    for (char& c : text)
    {
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }

    return text;
  }

  // "fieldOfView" -> "fov"
  [[nodiscard]] std::string initials(const std::string& key)
  {
    std::string result;
    for (std::size_t i = 0; i < key.size(); ++i)
    {
      if (i == 0 || std::isupper(static_cast<unsigned char>(key[i])))
      {
        result += key[i];
      }
    }

    return lowered(result);
  }

  [[nodiscard]] std::size_t editDistance(const std::string& from, const std::string& to)
  {
    std::vector<std::size_t> row(to.size() + 1);
    std::iota(row.begin(), row.end(), std::size_t{ 0 });

    for (std::size_t i = 1; i <= from.size(); ++i)
    {
      std::size_t diagonal = row[0];
      row[0] = i;
      for (std::size_t j = 1; j <= to.size(); ++j)
      {
        const std::size_t substituted = diagonal + (from[i - 1] == to[j - 1] ? 0 : 1);
        diagonal = row[j];
        row[j] = std::min({ row[j] + 1, row[j - 1] + 1, substituted });
      }
    }

    return row.back();
  }

  [[nodiscard]] std::string typeNameOf(const nlohmann::json& sample)
  {
    if (sample.is_number_integer())
    {
      return sample.is_number_unsigned() ? "a non-negative whole number" : "a whole number";
    }

    return sample.is_number() ? "a number" : std::string("a value of type ") + sample.type_name();
  }

  [[nodiscard]] bool matchesType(const nlohmann::json& value, const nlohmann::json& sample)
  {
    if (sample.is_number_unsigned())
    {
      return value.is_number_unsigned();
    }

    if (sample.is_number_integer())
    {
      return value.is_number_integer();
    }

    if (sample.is_number())
    {
      return value.is_number();
    }

    return value.type() == sample.type();
  }

  [[nodiscard]] bool isVector(const nlohmann::json& sample)
  {
    return sample.is_array() && sample.size() == 3 && sample[0].is_number_float();
  }
}

namespace projectSchema {
  std::string childPath(const std::string& path, const std::string& key)
  {
    return path.empty() ? key : path + "." + key;
  }

  std::string itemPath(const std::string& path, const std::size_t index)
  {
    return path + "[" + std::to_string(index) + "]";
  }

  std::string suggestKey(const std::string& key, const std::vector<std::string>& known)
  {
    std::string best;
    std::size_t bestDistance = 3;

    for (const auto& candidate : known)
    {
      if (initials(key) == lowered(candidate) || initials(candidate) == lowered(key))
      {
        return candidate;
      }

      const std::size_t distance = editDistance(lowered(key), lowered(candidate));
      // Short keys are all within two edits of each other.
      if (distance < bestDistance && distance * 2 < candidate.size())
      {
        best = candidate;
        bestDistance = distance;
      }
    }

    return best;
  }

  void reportUnknownKeys(const nlohmann::json& value, const std::vector<std::string>& known,
                         const std::string& path, ProjectProblems& problems)
  {
    for (const auto& [key, _] : value.items())
    {
      if (std::ranges::find(known, key) != known.end())
      {
        continue;
      }

      const std::string suggestion = suggestKey(key, known);
      const std::string hint = suggestion.empty() ? "" : " (did you mean '" + suggestion + "'?)";
      problems.push_back({ childPath(path, key), "unknown key" + hint });
    }
  }

  void checkShape(const nlohmann::json& value, const nlohmann::json& sample, const std::string& path,
                  ProjectProblems& problems)
  {
    if (sample.is_null())
    {
      return;
    }

    if (!matchesType(value, sample))
    {
      problems.push_back({ path, "expected " + typeNameOf(sample) + ", got " + value.dump() });
      return;
    }

    if (isVector(sample) && value.size() != 3)
    {
      problems.push_back({ path, "expected 3 numbers, got " + std::to_string(value.size()) });
      return;
    }

    if (sample.is_object())
    {
      reportUnknownKeys(value, keysOf(sample), path, problems);
      for (const auto& [key, child] : value.items())
      {
        if (sample.contains(key))
        {
          checkShape(child, sample.at(key), childPath(path, key), problems);
        }
      }
    }
    else if (sample.is_array() && !sample.empty())
    {
      for (std::size_t i = 0; i < value.size(); ++i)
      {
        checkShape(value[i], sample[0], itemPath(path, i), problems);
      }
    }
  }

  std::vector<std::string> keysOf(const nlohmann::json& object)
  {
    std::vector<std::string> keys;
    for (const auto& [key, _] : object.items())
    {
      keys.push_back(key);
    }

    return keys;
  }
}
