#ifndef ASSETLOADSTATUS_H
#define ASSETLOADSTATUS_H

#include <cstddef>

// How far the assets a view draws have loaded.
struct AssetLoadStatus {
  // The models of the current load.
  std::size_t ready = 0;
  std::size_t total = 0;
  // False while the last frame left out something it wanted to draw.
  bool settled = true;
};

#endif //ASSETLOADSTATUS_H
