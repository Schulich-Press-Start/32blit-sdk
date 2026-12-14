#pragma once

// Internal to BlitModelImport: the format-neutral source mesh every reader
// produces, and the source-file tracker that snapshots dependencies.

#include "model_import.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace sdk::model_import {
  namespace fs = std::filesystem;

  /// @brief A source problem that aborts the import, reported at file:line.
  struct ImportFailure : std::runtime_error {
    fs::path file;
    size_t line;
    ImportFailure(fs::path file, size_t line, std::string message)
      : std::runtime_error(std::move(message)), file(std::move(file)), line(line) {}
  };
  /// @brief Throw an ImportFailure.
  /// @param file Source the problem belongs to.
  /// @param line One-based line, or zero for a whole-file problem.
  /// @param message User-facing explanation and fix.
  [[noreturn]] void fail(const fs::path &file, size_t line, const std::string &message);

  /// @brief Validate a relative dependency/output path written with '/'.
  /// @param text Path text from a source file or caller.
  /// @param file Owner reported on failure.
  /// @param line Owner line reported on failure.
  /// @return Lexically normal relative path; fails on '..', drives, devices or directories.
  fs::path relative_path(std::string_view text, const fs::path &file = {}, size_t line = 0);

  struct Vec {
    double x = 0, y = 0, z = 0;
    Vec operator+(Vec b) const { return {x + b.x, y + b.y, z + b.z}; }
    Vec operator-(Vec b) const { return {x - b.x, y - b.y, z - b.z}; }
    Vec operator*(double s) const { return {x * s, y * s, z * s}; }
  };
  inline double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
  inline Vec cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
  inline double length(Vec v) { return std::sqrt(dot(v, v)); }
  /// @brief Normalise a vector, failing on zero or non-finite input.
  /// @param v Vector to normalise.
  /// @param file Source reported on failure.
  /// @param line Source line reported on failure.
  /// @return Unit-length vector.
  Vec unit(Vec v, const fs::path &file, size_t line);

  using Rgb = std::array<uint8_t, 3>;

  /// @brief Encoded PNG/JPEG bytes copied into the project unchanged.
  struct SourceTexture {
    std::shared_ptr<const std::string> bytes;
    // ".png", ".jpg" or ".jpeg".
    std::string extension;
    // Source file or embedded location, for diagnostics.
    std::string origin;
  };
  /// @brief Opaque diffuse material; the colour multiplies the texture.
  struct SourceMaterial {
    std::array<int, 3> color{{255, 255, 255}};
    // Index into SourceMesh::textures.
    int texture = -1;
    // Diagnostic origin.
    fs::path file;
    size_t line = 0;
  };
  /// @brief A named submesh with one material.
  struct SourceSlot {
    std::string name;
    // Index into SourceMesh::materials; -1 is the default white material.
    int material = -1;
  };
  struct SourceTriangle {
    // Counter-clockwise front face.
    std::array<uint32_t, 3> corners{};
    uint32_t slot = 0;
    // Source line for diagnostics, or zero.
    size_t line = 0;
  };
  /// @brief Format-neutral static mesh every reader produces for the native writer.
  /// positions, normals and uvs are parallel; colors is empty or parallel too.
  struct SourceMesh {
    std::vector<Vec> positions;
    // A zero normal asks the writer for the flat triangle normal.
    std::vector<Vec> normals;
    // x/y in the native top-left texture origin; z unused.
    std::vector<Vec> uvs;
    std::vector<Rgb> colors;
    std::vector<SourceTriangle> triangles;
    std::vector<SourceSlot> slots;
    // All written, in order, even when unused.
    std::vector<SourceMaterial> materials;
    std::vector<SourceTexture> textures;
    std::vector<ModelImportDiagnostic> diagnostics;
  };

  /// @brief Reads the chosen model and its dependencies, keeping every byte for snapshots.
  /// Dependencies must be regular, non-link files beside or below the model.
  class SourceFiles {
  public:
    /// @brief Pin the model file and its directory as the dependency root.
    /// @param model Model file chosen by the user.
    explicit SourceFiles(const fs::path &model);
    /// @brief Canonical model path.
    const fs::path &model() const { return model_; }
    /// @brief Canonical directory every dependency must stay inside.
    const fs::path &root() const { return root_; }
    /// @brief Read a canonical file once; later calls share the bytes.
    /// @param canonical Canonical path inside root().
    /// @return Bytes owned by this tracker.
    const std::shared_ptr<const std::string> &read(const fs::path &canonical);
    /// @brief Resolve and read a relative dependency named in an owner file.
    /// @param owner File naming the dependency.
    /// @param text Relative path using '/'.
    /// @param line Owner line for diagnostics.
    /// @return Canonical dependency path, already read.
    fs::path dependency(const fs::path &owner, std::string_view text, size_t line);
    /// @brief Every file read so far, keyed by canonical path.
    const std::map<fs::path, std::shared_ptr<const std::string>> &files() const { return files_; }
  private:
    fs::path model_, root_;
    std::map<fs::path, std::shared_ptr<const std::string>> files_;
  };

  /// @brief Lower-case extension of a path, including the dot.
  std::string lower_extension(const fs::path &path);

  /// @brief Parse a static OBJ/MTL model.
  SourceMesh read_obj(SourceFiles &files);
  /// @brief Parse a glTF 2.0 JSON or GLB model.
  SourceMesh read_gltf(SourceFiles &files);
  /// @brief Parse a binary or ASCII FBX model.
  SourceMesh read_fbx(SourceFiles &files);
}
