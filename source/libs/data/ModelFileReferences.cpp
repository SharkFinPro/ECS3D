#include "ModelFileReferences.h"
#include "ProjectPaths.h"
#include <nlohmann/json.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <fstream>
#include <functional>
#include <locale>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

namespace
{
  std::string asciiLower(std::string text)
  {
    for (char& c : text)
    {
      if (c >= 'A' && c <= 'Z')
      {
        c = static_cast<char>(c - 'A' + 'a');
      }
    }

    return text;
  }

  // Adds one path component to parts; false when it is one a model may not use.
  bool appendComponent(std::vector<std::string>& parts, const std::string& part)
  {
    if (part.empty() || part == ".")
    {
      return true;
    }

    if (part == "..")
    {
      if (parts.empty())
      {
        return false;
      }

      parts.pop_back();
      return true;
    }

    // Windows drops trailing dots and spaces, so ".. " and the like can still climb.
    parts.push_back(part);
    return part.find_first_not_of(". ") != std::string::npos;
  }

  // The reference seen from the model's folder, or nothing when it is not a file name inside that folder.
  // Both slashes separate, so every platform reaches the same verdict.
  std::optional<std::string> insideModelFolder(const std::string& folder, const std::string& reference)
  {
    // A ':' covers drives and uri schemes alike.
    if (reference.empty() || reference.find_first_of("/\\") == 0 ||
        reference.find(':') != std::string::npos || reference.find('\0') != std::string::npos)
    {
      return std::nullopt;
    }

    const std::string joined = folder.empty() ? reference : folder + "/" + reference;
    std::vector<std::string> parts;
    for (std::size_t start = 0; start <= joined.size();)
    {
      auto end = joined.find_first_of("/\\", start);
      end = end == std::string::npos ? joined.size() : end;
      if (!appendComponent(parts, joined.substr(start, end - start)))
      {
        return std::nullopt;
      }

      start = end + 1;
    }

    std::string result;
    for (const auto& part : parts)
    {
      result += result.empty() ? part : "/" + part;
    }

    if (result.empty())
    {
      return std::nullopt;
    }

    return result;
  }

  // Bytes that are not UTF-8 cannot become a path or a record on every platform, nor be shown.
  void requireUtf8(const std::string& name)
  {
    try
    {
      static_cast<void>(nlohmann::json(name).dump());
    }
    catch (const nlohmann::json::type_error&)
    {
      throw std::runtime_error("The model names a file whose name is not UTF-8 text. Save the model and its "
                               "materials as UTF-8, or rename the file.");
    }
  }

  // Follows links, which the text of a name does not show.
  bool resolvesInside(const std::filesystem::path& folder, const std::string& file)
  {
    std::error_code folderError;
    std::error_code fileError;
    const auto root = std::filesystem::weakly_canonical(folder, folderError);
    const auto target = std::filesystem::weakly_canonical(folder / pathFromUtf8(file.c_str()), fileError);
    if (folderError || fileError)
    {
      return false;
    }

    const auto relative = target.lexically_relative(root);

    return !relative.empty() && *relative.begin() != "..";
  }

  class References {
  public:
    explicit References(const std::filesystem::path& modelFolder)
      : m_modelFolder(modelFolder.empty() ? std::filesystem::path(".") : modelFolder)
    {}

    // written is the reference as the file spells it, for the message.
    std::string add(const std::string& folder, const std::string& reference, const std::string& written)
    {
      requireUtf8(reference);
      const auto file = insideModelFolder(folder, reference);
      if (!file || !resolvesInside(m_modelFolder, *file))
      {
        throw std::runtime_error("The model names '" + written + "', which is not a file inside its own folder.");
      }

      if (m_seen.insert(*file).second)
      {
        m_files.push_back(*file);
      }

      return *file;
    }

    [[nodiscard]] const std::vector<std::string>& files() const
    {
      return m_files;
    }

  private:
    std::filesystem::path m_modelFolder;
    std::vector<std::string> m_files;
    std::set<std::string> m_seen;
  };

  int hexValue(const char c)
  {
    if (c >= '0' && c <= '9')
    {
      return c - '0';
    }

    if (c >= 'a' && c <= 'f')
    {
      return c - 'a' + 10;
    }

    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
  }

  std::string percentDecoded(const std::string& uri)
  {
    std::string result;
    for (std::size_t i = 0; i < uri.size(); ++i)
    {
      if (uri[i] != '%')
      {
        result += uri[i];
        continue;
      }

      const int high = i + 2 < uri.size() ? hexValue(uri[i + 1]) : -1;
      const int low = i + 2 < uri.size() ? hexValue(uri[i + 2]) : -1;
      if (high < 0 || low < 0)
      {
        throw std::runtime_error("The model names '" + uri + "', which has an invalid percent escape.");
      }

      result += static_cast<char>(high * 16 + low);
      i += 2;
    }

    return result;
  }

  void addEntryUri(const nlohmann::json& entry, References& references)
  {
    if (!entry.is_object())
    {
      return;
    }

    const auto uri = entry.find("uri");
    if (uri == entry.end() || !uri->is_string())
    {
      return;
    }

    const auto& text = uri->get_ref<const std::string&>();
    if (asciiLower(text.substr(0, 5)) != "data:")
    {
      references.add("", percentDecoded(text), text);
    }
  }

  void addGltfUris(const nlohmann::json& document, References& references)
  {
    if (!document.is_object())
    {
      throw std::runtime_error("The model's glTF JSON could not be read.");
    }

    for (const char* key : { "buffers", "images" })
    {
      const auto list = document.find(key);
      if (list == document.end() || !list->is_array())
      {
        continue;
      }

      for (const auto& entry : *list)
      {
        addEntryUri(entry, references);
      }
    }
  }

  std::uint32_t littleEndian(const char* bytes)
  {
    std::uint32_t value = 0;
    for (int i = 3; i >= 0; --i)
    {
      value = (value << 8) | static_cast<unsigned char>(bytes[i]);
    }

    return value;
  }

  // Only the JSON chunk is read: the binary chunk after it can be very large.
  nlohmann::json glbDocument(const std::filesystem::path& model)
  {
    std::ifstream in(model, std::ios::binary);
    std::array<char, 20> header{};
    in.read(header.data(), static_cast<std::streamsize>(header.size()));

    std::error_code error;
    const auto size = std::filesystem::file_size(model, error);
    const auto length = littleEndian(header.data() + 12);
    if (!in || error || std::string_view(header.data(), 4) != "glTF" ||
        std::string_view(header.data() + 16, 4) != "JSON" || length > size - header.size())
    {
      throw std::runtime_error("This file is not a valid .glb model.");
    }

    std::string text(length, '\0');
    in.read(text.data(), static_cast<std::streamsize>(length));

    return nlohmann::json::parse(text, nullptr, false);
  }

  std::string trimmed(const std::string& text)
  {
    const auto first = text.find_first_not_of(" \t");
    const auto last = text.find_last_not_of(" \t");

    return first == std::string::npos ? std::string() : text.substr(first, last - first + 1);
  }

  // The first word and the trimmed remainder.
  std::pair<std::string, std::string> splitWord(const std::string& text)
  {
    const auto end = text.find_first_of(" \t");
    if (end == std::string::npos)
    {
      return { text, {} };
    }

    return { text.substr(0, end), trimmed(text.substr(end)) };
  }

  using Statement = std::function<void(const std::string& keyword, const std::string& rest)>;

  // Reads an .obj or .mtl line by line. The keyword is lowercased. The loader joins "\" continuations in an .obj,
  // comment lines included, and never in an .mtl.
  void forEachStatement(const std::filesystem::path& file, const bool joinContinuations, const Statement& handle)
  {
    std::ifstream in(file, std::ios::binary);
    if (!in)
    {
      throw std::runtime_error("Could not read " + pathToUtf8(file.filename()) + ".");
    }

    const auto emit = [&handle](const std::string& statement) {
      const auto [keyword, rest] = splitWord(trimmed(statement));
      handle(asciiLower(keyword), rest);
    };

    std::string line;
    std::string statement;
    for (bool first = true; std::getline(in, line); first = false)
    {
      if (first && line.starts_with("\xEF\xBB\xBF"))
      {
        line.erase(0, 3);
      }

      if (!line.empty() && line.back() == '\r')
      {
        line.pop_back();
      }

      if (joinContinuations && !line.empty() && line.back() == '\\')
      {
        line.pop_back();
        statement += line + ' ';
        continue;
      }

      statement += line;
      emit(statement);
      statement.clear();
    }

    emit(statement);
  }

  bool isNumber(const std::string& word)
  {
    std::istringstream stream(word);
    stream.imbue(std::locale::classic());
    float value = 0.0f;
    stream >> value;

    return !stream.fail() && stream.eof();
  }

  int argumentCount(const std::string& option)
  {
    if (option == "-mm")
    {
      return 2;
    }

    static const std::set<std::string> single = { "-bm", "-blendu", "-blendv", "-boost", "-cc", "-clamp",
                                                  "-imfchan", "-texres", "-type" };
    return single.contains(option) ? 1 : 0;
  }

  // -s, -o and -t take one to three numbers, never the last word, which is the file name.
  std::string skipNumbers(std::string rest)
  {
    for (int i = 0; i < 3; ++i)
    {
      const auto [value, remainder] = splitWord(rest);
      if (remainder.empty() || !isNumber(value))
      {
        break;
      }

      rest = remainder;
    }

    return rest;
  }

  std::string skipWords(std::string rest, const int count)
  {
    for (int i = 0; i < count; ++i)
    {
      rest = splitWord(rest).second;
    }

    return rest;
  }

  // What follows the options of a texture map statement: the file name, which may hold spaces.
  std::string mapFileName(std::string rest)
  {
    while (true)
    {
      const auto [word, after] = splitWord(rest);
      const std::string option = asciiLower(word);
      if (option == "-s" || option == "-o" || option == "-t")
      {
        rest = skipNumbers(after);
      }
      else if (const int count = argumentCount(option); count > 0)
      {
        rest = skipWords(after, count);
      }
      else
      {
        return rest;
      }
    }
  }

  void addMaterialMaps(const std::filesystem::path& modelFolder, const std::string& library, References& references)
  {
    static const std::set<std::string> maps = { "map_kd", "map_ka", "map_ks", "map_ke", "map_emissive", "map_ns",
                                                "map_d", "map_bump", "bump", "map_disp", "disp", "decal", "map_kn",
                                                "norm", "refl", "map_pr", "map_pm", "map_ps" };

    const auto file = modelFolder / pathFromUtf8(library.c_str());
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error))
    {
      return;
    }

    const auto slash = library.rfind('/');
    const std::string folder = slash == std::string::npos ? std::string() : library.substr(0, slash);
    forEachStatement(file, false, [&](const std::string& keyword, const std::string& rest) {
      if (!maps.contains(keyword))
      {
        return;
      }

      // A lone "\" is a continuation the loader does not follow.
      if (const std::string name = mapFileName(rest); !name.empty() && name != "\\")
      {
        references.add(folder, name, name);
      }
    });
  }

  // The whole line is one name when that file exists, otherwise each word is a name.
  std::vector<std::string> libraryNames(const std::filesystem::path& modelFolder, const std::string& line)
  {
    requireUtf8(line);
    std::error_code error;
    if (const auto whole = insideModelFolder("", line);
        whole && std::filesystem::is_regular_file(modelFolder / pathFromUtf8(whole->c_str()), error))
    {
      return { line };
    }

    std::vector<std::string> names;
    for (std::string rest = line; !rest.empty();)
    {
      auto [word, after] = splitWord(rest);
      names.push_back(word);
      rest = after;
    }

    return names;
  }

  void addObjFiles(const std::filesystem::path& model, References& references)
  {
    const auto folder = model.parent_path();
    std::set<std::string> libraries;
    forEachStatement(model, true, [&](const std::string& keyword, const std::string& rest) {
      if (keyword != "mtllib" || rest.empty())
      {
        return;
      }

      for (const auto& name : libraryNames(folder, rest))
      {
        libraries.insert(references.add("", name, name));
      }
    });

    for (const auto& library : libraries)
    {
      addMaterialMaps(folder, library, references);
    }
  }
}

ModelFileReferences findModelFileReferences(const std::filesystem::path& model)
{
  ModelFileReferences result;
  try
  {
    const std::string extension = asciiLower(pathToUtf8(model.extension()));
    References references(model.parent_path());
    if (extension == ".gltf")
    {
      std::ifstream in(model, std::ios::binary);
      addGltfUris(nlohmann::json::parse(in, nullptr, false), references);
    }
    else if (extension == ".glb")
    {
      addGltfUris(glbDocument(model), references);
    }
    else if (extension == ".obj")
    {
      addObjFiles(model, references);
    }

    result.files = references.files();
  }
  catch (const std::exception& e)
  {
    result.error = e.what();
  }

  return result;
}
