#include "scene_preview.hpp"
#include "builtin_defaults.hpp"
#include "documents.hpp"
#include "project.hpp"
#ifndef __EMSCRIPTEN__
#include "three_d_preview.hpp"
#endif
#include "scene_metadata.hpp"

#include <imgui.h>
#include <imgui_internal.h> // Custom combo previews render literal names.
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <deque>
#include <fstream>
#include <stdexcept>
#include <cmath>
#include <cstdio>

namespace editor {
  namespace fs = std::filesystem;

  std::optional<uint32_t> pick_field_choice(const sdk::FieldInfo &field, const char *value, const char *label) {
    uint32_t current = 0;
    const bool known = sdk::parse_value(sdk::FieldType::UInt32, value, &current);
    const auto *choice = known ? scene_field_choice(field, current) : nullptr;
    std::optional<uint32_t> selected;
    if(ImGui::BeginCombo(label, nullptr, ImGuiComboFlags_CustomPreview)) {
      for(uint8_t i = 0; i < field.choice_count; ++i) {
        const auto &entry = field.choices[i];
        ImGui::PushID(i);
        const auto position = ImGui::GetCursorScreenPos();
        const bool active = known && current == entry.value;
        if(ImGui::Selectable("##value", active, 0, {0, ImGui::GetTextLineHeight()})) selected = entry.value;
        ImGui::GetWindowDrawList()->AddText(position, ImGui::GetColorU32(ImGuiCol_Text), entry.name);
        if(active) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    if(ImGui::BeginComboPreview()) {
      ImGui::TextUnformatted(choice ? choice->name : known ? value : "Choose value");
      ImGui::EndComboPreview();
    }
    return selected;
  }

  struct MapDocument {
    explicit MapDocument(fs::path path) : path(std::move(path)) {}

    // For an appended layer, layer is the previous paint target and added_layer is its name.
    // Order and solidity edits each carry the previous value instead of tile art.
    struct CellEdit {
      size_t cell;
      uint8_t tile = 0, transform = 0;
      sdk::SolidOverride solidity = sdk::SolidOverride::Inherit;
    };
    struct TileEdit {
      size_t layer, cell;
      uint8_t tile, transform;
      uint64_t revision = 0;
      std::string added_layer{};
      std::optional<int32_t> order{};
      std::optional<sdk::SolidOverride> solidity{};
      uint64_t file_revision = 0;
      std::vector<CellEdit> cells{}; // One original snapshot per changed cell in a stroke.
    };

    struct FileRevision {
      uint64_t current = 0, saved = 0;
      bool dirty() const { return current != saved; }
    } native, sidecar;

    FileRevision &edit_file(const TileEdit &edit) { return edit.solidity ? sidecar : native; }

    fs::path sidecar_path() const { auto file = path; file += ".json"; return file; }

    void finish_stroke() {
      stroke_owner = nullptr;
      stroke_last = -1;
      stroke_x = stroke_y = -1;
      if(stroke_recorded && !undo.empty())
        for(const auto &cell : undo.back().cells) stroke_seen[cell.cell] = 0;
      stroke_recorded = false;
    }

    void record_edit(TileEdit edit) {
      finish_stroke();
      edit.revision = revision;
      auto &file = edit_file(edit);
      edit.file_revision = file.current;
      if(undo.size() == 20) undo.erase(undo.begin());
      undo.push_back(std::move(edit));
      redo.clear();
      revision = ++next_revision;
      file.current = revision;
    }
    void record_paint(CellEdit cell) {
      if(stroke_seen[cell.cell]) return;
      stroke_seen[cell.cell] = 1;
      if(!stroke_recorded) {
        TileEdit edit{layer, 0, 0, 0};
        edit.solidity = solid_brush;
        edit.revision = revision;
        auto &file = edit_file(edit);
        edit.file_revision = file.current;
        if(undo.size() == 20) undo.erase(undo.begin());
        undo.push_back(std::move(edit));
        redo.clear();
        revision = ++next_revision;
        file.current = revision;
        stroke_recorded = true;
      }
      undo.back().cells.push_back(cell);
      save_error.clear();
    }

    TilePreview tiles;
    fs::path path;
    std::string tileset, metadata_error, save_error;
    std::optional<std::string> sidecar_original;
    sdk::TilesetDescriptor::Properties tile_properties;
    std::vector<sdk::TerrainSet> terrains;
    std::optional<sdk::TerrainSet> terrain_brush;
    uint8_t terrain_color = 0;
    std::string terrain_error;
    std::string new_layer, layer_error;
    std::vector<TileEdit> undo, redo;
    uint64_t revision = 0, next_revision = 0;
    uint64_t load_revision = 0;
    size_t layer = 0;
    int brush = -1; // The stamp's top-left tile, or -1 before a tile brush is chosen.
    TileStamp stamp;
    enum class Tool { Pencil, Rectangle, Fill } tool = Tool::Pencil;
    int stroke_x = -1, stroke_y = -1; // First cell of the current pencil stroke.
    std::optional<std::pair<int, int>> drag_start, pick_start; // Rectangle and right-drag pick corners, in cells.
    std::vector<uint32_t> flood_queue;
    std::vector<uint8_t> flood_seen;
    std::optional<sdk::SolidOverride> solid_brush;
    ScenePreview *stroke_owner = nullptr;
    std::vector<uint8_t> stroke_seen; // Reused map-sized marks; no per-cell hash allocation.
    int32_t stroke_last = -1;
    int stroke_frame = -1;
    bool stroke_recorded = false;
    bool sidecar_writable = false;
    bool loaded = false, paint = false, paint_initialized = false, writable = false;
    bool order_error = false;
  };

  namespace {
    constexpr int scene_file_limit = 1024 * 1024;
    constexpr int map_sidecar_limit = 16 * 1024 * 1024;

    fs::path scene_path(const fs::path &root, std::string_view path) {
      const auto requested = fs::u8path(path);
      if(requested.has_root_path()) return {};
      std::error_code error;
      const auto absolute = fs::canonical(root / requested, error);
      if(error) return {};
      const auto relative = absolute.lexically_relative(root);
      if(relative.empty() || *relative.begin() == ".." || !fs::is_regular_file(absolute, error)) return {};
      return absolute;
    }

    bool read_text(const fs::path &path, std::string &text, int limit = scene_file_limit) {
      std::ifstream input(path, std::ios::binary | std::ios::ate);
      const auto size = input.tellg();
      if(size < 0 || size > limit) return false;
      text.resize(static_cast<size_t>(size));
      input.seekg(0);
      return static_cast<bool>(input.read(text.data(), static_cast<std::streamsize>(size)));
    }

    struct SceneFiles {
      const fs::path &root;
      std::deque<std::string> contents; // The parser borrows each file until parsing completes.
      std::vector<std::pair<std::string, std::string>> originals;

      static bool read(void *context, std::string_view path, std::string_view &text) {
        auto &files = *static_cast<SceneFiles *>(context);
        auto &buffer = files.contents.emplace_back();
        if(!read_text(scene_path(files.root, path), buffer)) return false;
        files.originals.emplace_back(std::string(path), buffer);
        text = buffer;
        return true;
      }
    };
    std::string scene_diagnostic(const sdk::SceneError &error) {
      return std::string(error.file) + ':' + std::to_string(error.line) + ": " + error.message;
    }

    const std::string *exported_default(const nlohmann::json &registry, const char *type, const char *field) {
      const auto defaults = registry.find("defaults");
      if(defaults == registry.end()) return nullptr;
      const auto component = defaults->find(type);
      if(component == defaults->end()) return nullptr;
      const auto value = component->find(field);
      return value == component->end() ? nullptr : value->get_ptr<const std::string *>();
    }

    const sdk::FieldInfo *typed_field(const sdk::ComponentInfo &type, const char *name, sdk::FieldType kind) {
      const auto *field = sdk::find_field(type, name);
      return field && field->type == kind ? field : nullptr;
    }

    const char *field_default(const nlohmann::json &registry, const sdk::ComponentInfo &type,
                              const sdk::FieldInfo &field, char (&buffer)[sdk::max_value_text]) {
      if(const auto *value = exported_default(registry, type.name, field.name)) return value->c_str();
      const auto *native = sdk::find_component(type.name);
      const auto *native_field = native ? sdk::find_field(*native, field.name) : nullptr;
      const auto *bytes = native ? static_cast<const char *>(sdk::builtin_component_defaults(*native)) : nullptr;
      if(bytes && native_field && native_field->type == field.type &&
         sdk::format_value(field.type, bytes + native_field->offset, buffer, sizeof(buffer)) >= 0) return buffer;
      return nullptr;
    }

    struct DoorFields {
      explicit DoorFields(const sdk::ComponentInfo &type) {
        if(std::string_view(type.name) != "Door") return;
        scene = sdk::find_field(type, "scene");
        if(scene && !sdk::text_field_size(scene->type)) scene = nullptr;
        arrival = typed_field(type, "arrival", sdk::FieldType::String);
      }
      bool has(const sdk::FieldInfo &field) const { return scene == &field || arrival == &field; }
      int scene_capacity() const { return scene ? sdk::text_field_size(scene->type) : 0; }
      uint8_t display_index(const sdk::ComponentInfo &type, uint8_t index) const {
        if(!scene || !arrival || scene < arrival) return index;
        const auto *field = type.fields + index;
        if(field == scene) return static_cast<uint8_t>(arrival - type.fields);
        if(field == arrival) return static_cast<uint8_t>(scene - type.fields);
        return index;
      }
      const sdk::FieldInfo *scene = nullptr, *arrival = nullptr;
    };



    bool is_collision_category(const sdk::ComponentInfo &type, const sdk::FieldInfo &field) {
      return std::string_view(type.name) == "BoxCollider2D" &&
             std::string_view(field.name) == "category" && field.type == sdk::FieldType::UInt32;
    }

    const char *collision_category_label(const std::vector<std::string> &labels, const char *value) {
      uint32_t index;
      if(!sdk::parse_value(sdk::FieldType::UInt32, value, &index) || index >= labels.size() || labels[index].empty())
        return nullptr;
      return labels[index].c_str();
    }

    std::optional<uint32_t> pick_collision_category(const std::vector<std::string> &labels, const char *value) {
      if(std::none_of(labels.begin(), labels.end(), [](const auto &label) { return !label.empty(); })) return {};
      const auto *label = collision_category_label(labels, value);
      std::optional<uint32_t> selected;
      if(ImGui::BeginCombo("##category", label ? label : "Choose named category")) {
        for(uint32_t i = 0; i < labels.size(); ++i) {
          if(labels[i].empty()) continue;
          ImGui::PushID(static_cast<int>(i));
          if(ImGui::Selectable(labels[i].c_str(), label == labels[i].c_str())) selected = i;
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      return selected;
    }

    enum class SpriteField { Other, Asset, Clip };

    SpriteField sprite_field(const sdk::ComponentInfo &type, const sdk::FieldInfo &field) {
      if(std::string_view(type.name) != "Sprite") return SpriteField::Other;
      if(field.type == sdk::FieldType::Path && std::string_view(field.name) == "asset") return SpriteField::Asset;
      if(field.type == sdk::FieldType::String && std::string_view(field.name) == "clip") return SpriteField::Clip;
      return SpriteField::Other;
    }

    template<class Options> std::optional<std::string_view> pick_string(const char *blank, const char *value,
                                                                       Options options, int capacity = 0) {
      std::optional<std::string_view> selection;
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
      if(ImGui::BeginCombo("##reference value", nullptr, ImGuiComboFlags_CustomPreview)) {
        if(ImGui::Selectable(blank, !*value)) selection = "";
        if(!*value) ImGui::SetItemDefaultFocus();
        bool too_long = false;
        const auto option = [&](const std::string &name) {
          if(capacity && name.size() >= static_cast<size_t>(capacity)) { too_long = true; return; }
          ImGui::PushID(&name);
          const auto pos = ImGui::GetCursorScreenPos();
          const bool selected = name == value;
          if(ImGui::Selectable("##option", selected, 0, {0, ImGui::CalcTextSize(name.c_str()).y})) selection = name;
          ImGui::GetWindowDrawList()->AddText(pos, ImGui::GetColorU32(ImGuiCol_Text), name.c_str());
          ImGui::SetItemTooltip("%s", name.c_str());
          if(selected) ImGui::SetItemDefaultFocus();
          ImGui::PopID();
        };
        options(option);
        if(too_long) ImGui::TextDisabled("Entries over %d UTF-8 bytes are omitted.", capacity - 1);
        ImGui::EndCombo();
      }
      if(ImGui::BeginComboPreview()) {
        ImGui::TextUnformatted(*value ? value : blank);
        ImGui::EndComboPreview();
      }
      return selection;
    }

    std::optional<std::string_view> pick_sprite(Documents &documents, SpriteField field, const char *value,
                                                const sdk::SpriteClips *descriptor) {
      const bool asset = field == SpriteField::Asset;
      const char *blank = asset ? "No sprite asset (blank value)" : "Use descriptor default (blank)";
      return pick_string(blank, value, [&](const auto &option) {
        if(asset) {
          if(ImGui::IsWindowAppearing()) documents.refresh_files();
          for(const auto &name : documents.sprite_stems()) option(name);
          if(documents.sprite_stems().empty()) ImGui::TextDisabled("No .sprite.json descriptors found.");
        } else if(descriptor) {
          for(const auto &entry : descriptor->clips) option(entry.first);
        } else ImGui::TextDisabled("Choose a valid sprite descriptor to list clips.");
      }, asset ? sdk::path_field_size : sdk::string_field_size);
    }

    void describe_clip(const char *value, const sdk::SpriteClips *descriptor) {
      if(!descriptor) {
        if(*value) ImGui::TextWrapped("Cannot resolve this clip without a valid sprite descriptor.");
      } else if(*value) {
        if(descriptor->clips.find(value) == descriptor->clips.end())
          ImGui::TextWrapped("Clip not found in the effective sprite descriptor.");
      } else if(descriptor->clips.empty()) ImGui::TextDisabled("Blank uses cell 0.");
      else {
        const auto &name = descriptor->clips.begin()->first;
        if(name.size() < sdk::string_field_size) ImGui::TextDisabled("Blank uses the first clip: %s", name.c_str());
        else ImGui::TextDisabled("Blank uses the first clip in the descriptor.");
      }
    }
  }

  void MapDocuments::finish_frame() {
    for(auto &[path, document] : documents_)
      if(document->stroke_owner && ((!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseReleased(ImGuiMouseButton_Left)) ||
          document->stroke_frame < ImGui::GetFrameCount() - 1 || ImGui::GetIO().AppFocusLost))
        document->finish_stroke();
    retired_images_.clear();
    for(auto it = documents_.begin(); it != documents_.end();) {
      if(it->second.use_count() == 1) it = documents_.erase(it);
      else ++it;
    }
  }

  void MapDocuments::retire_image(PreviewImage image) {
    // Earlier panels can have queued ImGui commands using the old texture.
    if(image.texture) retired_images_.push_back(std::move(image));
  }

  ScenePreview::ScenePreview(std::string path, SDL_Renderer *renderer, MapDocuments &maps, ThreeDPreviewContext *three_d_context)
    : map_only_(fs::u8path(path).extension() == ".map"), path_(std::move(path)), renderer_(renderer), three_d_context_(three_d_context), maps_(maps) {
    auto map_path = fs::u8path(path_).lexically_normal();
    map_path.replace_extension(".map");
    if(!maps_.root_.empty() && !map_path.has_root_path()) {
      std::error_code error;
      const auto canonical = fs::weakly_canonical(maps_.root_ / map_path, error);
      const auto relative = canonical.lexically_relative(maps_.root_);
      if(!error && !relative.empty() && *relative.begin() != "..") map_path = relative;
    }
    auto &entry = maps_.documents_[map_path];
    if(!entry) entry = std::make_shared<MapDocument>(std::move(map_path));
    map_ = entry;
    if(map_only_ && !map_->paint_initialized) {
      map_->paint_initialized = true;
      map_->paint = true;
    }
  }

  ScenePreview::~ScenePreview() {
    if(owns_paint_stroke()) finish_paint_stroke();
#ifndef __EMSCRIPTEN__
    if(three_d_context_) three_d_context_->forget_scene(this);
#endif
  }

  bool ScenePreview::depends_on(const fs::path &file) const {
    for(const auto &source : scene_.sources()) {
      std::error_code error;
      if(fs::equivalent(maps_.root_ / fs::u8path(source.path), file, error) && !error) return true;
    }
    return false;
  }

  const std::string &ScenePreview::tileset_path() const { return map_->tileset; }
  TilePreview &ScenePreview::tiles() { return map_->tiles; }
  const TilePreview &ScenePreview::tiles() const { return map_->tiles; }
  bool ScenePreview::paint_mode() const { return !three_d() && tiles().map() && map_->paint; }
  bool ScenePreview::dirty(bool map) const {
    return map ? map_->native.dirty() || map_->sidecar.dirty() : revision_ != saved_revision_;
  }
  bool ScenePreview::can_history(bool map, bool redo) const {
    return map ? !(redo ? map_->redo : map_->undo).empty() : !(redo ? redo_ : undo_).empty();
  }

  void ScenePreview::select_brush(int tile) {
    if(tile >= 0 && tile <= 255) select_stamp(TileStamp::single(static_cast<uint8_t>(tile)));
  }

  void ScenePreview::select_stamp(const TileStamp &stamp) {
    const int count = tiles().tile_count();
    if(!tiles().map() || stamp.width <= 0 || stamp.height <= 0 || stamp.tiles.size() != size_t(stamp.width) * stamp.height ||
       std::any_of(stamp.tiles.begin(), stamp.tiles.end(), [count](uint8_t tile) { return tile > count; })) return;
    finish_paint_stroke();
    map_->stamp = stamp;
    map_->brush = stamp.at(0, 0);
    map_->solid_brush.reset();
    map_->terrain_brush.reset();
    map_->terrain_error.clear();
  }

  void ScenePreview::refresh_terrain_brush(const sdk::TerrainSet &set) {
    if(!tiles().map() || !map_->terrain_brush || map_->terrain_brush->name != set.name) return;
    finish_paint_stroke();
    map_->terrain_brush = set;
    if(map_->terrain_color > set.colors.size()) map_->terrain_color = 0;
    map_->terrain_error.clear();
  }

  void ScenePreview::select_terrain_brush(const sdk::TerrainSet &set, uint8_t color) {
    if(!tiles().map() || color > set.colors.size()) return;
    finish_paint_stroke();
    map_->terrain_brush = set;
    map_->terrain_color = color;
    map_->brush = -1;
    map_->solid_brush.reset();
    map_->terrain_error.clear();
  }

  int ScenePreview::selected_brush() const { return tiles().map() ? map_->brush : -1; }

  void ScenePreview::invalidate_maps() { finish_paint_stroke(); map_->loaded = false; }

  void ScenePreview::prepare_map(const Project &project) {
    if(!map_->loaded) refresh_layers(project);
  }

  void ScenePreview::discard_map(const Project &project) {
    finish_paint_stroke();
    maps_.retire_image(tiles().release_atlas());
    MapDocument fresh(map_->path);
    fresh.paint = map_->paint;
    fresh.paint_initialized = map_->paint_initialized;
    fresh.solid_brush = map_->solid_brush;
    fresh.load_revision = map_->load_revision;
    *map_ = std::move(fresh);
    prepare_map(project);
  }

  void ScenePreview::reload(const Project &project) {
    loaded_ = true;
    error_.clear();
    notice_.clear();
    writable_ = false;
    undo_.clear();
    redo_.clear();
    revision_ = saved_revision_ = next_revision_ = 0;
#ifndef __EMSCRIPTEN__
    rename_epoch_ = ++next_rename_epoch_;
    rename_request_.reset();
#endif
    source_originals_.clear();
    route_revision_.reset();
    markers_dirty_ = true;
    ++three_d_epoch_;
    for(auto &entry : sprite_previews_) maps_.retire_image(std::move(entry.second.image));
    sprite_previews_.clear();
    door_destinations_.clear();
    selected_ = dragging_ = sdk::scene_end;
    add_component_type_ = UINT16_MAX;
    try {
      collision_categories_ = project.collision_categories();
      const auto &path = project.registry();
      std::ifstream input(project.root() / fs::u8path(path));
      if(!input) throw std::runtime_error("Missing " + path + ". Build the project's component registry target and reload.");
      registry_ = nlohmann::json::parse(input);
      type_count_ = read_scene_metadata(registry_, types_, fields_, choices_);
      sdk::SceneDocument candidate(scene_authoring_limits(types_.data(), type_count_));
      SceneFiles files{project.root(), {}};
      sdk::SceneError error;
      if(!sdk::read_scene_authoring(candidate, path_, {&files, SceneFiles::read}, error, types_.data(), type_count_)) {
        error_ = scene_diagnostic(error);
        if(std::string_view(error.message) == "cannot read scene include") error_ += " (Check the included project file.)";
        return;
      }
      scene_.restore_from(candidate);
      original_ = std::move(files.contents.front());
      source_originals_ = std::move(files.originals);
      three_d_ = false;
      for(const auto &object : scene_.objects()) {
        for(auto i = object.first_component; i != sdk::scene_end; i = scene_.component(i).next) {
          const auto *type = scene_.type(scene_.component(i).type);
          if(type && (std::string_view(type->name) == "Transform3D" || std::string_view(type->name) == "MeshRenderer3D" ||
                      std::string_view(type->name) == "Camera3D" || std::string_view(type->name) == "Light3D" ||
                      std::string_view(type->name) == "Sprite3D" || std::string_view(type->name) == "Ui3D")) three_d_ = true;
        }
      }
      const auto relative = fs::u8path(path_);
      // Edit only a real, authored root file; never follow aliases for writes.
      writable_ = *relative.begin() != "generated" && scene_path(project.root(), path_) == project.root() / relative;
    } catch(const std::exception &error) { error_ = error.what(); }
  }

  void ScenePreview::save(const Project &project) {
    try {
      const auto path = project.root() / fs::u8path(path_);
      const auto unchanged = [&] {
        std::string current;
        return scene_path(project.root(), path_) == path && read_text(path, current) && current == original_;
      };
      if(!unchanged()) throw std::runtime_error("Scene changed on disk. Discard and reload before saving again.");
      std::string output(scene_file_limit, '\0');
      const int size = sdk::write_scene(scene_, output.data(), scene_file_limit);
      if(size < 0) throw std::runtime_error("Could not serialize scene within the file size limit.");
      auto directory = path;
      directory += ".editor-save";
      const auto staged = directory / path.filename();
      if(!fs::create_directory(directory)) throw std::runtime_error("Scene save staging directory already exists.");
      struct Cleanup {
        const fs::path &file, &directory;
        ~Cleanup() { std::error_code error; fs::remove(file, error); fs::remove(directory, error); }
      } cleanup{staged, directory};
      std::ofstream out(staged, std::ios::binary);
      out.write(output.data(), size);
      out.close();
      if(!out) throw std::runtime_error("Could not write staged scene.");
      if(!unchanged()) throw std::runtime_error("Scene changed on disk. Discard and reload before saving again.");
      fs::rename(staged, path);
      output.resize(static_cast<size_t>(size));
      original_ = std::move(output);
      if(!source_originals_.empty()) source_originals_.front().second = original_;
      saved_revision_ = revision_;
      notice_ = "Scene saved.";
    } catch(const std::exception &error) { notice_ = error.what(); }
  }

#ifndef __EMSCRIPTEN__
  struct ScenePreview::RenameState {
    std::unique_ptr<const sdk::SceneDocument> document, exchange;
    std::vector<Revision> undo, redo;
    std::vector<std::pair<std::string, std::string>> sources;
    std::string original;
    uint32_t selection = sdk::scene_end;
    uint64_t revision = 0, next_revision = 0, saved_revision = 0, epoch = 0;
  };

  std::vector<SceneRenameFile> ScenePreview::prepare_key_rename(const Project &project,
      const std::vector<std::string> &scenes, const SceneRenameTarget &target, std::string_view replacement) const {
    if(!loaded_ || !error_.empty()) throw std::runtime_error("Load a valid scene and component registry before renaming.");
    return prepare_scene_rename(project.root(), scenes, types_.data(), type_count_, target, replacement);
  }

  void ScenePreview::validate_key_rename(const Project &project, const std::vector<std::string> &scenes,
      const std::vector<SceneRenameFile> &files, bool undo) const {
    if(!loaded_ || !error_.empty()) throw std::runtime_error("Load a valid scene and component registry before changing rename history.");
    validate_scene_rename(project.root(), scenes, types_.data(), type_count_, files, undo);
  }

  void ScenePreview::check_saved_sources(const Project &project) const {
    if(dirty(false)) throw std::runtime_error("Save scene edits before renaming: " + path_);
    if(!loaded_ || !error_.empty()) throw std::runtime_error("Reload the affected scene before renaming: " + path_);
    for(const auto &source : source_originals_) {
      std::string current;
      if(!read_text(scene_path(project.root(), source.first), current) || current != source.second)
        throw std::runtime_error("Scene source changed on disk: " + source.first + ". Reload its affected views before renaming.");
    }
  }

  std::shared_ptr<ScenePreview::RenameState> ScenePreview::prepare_rename_state(const Project &project,
      const std::vector<SceneRenameFile> &files, const SceneRenameTarget &target, std::string_view replacement, bool undo) {
    check_saved_sources(project);
    auto state = std::make_shared<RenameState>();
    auto document = std::make_unique<sdk::SceneDocument>(scene_authoring_limits(types_.data(), type_count_));
    struct Reader {
      const fs::path &root;
      const std::vector<SceneRenameFile> &files;
      bool undo;
      std::deque<std::string> contents;
      std::vector<std::pair<std::string, std::string>> sources;
      static bool read(void *context, std::string_view path, std::string_view &text) {
        auto &reader = *static_cast<Reader *>(context);
        const auto key = fs::u8path(path).lexically_normal().generic_u8string();
        const auto changed = std::find_if(reader.files.begin(), reader.files.end(), [&](const auto &file) { return file.path == key; });
        auto &content = reader.contents.emplace_back();
        if(changed != reader.files.end()) content = reader.undo ? changed->before : changed->after;
        else if(!read_text(scene_path(reader.root, path), content)) return false;
        reader.sources.emplace_back(std::string(path), content);
        text = content;
        return true;
      }
    } reader{project.root(), files, undo, {}, {}};
    sdk::SceneError error;
    if(!sdk::read_scene_authoring(*document, path_, {&reader, Reader::read}, error, types_.data(), type_count_))
      throw std::runtime_error("Cannot refresh renamed view: " + scene_diagnostic(error));
    state->document = document->snapshot_copy();
    state->original = std::move(reader.contents.front());
    state->sources = std::move(reader.sources);
    state->epoch = ++next_rename_epoch_;
    if(selected_ < scene_.objects().size()) {
      const auto &selected = scene_.objects()[selected_];
      const auto source = fs::u8path(scene_.sources()[selected.source].path).lexically_normal().generic_u8string();
      const auto key = selected.prefab == target.prefab && source == target.source && target.key == selected.key
        ? replacement : std::string_view(selected.key);
      const auto &objects = state->document->objects();
      for(uint32_t i = 0; i < objects.size(); ++i) {
        const auto &object = objects[i];
        if(object.prefab == selected.prefab && key == object.key &&
           fs::u8path(state->document->sources()[object.source].path).lexically_normal().generic_u8string() == source) {
          state->selection = i;
          break;
        }
      }
    }
    prepare_rename_exchange(*state);
    return state;
  }

  void ScenePreview::prepare_rename_exchange(RenameState &state) const {
    state.exchange = snapshot().document;
  }

  void ScenePreview::swap_rename_state(RenameState &state) {
    scene_.restore_from(*state.document);
    state.document = std::move(state.exchange);
    undo_.swap(state.undo);
    redo_.swap(state.redo);
    source_originals_.swap(state.sources);
    original_.swap(state.original);
    std::swap(selected_, state.selection);
    std::swap(revision_, state.revision);
    std::swap(next_revision_, state.next_revision);
    std::swap(saved_revision_, state.saved_revision);
    std::swap(rename_epoch_, state.epoch);
    dragging_ = sdk::scene_end;
    add_component_type_ = UINT16_MAX;
    route_revision_.reset();
    ++three_d_epoch_;
    door_destinations_.clear();
    changed(true, {});
  }

  void ScenePreview::draw_rename(uint32_t index) {
    const auto &object = scene_.objects()[index];
    const auto source = fs::u8path(scene_.sources()[object.source].path).lexically_normal().generic_u8string();
    if(ImGui::SmallButton("Rename...")) rename_request_ = SceneRenameTarget{source, object.key, object.prefab};
    ImGui::SetItemTooltip("Rename %s key '%s' in %s and saved scene references, including closed scenes.",
                          object.prefab ? "prefab" : "entity", object.key, source.c_str());
  }
#endif

  ScenePreview::Revision ScenePreview::snapshot() const {
    return {scene_.snapshot_copy(), selected_, revision_};
  }

  void ScenePreview::record(std::vector<Revision> &stack, Revision revision) {
    if(stack.size() == 20) stack.erase(stack.begin());
    stack.push_back(std::move(revision));
  }

  void ScenePreview::undo_or_redo(bool redo) {
    auto &from = redo ? redo_ : undo_;
    if(from.empty()) return;
    record(redo ? undo_ : redo_, snapshot());
    const auto &state = from.back();
    scene_.restore_from(*state.document);
    selected_ = state.selection;
    revision_ = state.id;
    from.pop_back();
    dragging_ = sdk::scene_end;
    changed(true, {});
  }

  void ScenePreview::changed(bool ok, const sdk::SceneError &error) {
    if(ok) {
      markers_dirty_ = true;
      notice_.clear();
    } else notice_ = error.message;
  }

  void ScenePreview::draw_add_object(bool prefab) {
    if(ImGui::SmallButton(prefab ? "Add Prefab" : "Add Entity")) {
      object_key_.clear();
      base_key_.clear();
      ImGui::OpenPopup("New scene object");
    }
    if(!ImGui::BeginPopup("New scene object")) return;
    ImGui::InputText("Key", &object_key_);
    if(!prefab && ImGui::BeginCombo("Prefab", base_key_.empty() ? "None" : base_key_.c_str())) {
      if(ImGui::Selectable("None", base_key_.empty())) base_key_.clear();
      for(const auto &object : scene_.objects()) {
        if(!object.prefab) continue;
        ImGui::PushID(object.key);
        if(ImGui::Selectable(object.key, base_key_ == object.key)) base_key_ = object.key;
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    if(ImGui::Button("Create")) {
      const bool ok = edit([&](auto &error) { return scene_.add_object(object_key_, base_key_, prefab, error); });
      if(ok && !prefab) selected_ = static_cast<uint32_t>(scene_.objects().size() - 1);
      if(ok) ImGui::CloseCurrentPopup();
    }
    if(!notice_.empty()) ImGui::TextWrapped("%s", notice_.c_str());
    ImGui::EndPopup();
  }

  const sdk::SceneObject *ScenePreview::prefab_for(const sdk::SceneObject &object) const {
    if(!*object.base) return nullptr;
    const auto &objects = scene_.objects();
    const auto base = std::find_if(objects.begin(), objects.end(), [&](const auto &candidate) {
      return candidate.prefab && std::string_view(candidate.key) == object.base;
    });
    return base != objects.end() ? &*base : nullptr;
  }

  bool ScenePreview::draw_add_component(const fs::path &root, Documents &documents, uint32_t index,
                                        const sdk::ComponentInfo *chosen) {
    if(chosen) {
      add_component_type_ = chosen->id;
      const auto *builtin = sdk::find_component(chosen->name);
      const auto *bytes = builtin ? static_cast<const char *>(sdk::builtin_component_defaults(*builtin)) : nullptr;
      for(uint8_t i = 0; i < chosen->field_count; ++i) {
        const auto &field = chosen->fields[i];
        auto &draft = initial_fields_[i];
        draft = {};
        if(const auto *text = exported_default(registry_, chosen->name, field.name)) draft.default_value = *text;
        if(!draft.default_value && bytes) {
          const auto *native_field = sdk::find_field(*builtin, field.name);
          char value[sdk::max_value_text];
          if(native_field && native_field->type == field.type &&
             sdk::format_value(field.type, bytes + native_field->offset, value, sizeof(value)) >= 0)
            draft.default_value = value;
        }
        if(draft.default_value) draft.value = *draft.default_value;
      }
      notice_.clear();
      ImGui::OpenPopup("Add prefab component");
    }
    if(!ImGui::BeginPopup("Add prefab component")) return false;
    const auto *type = scene_.type(add_component_type_);
    if(!type) {
      ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
      return false;
    }
    ImGui::Text("Add %s", type->name);
    if(type->field_count) ImGui::TextDisabled("Check a field to set an initial override.");
    const auto *asset_field = std::string_view(type->name) == "Sprite" ? typed_field(*type, "asset", sdk::FieldType::Path) : nullptr;
    const DoorFields door(*type);
    for(uint8_t position = 0; position < type->field_count; ++position) {
      const auto i = door.display_index(*type, position);
      const auto &field = type->fields[i];
      auto &draft = initial_fields_[i];
      ImGui::PushID(i);
      ImGui::Checkbox(field.name, &draft.enabled);
      ImGui::SameLine();
      if(draft.default_value) {
        const auto &value = *draft.default_value;
        ImGui::TextDisabled("(%s, default: %s)", sdk::field_type_name(field.type), value.empty() ? "\"\"" : value.c_str());
      } else ImGui::TextDisabled("(%s, default unavailable)", sdk::field_type_name(field.type));
      if(draft.enabled) {
        ImGui::Indent();
        const auto picker = sprite_field(*type, field);
        if(picker != SpriteField::Other) {
          const SpritePreview *sprite = nullptr;
          if(asset_field) {
            const auto &asset = initial_fields_[asset_field - type->fields];
            const auto *stem = asset.enabled ? &asset.value : asset.default_value ? &*asset.default_value : nullptr;
            if(stem && stem->size() < sdk::path_field_size && sdk::valid_project_relative_path(*stem))
              sprite = &sprite_descriptor(root, *stem, true);
          }
          const auto *descriptor = sprite && !sprite->descriptor_error ? &sprite->descriptor : nullptr;
          if(picker == SpriteField::Clip) describe_clip(draft.value.c_str(), descriptor);
          else if(sprite && sprite->descriptor_error) ImGui::TextWrapped("%s", sprite->descriptor_error);
          if(const auto value = pick_sprite(documents, picker, draft.value.c_str(), descriptor)) draft.value.assign(*value);
        } else if(door.has(field)) {
          const char *scene = "";
          if(door.scene) {
            const auto &target = initial_fields_[door.scene - type->fields];
            if(target.enabled) scene = target.value.c_str();
            else if(target.default_value) scene = target.default_value->c_str();
          }
          if(const auto value = draw_door_field(root, documents, &field == door.scene, draft.value.c_str(),
                                               scene, door.scene_capacity(), true))
            draft.value.assign(*value);
        } else if(is_collision_category(*type, field)) {
          if(const auto choice = pick_collision_category(collision_categories_, draft.value.c_str()))
            draft.value = std::to_string(*choice);
        }
        if(field.choice_count) {
          if(const auto choice = pick_field_choice(field, draft.value.c_str())) draft.value = std::to_string(*choice);
        } else if(field.type == sdk::FieldType::Bool) {
          bool checked = false;
          if(draft.value.empty()) draft.value = "false";
          sdk::parse_value(field.type, draft.value.c_str(), &checked);
          if(ImGui::Checkbox("##initial value", &checked)) draft.value = checked ? "true" : "false";
        } else {
          ImGui::SetNextItemWidth(ImGui::GetFontSize() * 15);
          ImGui::InputText("##initial value", &draft.value);
        }
        ImGui::Unindent();
      }
      ImGui::PopID();
    }
    const bool attempted = ImGui::Button("Add");
    if(attempted) {
      const char *failed_field = nullptr;
      const bool ok = edit([&](auto &error) {
        if(!scene_.edit_component(index, type->id, true, error)) return false;
        for(uint8_t i = 0; i < type->field_count; ++i) {
          const auto &draft = initial_fields_[i];
          if(!draft.enabled) continue;
          const std::string_view text = draft.value;
          if(!scene_.edit_field(index, type->id, i, &text, error)) {
            failed_field = type->fields[i].name;
            return false;
          }
        }
        return true;
      });
      if(ok) ImGui::CloseCurrentPopup();
      else if(failed_field) notice_ = std::string(failed_field) + ": " + notice_;
    }
    ImGui::SameLine();
    if(ImGui::Button("Cancel")) {
      notice_.clear();
      ImGui::CloseCurrentPopup();
    }
    if(!notice_.empty()) ImGui::TextWrapped("%s", notice_.c_str());
    ImGui::EndPopup();
    return attempted; // A failed transaction can also invalidate the inspector's scene references.
  }

  void ScenePreview::draw_object(const fs::path &root, Documents &documents, uint32_t index) {
    const auto &entity = scene_.objects()[index];
    ImGui::TextWrapped("%s key: %s", entity.prefab ? "Prefab" : "Entity", entity.key);
    const bool editable = writable_ && entity.source == 0;
    std::array<const sdk::SceneComponent *, sdk::max_components> inherited{}, authored{};
    const auto collect = [&](const sdk::SceneObject &object, auto &components) {
      for(auto i = object.first_component; i != sdk::scene_end; i = scene_.component(i).next) {
        const auto &component = scene_.component(i);
        components[component.type] = &component;
      }
    };
    if(const auto *base = prefab_for(entity)) {
      collect(*base, inherited);
      ImGui::TextDisabled("Prefab: %s", entity.base);
    }
    collect(entity, authored);
    const auto &source = scene_.sources()[entity.source];
    if(entity.line) ImGui::TextWrapped("%s:%u", source.path, entity.line);
    if(!editable) ImGui::TextDisabled("Read-only source");
    if(*entity.name) ImGui::TextWrapped("Name.value: %s", entity.name);
    const sdk::ComponentInfo *chosen = nullptr;
    if(editable && ImGui::BeginCombo("##add component", "Add Component")) {
      for(uint16_t id = 0; id < types_.size(); ++id) {
        const auto *type = scene_.type(id);
        if(!type) break;
        if(inherited[id] || authored[id] || std::string_view(type->name) == "Name") continue;
        if(ImGui::Selectable(type->name)) chosen = type;
      }
      ImGui::EndCombo();
    }
    if(editable && entity.prefab) {
      if(draw_add_component(root, documents, index, chosen)) return;
    } else if(chosen) {
      edit([&](auto &error) { return scene_.edit_component(index, chosen->id, true, error); });
      return;
    }
    for(uint16_t id = 0; id < types_.size(); ++id) {
      const auto *type = scene_.type(id);
      if(!type) break;
      if(!inherited[id] && !authored[id]) continue;
      ImGui::PushID(id);
      ImGui::SeparatorText(type->name);
      if(editable && authored[id] && ImGui::SmallButton(inherited[id] ? "Remove local component overrides" : "Remove Component")) {
        edit([&](auto &error) { return scene_.edit_component(index, id, false, error); });
        ImGui::PopID();
        return;
      }
#ifndef __EMSCRIPTEN__
      const std::string_view type_name=type->name;
      const bool native_editor=!entity.prefab&&three_d()&&three_d_context_&&
        (type_name=="Transform3D"||type_name=="MeshRenderer3D"||type_name=="Camera3D"||type_name=="Light3D"||type_name=="Motion3D"||type_name=="Sprite3D"||type_name=="Ui3D");
      if(native_editor) {
        if(editable&&authored[id]&&authored[id]->first_field!=sdk::scene_end&&ImGui::TreeNode("Local field overrides")) {
          for(auto field=authored[id]->first_field;field!=sdk::scene_end;field=scene_.field(field).next) {
            const auto member=scene_.field(field).field;ImGui::PushID(member);
            ImGui::TextUnformatted(type->fields[member].name);ImGui::SameLine();
            if(ImGui::SmallButton("Use prefab / default")) {
              edit([&](auto &error) {return scene_.edit_field(index,id,member,nullptr,error);});
              ImGui::PopID();ImGui::TreePop();ImGui::PopID();return;
            }
            ImGui::PopID();
          }
          ImGui::TreePop();
        }
        ImGui::PopID();continue;
      }
#endif
      std::array<const char *, sdk::max_component_fields> values{};
      const auto apply = [&](const sdk::SceneComponent *component) {
        if(!component) return;
        for(auto i = component->first_field; i != sdk::scene_end; i = scene_.field(i).next) {
          const auto &field = scene_.field(i);
          values[field.field] = field.value;
        }
      };
      apply(authored[id]);
      const auto local = values;
      apply(inherited[id]);
      const SpritePreview *sprite = nullptr;
      if(std::string_view(type->name) == "Sprite") {
        if(const auto *asset = typed_field(*type, "asset", sdk::FieldType::Path)) {
          const auto i = asset - type->fields;
          const auto *stem = local[i] ? local[i] : values[i];
          if(stem && *stem) sprite = &sprite_descriptor(root, stem, true);
        }
      }
      const auto *descriptor = sprite && !sprite->descriptor_error ? &sprite->descriptor : nullptr;
      const DoorFields door(*type);
      const auto effective_door_value = [&](const sdk::FieldInfo *field) -> const char * {
        if(!field) return nullptr;
        const auto i = field - type->fields;
        if(local[i] || values[i]) return local[i] ? local[i] : values[i];
        const auto *value = exported_default(registry_, type->name, field->name);
        return value ? value->c_str() : nullptr;
      };
      const auto *target = effective_door_value(door.scene);
      for(uint8_t position = 0; position < type->field_count; ++position) {
        const auto i = door.display_index(*type, position);
        const auto &field = type->fields[i];
        const bool door_picker = door.has(field);
        char default_buffer[sdk::max_value_text];
        const auto *value = door_picker ? effective_door_value(&field) : local[i] ? local[i] : values[i];
        if(!value && (field.choice_count || field.type == sdk::FieldType::Bool))
          value = field_default(registry_, *type, field, default_buffer);
        const bool category = is_collision_category(*type, field);
        const char *text = value ? value : category ? "0" : "";
        ImGui::TextWrapped("%s: %s%s", field.name, value ? (*value ? value : "\"\"") : "Uses component default",
                          local[i] ? " (set here)" : values[i] ? " (inherited)" : value ? " (component default)" : "");
        if(field.choice_count) {
          uint32_t number;
          if(sdk::parse_value(field.type, text, &number))
            if(const auto *choice = scene_field_choice(field, number)) ImGui::TextDisabled("%s", choice->name);
        }
        if(category)
          if(const auto *label = collision_category_label(collision_categories_, text)) ImGui::TextDisabled("%s", label);
        const auto picker = sprite_field(*type, field);
        if(picker == SpriteField::Clip) describe_clip(text, descriptor);
        else if(picker == SpriteField::Asset && sprite && sprite->descriptor_error)
          ImGui::TextWrapped("%s", sprite->descriptor_error);
        ImGui::PushID(i);
        std::optional<std::string_view> selection;
        if(door_picker) selection = draw_door_field(root, documents, &field == door.scene, text,
                                                   target ? target : "", door.scene_capacity(), editable);
        else if(editable && picker != SpriteField::Other) selection = pick_sprite(documents, picker, text, descriptor);
        std::string category_value;
        if(editable && category) {
          if(const auto choice = pick_collision_category(collision_categories_, text)) {
            category_value = std::to_string(*choice);
            selection = category_value;
          }
        }
        if(editable && field.choice_count) {
          if(const auto choice = pick_field_choice(field, text)) {
            category_value = std::to_string(*choice);
            selection = category_value;
          }
        } else if(editable && field.type == sdk::FieldType::Bool) {
          bool checked = false;
          sdk::parse_value(field.type, text, &checked);
          if(ImGui::Checkbox("##bool value", &checked)) selection = checked ? "true" : "false";
        }
        if(!editable) { ImGui::PopID(); continue; }
        if(selection && (!local[i] || *selection != local[i])) {
          edit([&](auto &error) { return scene_.edit_field(index, id, i, &*selection, error); });
          ImGui::PopID();
          ImGui::PopID();
          return;
        }
        if(ImGui::SmallButton(door_picker || picker != SpriteField::Other || category || field.choice_count ||
                             field.type == sdk::FieldType::Bool ? "Edit text / Reset" : "Edit")) {
          draft_ = text;
          notice_.clear();
          ImGui::OpenPopup("Edit scene field");
        }
        bool attempted = false;
        if(ImGui::BeginPopup("Edit scene field")) {
          bool updated = false;
          ImGui::Text("%s (%s)", field.name, sdk::field_type_name(field.type));
          if(ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
          const bool enter = ImGui::InputText("##value", &draft_, ImGuiInputTextFlags_EnterReturnsTrue);
          const auto capacity = sdk::text_field_size(field.type);
          if(capacity && draft_.size() >= static_cast<size_t>(capacity))
            ImGui::TextWrapped("%s.%s can hold at most %d UTF-8 bytes.", type->name, field.name, capacity - 1);
          if(ImGui::Button("Set") || enter) {
            attempted = true;
            const std::string_view text = draft_;
            updated = edit([&](auto &error) { return scene_.edit_field(index, id, i, &text, error); });
          }
          if(!attempted && local[i]) {
            ImGui::SameLine();
            if(ImGui::Button("Reset")) {
              attempted = true;
              updated = edit([&](auto &error) { return scene_.edit_field(index, id, i, nullptr, error); });
            }
          }
          if(updated) ImGui::CloseCurrentPopup();
          else if(!notice_.empty()) ImGui::TextWrapped("%s", notice_.c_str());
          ImGui::EndPopup();
        }
        ImGui::PopID();
        if(attempted) { ImGui::PopID(); return; }
      }
      ImGui::PopID();
    }
  }

  void ScenePreview::prepare_scene(const Project &project) {
    if(!map_only_ && !loaded_) reload(project);
  }

  bool ScenePreview::ready(const Project &project) {
    if(map_only_) return true;
    prepare_scene(project);
    if(error_.empty()) return true;
    ImGui::TextWrapped("%s", error_.c_str());
    return false;
  }

  void ScenePreview::save_file(const Project &project, bool map) {
    finish_paint_stroke();
    if(!dirty(map)) return;
    if(!map) { save(project); return; }
    const auto path = project.root() / map_->path;
    try {
      if(scene_path(project.root(), map_->path.generic_u8string()) != path)
        throw std::runtime_error("Map path changed on disk; reload before saving.");
      const auto save_native = [&] {
        if(!map_->native.dirty()) return;
        if(!tiles().save(path, map_->save_error)) throw std::runtime_error(map_->save_error);
        map_->native.saved = map_->native.current;
      };
      if(map_->sidecar.dirty()) {
        const auto relative = map_->sidecar_path();
        const auto filename = project.root() / relative;
        const auto unchanged = [&] {
          std::string current;
          return map_->sidecar_original && scene_path(project.root(), relative.generic_u8string()) == filename &&
                 read_text(filename, current, map_sidecar_limit) && current == *map_->sidecar_original;
        };
        const char *changed = "Map sidecar changed on disk; revert before saving solidity overrides.";
        if(!unchanged()) throw std::runtime_error(changed);
        auto json = nlohmann::json::parse(*map_->sidecar_original);
        sdk::write_map_solidity(json, tiles().map()->bounds.w, tiles().solid_overrides());
        auto output = json.dump(2) + '\n';
        if(output.size() > map_sidecar_limit) throw std::runtime_error("Map sidecar exceeds the supported size limit.");
        auto directory = filename;
        directory += ".editor-save";
        const auto staged = directory / filename.filename();
        if(!fs::create_directory(directory)) throw std::runtime_error("Map sidecar save staging directory already exists.");
        struct Cleanup {
          const fs::path &file, &directory;
          ~Cleanup() { std::error_code error; fs::remove(file, error); fs::remove(directory, error); }
        } cleanup{staged, directory};
        std::ofstream out(staged, std::ios::binary);
        out.write(output.data(), static_cast<std::streamsize>(output.size()));
        out.close();
        if(!out) throw std::runtime_error("Could not write staged map sidecar.");
        if(!unchanged()) throw std::runtime_error(changed);
        if(map_->native.dirty()) save_native();
        else if(!tiles().unchanged(path)) throw std::runtime_error("Map changed on disk; revert before saving solidity overrides.");
        if(!unchanged()) throw std::runtime_error(changed);
        fs::rename(staged, filename);
        map_->sidecar_original = std::move(output);
        map_->sidecar.saved = map_->sidecar.current;
      } else save_native();
      map_->save_error.clear();
    } catch(const std::exception &error) { map_->save_error = error.what(); }
  }

  std::string ScenePreview::file_path(bool map) const { return map ? map_->path.generic_u8string() : path_; }

  void ScenePreview::revert_file(const Project &project, bool map) {
    if(map) discard_map(project);
    else reload(project);
  }

  ScenePreview::SpritePreview &ScenePreview::sprite_descriptor(const fs::path &root, std::string_view asset, bool inspect) {
    // The canvas uses cached data; visible inspector fields check each descriptor once per frame.
    const auto frame = ImGui::GetFrameCount();
    const auto found = sprite_previews_.find(asset);
    if(found != sprite_previews_.end() && (!inspect || found->second.checked_frame == frame)) return found->second;
    auto &preview = found == sprite_previews_.end() ? sprite_previews_[std::string(asset)] : found->second;
    preview.checked_frame = frame;
    fs::path path;
    try { path = scene_path(root, std::string(asset) + ".sprite.json"); }
    catch(const std::system_error &) {} // An authored byte string need not be a valid filesystem path.
    catch(const std::range_error &) {}
    std::error_code error;
    const auto modified = path.empty() ? fs::file_time_type::min() : fs::last_write_time(path, error);
    const auto size = path.empty() || error ? uintmax_t(-1) : fs::file_size(path, error);
    if(found != sprite_previews_.end() && preview.modified == modified && preview.descriptor_size == size) return preview;
    preview.modified = modified;
    preview.descriptor_size = size;
    preview.descriptor = {};
    maps_.retire_image(std::move(preview.image));
    preview.image_attempted = false;
    std::string text;
    preview.descriptor_error = !read_text(path, text) ? "Sprite descriptor is missing or unreadable." :
      sdk::read_sprite_clips(nlohmann::json::parse(text, nullptr, false), preview.descriptor);
    return preview;
  }

  const ScenePreview::SpritePreview &ScenePreview::sprite_preview(const fs::path &root, std::string_view asset) {
    auto &preview = sprite_descriptor(root, asset, false);
    if(preview.image_attempted || preview.descriptor_error) return preview;
    preview.image_attempted = true;
    std::ifstream input(scene_path(root, preview.descriptor.image), std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if(size <= 0 || size > 16 * 1024 * 1024) return preview;
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if(input.seekg(0).read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(size)))
      preview.image.load_png(renderer_, bytes);
    return preview;
  }

  const ScenePreview::DoorDestination &ScenePreview::door_destination(const fs::path &root, std::string_view path, bool refresh) {
    const auto now = ImGui::GetTime();
    const auto found = door_destinations_.find(path);
    const bool first = found == door_destinations_.end();
    auto &destination = first ? door_destinations_[std::string(path)] : found->second;
    if(!first && !refresh && now < destination.next_check) return destination;
    destination.next_check = now + 1.0;

    const auto stamp = [&](std::string_view name) {
      DoorSourceStamp source;
      try { source.file = scene_path(root, name); }
      catch(const std::system_error &) {}
      catch(const std::range_error &) {}
      if(!source.file.empty()) {
        std::error_code error;
        source.modified = fs::last_write_time(source.file, error);
        if(!error) source.size = fs::file_size(source.file, error);
      }
      return source;
    };
    // Include attempted reads so repairing a missing include invalidates the cached error, too.
    if(!first && std::all_of(destination.sources.begin(), destination.sources.end(), [&](const auto &source) {
      return stamp(source.first) == source.second;
    })) return destination;
    destination.sources.clear();
    destination.arrivals.clear();
    destination.error.clear();
    constexpr std::string_view suffix = ".scene";
    if(path.size() <= suffix.size() || path.substr(path.size() - suffix.size()) != suffix) {
      destination.error = "Expected a project-relative .scene path.";
      return destination;
    }

    struct DestinationReader {
      decltype(stamp) &stamp_file;
      DoorDestination &destination;
      std::deque<std::string> contents;
    } files{stamp, destination, {}};
    const auto read = [](void *context, std::string_view name, std::string_view &text) {
      auto &files = *static_cast<DestinationReader *>(context);
      const auto &source = files.destination.sources.emplace_back(std::string(name), files.stamp_file(name));
      auto &buffer = files.contents.emplace_back();
      if(!read_text(source.second.file, buffer)) return false;
      text = buffer;
      return true;
    };
    sdk::SceneDocument target(scene_authoring_limits(types_.data(), type_count_));
    sdk::SceneError error;
    const auto count = static_cast<uint16_t>(registry_.at("components").size());
    if(!sdk::read_scene_authoring(target, path, {&files, read}, error, types_.data(), count)) {
      destination.error = scene_diagnostic(error);
      return destination;
    }

    uint16_t transform = 0;
    while(const auto *type = target.type(transform)) {
      if(std::string_view(type->name) == "Transform2D") break;
      ++transform;
    }
    const auto has_transform = [&](const sdk::SceneObject &object) {
      for(auto i = object.first_component; i != sdk::scene_end; i = target.component(i).next)
        if(target.component(i).type == transform) return true;
      return false;
    };
    std::vector<std::string_view> transformed_prefabs;
    for(const auto &object : target.objects())
      if(object.prefab && has_transform(object)) transformed_prefabs.emplace_back(object.key);
    std::sort(transformed_prefabs.begin(), transformed_prefabs.end());
    std::map<std::string_view, bool> named;
    for(const auto &object : target.objects()) {
      if(object.prefab || !*object.name) continue;
      const bool positioned = has_transform(object) ||
        std::binary_search(transformed_prefabs.begin(), transformed_prefabs.end(), std::string_view(object.base));
      if(!named.emplace(object.name, positioned).second) {
        destination.error = std::string(target.sources()[object.source].path) + ':' + std::to_string(object.line) +
                            ": duplicate entity name: " + object.name;
        return destination;
      }
    }
    for(const auto &[name, positioned] : named)
      if(positioned) destination.arrivals.emplace_back(name);
    return destination;
  }

  std::optional<std::string_view> ScenePreview::draw_door_field(const fs::path &root, Documents &documents,
                                                               bool scene_field, const char *value, const char *scene,
                                                               int scene_capacity, bool editable) {
    const auto *destination = *scene && std::string_view(scene).size() < static_cast<size_t>(scene_capacity) &&
      sdk::valid_project_relative_path(scene)
      ? &door_destination(root, scene) : nullptr;
    const bool valid_scene = destination && destination->error.empty();
    const auto capacity = scene_field ? scene_capacity : sdk::string_field_size;
    if(std::string_view(value).size() >= static_cast<size_t>(capacity))
      ImGui::TextWrapped("Door.%s can hold at most %d UTF-8 bytes.", scene_field ? "scene" : "arrival", capacity - 1);
    else if(scene_field && *value && !sdk::valid_project_relative_path(value))
      ImGui::TextWrapped("Door.scene must be a project-relative path using /.");
    else if(scene_field && destination && !valid_scene)
      ImGui::TextWrapped("Destination scene: %s", destination->error.c_str());
    else if(!scene_field && *value) {
      if(!valid_scene) ImGui::TextWrapped("Cannot resolve this arrival without a valid destination scene.");
      else if(!std::binary_search(destination->arrivals.begin(), destination->arrivals.end(), value))
        ImGui::TextWrapped("No entity with this name and Transform2D in the saved destination scene.");
    }
    if(!editable) return std::nullopt;
    const char *blank = scene_field ? "No destination scene (blank)" : "No arrival name (blank)";
    return pick_string(blank, value, [&](const auto &option) {
      if(scene_field) {
        if(ImGui::IsWindowAppearing()) documents.refresh_files();
        for(const auto &path : documents.scene_paths()) option(path);
        if(documents.scene_paths().empty()) ImGui::TextDisabled("No .scene files found.");
      } else {
        if(destination && ImGui::IsWindowAppearing()) door_destination(root, scene, true);
        if(!destination || !destination->error.empty()) {
          ImGui::TextDisabled("Choose a valid destination scene to list arrivals.");
        } else {
          for(const auto &name : destination->arrivals) option(name);
          if(destination->arrivals.empty()) ImGui::TextDisabled("No named entities with Transform2D in the saved scene.");
        }
      }
    }, capacity);
  }

  bool ScenePreview::show_solid_overlay() const {
    return (paint_mode() && map_->solid_brush) || shown_tile_property_ == "solid";
  }

  const sdk::TilesetDescriptor::Assignments *ScenePreview::shown_tile_property() const {
    const std::string_view name = show_solid_overlay() ? "solid" : std::string_view(shown_tile_property_);
    if(name.empty()) return nullptr;
    const auto found = map_->tile_properties.find(name);
    return found == map_->tile_properties.end() ? nullptr : &found->second;
  }

  bool ScenePreview::can_validate_route() const {
    return !map_only_ && tiles().map() && map_->tile_properties.find("path") != map_->tile_properties.end();
  }

  void ScenePreview::refresh_route() {
    const std::array<uint64_t, 3> revisions{revision_, map_->revision, map_->load_revision};
    if(route_revision_ == revisions) return;
    route_revision_ = revisions;
    route_cells_.clear();
    if(markers_dirty_) refresh_markers();

    const auto &map = *tiles().map();
    const auto &objects = scene_.objects();
    const auto endpoint = [&](std::string_view name, sdk::RouteCell &cell) -> const char * {
      const bool spawn = name == "spawn";
      const auto marker = std::find_if(markers_.begin(), markers_.end(), [&](const auto &marker) {
        return objects[marker.object].name == name;
      });
      if(marker == markers_.end())
        return spawn ? "No entity named 'spawn' with Transform2D." : "No entity named 'goal' with Transform2D.";
      if(sdk::centered_route_cell(map.bounds.w, map.bounds.h, map.tile_size(), marker->x, marker->y, cell))
        return nullptr;
      if(cell.x < 0)
        return spawn ? "'spawn' is outside the map." : "'goal' is outside the map.";
      return spawn ? "Center 'spawn' on its tile." : "Center 'goal' on its tile.";
    };
    sdk::RouteCell spawn{-1, -1}, goal{-1, -1};
    if(const auto *error = endpoint("spawn", spawn)) {
      route_issue_ = {error, spawn};
      return;
    }
    if(const auto *error = endpoint("goal", goal)) {
      route_issue_ = {error, goal};
      return;
    }
    const auto &property = map_->tile_properties.find("path")->second;
    route_issue_ = sdk::trace_route(map.bounds.w, map.bounds.h, spawn, goal, [&](sdk::RouteCell cell) {
      const auto index = size_t(cell.y) * map.bounds.w + cell.x;
      for(const auto &entry : map.layers) {
        const auto id = entry.second.tiles[index];
        if(id && property.test(id)) return true;
      }
      return false;
    }, [&](sdk::RouteCell cell) { route_cells_.push_back(cell); });
    if(route_issue_.message) route_cells_.clear();
  }

  void ScenePreview::draw_viewport(const Project &project, ImGuiKey frame_key, ImGuiKey pan_key) {
    for(auto &[path, document] : maps_.documents_)
      if(document->stroke_owner && document->stroke_owner != this) document->finish_stroke();
    const auto reload_view = [&] {
      if(map_only_ || !dirty(true)) discard_map(project);
      if(!map_only_) reload(project);
    };
    ImGui::BeginDisabled(dirty(map_only_));
    if(ImGui::SmallButton("Reload")) reload_view();
    ImGui::EndDisabled();
    if(dirty(map_only_)) ImGui::SetItemTooltip("Save or use File > Revert before reloading.");
    if(!ready(project)) return;
    if(!map_only_) {
      ImGui::SameLine();
      if(ImGui::SmallButton(three_d() ? "3D View###scene mode" : "2D View###scene mode")) set_three_d(!three_d());
    }
    if(three_d()) {
#ifndef __EMSCRIPTEN__
      if(three_d_context_) draw_three_d(project, frame_key, pan_key);
      else ImGui::TextWrapped("Native 3D rendering requires the editor's shared 3D preview context.");
#else
      ImGui::TextWrapped("3D scene rendering, mesh placement and 3D numeric authoring are available in the desktop editor, not the browser. Switch to 2D View for map authoring.");
#endif
      return;
    }
    prepare_map(project);
    ImGui::SameLine();
    const bool frame = !map_only_ && ImGui::SmallButton("Frame");
    if(!map_only_) {
      ImGui::SetItemTooltip("Frame Selection (%s)", ImGui::GetKeyName(frame_key));
      ImGui::SameLine();
    }
    const bool fit = ImGui::SmallButton(map_only_ ? "Fit Map" : "Fit Screen");
    ImGui::SameLine();
    if(ImGui::SmallButton("View")) {
      std::copy_n(screen_size_, 2, screen_draft_);
      ImGui::OpenPopup("Viewport options");
    }
    if(ImGui::BeginPopup("Viewport options")) {
      ImGui::Checkbox("Grid", &show_grid_);
      if(!map_only_) {
        const bool route_available = can_validate_route();
        ImGui::BeginDisabled(!route_available && !show_route_);
        ImGui::Checkbox("Validate Route", &show_route_);
        ImGui::EndDisabled();
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
          ImGui::SetTooltip("Trace from 'spawn' to 'goal' using the saved 'path' tile property on all layers.\nUses the current scene and tile edits without saving.");
        ImGui::Checkbox("Snap", &snap_);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5);
        if(ImGui::InputInt("Grid px", &grid_size_, 0, 0)) grid_size_ = std::clamp(grid_size_, 1, 512);
        ImGui::SetItemTooltip("Entity grid and snapping in world pixels. In Paint mode the grid follows the tileset.");
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
        ImGui::InputInt2("Game width / height", screen_draft_);
        if(ImGui::Button("Apply Game Size")) {
          for(int i = 0; i < 2; ++i) screen_size_[i] = std::clamp(screen_draft_[i], 96, 4096);
        }
      }
      ImGui::SeparatorText("Show Tile Property");
      if(tiles().map()) {
        static const std::string solid_property = "solid";
        const auto *shown = shown_tile_property_ == "solid" || map_->tile_properties.count(shown_tile_property_)
          ? shown_tile_property_.c_str() : "";
        if(const auto selection = pick_string("Off", shown, [&](const auto &option) {
          option(solid_property);
          for(const auto &entry : map_->tile_properties)
            if(entry.first != "solid") option(entry.first);
        })) shown_tile_property_.assign(*selection);
        ImGui::TextDisabled("Checks all layers, including hidden ones.");
      } else ImGui::TextDisabled("No tile properties on this map.");
      ImGui::EndPopup();
    }
    const char *paint_hint = nullptr;
    if(tiles().map()) {
      ImGui::SameLine();
      if(ImGui::SmallButton(map_->paint ? "Paint: on###paint" : "Paint: off###paint")) {
        finish_paint_stroke();
        map_->paint = !map_->paint;
        map_->paint_initialized = true;
        dragging_ = sdk::scene_end;
      }
      if(!map_->paint) {
        ImGui::SetItemTooltip("%s", map_only_ ? "Turn on to paint tiles instead of panning." :
                                               "Turn on to paint tiles instead of moving entities.");
      } else {
        if(!map_->solid_brush && !paint_problem()) {
          const auto &layer = tiles().map()->layer_order[map_->layer];
          if(map_->terrain_brush) ImGui::SetItemTooltip("Terrain %s -> %s", map_->terrain_brush->name.c_str(), layer.c_str());
          else if(map_->brush == 0) ImGui::SetItemTooltip("Eraser -> %s", layer.c_str());
          else ImGui::SetItemTooltip("Tile %d -> %s", map_->brush, layer.c_str());
        }
        using Override = sdk::SolidOverride;
        const std::pair<const char *, std::optional<Override>> brushes[] = {
          {"Tiles", std::nullopt}, {"Solid", Override::Solid}, {"Walkable", Override::Walkable},
          {"Inherit", Override::Inherit}
        };
        const char *label = map_->terrain_brush ? "Terrain" : "Tiles";
        for(const auto &[name, mode] : brushes) if(mode == map_->solid_brush && !map_->terrain_brush) label = name;
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7);
        if(ImGui::BeginCombo("##map brush", label)) {
          for(const auto &[name, mode] : brushes)
            if(ImGui::Selectable(name, mode == map_->solid_brush && !map_->terrain_brush)) {
              finish_paint_stroke();
              map_->solid_brush = mode;
              map_->terrain_brush.reset();
              map_->terrain_error.clear();
            }
          for(const auto &set : map_->terrains) {
            ImGui::PushID(&set);
            if(ImGui::BeginMenu(set.name.c_str())) {
              if(ImGui::MenuItem("No terrain (transition eraser)")) select_terrain_brush(set, 0);
              for(size_t color = 0; color < set.colors.size(); ++color)
                if(ImGui::MenuItem(set.colors[color].name.c_str())) select_terrain_brush(set, static_cast<uint8_t>(color + 1));
              ImGui::EndMenu();
            }
            ImGui::PopID();
          }
          ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("Choose tile/solidity mode or a saved terrain set and color. Author terrain tags in Tilesets.");
        if(map_->terrain_brush) {
          const auto &set = *map_->terrain_brush;
          ImGui::SameLine();
          ImGui::TextDisabled("%s / %s", set.name.c_str(), map_->terrain_color ? set.colors[map_->terrain_color - 1].name.c_str() : "No terrain");
        }
        draw_tool_bar();
        paint_hint = paint_problem();
      }
    }
    ImGui::SameLine();
    const bool map_status = map_only_ || paint_mode();
    ImGui::TextDisabled("%s", map_status ? (tiles().map() ? (dirty(true) ? "Map unsaved" : "Map saved") : "Map unavailable") :
                                          (dirty(false) ? "Scene unsaved" : "Scene saved"));
    if(paint_hint) ImGui::TextWrapped("%s", paint_hint);
    if(!map_->terrain_error.empty()) ImGui::TextWrapped("%s", map_->terrain_error.c_str());
    if(!notice_.empty()) ImGui::TextWrapped("%s", notice_.c_str());
    if(!map_->metadata_error.empty()) ImGui::TextWrapped("%s", map_->metadata_error.c_str());
    if(!map_->save_error.empty()) ImGui::TextWrapped("%s", map_->save_error.c_str());
    draw_canvas(project.root(), frame, fit, frame_key, pan_key);
  }

  void ScenePreview::draw_objects(const Project &project, bool prefabs, Documents &documents) {
    if(map_only_) {
      ImGui::TextDisabled("Entities and prefabs belong to scene tabs.");
      return;
    }
    if(!ready(project)) return;
    if(writable_) draw_add_object(prefabs);
    if(!notice_.empty()) ImGui::TextWrapped("%s", notice_.c_str());
    bool empty = true;
    for(uint32_t i = 0; i < scene_.objects().size(); ++i) {
      const auto &entity = scene_.objects()[i];
      if(entity.prefab != prefabs) continue;
      empty = false;
      ImGui::PushID(entity.key);
      const char *label = *entity.name ? entity.name : entity.key;
      if(prefabs) {
        const bool expanded = ImGui::TreeNodeEx("object", ImGuiTreeNodeFlags_SpanLabelWidth | ImGuiTreeNodeFlags_FramePadding, "%s", label);
#ifndef __EMSCRIPTEN__
        const auto &style = ImGui::GetStyle();
        const float button_width = ImGui::CalcTextSize("Rename...").x + 2 * style.FramePadding.x;
        if(ImGui::GetItemRectMax().x + style.ItemSpacing.x + button_width <=
           ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x) ImGui::SameLine();
        draw_rename(i);
#endif
        if(expanded) {
#ifndef __EMSCRIPTEN__
          if(three_d() && three_d_context_) draw_three_d_inspector(project.root(), i);
#endif
          draw_object(project.root(), documents, i);
          ImGui::TreePop();
        }
      } else if(ImGui::Selectable(label, selected_ == i)) selected_ = i;
      ImGui::PopID();
    }
    if(empty) ImGui::TextDisabled("%s", prefabs ? "No prefabs." : "No placed entities.");
    if(!prefabs && selected_ != sdk::scene_end) {
      ImGui::PushID(scene_.objects()[selected_].key);
      const uint32_t index = selected_;
#ifndef __EMSCRIPTEN__
      draw_rename(index);
#endif
      if(writable_ && scene_.objects()[index].source == 0) {
        if(ImGui::SmallButton("Duplicate")) { object_key_.clear(); ImGui::OpenPopup("Duplicate entity"); }
        if(ImGui::BeginPopup("Duplicate entity")) {
          ImGui::InputText("New key", &object_key_);
          if(ImGui::Button("Create copy") && edit([&](auto &error) { return scene_.duplicate_entity(index, object_key_, error); })) {
            selected_ = static_cast<uint32_t>(scene_.objects().size() - 1);
            ImGui::CloseCurrentPopup();
          }
          ImGui::EndPopup();
        }
        ImGui::SameLine();
        if(ImGui::SmallButton("Delete") && edit([&](auto &error) { return scene_.delete_entity(index, error); })) {
          selected_ = sdk::scene_end;
          ImGui::PopID();
          return;
        }
      }
      if(selected_ != index) { ImGui::PopID(); return; }
      ImGui::SeparatorText(*scene_.objects()[selected_].name ? scene_.objects()[selected_].name : scene_.objects()[selected_].key);
#ifndef __EMSCRIPTEN__
      if(three_d() && three_d_context_) draw_three_d_inspector(project.root(), selected_);
#endif
      draw_object(project.root(), documents, selected_);
      ImGui::PopID();
    }
  }

  void ScenePreview::refresh_layers(const Project &project) {
    finish_paint_stroke();
    map_->loaded = true;
    ++map_->load_revision;
    map_->tileset.clear();
    map_->metadata_error.clear();
    map_->tile_properties.clear();
    map_->terrains.clear();
    map_->sidecar_writable = false;
    const auto path = scene_path(project.root(), map_->path.generic_u8string());
    map_->writable = !path.empty() && path == project.root() / map_->path;
    if(path.empty() && !tiles().map()) {
      if(map_only_) tiles().load(renderer_, {}, {}, {});
      return;
    }

    fs::path atlas;
    std::string transparent;
    int tile_size = blit::default_tile_size;
    const auto sidecar = map_->sidecar_path();
    const auto sidecar_file = scene_path(project.root(), sidecar.generic_u8string());
    std::string sidecar_text;
    nlohmann::json association;
    std::vector<sdk::TileAnimation> animations;
    try {
      if(!read_text(sidecar_file, sidecar_text, map_sidecar_limit))
        throw std::runtime_error("Missing or unreadable " + sidecar.generic_u8string());
      association = nlohmann::json::parse(sidecar_text);
      const auto relative = association.at("tileset").get<std::string>();
      std::string text;
      constexpr std::string_view suffix = ".tileset.json";
      if(relative.size() <= suffix.size() || relative.compare(relative.size() - suffix.size(), suffix.size(), suffix) != 0 ||
         !read_text(scene_path(project.root(), relative), text, map_sidecar_limit))
        throw std::runtime_error("Cannot read tileset descriptor: " + relative);
      map_->tileset = fs::u8path(relative).lexically_normal().generic_u8string();
      sdk::TilesetDescriptor tileset;
      if(const auto error = sdk::read_tileset_descriptor(nlohmann::json::parse(text), tileset))
        throw std::runtime_error(error);
      tile_size = tileset.tile_size;
      atlas = scene_path(project.root(), tileset.image);
      if(atlas.empty()) throw std::runtime_error("Cannot read tileset image: " + tileset.image);
      transparent = std::move(tileset.transparent);
      map_->tile_properties = std::move(tileset.properties);
      animations = std::move(tileset.animations);
      map_->terrains = std::move(tileset.terrains);
    } catch(const std::exception &error) {
      map_->metadata_error = "Map tileset: " + std::string(error.what());
      atlas.clear();
    }
    maps_.retire_image(tiles().release_atlas());
    tiles().load(renderer_, path, atlas, transparent, tile_size, std::move(animations));
    if(const auto *map = tiles().map(); map && association.is_object()) {
      const char *error = nullptr;
      if(!map_->sidecar_original) {
        error = sdk::read_map_solidity(association, map->bounds.w, map->bounds.h, tiles().solid_overrides());
        if(!error) map_->sidecar_original = std::move(sidecar_text);
      } else if(sidecar_text != *map_->sidecar_original) {
        error = "Map sidecar changed on disk; reload to read its solidity overrides.";
      }
      if(error) {
        if(!map_->metadata_error.empty()) map_->metadata_error += '\n';
        map_->metadata_error += error;
      } else map_->sidecar_writable = sidecar_file == project.root() / sidecar;
    }
    if(map_->brush > tiles().tile_count()) map_->brush = -1;
    if(map_->terrain_brush) {
      const auto &previous = *map_->terrain_brush;
      const auto set = std::find_if(map_->terrains.begin(), map_->terrains.end(), [&](const auto &entry) { return entry.name == previous.name; });
      int selected_color = map_->terrain_color ? -1 : 0;
      if(set != map_->terrains.end() && map_->terrain_color) {
        const auto &name = previous.colors[map_->terrain_color - 1].name;
        for(size_t i = 0; i < set->colors.size(); ++i)
          if(set->colors[i].name == name) { selected_color = int(i) + 1; break; }
      }
      if(set != map_->terrains.end() && selected_color >= 0) {
        map_->terrain_brush = *set;
        map_->terrain_color = static_cast<uint8_t>(selected_color);
      } else {
        map_->terrain_brush.reset();
        map_->terrain_error = "The selected terrain set or color changed. Choose the terrain brush again in Tilesets or the viewport.";
      }
    }
  }

  void ScenePreview::map_history(bool redo) {
    finish_paint_stroke();
    auto &from = redo ? map_->redo : map_->undo;
    if(from.empty()) return;
    auto change = std::move(from.back());
    from.pop_back();
    auto &map = *tiles().map();
    if(!change.cells.empty()) {
      if(change.solidity) {
        auto &overrides = tiles().solid_overrides();
        for(auto &cell : change.cells) std::swap(overrides[cell.cell], cell.solidity);
      } else {
        auto &layer = map.layers.at(map.layer_order[change.layer]);
        for(auto &cell : change.cells) {
          std::swap(layer.tiles[cell.cell], cell.tile);
          std::swap(layer.transforms[cell.cell], cell.transform);
        }
      }
    } else if(change.solidity) {
      std::swap(tiles().solid_overrides()[change.cell], *change.solidity);
    } else if(change.order) {
      std::swap(map.layers.at(map.layer_order[change.layer]).layer, *change.order);
    } else if(change.added_layer.empty()) {
      auto &layer = map.layers.at(map.layer_order[change.layer]);
      std::swap(layer.tiles[change.cell], change.tile);
      std::swap(layer.transforms[change.cell], change.transform);
    } else if(redo) {
      tiles().append_layer(change.added_layer);
      map_->layer = map.layer_order.size() - 1;
    } else {
      tiles().pop_layer();
      map_->layer = change.layer;
    }
    std::swap(map_->revision, change.revision);
    std::swap(map_->edit_file(change).current, change.file_revision);
    (redo ? map_->undo : map_->redo).push_back(std::move(change));
    map_->save_error.clear();
    map_->order_error = false;
  }

  const char *ScenePreview::paint_problem() const {
    if(!map_->writable) return "This map is read-only.";
    if(map_->solid_brush) return map_->sidecar_writable ? nullptr : "The map sidecar is not editable; check its path and contents.";
    const int count = tiles().tile_count();
    if(map_->terrain_brush) {
      if(!count) return "Terrain painting needs a valid tileset PNG atlas.";
      for(const auto &tile : map_->terrain_brush->tiles)
        if(tile.cell > count) return "A terrain variant is outside this map's atlas. Save and reselect its tileset brush.";
    }
    const auto *map = tiles().map();
    if(map->layer_order.empty()) return "This map has no layers.";
    const bool no_tile = !map_->terrain_brush && (map_->brush < 0 ||
      std::any_of(map_->stamp.tiles.begin(), map_->stamp.tiles.end(), [count](uint8_t tile) { return tile > count; }));
    if(map_->layer >= map->layer_order.size())
      return no_tile ? "Pick a tile in Tilesets and a layer in Layers." : "Pick a paint target in Layers.";
    if(!tiles().visible(map_->layer))
      return no_tile ? "Show the target layer and pick a tile in Tilesets." : "Show the target layer in Layers to paint.";
    return no_tile ? "Pick a tile or Eraser in Tilesets, or right-click the map to pick one." : nullptr;
  }

  int32_t ScenePreview::paint_index(double x, double y) const {
    auto *map = tiles().map();
    if(!map) return -1;
    const auto world = map->pixel_size();
    if(!(x >= 0 && x < world.w && y >= 0 && y < world.h)) return -1;
    return map->tile_index(map->cell_at({static_cast<int>(x), static_cast<int>(y)}));
  }

  const char *ScenePreview::solid_brush_status(double x, double y) const {
    if(!map_->solid_brush) return nullptr;
    const auto index = paint_index(x, y);
    if(index < 0) return nullptr;
    switch(sdk::solid_override_at(tiles().solid_overrides(), index)) {
      case sdk::SolidOverride::Solid: return "Solid override";
      case sdk::SolidOverride::Walkable: return "Walkable override";
      default: return "Inherits tileset solidity";
    }
  }

  void ScenePreview::paint_cell(double x, double y) {
    auto *map = tiles().map();
    const auto index = paint_index(x, y);
    if(index < 0 || paint_problem() || !owns_paint_stroke()) return;
    const auto cell = static_cast<size_t>(index);
    if(map_->solid_brush) {
      auto &cells = tiles().solid_overrides();
      const auto previous = sdk::solid_override_at(cells, cell);
      if(previous == *map_->solid_brush) return;
      if(cells.empty()) cells.resize(size_t(map->bounds.w) * map->bounds.h);
      map_->record_paint({cell, 0, 0, previous});
      cells[cell] = *map_->solid_brush;
      return;
    }
    auto &layer = map->layers.at(map->layer_order[map_->layer]);
    if(map_->terrain_brush) {
      std::array<sdk::TerrainPaintChange, 9> changes;
      size_t count = 0;
      const char *error = nullptr;
      sdk::TerrainPaintIssue issue;
      if(!sdk::plan_terrain_paint(*map_->terrain_brush, layer.tiles.data(), layer.transforms.data(),
          map->bounds.w, map->bounds.h, int(cell % map->bounds.w), int(cell / map->bounds.w),
          map_->terrain_color, changes, count, error, &issue)) {
        map_->terrain_error = "Terrain '" + map_->terrain_brush->name + "': " + (error ? error : "Terrain paint failed.");
        if(std::any_of(issue.colors.begin(), issue.colors.end(), [](uint8_t color) { return color != 0; })) {
          map_->terrain_error += " Cell (" + std::to_string(issue.cell % map->bounds.w) + ", " +
            std::to_string(issue.cell / map->bounds.w) + ") needs a tile tagged " +
            describe_terrain_tags(*map_->terrain_brush, issue.colors) + ". Tilesets lists every missing combination.";
        }
        return;
      }
      map_->terrain_error.clear();
      for(size_t i = 0; i < count; ++i) {
        const auto &change = changes[i];
        map_->record_paint({change.cell, layer.tiles[change.cell], layer.transforms[change.cell]});
        layer.tiles[change.cell] = change.tile;
        layer.transforms[change.cell] = change.transform;
      }
      return;
    }
    const int cx = int(cell % map->bounds.w), cy = int(cell / map->bounds.w);
    if(map_->stroke_x < 0) { map_->stroke_x = cx; map_->stroke_y = cy; }
    int anchor_x = cx, anchor_y = cy;
    stroke_anchor(map_->stamp, map_->stroke_x, map_->stroke_y, cx, cy, anchor_x, anchor_y);
    visit_stamp(map_->stamp, map->bounds.w, map->bounds.h, anchor_x, anchor_y,
                [&](size_t target, uint8_t tile) { paint_tile(target, tile); });
  }

  void ScenePreview::paint_tile(size_t cell, uint8_t tile) {
    auto &layer = tiles().map()->layers.at(tiles().map()->layer_order[map_->layer]);
    if(layer.tiles[cell] == tile && !layer.transforms[cell]) return;
    map_->record_paint({cell, layer.tiles[cell], layer.transforms[cell]});
    layer.tiles[cell] = tile;
    layer.transforms[cell] = 0;
  }

  // Rectangle and fill commit as one undo step. Solidity and terrain brushes dab
  // every covered cell; tile brushes repeat the stamp across the area.
  void ScenePreview::paint_rectangle(int x0, int y0, int x1, int y1) {
    auto *map = tiles().map();
    if(!map || paint_problem()) return;
    begin_paint_stroke();
    const int size = map->tile_size();
    if(map_->solid_brush || map_->terrain_brush) {
      for(int y = std::max(0, std::min(y0, y1)); y <= std::min(map->bounds.h - 1, std::max(y0, y1)) && map_->terrain_error.empty(); ++y)
        for(int x = std::max(0, std::min(x0, x1)); x <= std::min(map->bounds.w - 1, std::max(x0, x1)) && map_->terrain_error.empty(); ++x)
          paint_cell((x + .5) * size, (y + .5) * size);
    } else visit_rectangle(map_->stamp, map->bounds.w, map->bounds.h, x0, y0, x1, y1,
                           [&](size_t cell, uint8_t tile) { paint_tile(cell, tile); });
    finish_paint_stroke();
  }

  void ScenePreview::paint_fill(int x, int y) {
    auto *map = tiles().map();
    if(!map || paint_problem() || x < 0 || y < 0 || x >= map->bounds.w || y >= map->bounds.h) return;
    const auto &layer = map->layers.at(map->layer_order[map_->layer]);
    // Collect first: painting changes the tiles the flood compares against.
    std::vector<std::pair<size_t, uint8_t>> region;
    visit_flood(layer.tiles.data(), layer.transforms.data(), map->bounds.w, map->bounds.h, x, y, map_->stamp,
                map_->flood_queue, map_->flood_seen, [&](size_t cell, uint8_t tile) { region.emplace_back(cell, tile); });
    begin_paint_stroke();
    const int size = map->tile_size();
    for(const auto &[cell, tile] : region) {
      if(!map_->terrain_error.empty()) break;
      if(map_->solid_brush || map_->terrain_brush) paint_cell((cell % map->bounds.w + .5) * size, (cell / map->bounds.w + .5) * size);
      else paint_tile(cell, tile);
    }
    finish_paint_stroke();
  }

  void ScenePreview::paint_input(bool hovered, bool painting, bool active, bool released, double x, double y) {
    using Tool = MapDocument::Tool;
    const auto *map = tiles().map();
    const auto &io = ImGui::GetIO();
    const int cell_x = map ? int(std::floor(x / map->tile_size())) : 0;
    const int cell_y = map ? int(std::floor(y / map->tile_size())) : 0;
    if(hovered && !io.WantTextInput && !io.KeyCtrl) {
      const std::pair<ImGuiKey, Tool> shortcuts[] = {{ImGuiKey_B, Tool::Pencil}, {ImGuiKey_R, Tool::Rectangle}, {ImGuiKey_G, Tool::Fill}};
      for(const auto &[key, tool] : shortcuts)
        if(ImGui::IsKeyPressed(key, false)) { finish_paint_stroke(); map_->tool = tool; map_->drag_start.reset(); }
      if(ImGui::IsKeyPressed(ImGuiKey_E, false)) select_brush(0);
    }
    if(hovered && active && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) map_->pick_start = std::make_pair(cell_x, cell_y);
    if(map_->pick_start && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
      if(hovered) pick_stamp(map_->pick_start->first, map_->pick_start->second, cell_x, cell_y);
      map_->pick_start.reset();
    }
    if(!painting || (!ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseReleased(ImGuiMouseButton_Right)))
      map_->pick_start.reset();
    if(hovered && !paint_problem() && !map_->pick_start) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      const bool pressed = active && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
      switch(map_->tool) {
        case Tool::Pencil:
          if(pressed) begin_paint_stroke();
          if(owns_paint_stroke()) drag_paint(x, y, true);
          break;
        case Tool::Rectangle:
          if(pressed) map_->drag_start = std::make_pair(cell_x, cell_y);
          if(map_->drag_start && released) {
            paint_rectangle(map_->drag_start->first, map_->drag_start->second, cell_x, cell_y);
            map_->drag_start.reset();
          }
          break;
        case Tool::Fill:
          if(pressed) paint_fill(cell_x, cell_y);
          break;
      }
      if(const auto *status = solid_brush_status(x, y)) ImGui::SetTooltip("%s", status);
    } else if(owns_paint_stroke()) drag_paint(-1, -1, false);
    if(!painting || (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !released)) map_->drag_start.reset();
  }

  void ScenePreview::draw_tool_bar() {
    using Tool = MapDocument::Tool;
    struct Choice { const char *label, *tip; Tool tool; };
    static constexpr Choice choices[] = {
      {"Pencil", "Pencil (B): click or drag to paint the brush.", Tool::Pencil},
      {"Rect", "Rectangle (R): drag to fill an area with the brush.", Tool::Rectangle},
      {"Fill", "Fill (G): fill the connected area of matching tiles on the target layer.", Tool::Fill},
    };
    const auto highlight = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
    for(const auto &choice : choices) {
      ImGui::SameLine();
      const bool active = map_->tool == choice.tool;
      if(active) ImGui::PushStyleColor(ImGuiCol_Button, highlight);
      if(ImGui::SmallButton(choice.label)) {
        finish_paint_stroke();
        map_->tool = choice.tool;
        map_->drag_start.reset();
      }
      if(active) ImGui::PopStyleColor();
      ImGui::SetItemTooltip("%s\nRight-click the map to pick a tile; right-drag to pick a stamp.", choice.tip);
    }
    if(map_->solid_brush || map_->terrain_brush || map_->brush < 0) return;
    const auto &stamp = map_->stamp;
    const float height = ImGui::GetFrameHeight(), cell = height / std::max(stamp.width, stamp.height);
    ImGui::SameLine();
    const auto origin = ImGui::GetCursorScreenPos();
    ImGui::Dummy({std::max(cell * stamp.width, height), height});
    auto &draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(origin, {origin.x + cell * stamp.width, origin.y + cell * stamp.height}, ImGui::GetColorU32(ImGuiCol_FrameBg));
    for(int y = 0; y < stamp.height; ++y)
      for(int x = 0; x < stamp.width; ++x) {
        const ImVec2 a(origin.x + x * cell, origin.y + y * cell), b(a.x + cell, a.y + cell);
        if(const auto tile = stamp.at(x, y)) tiles().draw_tile(draw, tile, a, b);
        else draw.AddLine(a, b, IM_COL32(230, 90, 80, 255));
      }
    if(stamp.is_single()) ImGui::SetItemTooltip(stamp.at(0, 0) ? "Brush: tile %d" : "Brush: eraser", int(stamp.at(0, 0)));
    else ImGui::SetItemTooltip("Brush: %d x %d stamp", stamp.width, stamp.height);
  }

  void ScenePreview::draw_brush_preview(ImDrawList &draw, ImVec2 top, ImVec2 bottom, double x, double y) {
    const auto *map = tiles().map();
    if(!map) return;
    const int size = map->tile_size();
    const ImVec2 center((top.x + bottom.x) * .5f, (top.y + bottom.y) * .5f);
    const auto pos = [&](int cx, int cy) {
      return ImVec2(float(center.x + (double(cx) * size - camera_x_) * zoom_), float(center.y + (double(cy) * size - camera_y_) * zoom_));
    };
    const int cx = int(std::floor(x / size)), cy = int(std::floor(y / size));
    const auto box = [&](int x0, int y0, int x1, int y1, ImU32 fill, ImU32 edge) {
      const auto a = pos(std::min(x0, x1), std::min(y0, y1)), b = pos(std::max(x0, x1) + 1, std::max(y0, y1) + 1);
      if(fill) draw.AddRectFilled(a, b, fill);
      draw.AddRect(a, b, IM_COL32(0, 0, 0, 200), 0, 0, 3);
      draw.AddRect(a, b, edge, 0, 0, 1.5f);
    };
    const auto ghost = [&](size_t cell, uint8_t tile) {
      const int tx = int(cell % map->bounds.w), ty = int(cell / map->bounds.w);
      const auto a = pos(tx, ty), b = pos(tx + 1, ty + 1);
      if(tile) tiles().draw_tile(draw, tile, a, b, IM_COL32(255, 255, 255, 170));
      else draw.AddRectFilled(a, b, IM_COL32(230, 90, 80, 110));
    };
    draw.PushClipRect(top, bottom, true);
    if(map_->pick_start) {
      box(map_->pick_start->first, map_->pick_start->second, cx, cy, IM_COL32(90, 200, 255, 50), IM_COL32(90, 200, 255, 255));
    } else if(map_->solid_brush || map_->terrain_brush) {
      ImU32 fill = IM_COL32(150, 150, 150, 70);
      if(map_->solid_brush == sdk::SolidOverride::Solid) fill = IM_COL32(255, 164, 57, 110);
      else if(map_->solid_brush == sdk::SolidOverride::Walkable) fill = IM_COL32(90, 220, 120, 90);
      else if(map_->terrain_brush && map_->terrain_color) {
        unsigned rgb = 0;
        std::sscanf(map_->terrain_brush->colors[map_->terrain_color - 1].color.c_str(), "#%x", &rgb);
        fill = IM_COL32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, 110);
      }
      if(map_->drag_start) box(map_->drag_start->first, map_->drag_start->second, cx, cy, fill, IM_COL32_WHITE);
      else box(cx, cy, cx, cy, fill, IM_COL32_WHITE);
    } else if(map_->brush >= 0) {
      const auto &stamp = map_->stamp;
      if(map_->drag_start) {
        const auto [sx, sy] = *map_->drag_start;
        if(int64_t(std::abs(cx - sx) + 1) * (std::abs(cy - sy) + 1) <= 4096)
          visit_rectangle(stamp, map->bounds.w, map->bounds.h, sx, sy, cx, cy, ghost);
        box(sx, sy, cx, cy, 0, IM_COL32_WHITE);
      } else {
        int ax = cx, ay = cy;
        if(owns_paint_stroke() && map_->stroke_x >= 0) stroke_anchor(stamp, map_->stroke_x, map_->stroke_y, cx, cy, ax, ay);
        visit_stamp(stamp, map->bounds.w, map->bounds.h, ax, ay, ghost);
        box(ax, ay, ax + stamp.width - 1, ay + stamp.height - 1, 0, IM_COL32_WHITE);
      }
    }
    draw.PopClipRect();
  }

  void ScenePreview::pick_stamp(int x0, int y0, int x1, int y1) {
    const auto *map = tiles().map();
    if(!map || map_->layer >= map->layer_order.size()) return;
    const auto &target = map->layers.at(map->layer_order[map_->layer]);
    auto stamp = map_stamp(target.tiles.data(), map->bounds.w, map->bounds.h, x0, y0, x1, y1);
    // A single empty cell on the target layer picks the topmost visible tile under it instead.
    if(stamp.is_single() && !stamp.at(0, 0) && x0 >= 0 && y0 >= 0 && x0 < map->bounds.w && y0 < map->bounds.h) {
      for(size_t i = map->layer_order.size(); i-- > 0;) {
        const auto tile = map->layers.at(map->layer_order[i]).tiles[size_t(y0) * map->bounds.w + x0];
        if(tile && tiles().visible(i)) { stamp = TileStamp::single(tile); break; }
      }
    }
    select_stamp(stamp);
  }

  void ScenePreview::begin_paint_stroke() {
    finish_paint_stroke();
    const auto *map = tiles().map();
    map_->stroke_seen.resize(size_t(map->bounds.w) * map->bounds.h, 0);
    map_->stroke_owner = this;
    touch_paint_stroke();
  }

  void ScenePreview::finish_paint_stroke() { map_->finish_stroke(); }
  bool ScenePreview::owns_paint_stroke() const { return map_->stroke_owner == this; }
  void ScenePreview::touch_paint_stroke() {
    if(owns_paint_stroke()) map_->stroke_frame = ImGui::GetFrameCount();
  }

  void ScenePreview::drag_paint(double x, double y, bool connected) {
    if(!owns_paint_stroke()) return;
    const auto index = paint_index(x, y);
    if(!connected || index < 0) map_->stroke_last = -1;
    if(index < 0) return;
    if(index == map_->stroke_last) return;
    auto *map = tiles().map();
    int px = int(index % map->bounds.w), py = int(index / map->bounds.w);
    if(map_->stroke_last >= 0) {
      px = int(map_->stroke_last % map->bounds.w);
      py = int(map_->stroke_last / map->bounds.w);
    }
    const int tx = int(index % map->bounds.w), ty = int(index / map->bounds.w);
    const int dx = std::abs(tx - px), dy = -std::abs(ty - py);
    const int sx = px < tx ? 1 : -1, sy = py < ty ? 1 : -1;
    int error = dx + dy;
    for(;;) {
      if(map_->stroke_last < 0 || size_t(py) * map->bounds.w + px != size_t(map_->stroke_last))
        paint_cell((px + .5) * map->tile_size(), (py + .5) * map->tile_size());
      if(!map_->terrain_error.empty()) {
        finish_paint_stroke(); // Keep the first failed pattern visible; do not paint past it.
        return;
      }
      if(px == tx && py == ty) break;
      const int twice = 2 * error;
      if(twice >= dy) { error += dy; px += sx; }
      if(twice <= dx) { error += dx; py += sy; }
    }
    map_->stroke_last = index;
  }

  void ScenePreview::draw_layers(const Project &project) {
    if(!map_only_ && ImGui::Checkbox("Entities", &show_entities_)) dragging_ = sdk::scene_end;
    prepare_map(project);
    if(!tiles().map() && tiles().error().empty()) ImGui::TextDisabled("No native map for this scene.");
    else {
      const auto previous_target = map_->layer;
      if(tiles().map() && map_->writable && ImGui::SmallButton("Add Layer")) {
        map_->new_layer.clear();
        map_->layer_error.clear();
        ImGui::OpenPopup("New map layer");
      }
      if(ImGui::BeginPopup("New map layer")) {
        if(ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        const bool enter = ImGui::InputText("Layer name", &map_->new_layer, ImGuiInputTextFlags_EnterReturnsTrue);
        if(ImGui::Button("Create") || enter) {
          try {
            tiles().append_layer(map_->new_layer);
            map_->record_edit({map_->layer, 0, 0, 0, 0, map_->new_layer});
            map_->layer = tiles().map()->layer_order.size() - 1;
            ImGui::CloseCurrentPopup();
          } catch(const std::exception &error) { map_->layer_error = error.what(); }
        }
        ImGui::SameLine();
        if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        if(!map_->layer_error.empty()) ImGui::TextWrapped("%s", map_->layer_error.c_str());
        ImGui::EndPopup();
      }
      tiles().draw_layers(map_->layer);
      auto *map = tiles().map();
      if(map_->layer != previous_target || !tiles().visible(map_->layer)) {
        finish_paint_stroke();
        map_->order_error = false;
      }
      if(map && map_->layer < map->layer_order.size()) {
        ImGui::PushID(static_cast<int>(map_->layer));
        auto &order = map->layers.at(map->layer_order[map_->layer]).layer;
        char value[sdk::max_value_text];
        sdk::format_value(sdk::FieldType::Int32, &order, value, sizeof(value));
        const ImGuiInputTextFlags flags = map_->writable ? ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll
                                                        : ImGuiInputTextFlags_ReadOnly;
        if(ImGui::InputText("Order", value, sizeof(value), flags)) {
          int32_t updated;
          map_->order_error = !sdk::parse_value(sdk::FieldType::Int32, value, &updated);
          if(!map_->order_error && updated != order) {
            map_->record_edit({map_->layer, 0, 0, 0, 0, {}, order});
            order = updated;
            map_->save_error.clear();
          }
        }
        ImGui::SetItemTooltip("Lower values draw in front. Press Enter to apply.");
        if(map_->order_error) ImGui::TextWrapped("Enter a whole number from -2147483648 to 2147483647.");
        ImGui::PopID();
      }
    }
  }
}
