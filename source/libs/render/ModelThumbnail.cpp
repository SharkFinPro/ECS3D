#include "ModelThumbnail.h"
#include "ThumbnailCell.h"
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

namespace thumbnail
{
  namespace
  {
    constexpr int renderSide = static_cast<int>(cellSide) * 2;
    constexpr double margin = 0.04;
    // Pixel tests a picture may cost, about a thousand layers, so a hostile file cannot hold a thread for minutes.
    constexpr std::uint64_t maxPixelTests = 64'000'000;
    constexpr double gray = 200.0;
    constexpr double ambient = 0.35;
    // How far the light reaches past a right angle, so faces turned from it still differ from each other.
    constexpr double wrap = 0.5;

    struct View
    {
      glm::dvec3 right;
      glm::dvec3 up;
      glm::dvec3 toCamera;
    };

    View viewFrom(const double yawDegrees)
    {
      const double yaw = glm::radians(yawDegrees);
      const double pitch = glm::radians(25.0);
      const glm::dvec3 toCamera(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw));
      const glm::dvec3 right = glm::normalize(glm::cross(-toCamera, glm::dvec3(0.0, 1.0, 0.0)));

      return { right, glm::cross(right, -toCamera), toCamera };
    }

    struct Mesh
    {
      std::span<const glm::vec3> positions;
      std::span<const glm::vec3> normals;
      std::span<const std::uint32_t> indices;
    };

    struct Triangle
    {
      std::array<std::uint32_t, 3> index;
      std::array<glm::dvec3, 3> corner;
      glm::dvec3 face;  // unit normal
    };

    bool isFinite(const glm::dvec3& v)
    {
      return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }

    // Nullopt for a triangle that cannot be drawn: a bad index or corner, or no area.
    std::optional<Triangle> triangleAt(const Mesh& mesh, const std::size_t first)
    {
      Triangle triangle;
      for (std::size_t i = 0; i < 3; ++i)
      {
        triangle.index[i] = mesh.indices[first + i];
        if (triangle.index[i] >= mesh.positions.size())
        {
          return std::nullopt;
        }

        triangle.corner[i] = glm::dvec3(mesh.positions[triangle.index[i]]);
        if (!isFinite(triangle.corner[i]))
        {
          return std::nullopt;
        }
      }

      const auto normal = glm::cross(triangle.corner[1] - triangle.corner[0], triangle.corner[2] - triangle.corner[0]);
      const double length = glm::length(normal);
      if (!(length > 0.0))
      {
        return std::nullopt;
      }

      triangle.face = normal / length;
      return triangle;
    }

    // The front right, unless the mesh is seen nearly edge on from there, as a thin upright card can be.
    View chooseView(const Mesh& mesh)
    {
      const View view = viewFrom(45.0);
      double facing = 0.0;
      double count = 0.0;
      for (std::size_t first = 0; first + 3 <= mesh.indices.size(); first += 3)
      {
        if (const auto triangle = triangleAt(mesh, first))
        {
          facing += std::abs(glm::dot(triangle->face, view.toCamera));
          count += 1.0;
        }
      }

      return facing < 0.15 * count ? viewFrom(-45.0) : view;
    }

    // From world space to picture pixels (y down), with z growing toward the camera.
    struct Fit
    {
      View view;
      glm::dvec3 center{0.0};
      double scale = 1.0;

      [[nodiscard]] glm::dvec3 project(const glm::dvec3& point) const
      {
        const glm::dvec3 seen(glm::dot(point, view.right), glm::dot(point, view.up), glm::dot(point, view.toCamera));
        const glm::dvec3 offset = (seen - center) * scale;
        constexpr double half = renderSide / 2.0;

        return { half + offset.x, half - offset.y, offset.z };
      }
    };

    std::optional<Fit> fitTo(const Mesh& mesh, const View& view)
    {
      glm::dvec3 low(std::numeric_limits<double>::max());
      glm::dvec3 high(std::numeric_limits<double>::lowest());
      const Fit plain{ view };
      for (std::size_t first = 0; first + 3 <= mesh.indices.size(); first += 3)
      {
        if (const auto triangle = triangleAt(mesh, first))
        {
          for (const auto& corner : triangle->corner)
          {
            const glm::dvec3 seen(glm::dot(corner, view.right), glm::dot(corner, view.up),
                                  glm::dot(corner, view.toCamera));
            low = glm::min(low, seen);
            high = glm::max(high, seen);
          }
        }
      }

      const double extent = std::max(high.x - low.x, high.y - low.y);
      if (!(extent > 0.0) || !std::isfinite(extent))
      {
        return std::nullopt;
      }

      return Fit{ view, (low + high) * 0.5, renderSide * (1.0 - 2.0 * margin) / extent };
    }

    // Turned to the side of the face that the camera sees, so both sides of a surface are lit and a smooth one has
    // no bright rim where its normals turn away.
    glm::dvec3 cornerNormal(const Mesh& mesh, const Triangle& triangle, const std::size_t corner,
                            const glm::dvec3& seenFace)
    {
      const std::uint32_t index = triangle.index[corner];
      if (index < mesh.normals.size())
      {
        const glm::dvec3 normal(mesh.normals[index]);
        const double length = glm::length(normal);
        if (length > 0.0 && std::isfinite(length))
        {
          return glm::dot(normal, seenFace) < 0.0 ? -normal / length : normal / length;
        }
      }

      return seenFace;
    }

    // A triangle in picture pixels.
    struct ScreenTriangle
    {
      std::array<glm::dvec3, 3> corner;
      std::array<glm::dvec3, 3> normal;
      glm::dvec3 face;  // unit normal, the side the camera sees
    };

    // Twice the signed area of the triangle a, b, (x, y).
    double edge(const glm::dvec3& a, const glm::dvec3& b, const double x, const double y)
    {
      return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
    }

    struct PixelRange
    {
      int first;
      int last;

      PixelRange(const double a, const double b, const double c)
        : first(pixel(std::min({ a, b, c }))), last(pixel(std::max({ a, b, c })))
      {}

      static int pixel(const double value)
      {
        return static_cast<int>(std::clamp(value, 0.0, static_cast<double>(renderSide - 1)));
      }

      [[nodiscard]] std::uint64_t count() const
      {
        return static_cast<std::uint64_t>(last - first + 1);
      }
    };

    class Canvas
    {
    public:
      explicit Canvas(const glm::dvec3& light)
        : m_light(light)
      {}

      // False once the pixel tests are used up.
      [[nodiscard]] bool draw(const ScreenTriangle& triangle)
      {
        const auto& [a, b, c] = triangle.corner;
        const double area = edge(a, b, c.x, c.y);
        if (area == 0.0 || !std::isfinite(area))
        {
          return true;
        }

        const PixelRange columns(a.x, b.x, c.x);
        const PixelRange rows(a.y, b.y, c.y);
        m_tests += columns.count() * rows.count();
        if (m_tests > maxPixelTests)
        {
          return false;
        }

        for (int y = rows.first; y <= rows.last; ++y)
        {
          for (int x = columns.first; x <= columns.last; ++x)
          {
            const glm::dvec3 weight = glm::dvec3(edge(b, c, x + 0.5, y + 0.5), edge(c, a, x + 0.5, y + 0.5),
                                                 edge(a, b, x + 0.5, y + 0.5)) / area;
            // The slack keeps rounding from leaving a seam between two triangles.
            if (weight.x >= -1e-9 && weight.y >= -1e-9 && weight.z >= -1e-9)
            {
              plot(static_cast<std::size_t>(y) * renderSide + static_cast<std::size_t>(x), triangle, weight);
            }
          }
        }

        return true;
      }

      [[nodiscard]] std::optional<RgbaImage> image() const
      {
        if (std::ranges::all_of(m_depth, [](const double depth) { return depth == empty; }))
        {
          return std::nullopt;
        }

        return shrinkToFit(m_pixels, renderSide, renderSide, cellSide);
      }

    private:
      static constexpr double empty = std::numeric_limits<double>::lowest();
      static constexpr std::size_t pixelCount = static_cast<std::size_t>(renderSide) * renderSide;

      void plot(const std::size_t at, const ScreenTriangle& triangle, const glm::dvec3& weight)
      {
        const auto& [a, b, c] = triangle.corner;
        const double depth = weight.x * a.z + weight.y * b.z + weight.z * c.z;
        if (depth <= m_depth[at])
        {
          return;
        }

        m_depth[at] = depth;
        const auto& normals = triangle.normal;
        const auto normal = weight.x * normals[0] + weight.y * normals[1] + weight.z * normals[2];
        const double length = glm::length(normal);
        const glm::dvec3 unit = length > 1e-6 ? normal / length : triangle.face;
        const double reach = std::max(0.0, (glm::dot(unit, m_light) + wrap) / (1.0 + wrap));
        const double lit = ambient + (1.0 - ambient) * reach;
        const auto value = static_cast<std::uint8_t>(std::clamp(gray * lit, 0.0, 255.0));
        m_pixels[at * 4] = value;
        m_pixels[at * 4 + 1] = value;
        m_pixels[at * 4 + 2] = value;
        m_pixels[at * 4 + 3] = 255;
      }

      glm::dvec3 m_light;
      std::vector<double> m_depth = std::vector<double>(pixelCount, empty);
      std::vector<std::uint8_t> m_pixels = std::vector<std::uint8_t>(pixelCount * 4, 0);
      std::uint64_t m_tests = 0;
    };

    ScreenTriangle onScreen(const Mesh& mesh, const Triangle& triangle, const Fit& fit)
    {
      const bool away = glm::dot(triangle.face, fit.view.toCamera) < 0.0;
      ScreenTriangle result;
      result.face = away ? -triangle.face : triangle.face;
      for (std::size_t i = 0; i < 3; ++i)
      {
        result.corner[i] = fit.project(triangle.corner[i]);
        result.normal[i] = cornerNormal(mesh, triangle, i, result.face);
      }

      return result;
    }
  }

  bool isModelFile(const std::filesystem::path& file)
  {
    const auto extension = file.extension().u8string();
    std::string lower;
    for (const char8_t c : extension)
    {
      lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }

    return lower == ".glb" || lower == ".gltf" || lower == ".obj" || lower == ".fbx";
  }

  std::optional<RgbaImage> drawModelThumbnail(const std::span<const glm::vec3> positions,
                                              const std::span<const glm::vec3> normals,
                                              const std::span<const std::uint32_t> indices)
  {
    const Mesh mesh{ positions, normals, indices };
    const auto fit = fitTo(mesh, chooseView(mesh));
    if (!fit)
    {
      return std::nullopt;
    }

    // From the camera's upper left.
    const View& view = fit->view;
    Canvas canvas(glm::normalize(0.7 * view.up + 0.6 * view.toCamera - 0.5 * view.right));
    for (std::size_t first = 0; first + 3 <= indices.size(); first += 3)
    {
      const auto triangle = triangleAt(mesh, first);
      if (triangle && !canvas.draw(onScreen(mesh, *triangle, *fit)))
      {
        return std::nullopt;
      }
    }

    return canvas.image();
  }
}
