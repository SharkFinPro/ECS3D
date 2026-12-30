#ifndef MODELPRELOAD_H
#define MODELPRELOAD_H

#include <uuid.h>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

struct ModelToRead {
  uuids::uuid uuid;
  std::string key;
  std::string recordPath;
};

// Which of the models a frame asks for have files worth reading together: each once, without those already asked of
// the cache (wasAsked, by key) and those without a record (findRecord returns null). None where fewer than two are
// left, which gain nothing over loading in turn.
template <typename WasAsked, typename FindRecord>
[[nodiscard]] std::vector<ModelToRead> pickModelsToRead(const std::span<const uuids::uuid> modelUUIDs,
                                                        const WasAsked& wasAsked, const FindRecord& findRecord)
{
  std::vector<ModelToRead> picked;
  std::unordered_set<uuids::uuid> seen;

  for (const auto& uuid : modelUUIDs)
  {
    if (!seen.insert(uuid).second)
    {
      continue;
    }

    auto key = uuids::to_string(uuid);

    if (wasAsked(key))
    {
      continue;
    }

    if (const auto* record = findRecord(uuid))
    {
      picked.push_back({ uuid, std::move(key), record->path });
    }
  }

  if (picked.size() < 2)
  {
    picked.clear();
  }

  return picked;
}

#endif //MODELPRELOAD_H
