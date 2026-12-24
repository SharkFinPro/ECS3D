#include "PortFile.h"
#include "ServerArguments.h"
#include <fstream>
#include <random>
#include <sstream>
#include <system_error>
#include <thread>

namespace net {

std::filesystem::path uniquePortFilePath()
{
  std::error_code error;
  auto directory = std::filesystem::temp_directory_path(error);
  if (error)
  {
    directory = std::filesystem::current_path();
  }

  std::random_device device;
  std::ostringstream name;
  name << "ecs3d-port-" << std::hex << device() << device() << ".txt";

  return directory / name.str();
}

std::string serverPortFileArguments(const std::filesystem::path& file)
{
  for (const auto c : file.native())
  {
    if (c == '"' || static_cast<unsigned long>(c) > 0x7F)
    {
      return {};
    }
  }

  const auto path = file.string();

  return serverPortArgument(0) + " --port-file \"" + path + "\"";
}

bool writePortFile(const std::filesystem::path& file, const int port)
{
  auto temporary = file;
  temporary += ".tmp";

  {
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    out << port << '\n';
    out.flush();
    if (!out)
    {
      return false;
    }
  }

  // A scanner or indexer can hold the new file briefly, which fails a rename on Windows.
  std::error_code error;
  for (int attempt = 0; attempt < 5; ++attempt)
  {
    std::filesystem::rename(temporary, file, error);
    if (!error)
    {
      return true;
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }

  std::filesystem::remove(temporary, error);
  return false;
}

void removePortFile(const std::filesystem::path& file)
{
  auto temporary = file;
  temporary += ".tmp";

  std::error_code ignored;
  std::filesystem::remove(file, ignored);
  std::filesystem::remove(temporary, ignored);
}

std::optional<int> readPortFile(const std::filesystem::path& file)
{
  std::ifstream in(file, std::ios::binary);
  if (!in)
  {
    return std::nullopt;
  }

  std::string text;
  std::getline(in, text);
  while (!text.empty() && (text.back() == '\r' || text.back() == ' ' || text.back() == '\t'))
  {
    text.pop_back();
  }

  const auto port = parsePortArgument(text);
  if (!port || *port == 0)
  {
    return std::nullopt;
  }

  return port;
}

PortFileResult waitForPortFile(const std::filesystem::path& file, const std::chrono::milliseconds timeout,
                               const std::function<bool()>& childExited, const std::chrono::milliseconds pollInterval,
                               const std::function<bool(std::chrono::milliseconds)>& pause)
{
  const auto deadline = std::chrono::steady_clock::now() + timeout;

  while (true)
  {
    if (const auto port = readPortFile(file))
    {
      return { PortFileWait::found, *port };
    }

    if (childExited && childExited())
    {
      if (const auto port = readPortFile(file))
      {
        return { PortFileWait::found, *port };
      }

      return { PortFileWait::childExited, 0 };
    }

    if (std::chrono::steady_clock::now() >= deadline)
    {
      return { PortFileWait::timedOut, 0 };
    }

    if (!pause)
    {
      std::this_thread::sleep_for(pollInterval);
    }
    else if (pause(pollInterval))
    {
      return { PortFileWait::stopped, 0 };
    }
  }
}

}
