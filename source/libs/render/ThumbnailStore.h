#ifndef THUMBNAILSTORE_H
#define THUMBNAILSTORE_H

#include "ThumbnailImage.h"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <string>

// Asset thumbnails kept on disk under a folder the caller owns. images/ holds one file per distinct source
// content, and index/ one small file per source path, so an unchanged source is not read again.
//
// load() may be called from any number of threads at once, and several programs may share the folder.
// Construction and destruction need the usual exclusive access. Nothing here touches the disk until the first
// load() call. A folder that cannot be written only means nothing is cached.
class ThumbnailStore
{
public:
  static constexpr std::uint64_t defaultMaxBytes = 256ULL * 1024 * 1024;

  // Makes the picture of a source not cached yet, from its path and bytes; its result must fit a thumbnail.
  // Runs on the threads that call load(), several at once. An empty one decodes the bytes as an image.
  using Decoder = std::function<std::optional<thumbnail::RgbaImage>(const std::filesystem::path& source,
                                                                    std::span<const std::uint8_t> bytes)>;

  explicit ThumbnailStore(std::filesystem::path folder, std::uint64_t maxBytes = defaultMaxBytes,
                          Decoder decoder = {});

  // Nullopt when the source cannot be read or decoded; failures are not remembered. Reads and decodes on the
  // calling thread.
  [[nodiscard]] std::optional<thumbnail::RgbaImage> load(const std::filesystem::path& source);

private:
  struct SourceStamp
  {
    std::string path;
    std::uintmax_t size = 0;
    std::int64_t modified = 0;

    bool operator==(const SourceStamp&) const = default;
  };

  [[nodiscard]] static std::optional<SourceStamp> stamp(const std::filesystem::path& source);
  [[nodiscard]] static std::string entryTail(const SourceStamp& source);

  [[nodiscard]] std::filesystem::path indexFile(const SourceStamp& source) const;
  [[nodiscard]] std::filesystem::path imageFile(const std::string& key) const;

  [[nodiscard]] std::optional<thumbnail::RgbaImage> lookUp(const SourceStamp& source);
  [[nodiscard]] std::optional<thumbnail::RgbaImage> loadImage(const std::string& key);

  void remember(const SourceStamp& source, const std::string& key);
  void write(const std::filesystem::path& file, std::span<const std::uint8_t> bytes);

  // Counts written bytes and removes the least recently used files once the folder is over its bound.
  void account(std::uint64_t written);
  void prune();

  std::filesystem::path m_folder;
  std::uint64_t m_maxBytes;
  Decoder m_decoder;

  std::mutex m_sizeMutex;
  std::optional<std::uint64_t> m_bytes;
};

#endif //THUMBNAILSTORE_H
