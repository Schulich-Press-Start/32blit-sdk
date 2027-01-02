#pragma once

#include "canvas_view.hpp"
#include "collision_box_2d.hpp"
#include "edit_history.hpp"
#include "safety_copy.hpp"
#include "scene.hpp"
#include "scene_metadata.hpp"
#include "sprite_clips.hpp"
#include "tile_preview.hpp"
#include "vfx_playback.hpp"
#include "tile_tools.hpp"
#include "split_pane.hpp"
#include "../libs/world/grid_route.hpp"
#ifndef __EMSCRIPTEN__
#include "entity_placement_3d.hpp"
#include "scene_rename.hpp"
#endif
#include <array>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <tuple>
#include <vector>

#ifndef __EMSCRIPTEN__
namespace sdk { struct Affine3D; struct Collider3D; }
#endif

#ifndef __EMSCRIPTEN__
namespace editor { struct PrefabScene; class CollisionTools3D; class PreviewScene3D; struct CollisionSubject3D; namespace view3d { struct Frame; } }
namespace sdk { class ProjectAssets; }
#endif

namespace editor {
  class Documents;
  class Project;
  class ThreeDPreviewContext;
  struct ShapeChoice3D;
  /// @brief Combo box for a field with named choices.
  ///
  /// Keeps wire values numeric and draws labels literally, including "##" and "###".
  /// @param field Field whose choices are listed.
  /// @param value The field's current value text.
  /// @param label ImGui label of the combo.
  /// @return The chosen numeric value on the frame the user picks one.
  std::optional<uint32_t> pick_field_choice(const sdk::FieldInfo &field, const char *value, const char *label = "##choice");

  struct MapDocument;
  /// @brief The native maps open in any scene view, shared so two views of one map edit the same document.
  class MapDocuments {
  public:
    /// @param root Project root.
    explicit MapDocuments(const std::filesystem::path &root) : root_(root) {}
    /// @brief Ends paint strokes whose button was released or whose view stopped drawing, and frees textures
    /// retired last frame. Call once per frame after drawing.
    void finish_frame();

  private:
    friend class ScenePreview;
    void retire_image(PreviewImage image);
    std::filesystem::path root_;
    std::map<std::filesystem::path, std::shared_ptr<MapDocument>> documents_;
    std::vector<PreviewImage> retired_images_;
  };

  /// @brief One scene viewport tab: a .scene document (2D or 3D) and the native map it shows, or a map on its own.
  ///
  /// The scene and the map are separate documents with separate dirty state, Undo and Save; the `map` flag selects
  /// which one a call targets.
  class ScenePreview {
  public:
    /// @param path Project-relative .scene or .map path.
    /// @param renderer Renderer for textures.
    /// @param maps Shared map documents; must outlive this view.
    /// @param three_d_context 3D renderer; null in builds without 3D.
    ScenePreview(std::string path, SDL_Renderer *renderer, MapDocuments &maps, ThreeDPreviewContext *three_d_context = nullptr);
    ~ScenePreview();
    /// @brief The tab's file.
    /// @return Project-relative path.
    const std::string &path() const { return path_; }
    /// @brief Reports whether the tab shows a map without a scene.
    /// @return True for a .map tab.
    bool map_only() const { return map_only_; }
    /// @brief Reports whether the scene is a 3D scene.
    /// @return True when the 3D viewport and inspector are used.
    bool three_d() const { return !map_only_ && three_d_; }
    /// @brief Reports whether the view uses a file, so the file is not deleted under it.
    /// @param file Absolute path.
    /// @return True for a scene source, the map's tileset or a tileset image.
    bool depends_on(const std::filesystem::path &file) const;
    /// @brief The map's tileset descriptor.
    /// @return Project-relative path; empty when the map has none.
    const std::string &tileset_path() const;
    /// @brief Changes whenever the map's content or loaded file changes, for composite caching.
    /// @return An opaque revision value.
    uint64_t map_revision() const;
    /// @brief Applies the map tool keys pressed this frame: B Pencil, R Rectangle, G Fill, E eraser brush.
    ///
    /// Does nothing unless the map is in paint mode, and never while text is being typed or Ctrl is held.
    /// The editor calls it once the viewport or the Tilesets panel is hovered or was the last of them to take focus.
    void tool_shortcuts();
    /// @brief Selects a single map tile as the paint brush; unknown tiles are ignored.
    /// @param tile Map tile reference.
    void select_brush(int64_t tile);
    /// @brief Selects a stamp of map tile references as the paint brush; stamps with unknown tiles are ignored.
    /// @param stamp Tiles in map references.
    void select_stamp(const TileStamp &stamp);
    /// @brief First map reference of the map's tileset, for converting tileset-local tiles.
    /// @return The first reference; 1 when the tileset is not found.
    blit::TileRef tileset_first_ref() const;
    /// @brief select_stamp() for tiles numbered locally in the map's tileset.
    /// @param stamp Tiles in tileset-local references.
    void select_tileset_stamp(const TileStamp &stamp);
    /// @brief Selects or refreshes a terrain brush given in tileset-local references.
    /// @param set Terrain set.
    /// @param color Terrain colour to paint.
    /// @param refresh True to only update an active brush of the same set (see refresh_terrain_brush()).
    void select_tileset_terrain(const sdk::TerrainSet &set,uint8_t color,bool refresh=false);
    /// @brief Selects a terrain brush in map references.
    /// @param set Terrain set.
    /// @param color Terrain colour to paint; out-of-range colours are ignored.
    void select_terrain_brush(const sdk::TerrainSet &set, uint8_t color);
    /// @brief Keeps painting with edited, unsaved tags: replaces the active terrain brush of the same name.
    /// @param set Edited terrain set, in map references.
    void refresh_terrain_brush(const sdk::TerrainSet &set);
    /// @brief The single tile brush.
    /// @return Map tile reference, or -1 for a stamp, terrain or no map.
    int64_t selected_brush() const;
    /// @brief Reports whether another tab shows the same map document.
    /// @param other Another view.
    /// @return True when both edit one map.
    bool other_map_view(const ScenePreview &other) const { return this != &other && map_ == other.map_; }
    /// @brief Reports whether the scene or the map has unsaved edits.
    /// @return True when either needs saving.
    bool dirty() const { return dirty(false) || dirty(true); }
    /// @brief Reports whether the 2D view is in map paint mode.
    /// @return True while map tools, not scene selection, receive clicks.
    bool paint_mode() const;
    /// @brief Reports unsaved edits in one document.
    /// @param map True for the map (tiles or sidecar), false for the scene (including pending inspector drafts).
    /// @return True when that document needs saving.
    bool dirty(bool map) const;
    /// @brief Reports unsaved tile edits.
    /// @return True when the .map file needs saving.
    bool native_map_dirty() const;
    /// @brief Reports unsaved solidity overrides.
    /// @return True when the map sidecar needs saving.
    bool map_sidecar_dirty() const;
    /// @brief Takes, once, a request from the inspector to show and focus the viewport.
    /// @return True after Reveal viewport or Frame in viewport.
    bool take_reveal_request() {return std::exchange(reveal_requested_,false);}
#ifndef __EMSCRIPTEN__
    /// @brief Takes, once, a request from Scene tools to bake the scene's light.
    /// @return True after Bake light.
    bool take_bake_request() { return std::exchange(bake_requested_, false); }
    /// @brief The scene as edited, including unsaved changes.
    /// @return The document; valid until the next edit.
    const sdk::SceneDocument &document() const { return scene_; }
    /// @brief Names the components that stop a 3D scene from loading because something they need is missing.
    /// @return Text such as "Unfinished: bot (Animator3D).", or empty when the scene loads or fails for another reason.
    std::string unfinished();
    /// @brief Counts inspector fields with typed but unapplied values.
    /// @return Number of pending drafts.
    size_t pending_drafts() const;
    /// @brief Applies every pending inspector draft as one Undo step.
    /// @return False when a draft is invalid; drafts are then kept.
    bool apply_drafts();
    /// @brief Drops every pending inspector draft.
    void discard_drafts();
#else
    size_t pending_drafts() const { return pending_fields(); }
    bool apply_drafts() { return apply_fields(); }
    void discard_drafts() { inline_fields_.clear(); }
#endif
    /// @brief Selects the entity whose rejected edit or unfinished component stopped a save; keeps the selection when none did.
    void select_problem();
    /// @brief The last load or save problem of one document.
    /// @param map True for the map, false for the scene.
    /// @return A message, or an empty string.
    const std::string &save_problem(bool map) const;
    /// @brief Reports whether one document can undo or redo.
    /// @param map True for the map, false for the scene.
    /// @param redo True to ask about Redo.
    /// @return True when history() would change something.
    bool can_history(bool map, bool redo) const;
    /// @brief Undoes or redoes one step in one document.
    /// @param map True for the map, false for the scene.
    /// @param redo True for Redo.
    void history(bool map, bool redo) { if(map) map_history(redo); else undo_or_redo(redo); }
    /// @brief Loads the scene if it is not loaded yet, before playback or drawing.
    /// @param project Open project.
    void prepare_scene(const Project &project);
    /// @brief Loads the map if it is not loaded yet. Shared with native playback and the browser authoring path.
    /// @param project Open project.
    void prepare_map(const Project &project);
    /// @brief Drops unsaved map edits and reloads the map from disk, keeping the paint settings.
    /// @param project Open project.
    void discard_map(const Project &project);
    /// @brief Saves one document if it is dirty. Errors are reported by save_problem().
    /// @param project Open project.
    /// @param map True for the map and its sidecar, false for the scene.
    void save_file(const Project &project, bool map);
    /// @brief The file one document saves to.
    /// @param map True for the map, false for the scene.
    /// @return Project-relative path.
    std::string file_path(bool map) const;
    /// @brief Reloads one document from disk, dropping its unsaved edits.
    /// @param project Open project.
    /// @param map True for the map, false for the scene.
    void revert_file(const Project &project, bool map);
#ifndef __EMSCRIPTEN__
    /// @brief Lists one document for the safety copies when it has unsaved edits.
    /// @param map True for the map and its sidecar, false for the scene.
    /// @param files Receives the document.
    void unsaved_file(bool map, std::vector<UnsavedFile> &files) const;
    /// @brief Replaces the scene with a safety copy, as one Undo step.
    /// @param project Open project.
    /// @param bytes The copied .scene text.
    /// @throws std::runtime_error When this scene is not loaded or the copy does not load; the scene is then unchanged.
    void restore_scene(const Project &project, const std::string &bytes);
    /// @brief Replaces the map, its solidity overrides or both with a safety copy, as one Undo step.
    /// @param project Open project.
    /// @param content The copied files.
    /// @throws std::exception When the map is not loaded or the copy is not readable; the map is then unchanged.
    void restore_map(const Project &project, const SafetyContent &content);
#endif
    /// @brief Draws the viewport: the 2D canvas or 3D view, its toolbar and the map paint tools.
    /// @param project Open project.
    /// @param frame_key Key that frames the selection.
    /// @param pan_key Key that pans while held.
    /// @param documents Lists project assets and opens the import dialogs.
    void draw_viewport(const Project &project, ImGuiKey frame_key, ImGuiKey pan_key, Documents &documents);
    /// @brief Draws the Entities or Prefabs panel: the object list and the inspector.
    /// @param project Open project.
    /// @param prefabs True for prefabs, false for entities.
    /// @param documents Opens referenced files and lists project assets.
    void draw_objects(const Project &project, bool prefabs, Documents &documents);
    /// @brief Draws the Layers panel for the map.
    /// @param project Open project.
    void draw_layers(const Project &project);
    /// @brief Reloads the map on next use, after its files changed on disk; ends any paint stroke.
    void invalidate_maps();
#ifndef __EMSCRIPTEN__
    /// @brief A prepared scene state for a project rename, swapped in and out by Undo and Redo.
    struct RenameState;
    /// @brief Takes, once, a rename the inspector asked for.
    /// @return The entity or prefab to rename, or nothing.
    std::optional<SceneRenameTarget> take_rename_request() { return std::exchange(rename_request_, std::nullopt); }
    /// @brief prepare_scene_rename() with this scene's component metadata.
    /// @param project Open project.
    /// @param scenes Project-relative saved root scenes.
    /// @param target What to rename.
    /// @param replacement New key.
    /// @return Changed files.
    /// @throws std::runtime_error When the scene or registry is not loaded, or as prepare_scene_rename().
    std::vector<SceneRenameFile> prepare_key_rename(const Project &project, const std::vector<std::string> &scenes,
                                                  const SceneRenameTarget &target, std::string_view replacement) const;
    /// @brief validate_scene_rename() with this scene's component metadata.
    /// @param project Open project.
    /// @param scenes Project-relative saved root scenes.
    /// @param files A recorded rename.
    /// @param undo True to check undoing it.
    /// @throws std::runtime_error When the scene or registry is not loaded, or as validate_scene_rename().
    void validate_key_rename(const Project &project, const std::vector<std::string> &scenes,
                             const std::vector<SceneRenameFile> &files, bool undo) const;
    /// @brief Checks that the scene is saved and every source still matches disk, before a rename.
    /// @param project Open project.
    /// @throws std::runtime_error When the scene is dirty, failed to load, or a source changed on disk.
    void check_saved_sources(const Project &project) const;
    /// @brief Builds the scene state this view will show after a rename, without changing the view.
    /// @param project Open project.
    /// @param files The rename.
    /// @param target What is renamed.
    /// @param replacement New key.
    /// @param undo True when building the state for undoing the rename.
    /// @return State for swap_rename_state().
    /// @throws std::runtime_error As check_saved_sources(), or when the renamed scene does not load.
    std::shared_ptr<RenameState> prepare_rename_state(const Project &project, const std::vector<SceneRenameFile> &files,
                                                    const SceneRenameTarget &target, std::string_view replacement, bool undo = false);
    /// @brief Snapshots the current document into the state, so the swap can be reversed.
    /// @param state State from prepare_rename_state().
    void prepare_rename_exchange(RenameState &state) const;
    /// @brief Exchanges the view's document, history, selection and sources with the state.
    /// @param state State prepared by prepare_rename_state() and prepare_rename_exchange().
    void swap_rename_state(RenameState &state);
    /// @brief Identifies the scene's state relative to renames, so rename history can tell whether it changed since.
    /// @return The rename epoch and the scene revision.
    std::pair<uint64_t, uint64_t> rename_boundary() const { return {rename_epoch_, revision_}; }
#endif

  private:
    friend struct EditorTestAccess;
    void reload(const Project &project);
#ifndef __EMSCRIPTEN__
    // The typed inspector values that were not accepted, as "entity: Component field = text" lines.
    std::string unapplied_edits() const;
#endif
    size_t pending_fields() const;
    bool apply_fields();
    bool edit_scene_field(uint32_t object,uint16_t component,uint8_t field,const std::string_view *value);
    struct InlineField {
      std::string key, value, original, error;
      bool pending() const { return value!=original || !error.empty(); }
    };
    struct DeferredFieldEdit {
      uint32_t object;
      uint16_t component;
      uint8_t field;
      std::string value;
      bool reset;
      float scroll_y;
    };
    std::optional<DeferredFieldEdit> deferred_field_edit_;
    std::map<std::tuple<uint32_t,uint16_t,uint8_t>,InlineField> inline_fields_;
    void save(const Project &project);
    /// @brief The short-lived "Scene saved." confirmation, or empty once it has expired or the scene changed again.
    std::string_view saved_notice() const;
    bool ready(const Project &project);
    void refresh_layers(const Project &project);
    void draw_add_object(const Project &project, Documents &documents, bool prefab);
    bool draw_add_asset(const Project &project, Documents &documents);
    bool draw_add_component(const std::filesystem::path &root, Documents &documents, uint32_t index,
                            const sdk::ComponentInfo *chosen);
    void draw_object(const std::filesystem::path &root, Documents &documents, uint32_t index);
    bool draw_component_need(uint32_t index, const char *component);
    using ObjectComponents = std::array<const sdk::SceneComponent *, sdk::max_components>;
    const sdk::ComponentInfo *pick_new_component(const ObjectComponents &inherited, const ObjectComponents &authored);
#ifndef __EMSCRIPTEN__
    void draw_rename(uint32_t index);
#endif
    const sdk::SceneObject *prefab_for(const sdk::SceneObject &object) const;
    void draw_canvas(const std::filesystem::path &root, bool frame_selection, bool frame_screen, ImGuiKey frame_key, ImGuiKey pan_key);
    void draw_three_d(const Project &project, ImGuiKey frame_key, ImGuiKey pan_key, Documents &documents);
    void make_effect_file(const std::filesystem::path &root, Documents &documents, uint32_t index);
    bool draw_three_d_inspector(const std::filesystem::path &root, uint32_t index, uint16_t component = UINT16_MAX);
    bool component_pending(uint32_t index, std::string_view component) const;
    bool commit_three_d(uint32_t index, std::string_view component,
                        const std::vector<std::pair<std::string, std::string>> &values);
    bool write_three_d_fields(uint32_t object,std::string_view component,
                              const std::vector<std::pair<std::string,std::string>> &values,sdk::SceneError &error);
    bool reset_three_d(uint32_t object,uint16_t component,uint8_t field);
    bool validate_three_d_edit(uint32_t object,std::string_view component,sdk::SceneError &error);
#ifndef __EMSCRIPTEN__
    bool refresh_three_d();
    bool accept_three_d_edit(uint32_t object,std::string_view component,bool was_ready,bool &prepared,sdk::SceneError &error);
    void adopt_prepared_three_d();
    // The names in a list of a .anim3d.json ("clips") or .skel.json ("bones") file.
    std::vector<std::string> rig_names(std::string_view path, const char *list) const;
    // Lights up a bone of the selected character in the 3D view for one frame.
    void point_at_bone(uint32_t object,std::string_view name);
    bool prepared_world_transform(uint32_t object,sdk::Affine3D &output);
    bool reparent_entity(uint32_t object,uint32_t parent,bool reset_parent=false);
#endif
#ifndef __EMSCRIPTEN__
    void place_three_d(const Project &project, Placement3D kind, std::string_view asset = {}, const sdk::Collider3D *collider = nullptr);
    void add_shape(const Project &project, const ShapeChoice3D &choice, bool collider);
#endif
    const sdk::TilesetDescriptor::Assignments *shown_tile_property() const;
    bool show_solid_overlay() const;
    bool can_validate_route() const;
    void refresh_route();
    void refresh_markers();
    void move_marker(uint32_t object, double x, double y);
    // The object's BoxCollider2D as the game reads it; empty when it has none or the box is off.
    std::optional<sdk::BoxCollider2D> box_collider(uint32_t object) const;
    void draw_box_collider(ImDrawList &draw, uint32_t object, double x, double y, const CanvasProjection &project, float stroke,
                           bool selected) const;
    // The collision controls under a component's header. Returns true after an edit, which invalidates the
    // inspector's scene references.
    bool draw_collision_tools(const std::filesystem::path &root, uint32_t object, const sdk::ComponentInfo &type);
    // Says what the game ignores or replaces in a collision component.
    void draw_collision_notes(uint32_t object, std::string_view component) const;
    // Whether the handles of a collision component are shown for an object.
    bool edits_collision(uint32_t object, std::string_view component) const;
    // The object whose collision the view shows brightest and edits: the selected entity, or the prefab shown alone.
    uint32_t collision_target() const { return prefab_shown() ? selected_prefab_ : selected_; }
    // The view shows a selected prefab alone until the scene is asked for. Editor state only.
    bool prefab_shown() const;
    void show_prefab(uint32_t prefab);
    void show_scene();
    void draw_prefab_view(const Project &project, ImGuiKey frame_key, ImGuiKey pan_key);
    void draw_prefab_canvas(const std::filesystem::path &root, bool frame, ImGuiKey frame_key, ImGuiKey pan_key);
#ifndef __EMSCRIPTEN__
    void draw_prefab_3d(const Project &project, bool frame, ImGuiKey frame_key, ImGuiKey pan_key);
#endif
    // Runs the handles of an object's box, with the object and the mouse at these world pixels. Returns true while they
    // own the mouse.
    bool edit_box_collider(uint32_t object, ImVec2 origin, const CanvasProjection &project, double x, double y, bool hovered);
    bool write_box_collider(uint32_t object, const sdk::BoxCollider2D &before, const sdk::BoxCollider2D &after);
    // Measures the sprite's visible pixels, or its whole frame. Returns why it cannot; empty on success.
    std::string fit_box_collider(const std::filesystem::path &root, uint32_t object, bool whole_frame, sdk::BoxCollider2D &box);
#ifndef __EMSCRIPTEN__
    std::shared_ptr<sdk::ProjectAssets> assets_3d(const std::filesystem::path &root);
    // Runs the handles of the edited component, and writes a finished drag to `target` in this scene as one Undo step.
    // Returns true while they own the mouse.
    bool edit_collision_3d(const view3d::Frame &frame, const CollisionSubject3D &subject, uint32_t target,
                           const PreviewScene3D &scene, sdk::ProjectAssets &assets);
    // Fits a collider or character to the entity's mesh as one Undo step, or only says why it cannot. Empty on success.
    std::string fit_collision_3d(const std::filesystem::path &root, uint32_t object, std::string_view component, bool apply);
#endif
    void place_sprite(std::string_view stem, float x, float y);
    void place_sprite_in_view(std::string_view stem);
    void changed(bool ok, const sdk::SceneError &error);
    const char *paint_problem() const;
    const char *solid_brush_status(double x, double y) const;
    std::optional<blit::Point> paint_target(double x,double y) const;
    void paint_cell(double x, double y);
    void paint_at(blit::Point cell);
    void paint_tile(blit::Point cell,blit::TileRef tile);
    void paint_rectangle(int x0, int y0, int x1, int y1);
    void paint_fill(int x, int y);
    void pick_stamp(int x0, int y0, int x1, int y1);
    // Right-click picking and pencil/rectangle/fill input at world pixel (x, y).
    void paint_input(bool hovered, bool painting, bool active, bool released, double x, double y);
    void draw_brush_preview(ImDrawList &draw, ImVec2 top, ImVec2 bottom, double x, double y);
    void draw_tool_bar();
    void begin_paint_stroke();
    void finish_paint_stroke();
    bool owns_paint_stroke() const;
    void drag_paint(double x, double y, bool connected);
    void touch_paint_stroke();
    void map_history(bool redo);
    TilePreview &tiles();
    const TilePreview &tiles() const;
    bool map_only_;
    bool show_grid_ = true;
    bool show_route_ = false;
    std::optional<std::array<uint64_t, 3>> route_revision_;
    std::vector<blit::Point> route_cells_;
    sdk::RouteIssue route_issue_{};

    struct Revision {
      std::unique_ptr<const sdk::SceneDocument> document;
      uint32_t selection;
      uint64_t id;
    };
    Revision snapshot() const;
    void undo_or_redo(bool redo);
    template<class Edit> bool edit(Edit operation) {
      auto before = snapshot();
      sdk::SceneError error;
      const bool ok = operation(error);
      if(ok) {
        push_history(undo_, std::move(before));
        redo_.clear();
        revision_ = ++next_revision_;
      } else scene_.restore_from(*before.document);
      changed(ok, error);
      return ok;
    }
    std::vector<Revision> undo_, redo_;
    uint64_t revision_ = 0, next_revision_ = 0, saved_revision_ = 0;
    bool snap_ = false;
    int grid_size_ = 8;

    // Owns the names borrowed by the reflection records.
    nlohmann::json registry_;
    std::vector<std::string> collision_categories_;
    SceneMetadataTypes types_;
    SceneMetadataFields fields_;
    SceneMetadataChoices choices_;
    uint16_t type_count_ = 0;
    std::vector<std::pair<std::string, std::string>> source_originals_;
#ifndef __EMSCRIPTEN__
    std::optional<SceneRenameTarget> rename_request_;
    uint64_t rename_epoch_ = 0, next_rename_epoch_ = 0;
#endif
    sdk::SceneDocument scene_{{}};
    // notice_ holds the latest error.
    std::string path_, error_, notice_, original_, object_key_, base_key_;
    // ImGui time at which the save confirmation stops showing.
    double saved_notice_until_ = 0;
    struct InitialField {
      std::optional<std::string> default_value;
      std::string value;
      bool enabled = false;
    };
    std::array<InitialField, sdk::max_component_fields> initial_fields_;
    uint16_t add_component_type_ = UINT16_MAX;
    std::string component_filter_;
    bool writable_ = false;
    bool loaded_ = false;
    SDL_Renderer *renderer_;
    ThreeDPreviewContext *three_d_context_;
    bool three_d_ = false;
    uint64_t three_d_epoch_ = 0;
    MapDocuments &maps_;
    std::shared_ptr<MapDocument> map_;
    bool show_entities_ = true;
    // Collision outlines of every entity, not only the selected one. View only.
    bool show_collision_ = false;
    // Collision component whose handles are shown on the selected entity, instead of the transform gizmo. Empty for none.
    std::string collision_edit_;
    BoxGizmo2D box_gizmo_;
    bool show_prefab_ = false;
    // The prefab the view was last framed on, so that another one is framed anew.
    std::string framed_prefab_;
    CanvasView prefab_canvas_;
#ifndef __EMSCRIPTEN__
    std::unique_ptr<CollisionTools3D> collision_3d_;
    std::unique_ptr<PrefabScene> prefab_scene_;
#endif

    struct SpritePreview {
      sdk::SpriteClips descriptor;
      PreviewImage image;
      PngPixels pixels;
      std::unique_ptr<blit::Surface> surface;
      std::filesystem::file_time_type modified{};
      uintmax_t descriptor_size = 0;
      const char *descriptor_error = nullptr;
      int checked_frame = -1;
      bool image_attempted = false;
    };
    SpritePreview &sprite_descriptor(const std::filesystem::path &root, std::string_view asset, bool inspect);
    const SpritePreview &sprite_preview(const std::filesystem::path &root, std::string_view asset);
    // The sheet cell a still sprite shows, without the part clip_bottom hides.
    struct SpriteCell { const SpritePreview *preview; PixelBox region; };
    std::optional<SpriteCell> sprite_cell(const std::filesystem::path &root, const sdk::Sprite &sprite);
    std::map<std::string, SpritePreview, std::less<>> sprite_previews_;
    struct DoorSourceStamp {
      std::filesystem::path file;
      std::filesystem::file_time_type modified{};
      uintmax_t size = uintmax_t(-1);
      bool operator==(const DoorSourceStamp &other) const {
        return file == other.file && modified == other.modified && size == other.size;
      }
    };
    struct DoorDestination {
      std::vector<std::pair<std::string, DoorSourceStamp>> sources;
      std::vector<std::string> arrivals;
      std::string error;
      double next_check = 0;
      // project_files_changed at the last check.
      uint64_t files_seen = 0;
    };
    const DoorDestination &door_destination(const std::filesystem::path &root, std::string_view path, bool refresh = false);
    // The scene a door leads to, or null when its path is blank or not usable.
    const DoorDestination *chosen_door_destination(const std::filesystem::path &root, const char *scene, int scene_capacity);
    std::optional<std::string_view> draw_door_field(const std::filesystem::path &root, Documents &documents,
                                                   bool scene_field, const char *value, const char *scene,
                                                   int scene_capacity, float trailing_width = 0.0f);
    void describe_door_field(const std::filesystem::path &root, bool scene_field, const char *value, const char *scene,
                             int scene_capacity);
    std::map<std::string, DoorDestination, std::less<>> door_destinations_;
    // Placed ParticleEmitter2D/Vfx2D effects play in the 2D viewport like the runtime draws them. An effect file is
    // loaded once with its own sprite pixels, and reloaded when it or a file it read changes (checked once a second).
    struct EffectArt {
      sdk::SpriteClips clips;
      PngPixels pixels;
      std::unique_ptr<blit::Surface> surface;
      sdk::detail::VfxGrid grid{};
      sdk::detail::VfxAnimations animations;
    };
    struct EffectAsset {
      sdk::detail::VfxDescriptor effect;
      std::map<std::string, EffectArt, std::less<>> arts;
      // Null for disc layers.
      std::vector<const EffectArt *> layer_art;
      std::vector<const sdk::detail::VfxAnimation *> clips;
      // Every file the last load read.
      std::vector<std::pair<std::string, DoorSourceStamp>> sources;
      std::string error;
      double next_check = 0;
      // project_files_changed at the last check.
      uint64_t files_seen = 0;
      uint64_t generation = 0;
    };
    const EffectAsset &effect_asset(const std::filesystem::path &root, std::string_view path);
    std::map<std::string, EffectAsset, std::less<>> effect_assets_;
    // One player per placed effect component, kept with its reserved pools across scene edits. It restarts when its
    // asset, recipe or seed changes, and finite effects loop on the shared viewport clock.
    struct EffectPlayer {
      uint32_t object = 0;
      bool vfx = false;
      std::string asset;
      const EffectAsset *bound = nullptr;
      uint64_t generation = 0;
      uint32_t seed = 1;
      double start = 0;
      // Effect frame of the last seek.
      uint64_t frame = UINT64_MAX;
      blit::Vec2 origin;
      // At the last seek, a sprite layer or particle lay in the view.
      bool particles_in_view = false;
      VfxPlayback playback;
    };
    // Zoomed in, consecutive effects draw at world resolution into this scratch, exactly like the runtime, and the
    // touched rectangle is scaled into the composite: far fewer blended pixels than drawing each one magnified.
    std::vector<uint8_t> effect_pixels_;
    std::unique_ptr<blit::Surface> effect_surface_;
    blit::Rect effect_dirty_{};
    std::vector<EffectPlayer> effect_players_;
    // Viewport clock in ms, and the ImGui time it last advanced.
    double effect_clock_ = 0, effect_wall_ = -1;
    bool play_effects_ = true;
    struct Marker {
      uint32_t object; float x, y; sdk::Sprite sprite{}; ImVec2 canvas_pos{}; bool sprite_drawn = false;
      sdk::ParticleEmitter2D emitter{}; sdk::Vfx2D vfx{};
      // effect_players_ for the emitter, then the Vfx2D.
      uint32_t effect_player[2] = {UINT32_MAX, UINT32_MAX};
    };
    std::vector<Marker> markers_;
    struct WorldDraw {
      int32_t order;
      size_t index;
      const blit::MapLayer *tile;
      ImTextureID texture{};
      ImVec2 min{}, max{}, uv_min{}, uv_max{};
      blit::Surface *surface=nullptr;
      blit::Rect source{};
      bool flip=false;
      const EffectPlayer *effect=nullptr;
      // Within one entity: sprite, then particle emitter, then Vfx2D, like the runtime.
      uint8_t part=0;
    };
    std::vector<WorldDraw> world_draw_;
    uint32_t selected_ = sdk::scene_end, dragging_ = sdk::scene_end;
    uint32_t selected_prefab_ = sdk::scene_end;
    std::string entity_filter_, prefab_filter_, action_error_;
    // Move to folder dialog: the entity it edits (by key, so list edits cannot retarget it), its draft and error.
    std::string entity_group_draft_, entity_group_key_, entity_group_error_;
    // Sort: Name instead of scene order, per list.
    bool sort_entities_by_name_ = false, sort_prefabs_by_name_ = false;
    struct EntityHierarchy {
      uint64_t revision=UINT64_MAX,epoch=UINT64_MAX;
      uint16_t component=UINT16_MAX;
      uint8_t field=UINT8_MAX;
      bool sorted=false;
      std::vector<uint32_t> order,parent,first_child,next_sibling;
      std::vector<uint8_t> visible,visited;
    };
    EntityHierarchy entity_hierarchy_;
    uint32_t expand_parent_once_=sdk::scene_end;
    bool reveal_requested_=false;
#ifndef __EMSCRIPTEN__
    bool bake_requested_=false;
    // Whether Add shape also adds a collider.
    bool shape_collider_=true;
#endif
    bool frame_requested_=false;
    int component_disclosure_=0;
    std::string inspector_scroll_key_;
    float inspector_scroll_y_ = 0.0f;
    bool inspector_scroll_prefab_ = false, inspector_scroll_pending_ = false;
    std::array<uint32_t,2> listed_selection_{{sdk::scene_end,sdk::scene_end}};
    std::array<SplitState,2> object_split_{SplitState{.32f,.32f},SplitState{.32f,.32f}};
    SplitState layer_split_{.25f,.25f};
    uint32_t reveal_component_object_=sdk::scene_end;
    uint16_t reveal_component_=UINT16_MAX;
    uint16_t transform_ = 0;
    uint8_t x_field_ = 0, y_field_ = 0;
    bool markers_dirty_ = true;
    CanvasView view_;
    std::string shown_tile_property_;
    int screen_size_[2] = {320, 240};
    // The project's screen when screen_size_ last followed it.
    std::array<int, 2> project_screen_{320, 240};
  };
}
