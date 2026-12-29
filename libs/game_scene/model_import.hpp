#pragma once

#include <array>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sdk {
  /// @brief One import message, tied to a source file and line where possible.
  struct ModelImportDiagnostic {
    /// @brief Source or output file the message is about.
    std::filesystem::path file;
    /// @brief 1-based source line; zero identifies a filesystem/descriptor diagnostic.
    size_t line = 0;
    /// @brief Human-readable explanation.
    std::string message;
  };

  /// @brief Outcome of import_model() or reimport_model().
  struct ModelImportResult {
    /// @brief True when every output was published.
    bool success = false;
    /// @brief Project-relative .mesh.json written.
    std::string mesh_path;
    /// @brief Project-relative signed sidecar that records the import for reimport_model().
    std::string provenance_path;
    /// @brief Project-relative materials, textures and editable sources.
    std::vector<std::string> related_files;
    /// @brief Errors on failure, plus warnings such as skipped skins or animation.
    std::vector<ModelImportDiagnostic> diagnostics;
    /// @brief Same as success.
    explicit operator bool() const noexcept { return success; }
  };

  /// @brief Points in an import transaction where ModelImportOptions::checkpoint is called.
  enum class ModelImportCheckpoint {
    /// @brief Every destination parent directory is pinned; nothing is published yet.
    ParentsPinned,
    /// @brief One output file was just published.
    FilePublished
  };
  /// @brief A signed source axis, for ModelImportTransform.
  enum class ModelImportAxis : uint8_t { PositiveX, NegativeX, PositiveY, NegativeY, PositiveZ, NegativeZ };
  /// @brief How an import places the source model in the SDK's right-handed, y-up space.
  /// The default leaves every position and normal unchanged.
  struct ModelImportTransform {
    /// @brief Uniform scale applied to positions after the axis change; finite and greater than zero.
    double scale = 1;
    /// @brief The source axis that becomes +Y (up). Blender's OBJ export without axis conversion uses +Z.
    /// FBX and glTF already arrive Y-up (FBX is converted from the file's own axes), so leave them +Y.
    ModelImportAxis up = ModelImportAxis::PositiveY;
    /// @brief The source axis that becomes +Z, the side a glTF model faces; perpendicular to up.
    /// Blender's front view looks along +Y, so its front faces -Y.
    ModelImportAxis forward = ModelImportAxis::PositiveZ;
  };
  /// @brief Compare two transforms field by field.
  /// @param a One transform.
  /// @param b The other.
  /// @return true when scale and both axes match.
  inline bool operator==(const ModelImportTransform &a, const ModelImportTransform &b) noexcept {
    return a.scale == b.scale && a.up == b.up && a.forward == b.forward;
  }
  /// @brief Settings for import_model() and reimport_model().
  struct ModelImportOptions {
    /// @brief Directory for the per-user signing key and import state.
    /// Empty selects LOCALAPPDATA/32blit-sdk/obj-import on Windows, or
    /// XDG_STATE_HOME/32blit-sdk/obj-import (HOME/.local/state fallback) on POSIX.
    /// The key directory is user-private (Windows ACL / POSIX mode 0700).
    /// An override must be separate from the project, never shipped with it.
    std::filesystem::path trusted_state_directory;
    /// @brief Test hook called with all destination parents pinned, then after each publication.
    /// Exceptions abort and roll back the transaction; callbacks must not move
    /// importer recovery directories. Leave empty for ordinary editor imports.
    std::function<void(ModelImportCheckpoint, std::string_view)> checkpoint;
    /// @brief Scale and axes, recorded in the .import.json sidecar. Empty imports with the default
    /// transform, and reimports with the one the sidecar recorded.
    std::optional<ModelImportTransform> transform;
  };

  /// @brief Lower-case source extensions import_model() accepts.
  inline constexpr std::array<std::string_view, 4> model_import_extensions{{".obj", ".gltf", ".glb", ".fbx"}};

  /// @brief Check whether a file has a model extension import_model() reads.
  /// @param source Any path; only its extension is inspected, case-insensitively.
  /// @return true for .obj, .gltf, .glb and .fbx.
  bool is_model_import_source(const std::filesystem::path &source);

  /// @brief The transform an earlier import recorded, for showing in a reimport dialog.
  /// Reads the sidecar without checking its signature; reimport_model() checks it.
  /// @param project_root Existing project directory.
  /// @param mesh_path Previously imported .mesh.json path.
  /// @return The recorded transform; the default when the sidecar records none, is missing or is unreadable.
  ModelImportTransform recorded_model_import_transform(const std::filesystem::path &project_root, std::string_view mesh_path);

  /// @brief Host-only static model import into native mesh, material and texture files.
  /// The format follows the source extension: Wavefront OBJ/MTL, glTF 2.0 (.gltf/.glb)
  /// or FBX. Skins, morph targets and animation are skipped with a diagnostic each.
  /// No files are replaced on first import. The signed sidecar never records a host path:
  /// a source inside the project is stored project-relative, and one outside it by file
  /// name only, with "original_source_external" set.
  /// @param source_model OBJ, glTF, GLB or FBX file; every dependency must live beside or below it.
  /// @param project_root Existing project directory.
  /// @param mesh_path Project-relative .mesh.json output of at most 63 UTF-8 bytes;
  ///        .obj-import-* components are reserved staging.
  /// @param options Ownership-state location and test checkpoints.
  /// @return Published paths on success; diagnostics either way.
  ModelImportResult import_model(const std::filesystem::path &source_model,
                                 const std::filesystem::path &project_root,
                                 std::string_view mesh_path,
                                 const ModelImportOptions &options = {});

  /// @brief Rebuild outputs authenticated by a per-user HMAC in the sidecar.
  /// Copied projects remain reimportable for that user on the same workstation; foreign,
  /// unsigned or edited sidecars require importing to a new output, never trust
  /// their ownership claims. Losing the external private key has the same rule;
  /// the key is never stored/shipped in a project.
  /// Edited local snapshots take precedence; overrides cannot discard those edits.
  /// Without an override, a source recorded inside the project is read again; an
  /// external one (recorded by name only) is rebuilt from its project snapshot, with a
  /// diagnostic that says so. Pass source_model to pick up edits made outside the project.
  /// Externally changed generated outputs are refused.
  /// @param project_root Existing project directory.
  /// @param mesh_path Previously imported .mesh.json path.
  /// @param source_model Optional replacement source; empty reuses the recorded project source or snapshot.
  /// @param options Ownership-state location and test checkpoints.
  /// @return Published paths on success; diagnostics either way.
  ModelImportResult reimport_model(const std::filesystem::path &project_root,
                                   std::string_view mesh_path,
                                   const std::filesystem::path &source_model = {},
                                   const ModelImportOptions &options = {});
}
