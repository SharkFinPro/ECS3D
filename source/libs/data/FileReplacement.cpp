#include "FileReplacement.h"
#include "ProjectPaths.h"
#include <chrono>
#include <exception>
#include <fstream>
#include <system_error>
#include <thread>

namespace
{
  constexpr int moveAttempts = 3;
  constexpr auto moveRetryDelay = std::chrono::milliseconds(20);
  constexpr int maxLinkHops = 40;

  // Follows links by hand, since canonical() cannot resolve one whose target does not exist yet.
  std::filesystem::path followLinks(std::filesystem::path file)
  {
    for (int hop = 0; hop < maxLinkHops; ++hop)
    {
      std::error_code error;

      if (!std::filesystem::is_symlink(file, error))
      {
        break;
      }

      const auto target = std::filesystem::read_symlink(file, error);

      if (error)
      {
        break;
      }

      file = target.is_absolute() ? target : file.parent_path() / target;
    }

    return file;
  }

  // Windows can refuse a rename while another process briefly holds a file, so a few short retries cover it.
  bool moveOnto(const std::filesystem::path& from, const std::filesystem::path& to, std::error_code& error)
  {
    for (int attempt = 0; attempt < moveAttempts; ++attempt)
    {
      std::filesystem::rename(from, to, error);

      if (!error)
      {
        return true;
      }

      if (attempt + 1 < moveAttempts)
      {
        std::this_thread::sleep_for(moveRetryDelay);
      }
    }

    return false;
  }

  // Returns what went wrong, or an empty string. The stream is closed on return.
  std::string writeTemporary(const std::filesystem::path& temporary,
                             const std::function<void(std::ostream&)>& write, const std::ios::openmode mode)
  {
    std::ofstream out(temporary, mode | std::ios::trunc);

    if (!out)
    {
      return "could not open the temporary file for writing";
    }

    try
    {
      write(out);
    }
    catch (const std::exception& e)
    {
      return e.what();
    }

    out.flush();

    if (!out)
    {
      return "could not write the temporary file";
    }

    out.close();

    return out.fail() ? "could not close the temporary file" : "";
  }
}

bool replaceFile(const std::filesystem::path& file, const std::function<void(std::ostream&)>& write,
                 std::string& error, const std::ios::openmode mode)
{
  const auto target = followLinks(file);
  std::error_code linkError;

  if (std::filesystem::is_symlink(target, linkError))
  {
    error = pathToUtf8(file) + ": could not resolve the symbolic link";
    return false;
  }

  auto temporary = target;
  temporary += temporaryFileSuffix;

  if (const auto problem = writeTemporary(temporary, write, mode); !problem.empty())
  {
    std::error_code ignored;
    std::filesystem::remove(temporary, ignored);
    error = pathToUtf8(temporary) + ": " + problem;
    return false;
  }

  std::error_code moveError;

  if (!moveOnto(temporary, target, moveError))
  {
    std::error_code ignored;
    std::filesystem::remove(temporary, ignored);
    error = pathToUtf8(target) + ": could not move the new file into place: " + moveError.message();
    return false;
  }

  return true;
}
