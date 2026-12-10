#pragma once

#include "edit_history.hpp"
#include "scene.hpp"
#include "scene_metadata.hpp"
#include "sprite_clips.hpp"
#include "tile_preview.hpp"
#include "tile_tools.hpp"
#include "split_pane.hpp"
#include "../libs/world/grid_route.hpp"
#ifndef __EMSCRIPTEN__
#include "scene_rename.hpp"
#endif
#include <array>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <utility>
#include <tuple>
#include <vector>

#ifndef __EMSCRIPTEN__
namespace sdk { struct Affine3D; }
#endif

namespace editor {
  class Documents;
  class Project;
  class ThreeDPreviewContext;
  // Keeps wire values numeric and displays labels literally, including ## / ###.
  std::optional<uint32_t> pick_field_choice(const sdk::FieldInfo &field, const char *value, const char *label = "##choice");

  struct MapDocument;
  class MapDocuments {
  public:
    explicit MapDocuments(const std::filesystem::path &root) : root_(root) {}
    void finish_frame();

  private:
    friend class ScenePreview;
    void retire_image(PreviewImage image);
    std::filesystem::path root_;
    std::map<std::filesystem::path, std::shared_ptr<MapDocument>> documents_;
    std::vector<PreviewImage> retired_images_;
  };

  class ScenePreview {
  public:
    ScenePreview(std::string path, SDL_Renderer *renderer, MapDocuments &maps, ThreeDPreviewContext *three_d_context = nullptr);
    ~ScenePreview();
    const std::string &path() const { return path_; }
    bool map_only() const { return map_only_; }
    bool three_d() const { return !map_only_ && three_d_; }
    /// @brief Reports whether the 2D view shows animated tiles, which change without input.
    /// @return True while the drawn map has tile animations.
    bool animating() const;
    bool depends_on(const std::filesystem::path &file) const;
    const std::string &tileset_path() const;
    uint64_t map_revision() const;
    void select_brush(int64_t tile);
    void select_stamp(const TileStamp &stamp);
    blit::TileRef tileset_first_ref() const;
    void select_tileset_stamp(const TileStamp &stamp);
    void select_tileset_terrain(const sdk::TerrainSet &set,uint8_t color,bool refresh=false);
    void select_terrain_brush(const sdk::TerrainSet &set, uint8_t color);
    // Keep painting with edited, unsaved tags: replaces the active terrain brush of the same name.
    void refresh_terrain_brush(const sdk::TerrainSet &set);
    int64_t selected_brush() const;
    bool other_map_view(const ScenePreview &other) const { return this != &other && map_ == other.map_; }
    bool dirty() const { return dirty(false) || dirty(true); }
    bool paint_mode() const;
    bool dirty(bool map) const;
    bool native_map_dirty() const;
    bool map_sidecar_dirty() const;
    bool take_reveal_request() {return std::exchange(reveal_requested_,false);}
#ifndef __EMSCRIPTEN__
    size_t pending_drafts() const;
    bool apply_drafts();
    void discard_drafts();
#else
    size_t pending_drafts() const { return pending_fields(); }
    bool apply_drafts() { return apply_fields(); }
    void discard_drafts() { inline_fields_.clear(); }
#endif
    const std::string &save_problem(bool map) const;
    bool can_history(bool map, bool redo) const;
    void history(bool map, bool redo) { if(map) map_history(redo); else undo_or_redo(redo); }
    void prepare_scene(const Project &project);
    void prepare_map(const Project &project);
    void discard_map(const Project &project);
    void save_file(const Project &project, bool map);
    std::string file_path(bool map) const;
    void revert_file(const Project &project, bool map);
    void draw_viewport(const Project &project, ImGuiKey frame_key, ImGuiKey pan_key);
    void draw_objects(const Project &project, bool prefabs, Documents &documents);
    void draw_layers(const Project &project);
    void invalidate_maps();
#ifndef __EMSCRIPTEN__
    struct RenameState;
    std::optional<SceneRenameTarget> take_rename_request() { return std::exchange(rename_request_, std::nullopt); }
    std::vector<SceneRenameFile> prepare_key_rename(const Project &project, const std::vector<std::string> &scenes,
                                                  const SceneRenameTarget &target, std::string_view replacement) const;
    void validate_key_rename(const Project &project, const std::vector<std::string> &scenes,
                             const std::vector<SceneRenameFile> &files, bool undo) const;
    void check_saved_sources(const Project &project) const;
    std::shared_ptr<RenameState> prepare_rename_state(const Project &project, const std::vector<SceneRenameFile> &files,
                                                    const SceneRenameTarget &target, std::string_view replacement, bool undo = false);
    void prepare_rename_exchange(RenameState &state) const;
    void swap_rename_state(RenameState &state);
    std::pair<uint64_t, uint64_t> rename_boundary() const { return {rename_epoch_, revision_}; }
#endif

  private:
    void reload(const Project &project);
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
    bool ready(const Project &project);
    void refresh_layers(const Project &project);
    void draw_add_object(bool prefab);
    bool draw_add_component(const std::filesystem::path &root, Documents &documents, uint32_t index,
                            const sdk::ComponentInfo *chosen);
    void draw_object(const std::filesystem::path &root, Documents &documents, uint32_t index);
#ifndef __EMSCRIPTEN__
    void draw_rename(uint32_t index);
#endif
    const sdk::SceneObject *prefab_for(const sdk::SceneObject &object) const;
    void draw_canvas(const std::filesystem::path &root, bool frame_selection, bool frame_screen, ImGuiKey frame_key, ImGuiKey pan_key);
    void draw_three_d(const Project &project, ImGuiKey frame_key, ImGuiKey pan_key);
    bool draw_three_d_inspector(const std::filesystem::path &root, uint32_t index, uint16_t component = UINT16_MAX);
    bool component_pending(uint32_t index, std::string_view component) const;
    bool commit_three_d(uint32_t index, std::string_view component,
                        const std::vector<std::pair<std::string, std::string>> &values);
    bool write_three_d_fields(uint32_t object,std::string_view component,
                              const std::vector<std::pair<std::string,std::string>> &values,sdk::SceneError &error);
    bool reset_three_d(uint32_t object,uint16_t component,uint8_t field);
    bool validate_three_d_edit(uint32_t object,std::string_view component,sdk::SceneError &error,bool prepare_scene);
#ifndef __EMSCRIPTEN__
    bool prepared_world_transform(uint32_t object,sdk::Affine3D &output);
    bool reparent_entity(uint32_t object,uint32_t parent,bool reset_parent=false);
#endif
    void place_three_d(const Project &project, std::string_view asset, int kind);
    const sdk::TilesetDescriptor::Assignments *shown_tile_property() const;
    bool show_solid_overlay() const;
    bool can_validate_route() const;
    void refresh_route();
    void refresh_markers();
    void move_marker(uint32_t object, double x, double y);
    void place_sprite(std::string_view stem, float x, float y);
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
    // Tool shortcuts, right-click picking and pencil/rectangle/fill input at world pixel (x, y).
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
    std::vector<sdk::RouteCell> route_cells_;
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

    nlohmann::json registry_; // Owns the names borrowed by the reflection records.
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
    std::string path_, error_, notice_, original_, object_key_, base_key_;
    struct InitialField {
      std::optional<std::string> default_value;
      std::string value;
      bool enabled = false;
    };
    std::array<InitialField, sdk::max_component_fields> initial_fields_;
    uint16_t add_component_type_ = UINT16_MAX;
    bool writable_ = false;
    bool loaded_ = false;
    SDL_Renderer *renderer_;
    ThreeDPreviewContext *three_d_context_;
    bool three_d_ = false;
    uint64_t three_d_epoch_ = 0;
    MapDocuments &maps_;
    std::shared_ptr<MapDocument> map_;
    bool show_entities_ = true;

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
    };
    const DoorDestination &door_destination(const std::filesystem::path &root, std::string_view path, bool refresh = false);
    std::optional<std::string_view> draw_door_field(const std::filesystem::path &root, Documents &documents,
                                                   bool scene_field, const char *value, const char *scene,
                                                   int scene_capacity, bool editable);
    std::map<std::string, DoorDestination, std::less<>> door_destinations_;
    struct Marker { uint32_t object; float x, y; sdk::Sprite sprite{}; ImVec2 canvas_pos{}; bool sprite_drawn = false; };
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
    };
    std::vector<WorldDraw> world_draw_;
    uint32_t selected_ = sdk::scene_end, dragging_ = sdk::scene_end;
    uint32_t selected_prefab_ = sdk::scene_end;
    std::string entity_filter_, prefab_filter_, action_error_;
    std::string entity_group_draft_, entity_group_key_, entity_group_error_;
    bool entity_group_active_ = false, sort_entities_by_name_ = false;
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
    double camera_x_ = 0, camera_y_ = 0, zoom_ = 0;
    std::string shown_tile_property_;
    int screen_size_[2] = {320, 240};
    int pan_button_ = -1;
  };
}
