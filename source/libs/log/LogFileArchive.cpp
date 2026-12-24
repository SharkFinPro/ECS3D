#include "LogFileArchive.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <map>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {
  constexpr std::string_view partMarker = ".part";
  // 'd' stands for a digit; every other character has to match as written.
  constexpr std::string_view linePattern = "dddd-dd-ddTdd:dd:dd.dddZ";
  constexpr std::string_view namePattern = "dddd-dd-ddTdd-dd-ddZ";
  constexpr int maxSameSecondRuns = 1000;

  // Sorts oldest first: the time, then the counter of runs that started in the same second.
  using RunKey = std::pair<std::string, int>;

  struct ArchiveName {
    RunKey run;
    bool part = false;
  };

  bool isDigit(const char c)
  {
    return c >= '0' && c <= '9';
  }

  bool matches(const std::string_view text, const std::string_view pattern)
  {
    return text.size() == pattern.size() &&
           std::equal(text.begin(), text.end(), pattern.begin(),
                      [](const char c, const char expected) { return expected == 'd' ? isDigit(c) : c == expected; });
  }

  std::filesystem::path archivePath(const std::filesystem::path& file, const std::string& time, const int counter,
                                    const bool part)
  {
    auto name = file.stem();
    name += "." + time;

    if (counter > 1)
    {
      name += "-" + std::to_string(counter);
    }

    if (part)
    {
      name += partMarker;
    }

    name += file.extension();

    return file.parent_path() / name;
  }

  // The "-k" between the time and the extension: 1 when there is none, nothing when it is anything else.
  std::optional<int> parseCounter(const std::string_view text)
  {
    if (text.empty())
    {
      return 1;
    }

    const auto digits = text.substr(1);
    if (text.front() != '-' || digits.empty() || digits.size() > 4 || digits.front() == '0' ||
        !std::ranges::all_of(digits, isDigit))
    {
      return std::nullopt;
    }

    const int counter = std::stoi(std::string(digits));

    return counter > 1 ? std::optional(counter) : std::nullopt;
  }

  // What lies between "<stem>." and the extension, when the name has both and it is plain ASCII.
  std::optional<std::string> middleOfName(const std::filesystem::path& name, const std::filesystem::path& file)
  {
    const auto& text = name.native();
    auto prefix = file.stem().native();
    prefix += static_cast<std::filesystem::path::value_type>('.');
    const auto suffix = file.extension().native();

    if (text.size() < prefix.size() + suffix.size() || !text.starts_with(prefix) || !text.ends_with(suffix))
    {
      return std::nullopt;
    }

    std::string middle;
    for (const auto c : text.substr(prefix.size(), text.size() - prefix.size() - suffix.size()))
    {
      // As unsigned, a negative char is out of range too.
      if (static_cast<std::uint32_t>(c) > 127)
      {
        return std::nullopt;
      }

      middle += static_cast<char>(c);
    }

    return middle;
  }

  std::optional<ArchiveName> parseArchiveName(const std::filesystem::path& name, const std::filesystem::path& file)
  {
    const auto middle = middleOfName(name, file);
    if (!middle || middle->size() < namePattern.size())
    {
      return std::nullopt;
    }

    const std::string_view text = *middle;
    const auto time = text.substr(0, namePattern.size());
    auto rest = text.substr(namePattern.size());

    const bool part = rest.ends_with(partMarker);
    if (part)
    {
      rest.remove_suffix(partMarker.size());
    }

    const auto counter = parseCounter(rest);
    if (!counter || !matches(time, namePattern))
    {
      return std::nullopt;
    }

    return ArchiveName{ { std::string(time), *counter }, part };
  }

  // "2026-01-02T03:04:05.006Z" -> "2026-01-02T03-04-05Z": a colon cannot be in a Windows file name.
  std::string toNameTime(const std::string_view lineTime)
  {
    std::string time(lineTime.substr(0, namePattern.size() - 1));
    std::ranges::replace(time, ':', '-');

    return time + "Z";
  }

  std::string startTimeOf(const std::filesystem::path& file)
  {
    std::array<char, linePattern.size()> start{};

    std::ifstream in(file, std::ios::in | std::ios::binary);
    in.read(start.data(), start.size());

    if (const std::string_view text(start.data(), start.size()); matches(text, linePattern))
    {
      return toNameTime(text);
    }

    std::error_code error;
    const auto written = std::filesystem::last_write_time(file, error);
    if (error)
    {
      return toNameTime(formatLogTimestamp(std::chrono::system_clock::now()));
    }

    // std::chrono::clock_cast is not on every CI standard library.
    const auto age = std::filesystem::file_time_type::clock::now() - written;

    return toNameTime(formatLogTimestamp(std::chrono::system_clock::now() -
                                         std::chrono::duration_cast<std::chrono::system_clock::duration>(age)));
  }

  bool isTaken(const std::filesystem::path& file)
  {
    std::error_code error;

    return std::filesystem::exists(file, error) || error;
  }

  bool isNonEmptyFile(const std::filesystem::path& file)
  {
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error))
    {
      return false;
    }

    const auto size = std::filesystem::file_size(file, error);

    return !error && size > 0;
  }

  // A part's name is free only when the run name beside it is too, so the two can share it later.
  std::filesystem::path freeArchivePath(const std::filesystem::path& file, const bool part)
  {
    const auto time = startTimeOf(file);

    for (int counter = 1; counter <= maxSameSecondRuns; ++counter)
    {
      const auto run = archivePath(file, time, counter, false);
      const auto candidate = archivePath(file, time, counter, part);

      if (!isTaken(run) && !isTaken(candidate))
      {
        return candidate;
      }
    }

    return {};
  }

  std::filesystem::path renameTo(const std::filesystem::path& file, const std::filesystem::path& target)
  {
    if (target.empty())
    {
      return {};
    }

    std::error_code error;
    std::filesystem::rename(file, target, error);

    // A viewer or a virus scanner can block the rename on Windows; a copy still keeps the lines.
    if (error)
    {
      std::filesystem::copy_file(file, target, std::filesystem::copy_options::overwrite_existing, error);
    }

    return error ? std::filesystem::path{} : target;
  }

  std::map<RunKey, std::vector<std::filesystem::path>> earlierRuns(const std::filesystem::path& file,
                                                                  const std::filesystem::path& currentPart)
  {
    std::map<RunKey, std::vector<std::filesystem::path>> runs;

    const auto directory = file.parent_path().empty() ? std::filesystem::path(".") : file.parent_path();

    std::error_code error;
    for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
    {
      const auto name = it->path().filename();
      const auto archive = parseArchiveName(name, file);

      if (archive && (currentPart.empty() || name != currentPart.filename()))
      {
        runs[archive->run].push_back(it->path());
      }
    }

    return runs;
  }
}

std::string formatLogTimestamp(const std::chrono::system_clock::time_point& time)
{
  // Avoids std::format and chrono's stream formatting - neither is available on every CI standard library
  // (macOS libc++ in particular).
  const auto seconds = std::chrono::floor<std::chrono::seconds>(time);
  const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(time - seconds).count();
  const std::time_t t = std::chrono::system_clock::to_time_t(seconds);

  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &t);
#else
  gmtime_r(&t, &tm);
#endif

  char buffer[32];
  std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%S", &tm);

  char withMilliseconds[40];
  std::snprintf(withMilliseconds, sizeof(withMilliseconds), "%s.%03dZ", buffer, static_cast<int>(milliseconds));

  return withMilliseconds;
}

std::filesystem::path archiveLogFile(const std::filesystem::path& file)
{
  try
  {
    return isNonEmptyFile(file) ? renameTo(file, freeArchivePath(file, false)) : std::filesystem::path{};
  }
  catch (...)
  {
    return {};
  }
}

std::filesystem::path archiveLogPart(const std::filesystem::path& file, const std::filesystem::path& previousPart)
{
  try
  {
    if (!isNonEmptyFile(file))
    {
      return {};
    }

    return renameTo(file, previousPart.empty() ? freeArchivePath(file, true) : previousPart);
  }
  catch (...)
  {
    return {};
  }
}

void pruneLogArchives(const std::filesystem::path& file, const int keptRuns,
                      const std::filesystem::path& currentPart)
{
  try
  {
    const auto runs = earlierRuns(file, currentPart);
    auto excess = static_cast<int>(runs.size()) - std::max(keptRuns, 0);

    for (auto run = runs.begin(); excess > 0; ++run, --excess)
    {
      for (const auto& archive : run->second)
      {
        std::error_code error;
        std::filesystem::remove(archive, error);
      }
    }
  }
  catch (...)
  {
  }
}
