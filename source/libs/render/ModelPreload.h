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

// Which of the models a frame asks for have files to read: each once, without those already asked of the cache
// (wasAsked) and those without a record (findRecord returns null).
template <typename WasAsked, typename FindRecord>
[[nodiscard]] std::vector<ModelToRead> pickModelsToRead(const std::span<const uuids::uuid> modelUUIDs,
                                                        const WasAsked& wasAsked, const FindRecord& findRecord)
{
  std::vector<ModelToRead> picked;
  std::unordered_set<uuids::uuid> seen;

  for (const auto& uuid : modelUUIDs)
  {
    // The key string is built only for a model to read: a frame asks for thousands.
    if (!seen.insert(uuid).second || wasAsked(uuid))
    {
      continue;
    }

    if (const auto* record = findRecord(uuid))
    {
      picked.push_back({ uuid, uuids::to_string(uuid), record->path });
    }
  }

  return picked;
}

#endif //MODELPRELOAD_H
