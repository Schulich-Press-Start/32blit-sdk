#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace sdk {
  struct ObjImportDiagnostic {
    std::filesystem::path file;
    size_t line = 0; // Zero identifies a filesystem/descriptor diagnostic.
    std::string message;
  };

  struct ObjImportResult {
    bool success = false;
    std::string mesh_path;
    std::string provenance_path;
    std::vector<std::string> related_files; // Project-relative materials, textures and editable sources.
    std::vector<ObjImportDiagnostic> diagnostics;
    explicit operator bool() const noexcept { return success; }
  };

  enum class ObjImportCheckpoint { ParentsPinned, FilePublished };
  struct ObjImportOptions {
    // Empty selects LOCALAPPDATA/32blit-sdk/obj-import on Windows, or
    // XDG_STATE_HOME/32blit-sdk/obj-import (HOME/.local/state fallback) on POSIX.
    // The key directory is user-private (Windows ACL / POSIX mode 0700).
    // An override must be separate from the project, never shipped with it.
    std::filesystem::path trusted_state_directory;
    // Called with all destination parents pinned, then after each publication.
    // Exceptions abort and roll back the transaction; callbacks must not move
    // importer recovery directories. Leave empty for ordinary editor imports.
    std::function<void(ObjImportCheckpoint, std::string_view)> checkpoint;
  };

  // Host-only static OBJ/MTL import. The mesh path must end in .mesh.json and
  // fit the runtime Path field; .obj-import-* components are reserved staging.
  // No files are replaced on first import.
  ObjImportResult import_obj(const std::filesystem::path &source_obj,
                             const std::filesystem::path &project_root,
                             std::string_view mesh_path,
                             const ObjImportOptions &options = {});

  // Rebuilds outputs authenticated by a per-user HMAC in the sidecar. Copied
  // projects remain reimportable for that user on the same workstation; foreign,
  // unsigned or edited sidecars require importing to a new output, never trust
  // their ownership claims. Losing the external private key has the same rule;
  // the key is never stored/shipped in a project.
  // Edited local snapshots take precedence; overrides cannot discard those edits.
  // Externally changed generated outputs are refused.
  ObjImportResult reimport_obj(const std::filesystem::path &project_root,
                               std::string_view mesh_path,
                               const std::filesystem::path &source_obj = {},
                               const ObjImportOptions &options = {});
}
