#pragma once

#include "scene.hpp"

namespace sdk {
  /// @brief The live-edit commands the console and the editor's bridge send: set a field, destroy an entity,
  /// add or remove a component, spawn a prefab, or load a scene.
  enum class ActionType : uint8_t { Set, Destroy, AddComponent, RemoveComponent, Spawn, LoadScene };

  /// @brief One parsed console command.
  struct Action {
    /// @brief Which command this is.
    ActionType type = ActionType::Set;
    /// Entity name, prefab key, or project-relative scene path.
    char target[scene_path_size] = {};
    /// Component.Field for set; Component for add/remove; x for spawn.
    char path[48] = {};
    /// Value for set; y for spawn.
    char value[path_field_size] = {};
  };

  /// @brief Outcome of parsing or applying a command.
  struct Result {
    /// @brief true on success.
    bool ok;
    /// @brief Reason for a failure; empty on success.
    char message[64];
    /// @brief Scene file of a scene load error; empty otherwise.
    char file[scene_path_size] = {};
    /// @brief 1-based line in that file; 0 when not tied to a line.
    uint32_t line = 0;
  };

  /// Parse set, destroy, add, remove, spawn or load_scene. No heap or World access.
  /// On failure, err describes the problem and out is unchanged.
  bool parse_console(const char *line, Action &out, Result &err);

  /// Apply a command to the live World. Failures leave it unchanged.
  /// Spawn and load_scene require a SceneRuntime bound to this World.
  Result apply(World &world, const Action &action, SceneRuntime *scenes = nullptr);

  /// Write a canonical command or a C++ statement using the variable `world`.
  /// C++ for spawn/load_scene also references a SceneRuntime variable named `scenes`.
  /// Returns length (excluding NUL), or -1 on invalid input/insufficient space.
  /// A writable buffer is set to an empty string on failure.
  int to_console(const Action &action, char *buf, int cap);
  /// @brief Write an action as a C++ statement using the variable `world` (and `scenes` for spawn and
  /// load_scene), with the same buffer contract as to_console().
  /// @param action The command.
  /// @param buf Output buffer.
  /// @param cap Size of buf in bytes.
  /// @return Length without the terminator, or -1 on invalid input or insufficient space.
  int to_cpp(const Action &action, char *buf, int cap);

  /// Write an entity-body fragment for set/add, quoting values as needed.
  /// For spawn, write an entity using the matching prefab and its key as a candidate
  /// stable key; callers must change that key if it collides in the destination.
  /// Same buffer contract; returns -1 for header-only Name edits, destroy, remove and load_scene.
  int to_scene(const Action &action, char *buf, int cap);
}
