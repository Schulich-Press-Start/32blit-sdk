// How text documents, scenes and maps are written to a safety copy and restored from one. Sprites and tilesets do the
// same beside their own save code.
#include "component_setup.hpp"
#include "documents.hpp"
#include "scene_preview_internal.hpp"
#include "project.hpp"
#include "safety_copy.hpp"
#include "scene_metadata.hpp"
#include "text_file.hpp"
#include "../libs/game_scene/scene_3d_assets.hpp"

#include <algorithm>
#include <deque>
#include <functional>
#include <memory>
#include <stdexcept>
#include <utility>

namespace editor {
  void Documents::unsaved_files(std::vector<UnsavedFile> &files) const {
    for(const auto &tab : tabs_) {
      if(!tab.unsaved()) continue;
      // An effect draft that was not accepted yet is not in the text.
      std::string draft, note;
      const bool pending = tab.vfx && tab.vfx->pending();
      if(pending) draft = tab.vfx->draft(note);
      const auto revision = tab.revision ^ std::hash<std::string>{}(draft);
      files.push_back({"Document", tab.path, revision, [&tab, draft, note] {
        return [path = tab.path, base = tab.original, content = draft.empty() ? tab.content : draft, note, bom = tab.bom,
                line_ending = tab.line_ending] {
          return SafetyContent{{{path, base, encode_text(content, bom, line_ending)}}, note};
        };
      }});
    }
  }

  void Documents::restore_copy(const std::string &path, std::string_view bytes) {
    if(!is_utf8_text(bytes)) throw std::runtime_error("The copy is not readable text.");
    const auto find = [&] { return std::find_if(tabs_.begin(), tabs_.end(), [&](const Tab &tab) { return tab.path == path; }); };
    const auto open_tab = [&](bool source) {
      if(!open(path, source)) throw std::runtime_error(std::exchange(error_, {}));
      return find();
    };
    auto tab = open_tab(false);
    if(tab == tabs_.end()) {
      // The file has its own panel, but this copy is from its text.
      asset_request_.clear();
      tab = open_tab(true);
    }
    bool bom;
    std::string_view line_ending;
    auto text = decode_text(bytes, bom, line_ending);
    if(text == tab->content) return;
    if(tab->vfx) tab->vfx->replace(tab->content, std::move(text));
    else if(tab->input) tab->input->replace(tab->content, std::move(text));
    else {
      tab->history.settle(tab->content);
      tab->content = std::move(text);
      tab->history.settle(tab->content);
    }
    tab->content_changed();
    tab->history_pending = false;
    tab->update_cursor(tab->cursor);
    if(tab->ui) tab->ui->invalidate();
    if(tab->audio) tab->audio->needs_parse = true;
    tab->reload_text = true;
  }

  void ScenePreview::unsaved_file(bool map, std::vector<UnsavedFile> &files) const {
    if(!map) {
      if(map_only_ || revision_ == saved_revision_) return;
      const auto note = pending_drafts() ? unapplied_edits() : std::string();
      files.push_back({"Scene", path_, (rename_epoch_ << 40) ^ revision_ ^ std::hash<std::string>{}(note), [this, note] {
        // The document borrows its component names from this view, so it is written here. The text is small.
        std::string output;
        int size = -1;
        for(int limit = 64 * 1024; size < 0; limit *= 4) {
          if(limit > scene_file_limit) throw std::runtime_error("The scene is larger than the file size limit.");
          output.resize(static_cast<size_t>(limit));
          size = sdk::write_scene(scene_, output.data(), limit);
        }
        output.resize(static_cast<size_t>(size));
        return [path = path_, base = original_, output = std::move(output), note] {
          return SafetyContent{{{path, base, output}}, note};
        };
      }});
      return;
    }
    if(!dirty(true) || !tiles().map()) return;
    const auto parts = uint64_t(map_->native.dirty()) << 62 | uint64_t(map_->sidecar.dirty()) << 63;
    files.push_back({"Map", file_path(true), map_revision() ^ parts, [this] {
      struct Snapshot {
        std::optional<blit::Map> map;
        std::shared_ptr<const std::vector<uint8_t>> original;
        std::optional<std::string> sidecar;
        TilePreview::SolidOverrides solid;
      };
      const auto snapshot = std::make_shared<Snapshot>();
      if(map_->native.dirty()) {
        snapshot->map = *tiles().map();
        snapshot->original = tiles().original();
      }
      if(map_->sidecar.dirty()) {
        snapshot->sidecar = map_->sidecar_original;
        snapshot->solid = tiles().data().solid_overrides;
      }
      return [snapshot, path = file_path(true), sidecar_path = map_->sidecar_path().generic_u8string()] {
        SafetyContent content;
        const auto text = [](const std::vector<uint8_t> &bytes) { return std::string(bytes.begin(), bytes.end()); };
        if(snapshot->map) {
          const auto bytes = blit::write_map(*snapshot->map);
          if(bytes.empty()) throw std::runtime_error("The map is larger than the native map limits.");
          content.files.push_back({path, text(*snapshot->original), text(bytes)});
        }
        if(snapshot->sidecar) {
          auto json = nlohmann::json::parse(*snapshot->sidecar);
          TilePreview::write_solidity(json, snapshot->solid);
          content.files.push_back({sidecar_path, snapshot->sidecar, json.dump(2) + '\n'});
        }
        return content;
      };
    }});
  }

  void ScenePreview::restore_scene(const Project &project, const std::string &bytes) {
    prepare_scene(project);
    if(!error_.empty()) throw std::runtime_error(error_);
    if(bytes == original_ && !dirty(false)) return;
    discard_drafts();
    struct Reader {
      const fs::path &root;
      const std::string &scene;
      // The parser borrows each file until parsing completes.
      std::deque<std::string> contents;
      static bool read(void *context, std::string_view path, std::string_view &text) {
        auto &reader = *static_cast<Reader *>(context);
        // The scene itself comes first, then the files it includes.
        auto &content = reader.contents.emplace_back();
        if(reader.contents.size() == 1) content = reader.scene;
        else if(!read_text(scene_path(reader.root, path), content)) return false;
        text = content;
        return true;
      }
    } reader{project.root(), bytes, {}};
    sdk::SceneDocument candidate(scene_authoring_limits(types_.data(), type_count_));
    sdk::SceneError problem;
    if(!sdk::read_scene_authoring(candidate, path_, {&reader, Reader::read}, problem, types_.data(), type_count_))
      throw std::runtime_error(scene_diagnostic(problem));
    edit([&](sdk::SceneError &) {
      scene_.restore_from(candidate);
      return true;
    });
    selected_ = selected_prefab_ = dragging_ = sdk::scene_end;
    three_d_ = uses_three_d(scene_);
    ++three_d_epoch_;
    route_revision_.reset();
  }

  void ScenePreview::restore_map(const Project &project, const SafetyContent &content) {
    prepare_map(project);
    const auto *current = tiles().map();
    if(!current) throw std::runtime_error(tiles().error().empty() ? "The map cannot be opened." : tiles().error());
    finish_paint_stroke();
    MapDocument::Restored restored;
    bool sidecar = false;
    for(const auto &file : content.files) {
      if(file.path == file_path(true)) {
        const auto &saved = *tiles().original();
        if(std::equal(file.bytes.begin(), file.bytes.end(), saved.begin(), saved.end(), [](char a, uint8_t b) { return uint8_t(a) == b; })) continue;
        restored.map = blit::load_tiled_map(reinterpret_cast<const uint8_t *>(file.bytes.data()), file.bytes.size());
        if(!restored.map) throw std::runtime_error("The copy does not hold a readable map.");
        // Old maps take their cell size from the tileset.
        if(restored.map->tilesets.empty()) restored.map->set_cell_size(current->cell_size());
        restored.map->art_overhang = current->art_overhang;
      } else {
        if(!map_->sidecar_original || !map_->sidecar_writable) throw std::runtime_error("The map's .json file is missing or cannot be edited.");
        if(file.bytes == *map_->sidecar_original) continue;
        sidecar = true;
        const auto json = nlohmann::json::parse(file.bytes);
        for(const auto &entry : json.value("solid_overrides", nlohmann::json::array()))
          restored.solid[{entry.at("x").get<int>(), entry.at("y").get<int>()}] = entry.at("solid").get<bool>();
      }
    }
    if(!restored.map && !sidecar) return;
    if(!sidecar) restored.solid = tiles().data().solid_overrides;
    MapDocument::TileEdit step{map_->layer, 0, 0, 0};
    // The step belongs to the map, or to the sidecar alone; a step for both also carries the sidecar's revision.
    if(!restored.map) step.solidity = sdk::SolidOverride::Inherit;
    else if(sidecar) restored.sidecar_revision = map_->sidecar.current;
    tiles().exchange_map(restored.map, restored.solid);
    const bool both = restored.sidecar_revision.has_value();
    step.restored = std::move(restored);
    map_->record_edit(std::move(step));
    if(both) map_->sidecar.current = map_->revision;
    map_->layer = std::min(map_->layer, tiles().map()->layer_order.size() - 1);
    map_->save_error.clear();
  }
}
