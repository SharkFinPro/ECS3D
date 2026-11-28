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
  const auto path = file.string();
  if (path.find('"') != std::string::npos)
  {
    return {};
  }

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

  std::error_code error;
  std::filesystem::rename(temporary, file, error);
  if (error)
  {
    std::filesystem::remove(temporary, error);
    return false;
  }

  return true;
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
                               const std::function<bool()>& childExited, const std::chrono::milliseconds pollInterval)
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

    std::this_thread::sleep_for(pollInterval);
  }
}

}
