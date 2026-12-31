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
  /// @brief One skeleton bone, as the reader found it, already in the SDK's rig format.
  /// A bone's `rest` is the ten-entry pose the native skeleton stores, relative to its parent bone,
  /// and `bind` is the row-major 3x4 inverse bind matrix that pairs with it. Readers convert the
  /// source's own convention (glTF joint hierarchies and bind matrices) into these two fields.
  struct SourceBone {
    // Reader-side bone name, used for the .skel.json entry and diagnostics.
    std::string name;
    // The bone this one hangs from, always an earlier slot; -1 for a root bone.
    int parent = -1;
    // [x,y,z,rx,ry,rz,rw,sx,sy,sz] relative to the parent bone.
    std::array<double,10> rest{};
    // Row-major 3x4, matching Affine3D; skeleton space into this bone's bound space.
    std::array<double,12> bind{};
  };
  /// @brief One keyframe of a bone track, as a pose relative to the same bone's parent.
  struct SourceKey {
    // Seconds from the start of the clip.
    double time = 0;
    // [x,y,z,rx,ry,rz,rw,sx,sy,sz], the same ten entries as a bone's rest pose.
    std::array<double,10> pose{};
  };
  /// @brief One bone's keyframes inside one clip.
  struct SourceTrack {
    // The bone slot this track poses.
    int bone = -1;
    // Keyframes in increasing time order.
    std::vector<SourceKey> keys;
  };
  /// @brief One named animation, its channels already folded onto skeleton bones.
  struct SourceClip {
    // Clip name an Animator3D can select.
    std::string name;
    // One track per animated bone.
    std::vector<SourceTrack> tracks;
  };
  /// @brief Format-neutral static mesh every reader produces for the native writer.
  /// positions, normals and uvs are parallel; colors and skin are empty or parallel too.
  struct SourceMesh {
    std::vector<Vec> positions;
    // A zero normal asks the writer for the flat triangle normal.
    std::vector<Vec> normals;
    // x/y in the native top-left texture origin; z unused.
    std::vector<Vec> uvs;
    std::vector<Rgb> colors;
    // [bone_a,weight_a,bone_b,weight_b] in 256ths, heaviest first, weights summing to 255. A bone
    // index of 255 means "this vertex is rigid", resolved to the identity bone by the writer.
    std::vector<std::array<uint8_t,4>> skin;
    // Empty unless the source carries a skeleton the runtime can drive.
    std::vector<SourceBone> bones;
    // Clips that skeleton can play; empty with no animation.
    std::vector<SourceClip> clips;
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

  // ModelImportTransform as a signed axis permutation: output axis i reads source component
  // index[i] times sign[i]. No sums, so the default keeps every value, including -0, exactly.
  // Readers and the writer share it, so a skinned model's bones, bind matrices and animation
  // translations land in exactly the space its baked vertex positions do.
  struct Placement {
    // Output axis i reads source component index[i].
    std::array<int,3> index{{0,1,2}};
    // ...times sign[i].
    std::array<double,3> sign{{1,1,1}};
    // Uniform scale applied after the axis change.
    double scale=1;
  };
  inline constexpr std::array<const char *,6> axis_names{{"+x","-x","+y","-y","+z","-z"}};
  /// @brief Axis as a signed unit vector along one source component.
  inline std::array<int,3> axis_vector(ModelImportAxis axis) {
    std::array<int,3> result{};
    result[size_t(axis)/2]=size_t(axis)%2?-1:1;
    return result;
  }
  /// @brief Validate an import transform and turn it into a Placement, failing on bad axes/scale.
  Placement placement(const ModelImportTransform &transform, const fs::path &file);
  /// @brief Component of a vector named by a placement index.
  inline double placement_component(const Vec &v, int index) { return index==0?v.x:index==1?v.y:v.z; }
  /// @brief Apply a placement (axis change and scale) to a position; normals use scale 1.
  inline Vec place(const Vec &v, const Placement &placement, double scale) {
    return {placement.sign[0]*placement_component(v,placement.index[0])*scale,
            placement.sign[1]*placement_component(v,placement.index[1])*scale,
            placement.sign[2]*placement_component(v,placement.index[2])*scale};
  }

  // Import must stay inside the caps ProjectAssets enforces, so a generated .skel.json or
  // .anim3d.json always loads instead of failing later at scene prepare. These mirror the
  // limits convert_skeleton3d()/convert_animation3d() apply, and live here so the reader that
  // fills them and the writer that emits them agree.
  constexpr size_t rig_max_bones=32,rig_max_clips=16,rig_max_tracks=32,rig_max_keys=256;

  /// @brief Row-major 3x4 affine matrix, the same layout the runtime's Affine3D uses.
  using Matrix3x4 = std::array<double,12>;
  /// @brief parent * local for row-major 3x4 affine matrices.
  inline Matrix3x4 matrix_multiply(const Matrix3x4 &parent, const Matrix3x4 &local) {
    Matrix3x4 out{};
    for(size_t row=0;row<3;++row)
      for(size_t column=0;column<4;++column)
        out[row*4+column]=parent[row*4]*local[column]+parent[row*4+1]*local[4+column]+
                          parent[row*4+2]*local[8+column]+(column==3?parent[row*4+3]:0.0);
    return out;
  }
  /// @brief Invert an affine matrix; false when its 3x3 part is flat.
  bool matrix_inverse(const Matrix3x4 &m, Matrix3x4 &out);
  /// @brief Decompose a matrix into [x,y,z,rx,ry,rz,rw,sx,sy,sz]; false for shear, mirroring or non-finite input.
  bool matrix_pose(const Matrix3x4 &m, std::array<double,10> &pose);
  /// @brief Rewrite a source-space matrix in placed space: A*m*A^-1 for the placement A.
  /// The scale cancels out of the 3x3 part and scales only the translation, exactly like place().
  inline Matrix3x4 place_matrix(const Matrix3x4 &m, const Placement &placement) {
    Matrix3x4 out{};
    for(size_t row=0;row<3;++row) {
      const double s=placement.sign[row];
      for(size_t column=0;column<3;++column)
        out[row*4+column]=s*placement.sign[column]*m[size_t(placement.index[row])*4+size_t(placement.index[column])];
      out[row*4+3]=s*placement.scale*m[size_t(placement.index[row])*4+3];
    }
    return out;
  }

  /// @brief Parse a static OBJ/MTL model.
  SourceMesh read_obj(SourceFiles &files);
  /// @brief Parse a glTF 2.0 JSON or GLB model, placing its rig through the import transform.
  SourceMesh read_gltf(SourceFiles &files, const ModelImportTransform &transform);
  /// @brief Parse a binary or ASCII FBX model.
  SourceMesh read_fbx(SourceFiles &files);
}
