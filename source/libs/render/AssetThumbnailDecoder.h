#ifndef ASSETTHUMBNAILDECODER_H
#define ASSETTHUMBNAILDECODER_H

#include "ThumbnailStore.h"

// The editor's thumbnail decoder: model files are read with the engine's importer and drawn, and anything else is
// decoded as an image.
[[nodiscard]] ThumbnailStore::Decoder makeAssetThumbnailDecoder();

#endif //ASSETTHUMBNAILDECODER_H
