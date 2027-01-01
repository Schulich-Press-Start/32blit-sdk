#include "scene_3d_assets.hpp"
#include "project_assets.hpp"
#include "../world/component_choices_3d.hpp"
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

    float number(const Json &value, std::string_view path, const std::string &label, bool coordinate) {
      if(!value.is_number()) invalid(path, label + " must be a finite number, not a string or boolean.");
      const double parsed = value.get<double>();
      const double maximum = coordinate ? 1000000 : double(std::numeric_limits<float>::max());
      if(!std::isfinite(parsed) || std::fabs(parsed) > maximum)
        invalid(path, label + (coordinate ? " must be finite and within +/-1000000."
                                         : " must be finite and representable as a float."));
      const float converted = float(parsed);
      if(parsed != 0 && converted == 0)
        invalid(path, label + " is too small to represent as a nonzero float.");
      return converted;
    }

    float scalar(const Json &value, std::string_view path, size_t vertex, size_t component, bool coordinate) {
      return number(value, path, "vertices[" + std::to_string(vertex) + "][" + std::to_string(component) + "]",
                    coordinate);
    }

    // A pose is [x,y,z, rx,ry,rz,rw, sx,sy,sz]: the same order Transform3DValue holds, so an
    // author can paste a Transform3D row into a keyframe. Quaternions are normalised on the way
    // in, exactly like mesh normals, so a wobble in an exported file cannot distort a pose.
    void pose_row(const Json &row, std::string_view path, const std::string &field, Transform3DValue &pose) {
      if(!row.is_array() || row.size() != 10)
        invalid(path, field + " must contain exactly [x,y,z,rx,ry,rz,rw,sx,sy,sz].");
      pose.position = {number(row[0], path, field + "[0]", true), number(row[1], path, field + "[1]", true),
                       number(row[2], path, field + "[2]", true)};
      pose.rotation_x = number(row[3], path, field + "[3]", false);
      pose.rotation_y = number(row[4], path, field + "[4]", false);
      pose.rotation_z = number(row[5], path, field + "[5]", false);
      pose.rotation_w = number(row[6], path, field + "[6]", false);
      pose.scale = {number(row[7], path, field + "[7]", true), number(row[8], path, field + "[8]", true),
                    number(row[9], path, field + "[9]", true)};
      const double magnitude = std::max({std::fabs(double(pose.rotation_x)), std::fabs(double(pose.rotation_y)),
                                         std::fabs(double(pose.rotation_z)), std::fabs(double(pose.rotation_w))});
      if(magnitude == 0) invalid(path, field + " quaternion must be nonzero.");
      const double x = pose.rotation_x / magnitude, y = pose.rotation_y / magnitude, z = pose.rotation_z / magnitude,
                   w = pose.rotation_w / magnitude;
      const double inverse = 1 / std::sqrt(x * x + y * y + z * z + w * w);
      pose.rotation_x = float(x * inverse);
      pose.rotation_y = float(y * inverse);
      pose.rotation_z = float(z * inverse);
      pose.rotation_w = float(w * inverse);
    }

    // Row-major 3x4, matching Affine3D, so a descriptor can be read straight against the SDK's
    // own matrix type. The translation column is index 3, 7 and 11.
    void matrix_row(const Json &row, std::string_view path, const std::string &field, float *out) {
      if(!row.is_array() || row.size() != 12)
        invalid(path, field + " must contain exactly twelve numbers as a row-major 3x4 matrix.");
      for(size_t i = 0; i < 12; ++i) out[i] = number(row[i], path, field + "[" + std::to_string(i) + "]", true);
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

    Color3D rgb(const Json &value, std::string_view path, const std::string &field) {
      if(!value.is_array() || value.size() != 3) invalid(path, field + " must contain exactly three integer RGB channels.");
      return {uint8_t(integer(value[0], path, field + "[0]", 255)), uint8_t(integer(value[1], path, field + "[1]", 255)),
              uint8_t(integer(value[2], path, field + "[2]", 255))};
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

    // Reuse the image decoder without keeping its RGBA surface pinned.
    const auto decoded = image(name);
    const int width = decoded->surface.bounds.w, height = decoded->surface.bounds.h;
    if(width <= 0 || height <= 0 || width > 2048 || height > 2048 ||
       (width & (width - 1)) || (height & (height - 1)))
      invalid(name, "3D texture dimensions must be powers of two, from 1 to 2048 pixels.");
    const size_t count = size_t(width) * size_t(height);
    const auto *rgba = decoded->pixels.get();
    TextureAsset3D converted;
    converted.width = uint16_t(width);
    converted.height = uint16_t(height);
    converted.pixels.resize(count);
    for(size_t i = 0; i < count; ++i) {
      const auto *pixel = rgba + i * 4;
      converted.pixels[i] = packed_rgb565(pixel);
      if(pixel[3] != 255 && converted.alpha.empty()) converted.alpha.resize(count, 255);
      if(!converted.alpha.empty()) converted.alpha[i] = pixel[3];
    }
    converted.byte_cost = sizeof(TextureAsset3D) + ownership_cost + converted.pixels.capacity() * sizeof(uint16_t)
      + converted.alpha.capacity() * sizeof(uint8_t);
    if(converted.byte_cost > asset_limit) invalid(name, "Converted 3D texture exceeds the supported asset size limit.");
    auto value = std::make_shared<const TextureAsset3D>(std::move(converted));
    textures3d_.emplace(resolved, value);
    return value;
  }

  std::shared_ptr<const DecalAsset3D> ProjectAssets::decal3d(std::string_view name) {
    resource_name(name);
    prune();
    const auto resolved = resource_path(name);
    if(const auto found = decals3d_.find(resolved); found != decals3d_.end())
      if(auto value = found->second.lock()) return value;

    // A decal keeps the image's alpha, so it goes through the billboard packer rather than
    // texture3d(): that form drops alpha and demands power-of-two sides, while prepare_
    // texture_pixels3d() pads both sides and marks the padding transparent.
    const auto decoded = image(name);
    DecalAsset3D converted;
    try {
      prepare_texture_pixels3d(decoded->surface, converted.texture);
    } catch(const std::domain_error &error) {
      throw ProjectAssetError(name, error.what());
    }
    converted.byte_cost = sizeof(DecalAsset3D) + ownership_cost + converted.texture.byte_cost - sizeof(TexturePixels3D);
    if(converted.byte_cost > asset_limit)
      throw ProjectAssetError(name, "Decal image exceeds the supported asset size limit.");
    auto value = std::make_shared<const DecalAsset3D>(std::move(converted));
    decals3d_.emplace(resolved, value);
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

  MaterialReflection3D ProjectAssets::material_reflection3d(const Json &descriptor, std::string_view name) {
    MaterialReflection3D reflection;
    if(const auto look = descriptor.find("reflection"); look != descriptor.end()) {
      bool known = false;
      // The component's own names, without "Material": a material has nothing else to follow.
      for(const auto &choice : detail::field_choices_of<ReflectionLook3D>::values) {
        if(!choice.value || !look->is_string() || look->get_ref<const std::string &>() != choice.name) continue;
        reflection.look = ReflectionLook3D(choice.value);
        known = true;
      }
      if(!known) invalid(name, "reflection must be None, Chrome, Gold, Copper, DarkSteel, Sky or Picture.");
    }
    reflection.picture = dependency(descriptor, "reflection_picture", name);
    if(reflection.look == ReflectionLook3D::Picture && reflection.picture.empty())
      invalid(name, "reflection is Picture, so reflection_picture must name an image.");
    if(const auto strength = descriptor.find("reflection_strength"); strength != descriptor.end()) {
      reflection.strength = number(*strength, name, "reflection_strength", false);
      if(reflection.strength < 0 || reflection.strength > 1) invalid(name, "reflection_strength must be between 0 and 1.");
    }
    if(const auto tint = descriptor.find("reflection_tint"); tint != descriptor.end())
      reflection.tint = rgb(*tint, name, "reflection_tint");
    return reflection;
  }

  void ProjectAssets::set_material_reflection3d(Json &descriptor, const MaterialReflection3D &reflection) {
    for(const char *field : {"reflection", "reflection_picture", "reflection_strength", "reflection_tint"}) descriptor.erase(field);
    if(reflection.look <= ReflectionLook3D::None) return;
    descriptor["reflection"] = detail::field_choices_of<ReflectionLook3D>::values[uint32_t(reflection.look)].name;
    if(reflection.look == ReflectionLook3D::Picture) descriptor["reflection_picture"] = reflection.picture;
    // The float's own short decimal, not the long one of the same value as a double.
    char strength[max_value_text];
    format_value(FieldType::Float, &reflection.strength, strength, sizeof(strength));
    descriptor["reflection_strength"] = Json::parse(strength);
    descriptor["reflection_tint"] = {reflection.tint.r, reflection.tint.g, reflection.tint.b};
  }

  MaterialAsset3D ProjectAssets::convert_material3d(const Json &descriptor, std::string_view name) {
    version(descriptor, name);
    MaterialAsset3D converted;
    if(const auto color = descriptor.find("color"); color != descriptor.end()) converted.color = rgb(*color, name, "color");
    const auto texture = dependency(descriptor, "texture", name);
    if(!texture.empty()) converted.texture = texture3d(texture);
    converted.reflection = material_reflection3d(descriptor, name);
    if(converted.reflection.look == ReflectionLook3D::Picture) converted.reflection_picture = texture3d(converted.reflection.picture);
    converted.byte_cost = sizeof(MaterialAsset3D) + ownership_cost + string_allocation(converted.reflection.picture);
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

    // Skin is optional and parallel to vertices, exactly like colors. One row is
    // [bone_a, weight_a, bone_b, weight_b] in 256ths; the pair is stored heaviest first so the
    // runtime blend never has to sort, and a rigid vertex simply repeats its bone.
    if(const auto skin = descriptor.find("skin"); skin != descriptor.end()) {
      if(!skin->is_array() || skin->size() != vertices->size())
        invalid(name, "skin must contain exactly one [bone_a,weight_a,bone_b,weight_b] entry per vertex (" +
                      std::to_string(vertices->size()) + ").");
      converted.skin.reserve(skin->size());
      for(size_t i = 0; i < skin->size(); ++i) {
        const auto &row = (*skin)[i];
        const auto field = "skin[" + std::to_string(i) + "]";
        if(!row.is_array() || row.size() != 4)
          invalid(name, field + " must contain exactly [bone_a,weight_a,bone_b,weight_b].");
        auto a = uint8_t(integer(row[0], name, field, 31, 0)), wa = uint8_t(integer(row[1], name, field, 255, 1));
        auto b = uint8_t(integer(row[2], name, field, 31, 2)), wb = uint8_t(integer(row[3], name, field, 255, 3));
        if(unsigned(wa) + wb != 255) invalid(name, field + " weights must sum to exactly 255.");
        // Store the heavier bone first so the runtime blend needs no sorting or branching; an
        // author may write either order, and a repeated bone is exactly a rigid vertex.
        if(wb > wa || (wb == wa && b < a)) { std::swap(a, b); std::swap(wa, wb); }
        // Both weights on one bone mean the vertex follows that bone completely.
        if(a == b) { wa = 255; wb = 0; }
        converted.skin.push_back(SkinVertex3D{{a, b}, {wa, wb}});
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
                        + converted.colors.capacity() * sizeof(Color3D) + converted.skin.capacity() * sizeof(SkinVertex3D)
                        + converted.primitives.capacity() * sizeof(MeshPrimitive3D);
    for(const auto &primitive : converted.primitives)
      converted.byte_cost += string_allocation(primitive.name) + primitive.indices.capacity() * sizeof(uint32_t);
    if(converted.byte_cost > asset_limit) invalid(name, "Converted 3D mesh exceeds the supported asset size limit.");
    return converted;
  }

  std::shared_ptr<const SkeletonAsset3D> ProjectAssets::skeleton3d(std::string_view name) {
    resource_name(name);
    prune();
    const auto resolved = resource_path(name);
    if(const auto found = skeletons3d_.find(resolved); found != skeletons3d_.end())
      if(auto value = found->second.lock()) return value;
    auto value = std::make_shared<const SkeletonAsset3D>(convert_skeleton3d(*json(name), name));
    skeletons3d_.emplace(resolved, value);
    return value;
  }

  void ProjectAssets::check_skeleton3d(std::string_view name, std::string_view contents) {
    resource_name(name);
    path(name);
    convert_skeleton3d(parsed_descriptor(name, contents), name);
  }

  SkeletonAsset3D ProjectAssets::convert_skeleton3d(const Json &descriptor, std::string_view name) {
    version(descriptor, name);
    const auto bones = descriptor.find("bones");
    if(bones == descriptor.end() || !bones->is_array() || bones->empty() || bones->size() > 32)
      invalid(name, "bones must be an array containing 1..32 bones.");

    SkeletonAsset3D converted;
    converted.bones.reserve(bones->size());
    for(size_t i = 0; i < bones->size(); ++i) {
      const auto &row = (*bones)[i];
      const auto field = "bones[" + std::to_string(i) + "]";
      if(!row.is_object()) invalid(name, field + " must be a bone object.");
      BoneRest3D bone;
      if(const auto label = row.find("name"); label != row.end()) {
        if(!label->is_string()) invalid(name, field + ".name must be a string.");
        bone.name = label->get_ref<const std::string &>();
      }
      // A parent is optional and, when present, must be an earlier bone. Parent-first order is
      // what lets the runtime build the palette in one forward pass, and it makes a cycle
      // impossible rather than something a loader has to detect.
      if(const auto parent = row.find("parent"); parent != row.end()) {
        if(!parent->is_number_integer()) invalid(name, field + ".parent must be an integer bone index or -1.");
        const auto index = parent->get<int64_t>();
        if(index < -1 || (index >= 0 && size_t(index) >= i))
          invalid(name, i == 0 ? std::string(field + ".parent must be -1: the first bone has no parent.")
                               : field + ".parent must be -1 or an earlier bone (0 to " + std::to_string(i - 1) + ").");
        bone.parent = int8_t(index);
      }
      if(const auto rest = row.find("rest"); rest != row.end()) pose_row(*rest, name, field + ".rest", bone.rest);
      if(const auto bind = row.find("inverse_bind"); bind != row.end()) {
        matrix_row(*bind, name, field + ".inverse_bind", bone.bind);
        // A bind matrix that cannot be undone would silently collapse the mesh, so it is
        // rejected here instead of at the first frame.
        const auto &m = bone.bind;
        const double determinant = double(m[0]) * (double(m[5]) * m[10] - double(m[6]) * m[9])
                                 - double(m[1]) * (double(m[4]) * m[10] - double(m[6]) * m[8])
                                 + double(m[2]) * (double(m[4]) * m[9] - double(m[5]) * m[8]);
        if(determinant == 0) invalid(name, field + ".inverse_bind must be invertible; a flat bone matrix cannot bind a mesh.");
        bone.has_bind = true;
      }
      converted.bones.push_back(std::move(bone));
    }
    converted.byte_cost = sizeof(SkeletonAsset3D) + ownership_cost + converted.bones.capacity() * sizeof(BoneRest3D);
    for(const auto &bone : converted.bones) converted.byte_cost += string_allocation(bone.name);
    if(converted.byte_cost > asset_limit) invalid(name, "Converted 3D skeleton exceeds the supported asset size limit.");
    return converted;
  }

  std::shared_ptr<const AnimationAsset3D> ProjectAssets::animation3d(std::string_view name) {
    resource_name(name);
    prune();
    const auto resolved = resource_path(name);
    if(const auto found = animations3d_.find(resolved); found != animations3d_.end())
      if(auto value = found->second.lock()) return value;
    auto value = std::make_shared<const AnimationAsset3D>(convert_animation3d(*json(name), name));
    animations3d_.emplace(resolved, value);
    return value;
  }

  void ProjectAssets::check_animation3d(std::string_view name, std::string_view contents) {
    resource_name(name);
    path(name);
    convert_animation3d(parsed_descriptor(name, contents), name);
  }

  AnimationAsset3D ProjectAssets::convert_animation3d(const Json &descriptor, std::string_view name) {
    version(descriptor, name);
    const auto clips = descriptor.find("clips");
    if(clips == descriptor.end() || !clips->is_array() || clips->empty() || clips->size() > 16)
      invalid(name, "clips must be an array containing 1..16 named clips.");

    AnimationAsset3D converted;
    converted.clips.reserve(clips->size());
    for(size_t i = 0; i < clips->size(); ++i) {
      const auto &row = (*clips)[i];
      const auto field = "clips[" + std::to_string(i) + "]";
      if(!row.is_object()) invalid(name, field + " must be a clip object.");
      AnimationClip3D clip;
      const auto label = row.find("name");
      if(label == row.end() || !label->is_string())
        invalid(name, field + ".name is required: an Animator3D picks clips by name.");
      clip.name = label->get_ref<const std::string &>();
      if(clip.name.empty() || clip.name.size() >= path_field_size)
        invalid(name, field + ".name must be 1 to 63 bytes, matching Animator3D clip.");
      for(size_t earlier = 0; earlier < converted.clips.size(); ++earlier)
        if(converted.clips[earlier].name == clip.name) invalid(name, field + ".name duplicates an earlier clip.");
      const auto tracks = row.find("tracks");
      if(tracks == row.end() || !tracks->is_array() || tracks->empty() || tracks->size() > 32)
        invalid(name, field + ".tracks must be an array containing 1..32 bone tracks.");
      clip.tracks.reserve(tracks->size());
      for(size_t t = 0; t < tracks->size(); ++t) {
        const auto &track_row = (*tracks)[t];
        const auto track_field = field + ".tracks[" + std::to_string(t) + "]";
        if(!track_row.is_object()) invalid(name, track_field + " must be a bone track object.");
        BoneTrack3D track;
        const auto bone = track_row.find("bone");
        if(bone == track_row.end() || !bone->is_number_integer())
          invalid(name, track_field + ".bone is required: the skeleton slot this track animates.");
        track.bone = uint8_t(integer(*bone, name, track_field + ".bone", 31));
        const auto keys = track_row.find("keys");
        if(keys == track_row.end() || !keys->is_array() || keys->empty() || keys->size() > 256)
          invalid(name, track_field + ".keys must be an array containing 1..256 keyframes.");
        track.keys.reserve(keys->size());
        for(size_t k = 0; k < keys->size(); ++k) {
          const auto &key_row = (*keys)[k];
          const auto key_field = track_field + ".keys[" + std::to_string(k) + "]";
          if(!key_row.is_array() || key_row.size() != 11)
            invalid(name, key_field + " must contain exactly [time,x,y,z,rx,ry,rz,rw,sx,sy,sz].");
          BoneKey3D key;
          key.time = number(key_row[0], name, key_field + "[0]", true);
          if(key.time < 0) invalid(name, key_field + " time must not be negative.");
          if(k > 0 && key.time <= track.keys[k - 1].time)
            invalid(name, key_field + " time must be greater than the previous key in the same track.");
          // The key's pose is the row minus its leading time, which pose_row reads as a
          // ten-entry pose.
          Json pose_values = Json::array();
          for(size_t component = 1; component < 11; ++component) pose_values.push_back(key_row[component]);
          pose_row(pose_values, name, key_field, key.pose);
          if(key.time > clip.duration) clip.duration = key.time;
          track.keys.push_back(key);
        }
        clip.tracks.push_back(std::move(track));
      }
      // duration is optional, but when given it must cover the clip: a shorter duration would
      // silently truncate the animation the author keyed.
      if(const auto span = row.find("duration"); span != row.end()) {
        const auto declared = number(*span, name, field + ".duration", true);
        if(declared <= 0) invalid(name, field + ".duration must be greater than zero.");
        if(declared < clip.duration)
          invalid(name, field + ".duration must be at least the last keyframe time (" + std::to_string(clip.duration) + "s).");
        clip.duration = declared;
      }
      converted.clips.push_back(std::move(clip));
    }
    converted.byte_cost = sizeof(AnimationAsset3D) + ownership_cost + converted.clips.capacity() * sizeof(AnimationClip3D);
    for(const auto &clip : converted.clips) {
      converted.byte_cost += string_allocation(clip.name) + clip.tracks.capacity() * sizeof(BoneTrack3D);
      for(const auto &track : clip.tracks) converted.byte_cost += track.keys.capacity() * sizeof(BoneKey3D);
    }
    if(converted.byte_cost > asset_limit) invalid(name, "Converted 3D animation exceeds the supported asset size limit.");
    return converted;
  }
}
