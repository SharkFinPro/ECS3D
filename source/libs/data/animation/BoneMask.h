#ifndef BONEMASK_H
#define BONEMASK_H

#include <cstdint>
#include <string_view>
#include <vector>

class Skeleton;

// The bones at and below the named one, ascending. An empty name is every bone, an unknown one none.
[[nodiscard]] std::vector<uint32_t> bonesUnder(const Skeleton& skeleton, std::string_view bone);

#endif //BONEMASK_H
