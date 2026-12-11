#pragma once

#include "world.hpp"

#include <string_view>
#include <memory>
#include <vector>

namespace sdk {
  /// @brief Size of an object key, base or field value buffer, including the terminator.
  constexpr size_t scene_key_size = 64;
  /// @brief Size of a project-relative scene path buffer, including the terminator.
  constexpr size_t scene_path_size = 96;
  /// @brief "No record": ends component and field lists and marks a missing index.
  constexpr uint32_t scene_end = UINT32_MAX;

  /// @brief Budgets for one SceneDocument.
  struct SceneLimits {
    /// @brief Most entities plus prefabs, component records, field records, and scene files (root plus includes).
    uint32_t objects = 256, components = 512, fields = 1024, sources = 16;
    /// @brief true reserves every budget at construction, so reading and editing never allocate.
    /// false only caps growth and storage grows on demand, for host authoring with large budgets.
    bool reserve = true;
  };

  /// @brief Where and why reading or editing a scene failed. Fixed-size, so reporting never allocates.
  struct SceneError {
    /// @brief Scene file the error is in; empty when it is not tied to a file.
    char file[scene_path_size] = {};
    /// @brief 1-based line in that file; 0 when not tied to a line.
    uint32_t line = 0;
    /// @brief Human-readable reason, truncated to fit.
    char message[96] = {};
  };

  class SceneDocument;

  /// @brief Return text for a project-relative path. The parser consumes it before
  /// returning; every returned view must remain valid until that call ends.
  struct SceneReader {
    /// @brief Passed unchanged to every callback.
    void *context = nullptr;
    /// @brief Set `text` to the file's contents; return false when it cannot be read.
    bool (*read)(void *context, std::string_view path, std::string_view &text) = nullptr;
    /// @brief SceneRuntime calls this after loading: publish staged assets only on success.
    void (*finish)(void *context, bool success) noexcept = nullptr;
    /// @brief Called on a newly read catalogue (including its includes/prefabs), before
    /// replacing any entities. Return false with an error to cancel the load.
    bool (*prepare)(void *context, const SceneDocument &scene, SceneError &error) = nullptr;
    /// @brief Restore stages effective snapshot fields, while retaining the authored catalogue.
    /// If absent, prepare receives the snapshot itself. Runs on same-source restores too.
    bool (*prepare_restore)(void *context, const SceneDocument &snapshot,
                            const SceneDocument &catalogue, SceneError &error) = nullptr;
  };

  /// @brief One scene file read for a document: the root or an include.
  struct SceneSource {
    /// @brief Project-relative path.
    char path[scene_path_size];
    /// @brief Index of the including source; scene_end for the root.
    uint32_t parent;
  };
  /// @brief An entity or prefab record. Components form a linked list through SceneComponent::next.
  struct SceneObject {
    /// @brief Stable key; `base` is a prefab key in scenes and a binding key in snapshots;
    /// `name` is the runtime Name (may be empty).
    char key[scene_key_size], base[scene_key_size], name[string_field_size];
    /// @brief Index into sources(), 1-based line, head of the component list, and an interned
    /// authoring folder path (scene_end for none; the runtime gives it no behaviour).
    uint32_t source, line, first_component = scene_end, group = scene_end;
    /// @brief true for a prefab, false for a placed entity.
    bool prefab;
  };
  /// @brief One component on an object. Fields form a linked list through SceneField::next.
  struct SceneComponent {
    /// @brief Component id in the document's metadata.
    uint16_t type;
    /// @brief 1-based line, head of the field list, next component of the same object.
    uint32_t line, first_field = scene_end, next = scene_end;
  };
  /// @brief One authored field value, kept as text until decoded.
  struct SceneField {
    /// @brief Index into the component's ComponentInfo::fields.
    uint8_t field;
    /// @brief Authored text; long enough for a Path.
    char value[scene_key_size + 1];
    /// @brief 1-based line and the next field of the same component.
    uint32_t line, next = scene_end;
  };
  static_assert(sizeof(SceneField::value) >= path_field_size, "scene field text must fit a Path");
  /** @var SceneLimits::components
      @brief Most component records in one document. */
  /** @var SceneLimits::fields
      @brief Most field records in one document. */
  /** @var SceneLimits::sources
      @brief Most scene files in one document: the root plus its includes. */
  /** @var SceneObject::base
      @brief Prefab key the entity inherits from in a scene, or the binding key in a snapshot; empty for none. */
  /** @var SceneObject::name
      @brief Runtime Name of the entity; empty for prefabs. */
  /** @var SceneObject::line
      @brief 1-based line of the object's header in its source file. */
  /** @var SceneObject::first_component
      @brief Index of the first SceneComponent record, or scene_end for none. */
  /** @var SceneObject::group
      @brief Interned authoring folder path (see SceneDocument::entity_group), or scene_end; no runtime effect. */
  /** @var SceneComponent::first_field
      @brief Index of the first SceneField record, or scene_end for none. */
  /** @var SceneComponent::next
      @brief Index of the object's next component record, or scene_end. */
  /** @var SceneField::next
      @brief Index of the component's next field record, or scene_end. */

  /// @brief An authored scene or snapshot held as records, for reading, editing and writing back.
  /// Budgets cap reading and editing. With SceneLimits::reserve they are reserved at
  /// construction and reading and editing never allocate.
  class SceneDocument {
  public:
    /// @brief Make an empty document.
    /// @param limits Budgets; reserved now when limits.reserve is true.
    explicit SceneDocument(SceneLimits limits);
    SceneDocument(const SceneDocument &) = delete;
    SceneDocument &operator=(const SceneDocument &) = delete;
    /// @brief Replace this document with a copy of another, for host undo history.
    /// Keeps borrowing the same external metadata as `source`.
    /// @param source The document to copy.
    void restore_from(const SceneDocument &source);
    /// @brief Copy a validated catalogue sized to its actual object, component and field counts.
    /// @return The copy; allocates.
    std::unique_ptr<SceneDocument> compact_copy() const;
    /// @brief Read-only host history: compact storage, preserving budgets on restore.
    /// @return The copy; allocates.
    std::unique_ptr<const SceneDocument> snapshot_copy() const;
    /// @brief Heap bytes this document holds, for cache budgets.
    /// @return Bytes of record storage.
    size_t memory_size() const;

    /// @brief The scene's title from its header line.
    /// @return The title; valid until the document changes.
    std::string_view title() const { return title_; }
    /// @brief Test whether this is a runtime snapshot rather than an authored scene.
    /// @return true for a snapshot.
    bool snapshot() const { return snapshot_; }
    /// @brief Test whether the document was read against caller-supplied metadata (read_scene_authoring).
    /// @return true when component ids index external metadata, not the C++ registry.
    bool uses_external_metadata() const { return types_ != nullptr; }
    /// @brief The authored scene a snapshot was saved from.
    /// @return Its path, or empty for authored scenes.
    std::string_view snapshot_source() const { return snapshot_source_; }
    /// @brief Every file read for this document, root first.
    /// @return The sources; indices match SceneObject::source.
    const std::vector<SceneSource> &sources() const { return sources_; }
    /// @brief Entities and prefabs in document order.
    /// @return The objects; invalidated by any edit.
    const std::vector<SceneObject> &objects() const { return objects_; }
    /// @brief The authoring folder of an object.
    /// @param object Object index.
    /// @return The folder path, or empty for none.
    std::string_view entity_group(uint32_t object) const;
    /// @brief A component record.
    /// @param index Record index from first_component or next; must be valid.
    /// @return The record; invalidated by any edit.
    const SceneComponent &component(uint32_t index) const { return components_[index]; }
    /// @brief A field record.
    /// @param index Record index from first_field or next; must be valid.
    /// @return The record; invalidated by any edit.
    const SceneField &field(uint32_t index) const { return fields_[index]; }
    /// @brief Metadata for a component id in this document.
    /// @param id Component id.
    /// @return The type, or nullptr for an unknown id.
    const ComponentInfo *type(uint16_t id) const;
    /// @brief Find a component type in this document's metadata by name.
    /// @param name Component name, such as "Transform2D".
    /// @return Its id in this document, or UINT16_MAX when the metadata has no such type.
    uint16_t type_id(std::string_view name) const;
    /// @brief Find an entity or prefab by key; the two use separate key namespaces.
    /// @param key Scene object key, without '@'.
    /// @param prefab true to search prefabs, false to search entities.
    /// @return The object index, or scene_end.
    uint32_t find_object(std::string_view key, bool prefab) const;
    /// @brief Find the prefab an authored entity inherits from.
    /// @param object An object stored in this document.
    /// @return The base prefab, or nullptr for prefabs, snapshot entities and entities without a base.
    const SceneObject *prefab_of(const SceneObject &object) const;
    /// @brief Report whether an object, or the prefab it inherits from, has a component.
    /// @param object An object stored in this document.
    /// @param type Component id in this document's metadata.
    /// @return true when either one lists the component.
    bool has_component(const SceneObject &object, uint16_t type) const;
    /// @brief Visit an object's own component records in authored order, ignoring its prefab.
    /// @param object An object stored in this document.
    /// @param fn Called as fn(const SceneComponent &).
    template<class F> void for_each_component(const SceneObject &object, F &&fn) const;
    /// @brief Visit one component record's own fields in authored order.
    /// @param component A component record of this document.
    /// @param fn Called as fn(const SceneField &).
    template<class F> void for_each_field(const SceneComponent &component, F &&fn) const;
    /// @brief Visit the effective fields of one component: the prefab's fields, then the object's overrides.
    /// A later visit of a field replaces an earlier one, so assigning in fn leaves the effective value.
    /// @param object An object stored in this document.
    /// @param type Component id in this document's metadata.
    /// @param fn Called as fn(const SceneObject &owner, const SceneField &field), where owner is
    ///   the prefab or object that wrote the field.
    template<class F> void for_each_field(const SceneObject &object, uint16_t type, F &&fn) const;
    /// @brief Decode the effective value of a registered component into its C++ struct.
    /// Fields are matched by name, so documents read with external metadata decode too.
    /// Entity fields are skipped; resolve them with find_object.
    /// @param object An object stored in this document.
    /// @param out Receives each field the prefab or object sets; other members keep their values.
    /// @param present Set to true when the object or its prefab has the component; otherwise unchanged.
    /// @param error Receives the file and line of the first field that does not decode.
    /// @return false when T is not registered or a field does not decode.
    template<class T> bool decode(const SceneObject &object, T &out, bool &present, SceneError &error) const {
      return decode(object, component_info<T>(), &out, present, error);
    }
    // The edits below take object indices, which select entities and prefabs unambiguously
    // even when keys match. Each fails without changing the document; only root-file objects are writable.

    /// @brief Append an entity or prefab to the root file.
    /// @param key Unique key in its namespace (entities and prefabs are separate).
    /// @param base Prefab key to inherit from, or empty.
    /// @param prefab true to add a prefab.
    /// @param error Receives the reason on failure.
    /// @return false for a duplicate or invalid key, unknown base or exhausted budget.
    bool add_object(std::string_view key, std::string_view base, bool prefab, SceneError &error);
    /// @brief Copy an entity, with its components and fields, under a new key.
    /// @param object Index of the entity to copy.
    /// @param key Unique key for the copy.
    /// @param error Receives the reason on failure.
    /// @return false for a prefab, read-only object, duplicate key or exhausted budget.
    bool duplicate_entity(uint32_t object, std::string_view key, SceneError &error);
    /// @brief Delete an entity. Fails while another object refers to it.
    /// @param object Index of the entity.
    /// @param error Receives the reason on failure.
    /// @return false for a prefab, read-only or referenced entity.
    bool delete_entity(uint32_t object, SceneError &error);
    /// @brief Move a writable entity before insertion gap `to`; `objects().size()` appends it.
    /// @param from Index of the entity.
    /// @param to Insertion gap, 0 to objects().size().
    /// @param error Receives the reason on failure.
    /// @return false for an invalid index or read-only entity.
    bool move_entity(uint32_t from, uint32_t to, SceneError &error);
    /// @brief Assign or clear the organizational folder path for a writable placed entity.
    /// @param object Index of the entity.
    /// @param group Folder path, or empty to clear it.
    /// @param error Receives the reason on failure.
    /// @return false for a prefab, read-only entity or invalid path.
    bool set_entity_group(uint32_t object, std::string_view group, SceneError &error);
    /// @brief Add or remove a component record on an object.
    /// @param object Object index.
    /// @param type Component id in this document's metadata.
    /// @param add true to add an empty record, false to remove the record and its fields.
    /// @param error Receives the reason on failure.
    /// @return false for a read-only object, unknown type, duplicate add or missing remove.
    bool edit_component(uint32_t object, uint16_t type, bool add, SceneError &error);
    /// @brief Set or clear one authored field, adding the component record when needed.
    /// @param object Object index.
    /// @param type Component id in this document's metadata.
    /// @param field Index into the type's fields.
    /// @param value New text, or null to clear the override (the prefab or default value then applies).
    /// @param error Receives the reason on failure.
    /// @return false for a read-only object, invalid field, unparsable value or exhausted budget.
    bool edit_field(uint32_t object, uint16_t type, uint8_t field, const std::string_view *value, SceneError &error);

  private:
    friend struct SceneParser;
    friend class SceneRuntime;
    friend bool set_scene_field(SceneDocument &, std::string_view, std::string_view, std::string_view,
                                std::string_view, SceneError &);
    friend bool rename_scene_entity(SceneDocument &, std::string_view, std::string_view, SceneError &);
    struct GroupPath { char value[string_field_size]; };
    SceneObject *editable_object(uint32_t index, SceneError &error);
    /// @brief The object's own record of a component, or scene_end.
    uint32_t own_component(const SceneObject &object, uint16_t type) const;
    bool decode(const SceneObject &object, const ComponentInfo *native, void *out, bool &present,
                SceneError &error) const;
    uint32_t group_path(std::string_view path);
    void erase_unused_group_path(uint32_t group);
    void erase_field(uint32_t &link);
    void clear();
    void swap(SceneDocument &other) noexcept;
    SceneLimits limits_;
    char title_[scene_key_size] = {};
    char snapshot_source_[scene_path_size] = {};
    bool snapshot_ = false;
    const ComponentInfo *types_ = nullptr;
    uint16_t type_count_ = 0;
    std::vector<SceneSource> sources_;
    std::vector<SceneObject> objects_;
    std::vector<GroupPath> group_paths_;
    std::vector<SceneComponent> components_;
    std::vector<SceneField> fields_;
  };

  template<class F> void SceneDocument::for_each_component(const SceneObject &object, F &&fn) const {
    for(auto index = object.first_component; index != scene_end; index = components_[index].next)
      fn(components_[index]);
  }

  template<class F> void SceneDocument::for_each_field(const SceneComponent &component, F &&fn) const {
    for(auto index = component.first_field; index != scene_end; index = fields_[index].next)
      fn(fields_[index]);
  }

  template<class F> void SceneDocument::for_each_field(const SceneObject &object, uint16_t type, F &&fn) const {
    const SceneObject *owners[] = {prefab_of(object), &object};
    for(const auto *owner : owners) {
      if(!owner) continue;
      const uint32_t component = own_component(*owner, type);
      if(component == scene_end) continue;
      for(auto index = components_[component].first_field; index != scene_end; index = fields_[index].next)
        fn(*owner, fields_[index]);
    }
  }

  /// @brief Read a version-1 scene or snapshot. Failure leaves `out` empty.
  /// @param out Receives the document.
  /// @param text The root file's text.
  /// @param path Its project-relative path, for errors and relative includes.
  /// @param reader Supplies included files.
  /// @param error Receives the reason on failure.
  /// @return true on success.
  bool read_scene(SceneDocument &out, std::string_view text, std::string_view path,
                  SceneReader reader, SceneError &error);
  /// @brief Validate a project-relative path, then read the root through reader.
  /// @param out Receives the document; empty on failure.
  /// @param path Project-relative path of the root.
  /// @param reader Supplies the root and included files.
  /// @param error Receives the reason on failure.
  /// @return true on success.
  bool read_scene_file(SceneDocument &out, std::string_view path, SceneReader reader, SceneError &error);
  /// @brief Read an authored scene using metadata in display order (ids equal array indices).
  /// Keep the metadata alive and unchanged while using the document. Runtime instantiation
  /// requires a document parsed against the actual C++ component registry instead.
  /// @param out Receives the document; empty on failure.
  /// @param path Project-relative path of the root.
  /// @param reader Supplies the root and included files.
  /// @param error Receives the reason on failure.
  /// @param types Component metadata, indexed by id.
  /// @param count Number of entries in types.
  /// @return true on success.
  bool read_scene_authoring(SceneDocument &out, std::string_view path, SceneReader reader, SceneError &error,
                            const ComponentInfo *types, uint16_t count);
  /// @brief Write the authored root only (keeps include directives, not included data).
  /// @param scene The document.
  /// @param buf Output buffer; not terminated.
  /// @param cap Size of buf in bytes.
  /// @return Bytes written, or a negative value when buf is too small.
  int write_scene(const SceneDocument &scene, char *buf, int cap);
  /// @brief Edit a root entity or prefab field by stable key (includes are read-only).
  /// @param scene The document.
  /// @param key Entity key, or a prefab key when no entity has it.
  /// @param component Component type name.
  /// @param field Field name.
  /// @param value New text.
  /// @param error Receives the reason on failure.
  /// @return false, leaving the document unchanged, when any part does not resolve or parse.
  bool set_scene_field(SceneDocument &scene, std::string_view key, std::string_view component,
                       std::string_view field, std::string_view value, SceneError &error);
  /// @brief Change an entity's key and update every reference to it.
  /// @param scene The document.
  /// @param key Current key.
  /// @param name New unique key.
  /// @param error Receives the reason on failure.
  /// @return false, leaving the document unchanged, for an unknown, read-only or duplicate key.
  bool rename_scene_entity(SceneDocument &scene, std::string_view key, std::string_view name, SceneError &error);

  /// @brief Atomically replace entities using the supplied document. `bindings` has
  /// at least one entry per SceneObject; prefab entries receive invalid handles.
  /// @param world The world to fill; on failure its entities are unchanged.
  /// @param scene A document read against the C++ registry.
  /// @param bindings Receives the entity created for each object.
  /// @param count Entries in bindings.
  /// @param error Receives the reason on failure.
  /// @return true on success.
  bool instantiate_scene(World &world, const SceneDocument &scene, Entity *bindings, size_t count, SceneError &error);

  /// @brief Save every registered component of every entity as a runtime snapshot.
  /// Snapshots carry a distinct header. They contain registered state,
  /// never includes/prefabs, and remap references instead of saving raw handles.
  /// @param world The world to save.
  /// @param buf Output buffer; not terminated.
  /// @param cap Size of buf in bytes.
  /// @return Bytes written, or a negative value when buf is too small.
  int save_world(const World &world, char *buf, int cap);
  /// @brief Replace the world's entities with a snapshot from save_world.
  /// @param world The world to fill; on failure its entities are unchanged.
  /// @param text Snapshot text.
  /// @param scratch Workspace document; its budgets cap the snapshot.
  /// @param bindings Receives the entity created for each snapshot object.
  /// @param count Entries in bindings.
  /// @param error Receives the reason on failure.
  /// @return true on success.
  bool load_world(World &world, std::string_view text, SceneDocument &scratch,
                  Entity *bindings, size_t count, SceneError &error);

  /// @brief Owns the preallocated loading workspace and the active prefab catalogue.
  /// The bound World must outlive this object.
  class SceneRuntime {
  public:
    /// @brief Reserve the workspace for scenes up to `limits`.
    /// @param world The world scenes load into.
    /// @param limits Budgets for each document.
    /// @param reader Supplies files and the load hooks.
    SceneRuntime(World &world, SceneLimits limits, SceneReader reader);
    /// @brief The bound world.
    /// @return The world given at construction.
    World &world() const { return world_; }
    /// @brief Read a scene and replace the world's entities with it.
    /// @param path Project-relative scene path.
    /// @param error Receives the reason on failure.
    /// @return false, leaving the world and active catalogue unchanged, on any failure.
    bool load(std::string_view path, SceneError &error);
    /// @brief Instantiate a previously validated native catalogue without reading its source again.
    /// The usual prepare/finish hooks still run; failure preserves the active world.
    /// @param catalogue A document read against the C++ registry.
    /// @param error Receives the reason on failure.
    /// @return true on success.
    bool load(const SceneDocument &catalogue, SceneError &error);
    /// @brief Create an entity from a prefab in the active catalogue.
    /// @param prefab Prefab key.
    /// @param x World x of the entity's Transform2D, which is always added; must be finite.
    /// @param y World y of the entity's Transform2D; must be finite.
    /// @param error Receives the reason on failure.
    /// @return The entity, or an invalid handle for an unknown prefab, full pool or dead reference.
    Entity spawn(std::string_view prefab, float x, float y, SceneError &error);
    /// @brief Save the world as a snapshot that remembers the active scene.
    /// @param buf Output buffer; not terminated.
    /// @param cap Size of buf in bytes.
    /// @return Bytes written, or a negative value when buf is too small.
    int save(char *buf, int cap) const;
    /// @brief Restore a snapshot from save(), reloading its scene's catalogue when it differs.
    /// @param text Snapshot text.
    /// @param error Receives the reason on failure.
    /// @return false, leaving the world unchanged, on any failure.
    bool restore(std::string_view text, SceneError &error);
    /// @brief Binding by index in the effective document passed to the last prepare hook.
    /// After restore these are snapshot indices, including runtime-added entities.
    /// @param index Object index.
    /// @return The live entity, or an invalid handle when out of range or destroyed.
    Entity object_binding(size_t index) const noexcept {
      return index < effective_count_ && world_.alive(effective_bindings_[index]) ? effective_bindings_[index] : Entity{};
    }
    /// @brief Number of indices object_binding accepts.
    /// @return Objects in the effective document.
    size_t object_binding_count() const noexcept { return effective_count_; }
    /// @brief Visit surviving authored placements in document order (including included
    /// entities); spawned entities have no placement. Do not load/restore in fn.
    /// @param fn Called as fn(Entity).
    template<class F> void each_placement(F &&fn) const {
      for(size_t i = 0; i < active_.objects().size(); ++i)
        if(world_.alive(bindings_[i])) fn(bindings_[i]);
    }

  private:
    World &world_;
    SceneReader reader_;
    SceneDocument active_, staging_, snapshot_;
    std::vector<Entity> bindings_, staging_bindings_;
    std::vector<Entity> effective_bindings_;
    size_t effective_count_ = 0;
    mutable std::vector<const char *> snapshot_keys_;
  };
}
