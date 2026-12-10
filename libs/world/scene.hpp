#pragma once

#include "world.hpp"

#include <string_view>
#include <memory>
#include <vector>

namespace sdk {
  constexpr size_t scene_key_size = 64;
  constexpr size_t scene_path_size = 96;
  constexpr uint32_t scene_end = UINT32_MAX;

  /// @brief Budgets for one SceneDocument.
  struct SceneLimits {
    /// Entities plus prefabs, component records, field records, and scene files (root plus includes).
    uint32_t objects = 256, components = 512, fields = 1024, sources = 16;
    /// true reserves every budget at construction, so reading and editing never allocate.
    /// false only caps growth and storage grows on demand, for host authoring with large budgets.
    bool reserve = true;
  };

  struct SceneError {
    char file[scene_path_size] = {};
    uint32_t line = 0;
    char message[96] = {};
  };

  class SceneDocument;

  /// Return text for a project-relative path. The parser consumes it before
  /// returning; every returned view must remain valid until that call ends.
  struct SceneReader {
    void *context = nullptr;
    bool (*read)(void *context, std::string_view path, std::string_view &text) = nullptr;
    /// SceneRuntime calls this after loading: publish staged assets only on success.
    void (*finish)(void *context, bool success) noexcept = nullptr;
    /// Called on a newly read catalogue (including its includes/prefabs), before
    /// replacing any entities. Return false with an error to cancel the load.
    bool (*prepare)(void *context, const SceneDocument &scene, SceneError &error) = nullptr;
    /// Restore stages effective snapshot fields, while retaining the authored catalogue.
    /// If absent, prepare receives the snapshot itself. Runs on same-source restores too.
    bool (*prepare_restore)(void *context, const SceneDocument &snapshot,
                            const SceneDocument &catalogue, SceneError &error) = nullptr;
  };

  struct SceneSource { char path[scene_path_size]; uint32_t parent; };
  struct SceneObject {
    // `group` indexes an interned authoring folder path; the runtime does not assign it behavior.
    // `base` is a prefab key in scenes and a binding key in snapshots.
    char key[scene_key_size], base[scene_key_size], name[string_field_size];
    uint32_t source, line, first_component = scene_end, group = scene_end;
    bool prefab;
  };
  struct SceneComponent { uint16_t type; uint32_t line, first_field = scene_end, next = scene_end; };
  struct SceneField { uint8_t field; char value[scene_key_size + 1]; uint32_t line, next = scene_end; };
  static_assert(sizeof(SceneField::value) >= path_field_size, "scene field text must fit a Path");

  /// Budgets cap reading and editing. With SceneLimits::reserve they are reserved at
  /// construction and reading and editing never allocate.
  class SceneDocument {
  public:
    explicit SceneDocument(SceneLimits limits);
    SceneDocument(const SceneDocument &) = delete;
    SceneDocument &operator=(const SceneDocument &) = delete;
    // Explicit snapshot for host authoring; retains the same borrowed registry.
    void restore_from(const SceneDocument &source);
    /// Cache a validated catalogue using only its actual object/component/field counts.
    std::unique_ptr<SceneDocument> compact_copy() const;
    /// Read-only host history: compact storage, preserving budgets on restore.
    std::unique_ptr<const SceneDocument> snapshot_copy() const;
    size_t memory_size() const;

    std::string_view title() const { return title_; }
    bool snapshot() const { return snapshot_; }
    bool uses_external_metadata() const { return types_ != nullptr; }
    std::string_view snapshot_source() const { return snapshot_source_; }
    const std::vector<SceneSource> &sources() const { return sources_; }
    const std::vector<SceneObject> &objects() const { return objects_; }
    std::string_view entity_group(uint32_t object) const;
    const SceneComponent &component(uint32_t index) const { return components_[index]; }
    const SceneField &field(uint32_t index) const { return fields_[index]; }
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
    // Object indices select entities and prefabs unambiguously, even when keys match.
    bool add_object(std::string_view key, std::string_view base, bool prefab, SceneError &error);
    bool duplicate_entity(uint32_t object, std::string_view key, SceneError &error);
    bool delete_entity(uint32_t object, SceneError &error);
    /// Move a writable entity before insertion gap `to`; `objects().size()` appends it.
    bool move_entity(uint32_t from, uint32_t to, SceneError &error);
    /// Assign or clear the organizational folder path for a writable placed entity.
    bool set_entity_group(uint32_t object, std::string_view group, SceneError &error);
    bool edit_component(uint32_t object, uint16_t type, bool add, SceneError &error);
    bool edit_field(uint32_t object, uint16_t type, uint8_t field, const std::string_view *value, SceneError &error);

  private:
    friend struct SceneParser;
    friend class SceneRuntime;
    friend bool set_scene_field(SceneDocument &, std::string_view, std::string_view, std::string_view,
                                std::string_view, SceneError &);
    friend bool rename_scene_entity(SceneDocument &, std::string_view, std::string_view, SceneError &);
    struct GroupPath { char value[string_field_size]; };
    SceneObject *editable_object(uint32_t index, SceneError &error);
    /// The object's own record of a component, or scene_end.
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

  /// Read a version-1 scene or snapshot. Failure leaves `out` empty.
  bool read_scene(SceneDocument &out, std::string_view text, std::string_view path,
                  SceneReader reader, SceneError &error);
  /// Validate a project-relative path before loading the root through reader.
  bool read_scene_file(SceneDocument &out, std::string_view path, SceneReader reader, SceneError &error);
  /// Read an authored scene using metadata in display order (ids equal array indices).
  /// Keep the metadata alive and unchanged while using the document. Runtime instantiation
  /// requires a document parsed against the actual C++ component registry instead.
  bool read_scene_authoring(SceneDocument &out, std::string_view path, SceneReader reader, SceneError &error,
                            const ComponentInfo *types, uint16_t count);
  /// Write the authored root only (keeps include directives, not included data).
  int write_scene(const SceneDocument &scene, char *buf, int cap);
  /// Edit a root entity or prefab by stable key (includes are read-only).
  bool set_scene_field(SceneDocument &scene, std::string_view key, std::string_view component,
                       std::string_view field, std::string_view value, SceneError &error);
  bool rename_scene_entity(SceneDocument &scene, std::string_view key, std::string_view name, SceneError &error);

  /// Atomically replace entities using the supplied document. `bindings` has
  /// at least one entry per SceneObject; prefab entries receive invalid handles.
  bool instantiate_scene(World &world, const SceneDocument &scene, Entity *bindings, size_t count, SceneError &error);

  /// Runtime snapshots carry a distinct header. They contain registered state,
  /// never includes/prefabs, and remap references instead of saving raw handles.
  int save_world(const World &world, char *buf, int cap);
  bool load_world(World &world, std::string_view text, SceneDocument &scratch,
                  Entity *bindings, size_t count, SceneError &error);

  /// Owns the preallocated loading workspace and the active prefab catalogue.
  /// The bound World must outlive this object.
  class SceneRuntime {
  public:
    SceneRuntime(World &world, SceneLimits limits, SceneReader reader);
    World &world() const { return world_; }
    bool load(std::string_view path, SceneError &error);
    /// Instantiate a previously validated native catalogue without reading its source again.
    /// The usual prepare/finish hooks still run; failure preserves the active world.
    bool load(const SceneDocument &catalogue, SceneError &error);
    Entity spawn(std::string_view prefab, float x, float y, SceneError &error);
    int save(char *buf, int cap) const;
    bool restore(std::string_view text, SceneError &error);
    /// Binding by index in the effective document passed to the last prepare hook.
    /// After restore these are snapshot indices, including runtime-added entities.
    Entity object_binding(size_t index) const noexcept {
      return index < effective_count_ && world_.alive(effective_bindings_[index]) ? effective_bindings_[index] : Entity{};
    }
    size_t object_binding_count() const noexcept { return effective_count_; }
    /// Visit surviving authored placements in document order (including included
    /// entities); spawned entities have no placement. Do not load/restore in fn.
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
