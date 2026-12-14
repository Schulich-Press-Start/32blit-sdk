#pragma once

#include "scene.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace editor {
  /// @brief The entity or prefab being renamed.
  struct SceneRenameTarget {
    /// Project-relative scene that defines it, and its current key.
    std::string source, key;
    /// True for a prefab, false for an entity; the two keep separate namespaces.
    bool prefab = false;
  };

  /// @brief One scene file a rename changes, as whole-file bytes.
  struct SceneRenameFile {
    /// Project-relative path, and the file's bytes before and after the rename.
    std::string path, before, after;
  };

  /// @brief Computes every file change a rename needs, without writing anything.
  ///
  /// Includes are resolved per root catalogue, not by matching text globally, so only references that bind to the
  /// target change. Comments, literal text and unrelated same-named keys are left alone.
  /// @param root Project root.
  /// @param scenes Project-relative saved root scenes; their includes are found recursively.
  /// @param types Component metadata, borrowed only during the call; it decides which fields hold references.
  /// @param count Number of entries in `types`.
  /// @param target What to rename.
  /// @param replacement New key.
  /// @return Changed files; empty when the key is unchanged.
  /// @throws std::runtime_error For an invalid or colliding key, a missing target, an unresolved include, or a shared
  ///   file whose reference binds differently in different catalogues.
  std::vector<SceneRenameFile> prepare_scene_rename(const std::filesystem::path &root,
      const std::vector<std::string> &scenes, const sdk::ComponentInfo *types, uint16_t count,
      const SceneRenameTarget &target, std::string_view replacement);

  /// @brief Checks that applying recorded rename bytes (or their reverse) is still valid with today's saved scenes.
  ///
  /// Undo and Redo use this instead of preparing the opposite rename, which could misread a preserved custom name.
  /// @param root Project root.
  /// @param scenes Project-relative saved root scenes.
  /// @param types Component metadata.
  /// @param count Number of entries in `types`.
  /// @param files A rename from prepare_scene_rename().
  /// @param undo True to check the `before` bytes, false for `after`.
  /// @throws std::runtime_error When another saved scene would break or collide.
  void validate_scene_rename(const std::filesystem::path &root,
      const std::vector<std::string> &scenes, const sdk::ComponentInfo *types, uint16_t count,
      const std::vector<SceneRenameFile> &files, bool undo = false);

  /// @brief Writes a rename to disk as one transaction.
  ///
  /// Every file must still hold the expected bytes before any is replaced. If a later file fails, files already
  /// replaced are restored.
  /// @param root Project root.
  /// @param files A rename from prepare_scene_rename().
  /// @param undo True to write `before` over `after`, false for the reverse.
  /// @throws std::runtime_error When a file changed on disk or cannot be written; user edits are never discarded.
  void publish_scene_rename(const std::filesystem::path &root,
      const std::vector<SceneRenameFile> &files, bool undo = false);
}
