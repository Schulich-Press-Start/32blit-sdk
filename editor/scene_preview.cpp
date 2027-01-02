#include "scene_preview_internal.hpp"
#include "component_setup.hpp"
#include "project.hpp"
#include "frame_pacing.hpp"
#ifndef __EMSCRIPTEN__
#include "three_d_preview.hpp"
#include "collision_tools_3d.hpp"
#include "prefab_scene.hpp"
#endif
#include "scene_metadata.hpp"
#include "toolbar.hpp"
#include "../libs/world/native_map_association.hpp"

#include <imgui.h>
#include <algorithm>
#include <deque>
#include <fstream>
#include <stdexcept>

namespace editor {
  namespace {
    struct SceneFiles {
      const fs::path &root;
      // The parser borrows each file until parsing completes.
      std::deque<std::string> contents;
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
  }

  void MapDocuments::finish_frame() {
    for(auto &[path,document]:documents_) document->tiles.finish_frame();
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
    if(three_d_context_) {three_d_context_->forget_scene(this);three_d_context_->forget_mesh(prefab_view_name(path_));}
#endif
  }

  bool ScenePreview::depends_on(const fs::path &file) const {
    for(const auto &source : scene_.sources()) {
      std::error_code error;
      if(fs::equivalent(maps_.root_ / fs::u8path(source.path), file, error) && !error) return true;
    }
    const auto matches=[&](std::string_view name) {std::error_code error;return !name.empty() && fs::equivalent(maps_.root_/fs::u8path(name),file,error) && !error;};
    if(matches(map_->tileset)) return true;
    for(const auto &page:tiles().data().pages) if(matches(page.image)) return true;
    if(tiles().map()) for(const auto &binding:tiles().map()->tilesets) if(matches(binding.source)) return true;
    return false;
  }

  const std::string &ScenePreview::tileset_path() const { return map_->tileset; }
  TilePreview &ScenePreview::tiles() { return map_->tiles; }
  const TilePreview &ScenePreview::tiles() const { return map_->tiles; }
  bool ScenePreview::paint_mode() const { return !three_d() && tiles().map() && map_->paint; }
  bool ScenePreview::dirty(bool map) const {
    return map ? map_->native.dirty() || map_->sidecar.dirty() : revision_ != saved_revision_ || pending_drafts();
  }
  bool ScenePreview::native_map_dirty() const {return map_->native.dirty();}
  bool ScenePreview::map_sidecar_dirty() const {return map_->sidecar.dirty();}

  bool ScenePreview::can_history(bool map, bool redo) const {
    return map ? !(redo ? map_->redo : map_->undo).empty() : !(redo ? redo_ : undo_).empty();
  }

  void ScenePreview::invalidate_maps() { finish_paint_stroke(); map_->loaded = false; }

  void ScenePreview::prepare_map(const Project &project) {
    // Preparation is shared with native playback and the browser authoring path.
    if(!map_->loaded) refresh_layers(project);
  }

  uint64_t ScenePreview::map_revision() const {return map_->revision^(map_->load_revision*0x9e3779b97f4a7c15ull);}

  void ScenePreview::discard_map(const Project &project) {
    finish_paint_stroke();
    tiles().retire_images(maps_.retired_images_);
    MapDocument fresh(map_->path);
    fresh.paint = map_->paint;
    fresh.paint_initialized = map_->paint_initialized;
    fresh.solid_brush = map_->solid_brush;
    fresh.load_revision = map_->load_revision;
    *map_ = std::move(fresh);
    prepare_map(project);
  }

  void ScenePreview::reload(const Project &project) {
    discard_drafts();
    entity_group_key_.clear();entity_group_draft_.clear();entity_group_error_.clear();
    inline_fields_.clear();
    inspector_scroll_pending_=false;
    selected_prefab_ = sdk::scene_end;
    loaded_ = true;
    error_.clear();
    notice_.clear();
    saved_notice_until_ = 0;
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
    // A reloaded scene restarts its effects and rereads their files.
    effect_players_.clear();
    effect_assets_.clear();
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
      auto associated=sdk::native_scene_map(candidate,[&](std::string_view name)->std::string_view {
        for(const auto &[path,text]:files.originals) if(path==name) return text;
        throw std::runtime_error("Scene source snapshot is unavailable: "+std::string(name));
      },[&](std::string_view name) {return !scene_path(project.root(),name).empty();});
      auto map_path=associated.empty()?fs::u8path(path_).replace_extension(".map"):fs::u8path(associated);
      map_path=map_path.lexically_normal();
      if(map_->path!=map_path) {
        if(dirty(true)) throw std::runtime_error("Save or revert the current map before changing this scene's native map association: "+map_->path.generic_u8string());
        auto &document=maps_.documents_[map_path];if(!document) document=std::make_shared<MapDocument>(map_path);map_=document;
      }
      scene_.restore_from(candidate);
      original_ = std::move(files.contents.front());
      source_originals_ = std::move(files.originals);
      three_d_ = uses_three_d(scene_);
      const auto relative = fs::u8path(path_);
      // Edit only a real, authored root file; never follow aliases for writes.
      writable_ = *relative.begin() != "generated" && scene_path(project.root(), path_) == project.root() / relative;
    } catch(const std::exception &error) { error_ = error.what(); }
  }

  void ScenePreview::save(const Project &project) {
    try {
      if(pending_drafts()) throw std::runtime_error("An inspector edit was rejected: correct it or press Discard edits in Entities / Prefabs before saving.");
      const auto path = project.root() / fs::u8path(path_);
      const auto unchanged = [&] {
        std::string current;
        return scene_path(project.root(), path_) == path && read_text(path, current) && current == original_;
      };
      const std::string changed = "Scene changed on disk. Discard and reload before saving again.";
      if(!unchanged()) throw std::runtime_error(changed);
      std::string output(scene_file_limit, '\0');
      const int size = sdk::write_scene(scene_, output.data(), scene_file_limit);
      if(size < 0) throw std::runtime_error("Could not serialize scene within the file size limit.");
      output.resize(static_cast<size_t>(size));
      publish_file(path, output, unchanged, changed);
      original_ = std::move(output);
      if(!source_originals_.empty()) source_originals_.front().second = original_;
      saved_revision_ = revision_;
      notice_.clear();
      saved_notice_until_ = ImGui::GetTime() + 3.0;
    } catch(const std::exception &error) { notice_ = error.what(); }
  }

  std::string_view ScenePreview::saved_notice() const {
    const double remaining = saved_notice_until_ - ImGui::GetTime();
    if(remaining <= 0 || dirty(false)) return {};
    request_frame(remaining * 1000);
    return "Scene saved.";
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
    if(compact_button("Rename key...")) rename_request_ = SceneRenameTarget{source, object.key, object.prefab};
    item_tooltip("Rename %s key '%s' in %s and saved scene references, including closed scenes.",
                          object.prefab ? "prefab" : "entity", object.key, source.c_str());
  }
#endif

  ScenePreview::Revision ScenePreview::snapshot() const {
    return {scene_.snapshot_copy(), selected_, revision_};
  }

  void ScenePreview::undo_or_redo(bool redo) {
    if(pending_drafts()) discard_drafts();
    auto &from = redo ? redo_ : undo_;
    if(from.empty()) return;
    push_history(redo ? undo_ : redo_, snapshot());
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
      // A scene file does not name its kind: an empty scene is 2D until it gets its first 3D component.
      if(!three_d_) three_d_ = uses_three_d(scene_);
    } else notice_ = error.message;
  }

  void ScenePreview::prepare_scene(const Project &project) {
    // A 2D scene of a 3D game has the 3D game's screen. A size typed in View options stays until the project's changes.
    std::array<int, 2> screen{320, 240};
    if(const auto profile = project.render_profile3d(); project.scenes_3d() != Scenes3D::Off && profile.selected())
      screen = {profile.width * profile.output_scale, profile.height * profile.output_scale};
    if(screen != project_screen_) {
      project_screen_ = screen;
      screen_size_[0] = screen[0];
      screen_size_[1] = screen[1];
    }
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
        const std::string changed = "Map sidecar changed on disk; revert before saving solidity overrides.";
        if(!unchanged()) throw std::runtime_error(changed);
        auto json = nlohmann::json::parse(*map_->sidecar_original);
        tiles().write_solidity(json);
        auto output = json.dump(2) + '\n';
        if(output.size() > map_sidecar_limit) throw std::runtime_error("Map sidecar exceeds the supported size limit.");
        // The sidecar is checked against disk three times: before staging (fail fast), after staging (another program
        // may have written it while the copy was made), and after saving the native map (which can take long enough
        // for another write). Only then is it published, so the sidecar never pairs with a map it was not saved with.
        StagedFile staged(filename, output);
        if(!unchanged()) throw std::runtime_error(changed);
        if(map_->native.dirty()) save_native();
        else if(!tiles().unchanged(path)) throw std::runtime_error("Map changed on disk; revert before saving solidity overrides.");
        if(!unchanged()) throw std::runtime_error(changed);
        staged.publish();
        map_->sidecar_original = std::move(output);
        map_->sidecar.saved = map_->sidecar.current;
      } else save_native();
      map_->save_error.clear();
    } catch(const std::exception &error) { map_->save_error = error.what(); }
  }

  std::string ScenePreview::file_path(bool map) const { return map ? map_->path.generic_u8string() : path_; }
  const std::string &ScenePreview::save_problem(bool map) const {return map?map_->save_error:notice_;}

  void ScenePreview::revert_file(const Project &project, bool map) {
    if(map) discard_map(project);
    else reload(project);
  }
}
