#include "scene_3d_assets.hpp"
#include "project_assets.hpp"
#include "../world/registry.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace sdk {
  namespace {
    using Json = nlohmann::json;
    constexpr size_t ownership_cost = 4 * sizeof(void *);

    uint16_t packed_rgb565(const uint8_t *rgba) {
      return uint16_t((rgba[0] >> 3) | ((rgba[1] >> 2) << 5) | ((rgba[2] >> 3) << 11));
    }

    [[noreturn]] void invalid(std::string_view path, const std::string &reason) {
      throw ProjectAssetError(path, reason);
    }

    uint64_t integer(const Json &value, std::string_view path, std::string_view field, uint64_t maximum,
                     size_t index = std::numeric_limits<size_t>::max()) {
      const auto label = [&] {
        return std::string(field) + (index == std::numeric_limits<size_t>::max() ? "" : "[" + std::to_string(index) + "]");
      };
      if(!value.is_number_integer()) invalid(path, label() + " must be an integer.");
      if(value.is_number_unsigned()) {
        const auto number = value.get<uint64_t>();
        if(number <= maximum) return number;
      } else {
        const auto number = value.get<int64_t>();
        if(number >= 0 && uint64_t(number) <= maximum) return uint64_t(number);
      }
      invalid(path, label() + " must be between 0 and " + std::to_string(maximum) + ".");
    }

    void version(const Json &descriptor, std::string_view path) {
      if(!descriptor.is_object()) invalid(path, "Expected a version 1 3D asset JSON object.");
      const auto found = descriptor.find("version");
      if(found == descriptor.end() || integer(*found, path, "version", 1) != 1)
        invalid(path, "Expected version: 1; other 3D asset versions are not supported.");
    }

    float scalar(const Json &value, std::string_view path, size_t vertex, size_t component, bool coordinate) {
      const auto label = [&] {
        return "vertices[" + std::to_string(vertex) + "][" + std::to_string(component) + "]";
      };
      if(!value.is_number()) invalid(path, label() + " must be a finite number, not a string or boolean.");
      const double number = value.get<double>();
      const double maximum = coordinate ? 1000000 : double(std::numeric_limits<float>::max());
      if(!std::isfinite(number) || std::fabs(number) > maximum)
        invalid(path, label() + (coordinate ? " must be finite and within +/-1000000."
                                           : " must be finite and representable as a float."));
      const float converted = float(number);
      if(number != 0 && converted == 0)
        invalid(path, label() + " is too small to represent as a nonzero float.");
      return converted;
    }

    std::string_view dependency(const Json &descriptor, const char *field, std::string_view path) {
      const auto found = descriptor.find(field);
      if(found == descriptor.end()) return {};
      if(!found->is_string()) invalid(path, std::string(field) + " must be a project-relative path string or empty.");
      const auto &name = found->get_ref<const std::string &>();
      if(!name.empty() && (name.size() >= path_field_size || !valid_project_relative_path(name)))
        invalid(path, std::string(field) + " must use project-relative / syntax and fit 63 UTF-8 bytes.");
      return name;
    }

    void resource_name(std::string_view name) {
      if(name.empty() || name.size() >= path_field_size || !valid_project_relative_path(name))
        invalid(name, "Expected a project-relative asset path using /, at most 63 UTF-8 bytes.");
    }

    Json parsed_descriptor(std::string_view name, std::string_view contents) {
      if(contents.size() > ProjectAssets::asset_limit) invalid(name, "File exceeds the supported size limit.");
      auto parsed = Json::parse(contents, nullptr, false);
      if(parsed.is_discarded()) invalid(name, "Invalid JSON; check this file's syntax.");
      return parsed;
    }

    size_t string_allocation(const std::string &value) {
      // Small-string storage is already included in sizeof(MeshPrimitive3D).
      const auto data = reinterpret_cast<uintptr_t>(value.data());
      const auto object = reinterpret_cast<uintptr_t>(&value);
      return data >= object && data < object + sizeof(value) ? 0 : value.capacity() + 1;
    }

    void normalize_normal(Vertex3D &vertex, std::string_view path, size_t index) {
      const double magnitude = std::max({std::fabs(double(vertex.normal.x)),
                                         std::fabs(double(vertex.normal.y)), std::fabs(double(vertex.normal.z))});
      if(magnitude == 0) invalid(path, "vertices[" + std::to_string(index) + "] normal must be nonzero.");
      const double x = vertex.normal.x / magnitude, y = vertex.normal.y / magnitude, z = vertex.normal.z / magnitude;
      const double inverse_length = 1 / std::sqrt(x * x + y * y + z * z);
      vertex.normal = {float(x * inverse_length), float(y * inverse_length), float(z * inverse_length)};
    }

    bool degenerate(const Vec3D &a, const Vec3D &b, const Vec3D &c) {
      const double ux = double(b.x) - a.x, uy = double(b.y) - a.y, uz = double(b.z) - a.z;
      const double vx = double(c.x) - a.x, vy = double(c.y) - a.y, vz = double(c.z) - a.z;
      return uy * vz - uz * vy == 0 && uz * vx - ux * vz == 0 && ux * vy - uy * vx == 0;
    }
  }

  void prepare_texture_pixels3d(const blit::Surface &source, TexturePixels3D &destination) {
    const int width = source.bounds.w, height = source.bounds.h;
    if(width <= 0 || height <= 0 || width > 2048 || height > 2048)
      throw std::domain_error("3D source dimensions must be from 1 to 2048 pixels.");
    if(source.format != blit::PixelFormat::RGBA && source.format != blit::PixelFormat::RGB565)
      throw std::domain_error("3D source pixels must use RGBA or RGB565.");
    const size_t stride = source.format == blit::PixelFormat::RGBA ? 4 : 2;
    if(!source.data || source.pixel_stride != stride || source.row_stride < size_t(width) * stride)
      throw std::domain_error("3D source pixels require valid data and complete row strides.");

    uint16_t padded_width = 1, padded_height = 1;
    while(padded_width < width) padded_width *= 2;
    while(padded_height < height) padded_height *= 2;
    const size_t count = size_t(padded_width) * padded_height;
    const size_t pixel_capacity = std::max(count, destination.pixels.capacity());
    const size_t alpha_capacity = std::max(count, destination.alpha.capacity());
    const size_t available = ProjectAssets::asset_limit - sizeof(TexturePixels3D);
    if(pixel_capacity > available / sizeof(uint16_t) ||
       alpha_capacity > available - pixel_capacity * sizeof(uint16_t))
      throw std::domain_error("Packed 3D texture exceeds the supported asset size limit.");

    if(destination.pixels.capacity() < count) destination.pixels.reserve(count);
    if(destination.alpha.capacity() < count) destination.alpha.reserve(count);
    destination.pixels.resize(count);
    destination.alpha.resize(count);
    for(int y = 0; y < height; ++y) {
      const auto *row = source.data + size_t(y) * source.row_stride;
      const size_t offset = size_t(y) * padded_width;
      auto *pixels = destination.pixels.data() + offset;
      auto *alpha = destination.alpha.data() + offset;
      if(source.format == blit::PixelFormat::RGB565) {
        std::memcpy(pixels, row, size_t(width) * sizeof(uint16_t));
        std::fill_n(alpha, width, uint8_t(255));
      } else {
        for(int x = 0; x < width; ++x, row += 4) {
          pixels[x] = packed_rgb565(row);
          alpha[x] = row[3];
        }
      }
      std::fill(pixels + width, pixels + padded_width, uint16_t(0));
      std::fill(alpha + width, alpha + padded_width, uint8_t(0));
    }
    const size_t bottom = size_t(height) * padded_width;
    std::fill(destination.pixels.begin() + bottom, destination.pixels.end(), uint16_t(0));
    std::fill(destination.alpha.begin() + bottom, destination.alpha.end(), uint8_t(0));
    destination.width = padded_width;
    destination.height = padded_height;
    destination.source_width = uint16_t(width);
    destination.source_height = uint16_t(height);
    destination.byte_cost = sizeof(TexturePixels3D) + destination.pixels.capacity() * sizeof(uint16_t)
                          + destination.alpha.capacity() * sizeof(uint8_t);
  }

  std::shared_ptr<const TextureAsset3D> ProjectAssets::texture3d(std::string_view name) {
    resource_name(name);
    prune();
    const auto resolved = resource_path(name);
    if(const auto found = textures3d_.find(resolved); found != textures3d_.end())
      if(auto value = found->second.lock()) return value;

    // Reuse the project's sole image decoder and generation cache. Do not retain
    // its RGBA owner after converting to the renderer's opaque RGB565 value type.
    const auto decoded = image(name);
    const int width = decoded->surface.bounds.w, height = decoded->surface.bounds.h;
    if(width <= 0 || height <= 0 || width > 2048 || height > 2048 ||
       (width & (width - 1)) || (height & (height - 1)))
      invalid(name, "3D texture dimensions must be powers of two, from 1 to 2048 pixels.");
    const size_t count = size_t(width) * size_t(height);
    const auto *rgba = decoded->pixels.get();
    for(size_t i = 0; i < count; ++i)
      if(rgba[i * 4 + 3] != 255)
        invalid(name, "3D textures must be fully opaque; remove alpha/transparency before importing.");
    TextureAsset3D converted;
    converted.width = uint16_t(width);
    converted.height = uint16_t(height);
    converted.pixels.resize(count);
    for(size_t i = 0; i < count; ++i) converted.pixels[i] = packed_rgb565(rgba + i * 4);
    converted.byte_cost = sizeof(TextureAsset3D) + ownership_cost + converted.pixels.capacity() * sizeof(uint16_t);
    if(converted.byte_cost > asset_limit) invalid(name, "Converted 3D texture exceeds the supported asset size limit.");
    auto value = std::make_shared<const TextureAsset3D>(std::move(converted));
    textures3d_.emplace(resolved, value);
    return value;
  }

  std::shared_ptr<const MaterialAsset3D> ProjectAssets::material3d(std::string_view name) {
    resource_name(name);
    prune();
    const auto resolved = resource_path(name);
    if(const auto found = materials3d_.find(resolved); found != materials3d_.end())
      if(auto value = found->second.lock()) return value;
    auto value = std::make_shared<const MaterialAsset3D>(convert_material3d(*json(name), name));
    materials3d_.emplace(resolved, value);
    return value;
  }

  void ProjectAssets::check_material3d(std::string_view name, std::string_view contents) {
    resource_name(name);
    path(name);
    convert_material3d(parsed_descriptor(name, contents), name);
  }

  MaterialAsset3D ProjectAssets::convert_material3d(const Json &descriptor, std::string_view name) {
    version(descriptor, name);
    MaterialAsset3D converted;
    if(const auto color = descriptor.find("color"); color != descriptor.end()) {
      if(!color->is_array() || color->size() != 3) invalid(name, "color must contain exactly three integer RGB channels.");
      converted.color = {uint8_t(integer((*color)[0], name, "color[0]", 255)),
                         uint8_t(integer((*color)[1], name, "color[1]", 255)),
                         uint8_t(integer((*color)[2], name, "color[2]", 255))};
    }
    const auto texture = dependency(descriptor, "texture", name);
    if(!texture.empty()) converted.texture = texture3d(texture);
    converted.byte_cost = sizeof(MaterialAsset3D) + ownership_cost;
    return converted;
  }

  std::shared_ptr<const MeshAsset3D> ProjectAssets::mesh3d(std::string_view name) {
    resource_name(name);
    prune();
    const auto resolved = resource_path(name);
    if(const auto found = meshes3d_.find(resolved); found != meshes3d_.end())
      if(auto value = found->second.lock()) return value;
    auto value = std::make_shared<const MeshAsset3D>(convert_mesh3d(*json(name), name));
    meshes3d_.emplace(resolved, value);
    return value;
  }

  void ProjectAssets::check_mesh3d(std::string_view name, std::string_view contents) {
    resource_name(name);
    path(name);
    convert_mesh3d(parsed_descriptor(name, contents), name);
  }

  MeshAsset3D ProjectAssets::convert_mesh3d(const Json &descriptor, std::string_view name) {
    version(descriptor, name);
    const auto vertices = descriptor.find("vertices");
    if(vertices == descriptor.end() || !vertices->is_array() || vertices->size() < 3 || vertices->size() > 65535)
      invalid(name, "vertices must be an array containing 3..65535 vertices.");
    const auto primitives = descriptor.find("primitives");
    if(primitives == descriptor.end() || !primitives->is_array() || primitives->empty() || primitives->size() > 64)
      invalid(name, "primitives must be an array containing 1..64 triangle primitives.");

    MeshAsset3D converted;
    converted.vertices.reserve(vertices->size());
    for(size_t i = 0; i < vertices->size(); ++i) {
      const auto &row = (*vertices)[i];
      if(!row.is_array() || row.size() != 8)
        invalid(name, "vertices[" + std::to_string(i) + "] must contain exactly [x,y,z,nx,ny,nz,u,v].");
      Vertex3D vertex;
      vertex.position = {scalar(row[0], name, i, 0, true), scalar(row[1], name, i, 1, true),
                         scalar(row[2], name, i, 2, true)};
      vertex.normal = {scalar(row[3], name, i, 3, false), scalar(row[4], name, i, 4, false),
                       scalar(row[5], name, i, 5, false)};
      vertex.u = scalar(row[6], name, i, 6, true);
      vertex.v = scalar(row[7], name, i, 7, true);
      normalize_normal(vertex, name, i);
      converted.vertices.push_back(vertex);
    }
    if(const auto colors = descriptor.find("colors"); colors != descriptor.end()) {
      if(!colors->is_array() || colors->size() != vertices->size())
        invalid(name, "colors must contain exactly one [r,g,b] entry per vertex (" + std::to_string(vertices->size()) + ").");
      converted.colors.reserve(colors->size());
      for(size_t i = 0; i < colors->size(); ++i) {
        const auto &row = (*colors)[i];
        const auto field = "colors[" + std::to_string(i) + "]";
        if(!row.is_array() || row.size() != 3) invalid(name, field + " must contain exactly three integer RGB channels.");
        converted.colors.push_back({uint8_t(integer(row[0], name, field, 255, 0)), uint8_t(integer(row[1], name, field, 255, 1)),
                                    uint8_t(integer(row[2], name, field, 255, 2))});
      }
    }

    converted.primitives.reserve(primitives->size());
    size_t total_indices = 0;
    for(size_t i = 0; i < primitives->size(); ++i) {
      const auto &row = (*primitives)[i];
      const auto field = "primitives[" + std::to_string(i) + "]";
      if(!row.is_object()) invalid(name, field + " must be a triangle primitive object.");
      const auto indices = row.find("indices");
      if(indices == row.end() || !indices->is_array() || indices->empty() || indices->size() % 3)
        invalid(name, field + ".indices must be a nonempty triangle list, divisible by three.");
      if(indices->size() > 196605 - total_indices)
        invalid(name, "Total primitive indices exceed the 196605 index limit.");
      total_indices += indices->size();
      MeshPrimitive3D primitive;
      if(const auto label = row.find("name"); label != row.end()) {
        if(!label->is_string()) invalid(name, field + ".name must be a string.");
        primitive.name = label->get_ref<const std::string &>();
      }
      primitive.indices.reserve(indices->size());
      const auto index_field = field + ".indices";
      for(size_t j = 0; j < indices->size(); ++j)
        primitive.indices.push_back(uint32_t(integer((*indices)[j], name, index_field,
                                                    converted.vertices.size() - 1, j)));
      for(size_t j = 0; j < primitive.indices.size(); j += 3) {
        const auto a = primitive.indices[j], b = primitive.indices[j + 1], c = primitive.indices[j + 2];
        if(degenerate(converted.vertices[a].position, converted.vertices[b].position, converted.vertices[c].position))
          invalid(name, field + " triangle " + std::to_string(j / 3) + " is degenerate; use three distinct noncollinear positions.");
      }
      const auto material = dependency(row, "material", name);
      if(!material.empty()) primitive.material = material3d(material);
      converted.primitives.push_back(std::move(primitive));
    }
    converted.byte_cost = sizeof(MeshAsset3D) + ownership_cost + converted.vertices.capacity() * sizeof(Vertex3D)
                        + converted.colors.capacity() * sizeof(Color3D) + converted.primitives.capacity() * sizeof(MeshPrimitive3D);
    for(const auto &primitive : converted.primitives)
      converted.byte_cost += string_allocation(primitive.name) + primitive.indices.capacity() * sizeof(uint32_t);
    if(converted.byte_cost > asset_limit) invalid(name, "Converted 3D mesh exceeds the supported asset size limit.");
    return converted;
  }
}
