#include "ThumbnailStore.h"
#include "ContentHash.h"
#include "TextureThumbnail.h"
#include <ProjectFingerprint.h>
#include <ProjectPaths.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace
{
  // Part of every file name and header: raise it when the thumbnail's pixels or a file layout change.
  constexpr std::uint32_t formatVersion = 1;
  constexpr std::string_view imageMagic = "E3TH";
  constexpr std::size_t headerBytes = 4 + 3 * sizeof(std::uint32_t) + sizeof(std::uint64_t);
  constexpr std::uintmax_t maxSourceFileBytes = 512ULL * 1024 * 1024;
  constexpr std::uintmax_t maxCacheFileBytes = 1024 * 1024;
  constexpr std::size_t keyLength = 32;

  std::optional<std::vector<std::uint8_t>> fileBytes(const std::filesystem::path& file, const std::uintmax_t limit)
  {
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error))
    {
      return std::nullopt;
    }

    const std::uintmax_t size = std::filesystem::file_size(file, error);
    if (error || size > limit)
    {
      return std::nullopt;
    }

    std::ifstream in(file, std::ios::binary);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!in || !in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size)))
    {
      return std::nullopt;
    }

    return bytes;
  }

  std::uint64_t checksum(const std::span<const std::uint8_t> bytes)
  {
    return fingerprintBytes({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
  }

  template <typename T>
  void append(std::vector<std::uint8_t>& out, const T value)
  {
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(&value);
    out.insert(out.end(), bytes, bytes + sizeof(T));
  }

  template <typename T>
  T valueAt(const std::vector<std::uint8_t>& bytes, const std::size_t offset)
  {
    T value;
    std::memcpy(&value, bytes.data() + offset, sizeof(T));
    return value;
  }

  // Host byte order: the cache never leaves the machine.
  std::vector<std::uint8_t> encodeImage(const thumbnail::RgbaImage& image)
  {
    std::vector<std::uint8_t> out(imageMagic.begin(), imageMagic.end());
    append(out, formatVersion);
    append(out, image.width);
    append(out, image.height);
    append(out, checksum(image.pixels));
    out.insert(out.end(), image.pixels.begin(), image.pixels.end());
    return out;
  }

  // The image must be a thumbnail's size and the file must hold exactly its pixels.
  bool isWholeImage(const thumbnail::RgbaImage& image, const std::size_t fileSize)
  {
    constexpr auto side = thumbnail::textureThumbnailSide;
    return image.width > 0 && image.height > 0 && image.width <= side && image.height <= side &&
           fileSize == headerBytes + static_cast<std::size_t>(image.width) * image.height * 4;
  }

  std::optional<thumbnail::RgbaImage> decodeImage(const std::vector<std::uint8_t>& bytes)
  {
    if (bytes.size() < headerBytes || !std::equal(imageMagic.begin(), imageMagic.end(), bytes.begin()) ||
        valueAt<std::uint32_t>(bytes, 4) != formatVersion)
    {
      return std::nullopt;
    }

    thumbnail::RgbaImage image{valueAt<std::uint32_t>(bytes, 8), valueAt<std::uint32_t>(bytes, 12), {}};
    if (!isWholeImage(image, bytes.size()))
    {
      return std::nullopt;
    }

    image.pixels.assign(bytes.begin() + headerBytes, bytes.end());
    if (checksum(image.pixels) != valueAt<std::uint64_t>(bytes, 16))
    {
      return std::nullopt;
    }

    return image;
  }

  bool isKey(const std::string& text)
  {
    return text.size() == keyLength && text.find_first_not_of("0123456789abcdef") == std::string::npos;
  }

  void touch(const std::filesystem::path& file)
  {
    std::error_code ignored;
    std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now(), ignored);
  }

  // Unique across threads and programs, so two writers of one file never share a staging file.
  std::filesystem::path stagingFile(const std::filesystem::path& file)
  {
    static const unsigned int process = std::random_device{}();
    static std::atomic<std::uint64_t> counter = 0;

    std::filesystem::path staging = file;
    staging += "." + std::to_string(process) + "-" + std::to_string(counter++) + ".tmp";
    return staging;
  }

  struct CacheFile
  {
    std::filesystem::path path;
    std::filesystem::file_time_type used;
    std::uintmax_t size;
  };

  // Only the store's own kinds of file are listed, so anything else in the folder is never removed.
  void listCacheFiles(const std::filesystem::path& folder, std::vector<CacheFile>& files)
  {
    std::error_code error;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
    {
      const auto extension = it->path().extension();
      if (extension != ".thumb" && extension != ".idx" && extension != ".tmp")
      {
        continue;
      }

      // Another program may remove a file while this one lists the folder.
      std::error_code timeError;
      std::error_code sizeError;
      const auto used = it->last_write_time(timeError);
      const auto size = it->file_size(sizeError);
      if (!timeError && !sizeError)
      {
        files.push_back({it->path(), used, size});
      }
    }
  }
}

ThumbnailStore::ThumbnailStore(std::filesystem::path folder, const std::uint64_t maxBytes, Decoder decoder)
  : m_folder(std::move(folder)), m_maxBytes(maxBytes), m_decoder(std::move(decoder))
{
  if (!m_decoder)
  {
    m_decoder = [](const std::filesystem::path&, const std::span<const std::uint8_t> bytes) {
      return thumbnail::decodeThumbnail(bytes);
    };
  }
}

std::optional<thumbnail::RgbaImage> ThumbnailStore::load(const std::filesystem::path& source)
{
  // Taken before the content is read, so a source that changes meanwhile no longer matches its entry.
  const auto current = stamp(source);
  if (!current)
  {
    return std::nullopt;
  }

  if (auto cached = lookUp(*current))
  {
    return cached;
  }

  const auto bytes = fileBytes(source, maxSourceFileBytes);
  if (!bytes)
  {
    return std::nullopt;
  }

  const std::string key = contentHash(*bytes);
  auto image = loadImage(key);
  if (!image)
  {
    image = m_decoder(source, *bytes);
    if (!image)
    {
      return std::nullopt;
    }

    // A decoder may read the file again, so one rewritten meanwhile could be kept under the old content's hash.
    if (stamp(source) != current)
    {
      return image;
    }

    write(imageFile(key), encodeImage(*image));
  }

  remember(*current, key);
  return image;
}

std::optional<ThumbnailStore::SourceStamp> ThumbnailStore::stamp(const std::filesystem::path& source)
{
  std::error_code error;
  const auto absolute = std::filesystem::absolute(source, error);
  if (error)
  {
    return std::nullopt;
  }

  const auto size = std::filesystem::file_size(absolute, error);
  if (error)
  {
    return std::nullopt;
  }

  const auto modified = std::filesystem::last_write_time(absolute, error);
  if (error)
  {
    return std::nullopt;
  }

  return SourceStamp{pathToUtf8(absolute.lexically_normal()), size,
                     static_cast<std::int64_t>(modified.time_since_epoch().count())};
}

std::string ThumbnailStore::entryTail(const SourceStamp& source)
{
  return "\n" + std::to_string(formatVersion) + " " + std::to_string(source.size) + " " +
         std::to_string(source.modified) + "\n" + source.path;
}

std::filesystem::path ThumbnailStore::indexFile(const SourceStamp& source) const
{
  const auto* path = reinterpret_cast<const std::uint8_t*>(source.path.data());
  return m_folder / "index" / (contentHash({path, source.path.size()}) + ".idx");
}

std::filesystem::path ThumbnailStore::imageFile(const std::string& key) const
{
  return m_folder / "images" / (key + "-v" + std::to_string(formatVersion) + ".thumb");
}

std::optional<thumbnail::RgbaImage> ThumbnailStore::lookUp(const SourceStamp& source)
{
  const auto file = indexFile(source);
  const auto bytes = fileBytes(file, maxCacheFileBytes);
  if (!bytes)
  {
    return std::nullopt;
  }

  // The key, then everything the source must still match.
  const std::string entry(bytes->begin(), bytes->end());
  const std::string key = entry.substr(0, keyLength);
  if (!isKey(key) || entry.substr(key.size()) != entryTail(source))
  {
    return std::nullopt;
  }

  auto image = loadImage(key);
  if (image)
  {
    touch(file);
  }

  return image;
}

std::optional<thumbnail::RgbaImage> ThumbnailStore::loadImage(const std::string& key)
{
  const auto file = imageFile(key);
  const auto bytes = fileBytes(file, maxCacheFileBytes);
  if (!bytes)
  {
    return std::nullopt;
  }

  auto image = decodeImage(*bytes);
  if (image)
  {
    touch(file);
  }

  return image;
}

void ThumbnailStore::remember(const SourceStamp& source, const std::string& key)
{
  const std::string entry = key + entryTail(source);
  write(indexFile(source), {reinterpret_cast<const std::uint8_t*>(entry.data()), entry.size()});
}

void ThumbnailStore::write(const std::filesystem::path& file, const std::span<const std::uint8_t> bytes)
{
  std::error_code error;
  std::filesystem::create_directories(file.parent_path(), error);
  if (error)
  {
    return;
  }

  const auto staging = stagingFile(file);
  std::ofstream out(staging, std::ios::binary | std::ios::trunc);
  out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  out.close();
  if (out)
  {
    std::filesystem::rename(staging, file, error);
    if (!error)
    {
      account(bytes.size());
      return;
    }
  }

  std::filesystem::remove(staging, error);
}

void ThumbnailStore::account(const std::uint64_t written)
{
  const std::lock_guard lock(m_sizeMutex);
  if (m_bytes)
  {
    *m_bytes += written;
  }

  // The first write measures what earlier runs left.
  if (!m_bytes || *m_bytes > m_maxBytes)
  {
    prune();
  }
}

void ThumbnailStore::prune()
{
  std::vector<CacheFile> files;
  listCacheFiles(m_folder / "images", files);
  listCacheFiles(m_folder / "index", files);

  std::uint64_t total = 0;
  for (const auto& file : files)
  {
    total += file.size;
  }

  if (total > m_maxBytes)
  {
    std::sort(files.begin(), files.end(),
              [](const CacheFile& left, const CacheFile& right) { return left.used < right.used; });

    // Prunes past the bound so that the next write does not list the folder again.
    const std::uint64_t target = m_maxBytes - m_maxBytes / 10;
    for (auto file = files.begin(); file != files.end() && total > target; ++file)
    {
      std::error_code error;
      if (std::filesystem::remove(file->path, error))
      {
        total -= file->size;
      }
    }
  }

  m_bytes = total;
}
