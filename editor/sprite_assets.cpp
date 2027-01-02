#include "sprite_assets.hpp"
#include "asset_path_ui.hpp"
#include "atlas_zoom.hpp"
#include "edit_history.hpp"
#include "frame_pacing.hpp"
#include "tabs.hpp"
#include "toolbar.hpp"
#include "numeric_field.hpp"
#include "timed_frames.hpp"
#include "windows_png_picker.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

namespace editor {
  namespace {
    namespace fs = std::filesystem;
    constexpr std::string_view suffix = ".sprite.json";
    constexpr int max_png_size = 16 * 1024 * 1024;
    constexpr int max_descriptor_size = 16 * 1024 * 1024;
    // PreviewImage's PNG decoder limit.
    constexpr int max_dimension = 2048;
    constexpr size_t max_frames = 1024;

    fs::path project_file(const fs::path &root, const fs::path &relative) {
      if(root.empty()) throw std::runtime_error("Open a project first.");
      const auto path = resolve_project_file(root, relative, false);
      if(path.empty()) throw std::runtime_error("Expected a regular project file inside the project: " + relative.generic_u8string());
      return path;
    }

    std::string descriptor_path(std::string_view input) {
      auto path = checked_relative_path(input).lexically_normal().generic_u8string();
      const auto name = fs::u8path(path).filename().generic_u8string();
      if(name.size() <= suffix.size() || !project_file_has_suffix(name, suffix))
        throw std::runtime_error("The sprite file is separate from the PNG. Use a name like assets/player.sprite.json.");
      return path;
    }

    template<class Buffer>
    Buffer read_asset(const fs::path &path, size_t limit) {
      Buffer bytes;
      if(!read_file_limited(path, limit, bytes) || bytes.empty())
        throw std::runtime_error("File is empty, unreadable, or exceeds 16 MiB: " + path.filename().u8string());
      return bytes;
    }

    std::vector<uint8_t> read_png(const fs::path &path) {
      auto ext = path.extension().u8string();
      for(auto &c : ext) if(c >= 'A' && c <= 'Z') c += 'a' - 'A';
      if(ext != ".png") throw std::runtime_error("The sprite atlas must be a PNG.");
      return read_asset<std::vector<uint8_t>>(path, max_png_size);
    }

    PreviewImage decode_png(SDL_Renderer *renderer, const std::vector<uint8_t> &bytes) {
      PreviewImage image;
      const auto error = image.load_png(renderer, bytes);
      if(!error.empty()) throw std::runtime_error(error);
      return image;
    }

    PreviewImage load_png(SDL_Renderer *renderer, const fs::path &root, const std::string &name) {
      return decode_png(renderer, read_png(project_file(root, checked_relative_path(name))));
    }

    unsigned check_grid(const sdk::SpriteClips &descriptor, const PreviewImage &image, unsigned width, unsigned height) {
      if(!width || !height || width > max_dimension || height > max_dimension)
        throw std::runtime_error("Frame width and height must be between 1 and 2048 pixels.");
      if(!image.texture || image.width % width || image.height % height)
        throw std::runtime_error("The PNG must contain a whole number of frames in both dimensions.");
      const unsigned count = (image.width / width) * (image.height / height);
      for(const auto &[name, clip] : descriptor.clips)
        for(const auto &frame : clip.frames)
          if(frame.cell >= count) throw std::runtime_error("Grid does not contain every cell used by clip: " + name);
      return count;
    }

    bool pick_png(const std::vector<std::string> &pngs, std::string &selected) {
      bool changed = false;
      if(pngs.empty()) ImGui::TextDisabled("No project PNGs found.");
      else if(ImGui::BeginListBox("##pngs", {ImGui::GetFontSize() * 25, 8 * ImGui::GetTextLineHeightWithSpacing()})) {
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(pngs.size()));
        while(clipper.Step()) for(int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
          ImGui::PushID(i);
          const bool active = pngs[i] == selected;
          if(ImGui::Selectable(pngs[i].c_str(), active) && !active) { selected = pngs[i]; changed = true; }
          item_tooltip("%s", pngs[i].c_str());
          ImGui::PopID();
        }
        ImGui::EndListBox();
      }
      return changed;
    }

    void cell_uv(const PreviewImage &image, const sdk::SpriteClips &grid, unsigned cell, ImVec2 &uv0, ImVec2 &uv1) {
      const unsigned columns = image.width / grid.frame_width;
      const unsigned x = cell % columns * grid.frame_width, y = cell / columns * grid.frame_height;
      uv0 = {float(x) / image.width, float(y) / image.height};
      uv1 = {float(x + grid.frame_width) / image.width, float(y + grid.frame_height) / image.height};
    }

    uint64_t now_ms() { return static_cast<uint64_t>(ImGui::GetTime() * 1000.0); }
  }

  SpriteAssets::SpriteAssets(SDL_Renderer *renderer, const fs::path &root)
    : renderer_(renderer), root_(root.empty() ? root : fs::weakly_canonical(root)) {}

  void SpriteAssets::open(const std::string &path) {
    try {
      const auto name = descriptor_path(path);
      auto [it, inserted] = tabs_.try_emplace(name);
      if(inserted || !it->second.loaded) load(name, it->second);
      pending_tab_ = name;
      error_.clear();
    } catch(const std::exception &error) { error_ = error.what(); }
  }

  void SpriteAssets::request_vfx_sprite(std::string effect_path) {
    vfx_request_ = std::move(effect_path);
  }

  void SpriteAssets::load(const std::string &path, Tab &tab) {
    try {
      Tab loaded;
      loaded.original = read_asset<std::string>(project_file(root_, fs::u8path(path)), max_descriptor_size);
      if(const auto error = sdk::read_sprite_clips(nlohmann::json::parse(*loaded.original), loaded.descriptor))
        throw std::runtime_error(error);
      loaded.width = std::min(loaded.descriptor.frame_width, unsigned(max_dimension));
      loaded.height = std::min(loaded.descriptor.frame_height, unsigned(max_dimension));
      if(!loaded.descriptor.clips.empty()) loaded.clip = loaded.descriptor.clips.begin()->first;
      loaded.loaded = true;
      try {
        loaded.preview = load_png(renderer_, root_, loaded.descriptor.image);
        check_grid(loaded.descriptor, loaded.preview, loaded.descriptor.frame_width, loaded.descriptor.frame_height);
      } catch(const std::exception &error) { loaded.error = error.what(); }
      loaded.vfx_path = std::move(tab.vfx_path);
      tab = std::move(loaded);
    } catch(const std::exception &error) { tab.error = error.what(); }
  }

  void SpriteAssets::suggest_draft(std::string image) {
    new_image_ = std::move(image);
    new_sprite_.error.clear();
    auto source = fs::u8path(new_image_);
    new_external_ = source.is_absolute();
    if(new_external_ || source.parent_path() != new_sprite_.folder)
      source = new_sprite_.folder / source.filename();
    const auto candidate = suggested_project_file_path(root_, source.parent_path(), source.stem().u8string(), suffix,
      [&](const fs::path &path) { return tabs_.count(path.generic_u8string()) != 0; });
    new_sprite_.path = project_file_input_name(candidate, suffix);
  }

  void SpriteAssets::create(const fs::path &file, const std::string &relative) {
    const auto path = descriptor_path(relative);
    const auto requested = fs::u8path(path);
    if(tabs_.count(path) || fs::exists(fs::symlink_status(file))) throw std::runtime_error("Sprite descriptor already exists.");
    Tab tab;
    std::vector<uint8_t> imported;
    fs::path destination;
    if(new_external_) {
      const auto source = fs::u8path(new_image_);
        const auto image = suggested_project_file_path(root_, requested.parent_path(), source.stem().u8string(), source.extension().u8string());
      destination = project_file(root_, image);
      if(fs::exists(fs::symlink_status(destination)))
        throw std::runtime_error("PNG copy destination already exists. Select the existing project PNG instead.");
      imported = read_png(source);
      tab.preview = decode_png(renderer_, imported);
      tab.descriptor.image = image.generic_u8string();
    } else {
      tab.descriptor.image = new_image_;
      tab.preview = load_png(renderer_, root_, new_image_);
    }
    tab.width = tab.preview.width;
    tab.height = tab.preview.height;
    if(!new_external_) {
      // A second descriptor for an existing sheet should start with its known grid.
      auto sibling = fs::u8path(new_image_);
      sibling.replace_extension(suffix);
      try {
        const auto source = project_file(root_, sibling);
        if(fs::is_regular_file(source)) {
          sdk::SpriteClips existing;
          const auto json = nlohmann::json::parse(read_asset<std::string>(source, max_descriptor_size));
          if(!sdk::read_sprite_clips(json, existing) && existing.image == tab.descriptor.image) {
            check_grid(existing, tab.preview, existing.frame_width, existing.frame_height);
            tab.width = existing.frame_width;
            tab.height = existing.frame_height;
          }
        }
      } catch(const std::exception &) {
        // An unrelated or invalid sibling is not needed to import the PNG.
      }
    }
    tab.descriptor.frame_width = tab.width;
    tab.descriptor.frame_height = tab.height;
    tab.loaded = true;
    tab.dirty = !new_external_;
    if(new_external_) {
      tab.original = sdk::write_sprite_clips(tab.descriptor).dump(2) + '\n';
      write_new_file(destination, imported.data(), imported.size());
      try { write_new_file(file, tab.original->data(), tab.original->size()); }
      catch(...) {
        std::error_code error;
        fs::remove(destination, error);
        throw;
      }
      refresh_pending_ = true;
    }
    tab.vfx_path = std::exchange(new_vfx_path_, {});
    tabs_.emplace(path, std::move(tab));
    pending_tab_ = path;
  }

  bool SpriteAssets::active_dirty() const {
    const auto tab = tabs_.find(active_tab_);
    return tab!=tabs_.end() && (tab->second.dirty || tab->second.timing_pending());
  }

  bool SpriteAssets::dirty() const {
    return std::any_of(tabs_.begin(),tabs_.end(),[](const auto &item) {return item.second.dirty || item.second.timing_pending();});
  }

  bool SpriteAssets::can_history(bool redo) const {
    const auto tab = tabs_.find(active_tab_);
    return tab!=tabs_.end() && !tab->second.timing_pending() && !(redo?tab->second.redo:tab->second.undo).empty();
  }

  void SpriteAssets::history(bool redo) {
    if(!can_history(redo)) return;
    auto &tab = tabs_.find(active_tab_)->second;
    auto &from = redo ? tab.redo : tab.undo;
    auto &to = redo ? tab.undo : tab.redo;
    auto &entry = from.back();
    try {
      if(entry.descriptor.image != tab.descriptor.image) {
        auto preview = load_png(renderer_, root_, entry.descriptor.image);
        check_grid(entry.descriptor, preview, entry.descriptor.frame_width, entry.descriptor.frame_height);
        tab.preview = std::move(preview);
      }
      to.push_back({std::move(tab.descriptor), std::move(tab.clip), tab.frame, tab.revision});
      tab.descriptor = std::move(entry.descriptor);
      tab.clip = std::move(entry.clip);
      tab.frame = entry.frame;
      tab.revision = entry.id;
      from.pop_back();
      tab.width = tab.descriptor.frame_width;
      tab.height = tab.descriptor.frame_height;
      const auto cells = (tab.preview.width / tab.width) * (tab.preview.height / tab.height);
      tab.cell = cells > 0 ? std::min(tab.cell, unsigned(cells - 1)) : 0;
      tab.playing=false;
      changed(tab);
      tab.dirty = !tab.original || tab.revision != tab.saved_revision;
    } catch(const std::exception &error) { tab.error = error.what(); }
  }

  void SpriteAssets::save(bool all) {
    for(auto &[path, tab] : tabs_)
      if(all || path == active_tab_) save_tab(path, tab);
  }

  bool SpriteAssets::save_tab(const std::string &path, Tab &tab) {
    if(tab.timing_pending()) {tab.error="Apply or discard every unapplied frame duration input before saving this sprite.";return false;}
    if(!tab.dirty) return true;
    try {
      auto preview = load_png(renderer_, root_, tab.descriptor.image);
      check_grid(tab.descriptor, preview, tab.descriptor.frame_width, tab.descriptor.frame_height);
      auto text = sdk::write_sprite_clips(tab.descriptor).dump(2) + '\n';
      if(text.size() > max_descriptor_size) throw std::runtime_error("Sprite descriptor exceeds 16 MiB.");
      const auto file = project_file(root_, fs::u8path(path));
      if(tab.original) {
        const auto unchanged = [&] {
          std::string current;
          return fs::is_regular_file(fs::symlink_status(file)) && read_file_limited(file, max_descriptor_size, current) && current == *tab.original;
        };
        publish_file(file, text, unchanged, "Sprite descriptor changed on disk. Revert to reload it before saving.");
      } else write_new_file(file, text.data(), text.size());
      tab.original = std::move(text);
      tab.preview = std::move(preview);
      tab.saved_revision = tab.revision;
      tab.dirty = false;
      tab.error.clear();
      refresh_pending_ = true;
      return true;
    } catch(const std::exception &error) {
      tab.error = error.what();
      return false;
    }
  }

  void SpriteAssets::revert(const std::string &path) {
    const auto tab = tabs_.find(path);
    if(tab == tabs_.end()) return;
    if(tab->second.original || !tab->second.loaded) load(path, tab->second);
    else {
      if(pending_tab_ == path) pending_tab_.clear();
      if(active_tab_ == path) active_tab_.clear();
      tabs_.erase(tab);
    }
  }

  void SpriteAssets::record_edit(Tab &tab) {
    push_history(tab.undo, {tab.descriptor, tab.clip, tab.frame, tab.revision});
    tab.redo.clear();
    tab.revision = ++tab.next_revision;
  }

#ifndef __EMSCRIPTEN__
  void SpriteAssets::unsaved_files(const std::string &kind, std::vector<UnsavedFile> &files) const {
    for(const auto &[path, tab] : tabs_) {
      if(!tab.dirty) continue;
      files.push_back({kind, path, tab.edits, [&path = path, &tab = tab] {
        const auto note = tab.timing_pending() ? "Frame duration: " + numeric_drafts().at(tab.duration_id).value : std::string();
        return [path, base = tab.original, descriptor = tab.descriptor, note] {
          return SafetyContent{{SafetyFile{path, base, sdk::write_sprite_clips(descriptor).dump(2) + '\n'}}, note};
        };
      }});
    }
  }

  void SpriteAssets::restore_copy(const std::string &path, const std::string &bytes) {
    sdk::SpriteClips descriptor;
    if(const auto error = sdk::read_sprite_clips(nlohmann::json::parse(bytes), descriptor)) throw std::runtime_error(error);
    const bool saved = fs::exists(project_file(root_, fs::u8path(descriptor_path(path))));
    if(saved) {
      open(path);
      if(!error_.empty()) throw std::runtime_error(error_);
    }
    auto &tab = tabs_[path];
    if(saved && !tab.loaded) throw std::runtime_error(tab.error);
    if(tab.original == bytes && !tab.dirty) return;
    const bool new_image = !tab.preview.texture || tab.descriptor.image != descriptor.image;
    if(tab.loaded) record_edit(tab);
    tab.loaded = true;
    tab.descriptor = std::move(descriptor);
    tab.width = std::min(tab.descriptor.frame_width, unsigned(max_dimension));
    tab.height = std::min(tab.descriptor.frame_height, unsigned(max_dimension));
    tab.clip = tab.descriptor.clips.empty() ? std::string() : tab.descriptor.clips.begin()->first;
    tab.frame = tab.cell = 0;
    tab.playing = false;
    changed(tab);
    try {
      if(new_image) tab.preview = load_png(renderer_, root_, tab.descriptor.image);
      check_grid(tab.descriptor, tab.preview, tab.descriptor.frame_width, tab.descriptor.frame_height);
    } catch(const std::exception &error) { tab.error = error.what(); }
    pending_tab_ = path;
  }
#endif

  void SpriteAssets::changed(Tab &tab) {
    static uint64_t edits = 0;
    tab.edits = ++edits;
    tab.dirty = true;
    tab.error.clear();
    tab.elapsed = 0;
    tab.started = now_ms();
  }

  void SpriteAssets::draw(const std::function<std::vector<std::string>()> &list_pngs,
                          const std::function<void()> &refresh_files, const BindVfx &bind_vfx) {
    if(root_.empty()) { ImGui::TextDisabled("Open a project to author sprite clips."); return; }
    if(!error_.empty()) ImGui::TextWrapped("%s", error_.c_str());
    if(ImGui::BeginTabBar("Sprite assets", ImGuiTabBarFlags_FittingPolicyResizeDown)) {
      if(trailing_add_tab_button("Create or import a sprite descriptor") || !vfx_request_.empty()) {
        new_vfx_path_ = std::exchange(vfx_request_, {});
        pngs_ = list_pngs();
        new_image_.clear();
        new_external_ = false;
        new_sprite_.request(root_);
        if(pngs_.size() == 1) suggest_draft(pngs_.front());
      }
      new_sprite_.action = new_external_ ? "Import" : "Create draft";
      new_sprite_.draw(root_, [&] {
        ImGui::TextUnformatted("Choose the source PNG, then name the new sprite file.");
        if(pick_png(pngs_, new_image_)) suggest_draft(new_image_);
#ifdef _WIN32
        if(ImGui::Button("Browse for PNG...")) {
          try {
            if(auto image = browse_png(root_); !image.empty()) suggest_draft(std::move(image));
          } catch(const std::exception &error) { new_sprite_.error = error.what(); }
        }
        if(new_external_) ImGui::TextWrapped("The PNG is copied beside the descriptor. A suffix is added if its filename is taken.");
#endif
        return !new_image_.empty();
      }, [&](const fs::path &file, const std::string &relative) { create(file, relative); });
      const auto requested = std::exchange(pending_tab_, {});
      for(auto it = tabs_.begin(); it != tabs_.end();) {
        auto &[path, tab] = *it;
        bool keep = true;
        ImGuiTabItemFlags flags = path == requested ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
        const bool unsaved = tab.dirty || tab.timing_pending();
        if(unsaved) flags |= ImGuiTabItemFlags_UnsavedDocument;
        ImGui::PushID(path.c_str());
        const auto label = fs::u8path(path).filename().u8string() + "###" + path;
        if(begin_tab(label.c_str(), &keep, flags)) {
          active_tab_ = path;
          item_tooltip("%s", path.c_str());
          if(tab.loaded) {
            if(!tab.vfx_path.empty()) draw_vfx_binding(path, tab, bind_vfx);
            draw_tab(tab, list_pngs);
          } else {
            if(ImGui::Button("Reload")) load(path, tab);
            if(!tab.error.empty()) ImGui::TextWrapped("%s", tab.error.c_str());
          }
          ImGui::EndTabItem();
        }
        ImGui::PopID();
        // Closing a tab with unsaved edits asks first.
        if(!keep && unsaved) {
          closing_tab_ = path;
          keep = true;
        }
        if(keep) ++it;
        else {
          if(active_tab_ == path) active_tab_.clear();
          it = tabs_.erase(it);
        }
      }
      ImGui::EndTabBar();
    }
    if(const auto closing = tabs_.find(closing_tab_); closing != tabs_.end()) {
      auto &[path, tab] = *closing;
      const auto choice = unsaved_close_prompt(path, tab.error, [&] { return save_tab(path, tab); });
      if(choice != CloseChoice::Waiting) closing_tab_.clear();
      if(choice == CloseChoice::Close) {
        if(active_tab_ == path) active_tab_.clear();
        if(pending_tab_ == path) pending_tab_.clear();
        // The duration box's ID comes from the path, so a reopened tab would inherit the discarded text.
        numeric_discard(tab.duration_id);
        tabs_.erase(closing);
      }
    }
    if(tabs_.empty()) wrapped_hint("No sprite open. Use + above to create one, or open a .sprite.json from Project Files.");
    if(refresh_pending_) { refresh_pending_ = false; refresh_files(); }
  }

  void SpriteAssets::draw_vfx_binding(const std::string &path, Tab &tab, const BindVfx &bind_vfx) {
    ImGui::TextWrapped("New layer for %s", tab.vfx_path.c_str());
    ImGui::BeginDisabled(!tab.descriptor.clips.count(tab.clip));
    const bool use_clip = ImGui::Button("Save & bind clip");
    ImGui::EndDisabled();
    item_tooltip("Save the sprite and add the selected clip to the effect.");
    ImGui::SameLine();
    ImGui::BeginDisabled(!tab.preview.texture);
    const bool use_cell = ImGui::Button("Save & bind cell");
    ImGui::EndDisabled();
    item_tooltip("Save the sprite and add the picked atlas cell to the effect.");
    ImGui::SameLine();
    if(compact_button("Cancel binding")) {
      tab.vfx_path.clear();
      tab.error.clear();
    } else if((use_clip || use_cell) && save_tab(path, tab)) {
      const auto clip = use_clip ? std::string_view(tab.clip) : std::string_view{};
      tab.error = bind_vfx(tab.vfx_path, path, clip, use_cell ? tab.cell : 0);
      if(tab.error.empty()) tab.vfx_path.clear();
    }
  }

  void SpriteAssets::draw_tab(Tab &tab, const std::function<std::vector<std::string>()> &list_pngs) {
    if(tab.timing_pending()) {
      ImGui::TextWrapped("Unapplied frame duration input. Apply it in its clip / frame before Save, or explicitly discard all timing inputs.");
      if(compact_button("Discard unapplied duration inputs")) numeric_discard(tab.duration_id);
    }
    if(compact_button("Sheet settings")) {
      pngs_ = list_pngs();
      ImGui::OpenPopup("Sprite sheet settings");
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%u x %u px frames", tab.descriptor.frame_width, tab.descriptor.frame_height);
    item_tooltip("%s", tab.descriptor.image.c_str());
    // The same bounded, centred popup as Add Component: the image list scrolls and Apply grid stays visible.
    ImVec2 max_size(0, 0);
    if(ImGui::IsPopupOpen("Sprite sheet settings")) max_size = center_creation_popup(30.0f, ImGuiCond_Always);
    if(ImGui::BeginPopup("Sprite sheet settings")) {
      auto selected = tab.descriptor.image;
      // Below the list: a separator, the "Frame size" label line, the boxes row and any error.
      begin_popup_list("Sheet image", max_size, tab.error.empty() ? 1 : 4);
      const bool picked = pick_png(pngs_, selected);
      ImGui::EndChild();
      if(picked) {
        try {
          auto preview = load_png(renderer_, root_, selected);
          const auto count = check_grid(tab.descriptor, preview, tab.width, tab.height);
          const bool modified = tab.descriptor.image != selected || tab.descriptor.frame_width != unsigned(tab.width) ||
                                tab.descriptor.frame_height != unsigned(tab.height);
          if(modified) record_edit(tab);
          tab.descriptor.image = std::move(selected);
          tab.descriptor.frame_width = tab.width;
          tab.descriptor.frame_height = tab.height;
          tab.preview = std::move(preview);
          tab.cell = std::min(tab.cell, count - 1);
          if(modified) changed(tab);
          else tab.error.clear();
        } catch(const std::exception &error) { tab.error = error.what(); }
        if(tab.error.empty()) ImGui::CloseCurrentPopup();
      }
      ImGui::Separator();
      ImGui::TextUnformatted("Frame size (px)");
      int dimensions[] = {tab.width, tab.height};
      const float box_width = ImGui::GetFontSize() * 6.0f;
      if(numeric_pair<int>("##Frame width","##Frame height",sdk::FieldType::Int32,dimensions,1.0f,1,max_dimension,box_width)) {
        tab.width = dimensions[0];
        tab.height = dimensions[1];
      }
      ImGui::SameLine();
      if(ImGui::Button("Apply grid")) {
        try {
          const auto count = check_grid(tab.descriptor, tab.preview, tab.width, tab.height);
          if(tab.descriptor.frame_width != unsigned(tab.width) || tab.descriptor.frame_height != unsigned(tab.height)) {
            record_edit(tab);
            tab.descriptor.frame_width = tab.width;
            tab.descriptor.frame_height = tab.height;
            tab.cell = std::min(tab.cell, count - 1);
            changed(tab);
          } else tab.error.clear();
          ImGui::CloseCurrentPopup();
        } catch(const std::exception &error) { tab.error = error.what(); }
      }
      if(!tab.error.empty()) ImGui::TextWrapped("%s", tab.error.c_str());
      ImGui::EndPopup();
    }
    if(!tab.error.empty()) ImGui::TextWrapped("%s", tab.error.c_str());
    SplitOptions options{"##sprite_splitter", "Atlas", "Clips", ImGui::GetFrameHeight() * 6.0f, ImGui::GetFrameHeight() * 6.0f};
    options.first_window_flags = ImGuiWindowFlags_HorizontalScrollbar;
    split_pane(tab.split, options, [&] { draw_atlas(tab); }, [&] { draw_clip(tab); });
  }

  void SpriteAssets::draw_atlas(Tab &tab) {
    ImGui::SeparatorText("Atlas cells");
    const auto &grid = tab.descriptor;
    if(!tab.preview.texture || tab.preview.width % grid.frame_width || tab.preview.height % grid.frame_height) {
      ImGui::TextWrapped("Choose a PNG and apply a frame size that divides its dimensions.");
      return;
    }
    const auto columns = tab.preview.width / grid.frame_width;
    const auto rows = tab.preview.height / grid.frame_height;
    int cell = static_cast<int>(tab.cell);
    ImGui::TextUnformatted("Cell (zero-based)");ImGui::SameLine();
    if(numeric_edit<int>("##Cell",sdk::FieldType::Int32,cell,cell,ImGui::GetFontSize()*6,1.0f,0,int(rows*columns)-1)) tab.cell = cell;
    const int zoom = tab.atlas_zoom ? tab.atlas_zoom
      : fitted_atlas_zoom(ImGui::GetContentRegionAvail().x, float(tab.preview.width),
                          float(std::min(grid.frame_width, grid.frame_height)), ImGui::GetFontSize() * 1.5f, max_atlas_zoom);
    atlas_zoom_slider(tab.atlas_zoom, zoom);

    // The whole sheet is one image item, like the tileset atlas: grid lines, the selected cell and a click target.
    const float cell_w = float(grid.frame_width * zoom), cell_h = float(grid.frame_height * zoom);
    const ImVec2 origin = ImGui::GetCursorScreenPos(), size(columns * cell_w, rows * cell_h);
    ImGui::InvisibleButton("atlas cells", size);
    atlas_zoom_wheel(tab.atlas_zoom, zoom);
    const ImVec2 end(origin.x + size.x, origin.y + size.y);
    auto &draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(origin, end, ImGui::GetColorU32(ImGuiCol_FrameBg));
    draw.AddImage(reinterpret_cast<ImTextureID>(tab.preview.texture.get()), origin, end);
    const auto line = ImGui::GetColorU32(ImGuiCol_Border, .45f);
    for(unsigned column = 1; column < columns; ++column) draw.AddLine({origin.x + column * cell_w, origin.y}, {origin.x + column * cell_w, end.y}, line);
    for(unsigned row = 1; row < rows; ++row) draw.AddLine({origin.x, origin.y + row * cell_h}, {end.x, origin.y + row * cell_h}, line);
    if(tab.cell < rows * columns) {
      const ImVec2 selected(origin.x + tab.cell % columns * cell_w, origin.y + tab.cell / columns * cell_h);
      draw.AddRect(selected, {selected.x + cell_w, selected.y + cell_h}, ImGui::GetColorU32(ImGuiCol_CheckMark), 0.0f, 0, 2.0f);
    }
    if(ImGui::IsItemHovered()) {
      const ImVec2 mouse = ImGui::GetIO().MousePos;
      const unsigned column = std::min(columns - 1, unsigned((mouse.x - origin.x) / cell_w));
      const unsigned row = std::min(rows - 1, unsigned((mouse.y - origin.y) / cell_h));
      const unsigned index = row * columns + column;
      ImGui::SetTooltip("Cell %u", index);
      if(ImGui::IsItemClicked(ImGuiMouseButton_Left)) tab.cell = index;
    }
  }

  void SpriteAssets::draw_clip(Tab &tab) {
    ImGui::SeparatorText("Named clips");
    auto &grid = tab.descriptor;
    if(ImGui::BeginCombo("Clip", tab.clip.empty() ? "Select a clip" : tab.clip.c_str())) {
      for(const auto &[name, clip] : grid.clips) {
        ImGui::PushID(&clip);
        if(ImGui::Selectable(name.c_str(), name == tab.clip)) {
          tab.clip = name;
          tab.frame = tab.elapsed = 0;
          tab.playing = false;
        }
        if(name == tab.clip) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    const auto count = tab.preview.texture && !(tab.preview.width % grid.frame_width) && !(tab.preview.height % grid.frame_height)
      ? (tab.preview.width / grid.frame_width) * (tab.preview.height / grid.frame_height) : 0;
    const bool enter = ImGui::InputTextWithHint("Name", "e.g. walk", tab.clip_name.data(), tab.clip_name.size(), ImGuiInputTextFlags_EnterReturnsTrue);
    const std::string_view proposed = tab.clip_name.data();
    const bool fresh_name = !proposed.empty() && proposed.find_first_not_of(" \t\r\n") != proposed.npos && !grid.clips.count(proposed);
    ImGui::BeginDisabled(!fresh_name || !count);
    const bool add = ImGui::Button("Add clip") || enter;
    ImGui::EndDisabled();
    if(add && fresh_name && count) {
      record_edit(tab);
      tab.clip = proposed;
      auto &clip = grid.clips[tab.clip];
      clip.frames.push_back({tab.cell, 100});
      tab.clip_name = {};
      tab.frame = 0;
      tab.playing = false;
      changed(tab);
    }
    auto selected = grid.clips.find(tab.clip);
    if(selected == grid.clips.end()) return;
    ImGui::SameLine();
    ImGui::BeginDisabled(!fresh_name || add);
    const bool rename = ImGui::Button("Rename");
    ImGui::EndDisabled();
    if(rename) {
      record_edit(tab);
      auto clip = grid.clips.extract(selected);
      tab.clip = proposed;
      clip.key() = tab.clip;
      selected = grid.clips.insert(std::move(clip)).position;
      tab.clip_name = {};
      changed(tab);
    }
    ImGui::SameLine();
    if(ImGui::Button("Delete clip")) ImGui::OpenPopup("Delete selected clip?");
    if(ImGui::BeginPopup("Delete selected clip?")) {
      ImGui::TextUnformatted(selected->first.c_str());
      if(ImGui::Button("Delete")) {
        record_edit(tab);
        grid.clips.erase(selected);
        tab.clip = grid.clips.empty() ? std::string{} : grid.clips.begin()->first;
        tab.frame = 0;
        tab.playing = false;
        changed(tab);
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
      }
      ImGui::SameLine();
      if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }

    auto &clip = selected->second;
    bool loop = clip.loop;
    if(ImGui::Checkbox("Loop", &loop)) { record_edit(tab); clip.loop = loop; changed(tab); }
    const auto total = clip.loop ? 0 : sdk::detail::timed_frame_duration(clip.frames);
    const auto now = now_ms();
    auto elapsed = tab.elapsed + (tab.playing ? now - tab.started : 0);
    if(!clip.loop && elapsed >= total) { tab.playing = false; tab.elapsed = elapsed = total; }
    if(ImGui::Button(tab.playing ? "Pause###playback" : "Play###playback")) {
      if(tab.playing) tab.elapsed = elapsed;
      else {
        if(!clip.loop && tab.elapsed >= total) tab.elapsed = elapsed = 0;
        tab.started = now;
      }
      tab.playing = !tab.playing;
    }
    ImGui::SameLine();
    if(ImGui::Button("Restart")) { tab.elapsed = elapsed = 0; tab.started = now; }
    if(tab.playing) request_frame(next_timed_frame_ms(clip.frames, elapsed));
    const unsigned shown = sdk::sprite_cell_at(clip, elapsed);
    if(shown < count) {
      ImVec2 uv0, uv1;
      cell_uv(tab.preview, grid, shown, uv0, uv1);
      const float scale = std::min(7.f * ImGui::GetFontSize(), ImGui::GetContentRegionAvail().x) /
                          std::max(grid.frame_width, grid.frame_height);
      if(scale > 0) ImGui::Image(reinterpret_cast<ImTextureID>(tab.preview.texture.get()),
                                 {grid.frame_width * scale, grid.frame_height * scale}, uv0, uv1);
    } else ImGui::TextDisabled("Preview cell is outside the atlas.");

    ImGui::SeparatorText("Frames");
    ImGui::BeginDisabled(!count || clip.frames.size() >= max_frames);
    if(ImGui::Button("Append picked cell")) {
      record_edit(tab);
      tab.frame = clip.frames.size();
      clip.frames.push_back({tab.cell, 100});
      changed(tab);
    }
    ImGui::EndDisabled();
    if(clip.frames.size() >= max_frames) ImGui::TextDisabled("Maximum 1024 frames per clip.");
    draw_frame_timing_list("##frames", "Cell", clip.frames, tab.frame,
                           {-1, 6 * ImGui::GetTextLineHeightWithSpacing()});
    tab.frame = std::min(tab.frame, clip.frames.size() - 1);
    auto &frame = clip.frames[tab.frame];
    ImGui::TextUnformatted("Duration (ms)");ImGui::SameLine();
    // One box per tab: only invalid typed text stays pending, and it applies to the frame on screen once corrected.
    tab.duration_id = ImGui::GetID("##duration");
    uint32_t duration = frame.duration_ms;
    if(numeric_edit<uint32_t>("##duration", sdk::FieldType::UInt32, frame.duration_ms, duration, ImGui::GetFontSize() * 8, 1.0f, 1, 60000)) {
      record_edit(tab);frame.duration_ms=duration;changed(tab);
    }
    ImGui::SameLine();
    const bool mixed = std::any_of(clip.frames.begin(), clip.frames.end(), [&](const auto &entry) {
      return entry.duration_ms != frame.duration_ms;
    });
    ImGui::BeginDisabled(!mixed);
    if(ImGui::Button("Set all")) {
      record_edit(tab);
      const auto ms = frame.duration_ms;
      for(auto &entry : clip.frames) entry.duration_ms = ms;
      changed(tab);
    }
    ImGui::EndDisabled();
    item_tooltip("Apply the selected duration to every frame in this clip.");
    ImGui::BeginDisabled(!count || tab.cell == frame.cell);
    if(ImGui::Button("Use picked cell")) { record_edit(tab); frame.cell = tab.cell; changed(tab); }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(tab.frame == 0);
    if(ImGui::Button("Move up")) { record_edit(tab); std::swap(clip.frames[tab.frame], clip.frames[tab.frame - 1]); --tab.frame; changed(tab); }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(tab.frame + 1 == clip.frames.size());
    if(ImGui::Button("Move down")) { record_edit(tab); std::swap(clip.frames[tab.frame], clip.frames[tab.frame + 1]); ++tab.frame; changed(tab); }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(clip.frames.size() <= 1);
    if(ImGui::Button("Remove frame")) {
      record_edit(tab);
      clip.frames.erase(clip.frames.begin() + tab.frame);
      tab.frame = std::min(tab.frame, clip.frames.size() - 1);
      changed(tab);
    }
    ImGui::EndDisabled();
  }
}
