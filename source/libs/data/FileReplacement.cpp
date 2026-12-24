#include "FileReplacement.h"
#include "ProjectPaths.h"
#include <chrono>
#include <exception>
#include <fstream>
#include <optional>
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

  // Reads the permissions the replacement has to keep, none when there is no file yet. Returns what forbids replacing
  // the file, or an empty string. The bits decide, since root can write a read-only file.
  std::string readPermissions(const std::filesystem::path& file,
                              std::optional<std::filesystem::perms>& permissions)
  {
    std::error_code error;
    const auto status = std::filesystem::status(file, error);

    if (status.type() == std::filesystem::file_type::not_found)
    {
      return "";
    }

    if (error)
    {
      return "could not read the file's permissions: " + error.message();
    }

    if ((status.permissions() & std::filesystem::perms::owner_write) == std::filesystem::perms::none)
    {
      return "the file is read-only";
    }

    permissions = status.permissions();
    return "";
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
                             const std::function<void(std::ostream&)>& write,
                             const std::optional<std::filesystem::perms>& permissions, const std::ios::openmode mode)
  {
    std::ofstream out(temporary, mode | std::ios::trunc);

    if (!out)
    {
      return "could not open the temporary file for writing";
    }

    // Permissions are never set through a link, whose target may be anything, a device included.
    std::error_code linkError;
    const bool isLink = std::filesystem::is_symlink(temporary, linkError);

    // Set while the file is still empty, so a private file's contents are never readable by others.
    if (permissions && !isLink)
    {
      std::error_code error;
      std::filesystem::permissions(temporary, *permissions, error);

      if (error)
      {
        return "could not copy the file's permissions: " + error.message();
      }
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

    if (out.fail())
    {
      return "could not close the temporary file";
    }

    // Renaming it would put the link in the file's place.
    return isLink ? "the temporary file is a symbolic link" : "";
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

  std::optional<std::filesystem::perms> permissions;

  if (const auto problem = readPermissions(target, permissions); !problem.empty())
  {
    error = pathToUtf8(target) + ": " + problem;
    return false;
  }

  auto temporary = target;
  temporary += temporaryFileSuffix;

  if (const auto problem = writeTemporary(temporary, write, permissions, mode); !problem.empty())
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
