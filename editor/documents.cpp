#include "documents.hpp"
#include "project_paths.hpp"
#include "tabs.hpp"
#include "text_file.hpp"
#include "toolbar.hpp"
#include "numeric_field.hpp"
#ifndef __EMSCRIPTEN__
#include "project_references.hpp"
#include "scene_rename.hpp"
#endif
#ifndef __EMSCRIPTEN__
#include "../libs/game_scene/model_import.hpp"
#include "three_d_descriptor.hpp"
#endif
#include "../libs/world/audio_descriptor.hpp"
#include "../libs/game_scene/vfx_descriptor.hpp"
#include "vfx3d_starts.hpp"
#include "font_path.hpp"
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace editor {
  namespace fs = std::filesystem;
  namespace {
    constexpr int text_limit = 256 * 1024;
    constexpr int png_limit = 16 * 1024 * 1024;

    std::vector<uint8_t> read_png(const fs::path &path) {
      std::vector<uint8_t> bytes;
      if(!read_file_limited(path, png_limit, bytes) || bytes.empty())
        throw std::runtime_error("PNG is empty, unreadable, or exceeds 16 MiB.");
      return bytes;
    }

    bool matches_disk(const fs::path &path, std::string_view original) {
      std::ifstream in(path, std::ios::binary);
      if(!in) return false;
      std::array<char, 4096> bytes;
      while(!original.empty()) {
        const auto n = std::min(original.size(), bytes.size());
        if(!in.read(bytes.data(), static_cast<std::streamsize>(n)) || std::memcmp(bytes.data(), original.data(), n) != 0)
          return false;
        original.remove_prefix(n);
      }
      return in.peek() == std::char_traits<char>::eof() && in.eof() && !in.bad();
    }

    bool is_tileset(std::string_view name) { return project_file_has_suffix(name, ".tileset.json"); }
    bool is_audio_descriptor(std::string_view name) { return project_file_has_suffix(name, ".audio.json"); }
    bool is_input_bindings(std::string_view name) { return project_file_has_suffix(name, ".bindings"); }

    // The noun for a panel that creates its own files, as its + button and empty state name it.
    const char *created_asset(Documents::Panel panel) {
      switch(panel) {
        case Documents::UI: return "UI layout";
        case Documents::Audio: return "audio cue file";
        case Documents::Vfx: return "VFX effect";
        case Documents::Input: return "input bindings file";
        default: return "bitmap font";
      }
    }

    bool is_relative_wav(std::string_view path) {
      constexpr std::string_view suffix = ".wav";
      if(path.size() <= suffix.size() || path.front() == '/' || path.find_first_of(":\\") != path.npos ||
         !std::equal(suffix.begin(), suffix.end(), path.end() - suffix.size(),
                     [](char a, unsigned char b) { return a == std::tolower(b); }) ||
         std::any_of(path.begin(), path.end(), [](unsigned char c) { return c < ' ' || c == 127; })) return false;
      for(auto slash = path.find('/'); slash != path.npos; slash = path.find('/')) {
        if(path.substr(0, slash) == "..") return false;
        path.remove_prefix(slash + 1);
      }
      return path.size() > suffix.size();
    }

    enum class FileKind { Hidden, Text, Asset, Png, Font, Viewport };

    FileKind file_kind(const fs::path &path) {
      if(path.extension() == ".scene" || path.extension() == ".map") return FileKind::Viewport;
      auto ext = path.extension().u8string();
      for(auto &c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      if(ext == ".png") return FileKind::Png;
      if(ext == ".font") return FileKind::Font;
      constexpr std::string_view text[] = {
        ".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl", ".cmake",
        ".scene", ".json", ".yaml", ".yml", ".toml",
        ".ini", ".cfg", ".bindings", ".csv", ".lua", ".py", ".glsl", ".vert", ".frag", ".txt", ".md", ".obj", ".mtl"
      };
      constexpr std::string_view assets[] = {
        ".jpg", ".jpeg", ".bmp", ".gif", ".webp", ".svg", ".ase", ".aseprite",
        ".wav", ".ogg", ".flac", ".mp3", ".mod", ".xm", ".ttf", ".otf", ".glb", ".gltf", ".fbx"
      };
      for(const auto type : text) if(ext == type) return FileKind::Text;
      for(const auto type : assets) if(ext == type) return FileKind::Asset;
      return FileKind::Hidden;
    }

    bool plain_entry(const fs::path &path, fs::file_status status) {
      if(!fs::is_directory(status) && !fs::is_regular_file(status)) return false;
#ifdef _WIN32
      // Junctions and mounted volumes can look like ordinary directories to symlink_status().
      const auto attributes = GetFileAttributesW(path.c_str());
      return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
      (void)path;
      return true;
#endif
    }

    fs::file_status checked_entry(const fs::path &root, const fs::path &relative) {
      if(root.empty() || relative.has_root_path() || fs::canonical(root) != root)
        throw std::runtime_error("The path is outside the project.");
      auto path = root;
      auto status = fs::symlink_status(path);
      if(!fs::is_directory(status) || !plain_entry(path, status))
        throw std::runtime_error("The project root is not a regular directory.");
      for(const auto &part : relative) {
        if(part.empty() || part == "." || part == ".." || !fs::is_directory(status))
          throw std::runtime_error("Invalid project path.");
        path /= part;
        status = fs::symlink_status(path);
        if(!fs::exists(status)) throw std::runtime_error("A project entry no longer exists: " + path.u8string());
        if(!plain_entry(path, status))
          throw std::runtime_error("Links, junctions and special files are not supported: " + path.u8string());
      }
      return status;
    }

    struct FileOperationEntry {
      fs::path relative;
      bool directory;
    };

    std::vector<FileOperationEntry> collect_entries(const fs::path &root, const fs::path &relative) {
      const auto directory = fs::is_directory(checked_entry(root, relative));
      std::vector<FileOperationEntry> entries{{relative, directory}};
      if(directory) {
        for(const auto &entry : fs::recursive_directory_iterator(root / relative)) {
          const auto status = entry.symlink_status();
          if(!plain_entry(entry.path(), status))
            throw std::runtime_error("Links, junctions and special files are not supported: " + entry.path().u8string());
          entries.push_back({entry.path().lexically_relative(root), fs::is_directory(status)});
        }
      }
      return entries;
    }

    void expect_kind(const fs::path &root, const FileOperationEntry &entry) {
      if(fs::is_directory(checked_entry(root, entry.relative)) != entry.directory)
        throw std::runtime_error("A project entry changed type: " + entry.relative.u8string());
    }
  }

  Documents::Documents(const fs::path &root, SDL_Renderer *renderer) : root_(root), renderer_(renderer) {
    new_font_.width_em = 42.0f;
#ifndef __EMSCRIPTEN__
    new_mesh_.width_em = 44.0f;
#endif
    if(root_.empty()) return;
    refresh_files();
  }

  Documents::~Documents() {
#ifndef __EMSCRIPTEN__
    stop_audio();
    if(audio_initialized_) SDL_QuitSubSystem(SDL_INIT_AUDIO);
#endif
  }

  void Documents::AudioEditor::parse(const std::string &source) {
    const auto previous = selected < cues.size() ? cues[selected].first : std::string{};
    needs_parse = false;
    parse_error.clear();
    cues.clear();
    try {
      const auto json = sdk::parse_audio_descriptor(source);
      cues.reserve(json.size());
      for(auto item = json.begin(); item != json.end(); ++item)
        cues.emplace_back(item.key(), sdk::audio_cue_path(item.key(), *item));
    } catch(const std::exception &error) {
      cues.clear();
      parse_error = error.what();
    }
    if(cues.empty()) select(std::string::npos);
    else {
      const auto entry = std::find_if(cues.begin(), cues.end(), [&](const auto &cue) { return cue.first == previous; });
      select(entry == cues.end() ? 0 : static_cast<std::size_t>(entry - cues.begin()));
    }
  }

  void Documents::AudioEditor::select(std::size_t index) {
    selected = index;
    if(index < cues.size()) {
      id = cues[index].first;
      wav = cues[index].second;
    } else {
      id.clear();
      wav.clear();
    }
    playback_error.clear();
  }

  void Documents::AudioEditor::write(std::string &source) const {
    auto json = nlohmann::json::object();
    for(const auto &[cue_id, path] : cues) json[cue_id] = path;
    const bool trailing_newline = !source.empty() && source.back() == '\n';
    source = json.dump(2);
    if(trailing_newline) source += '\n';
  }

  void Documents::Tab::load_text() {
    content = decode_text(original, bom, line_ending);
    history.reset(content);
    history_pending = false;
    index_lines();
  }

  void Documents::Tab::index_lines() {
    line_starts.clear();
    line_starts.push_back(0);
    for(auto next = content.find('\n'); next != content.npos; next = content.find('\n', next + 1))
      line_starts.push_back(static_cast<int>(next + 1));
  }

  void Documents::Tab::update_cursor(int offset) {
    cursor = std::clamp(offset, 0, static_cast<int>(content.size()));
    const auto start = std::upper_bound(line_starts.begin(), line_starts.end(), cursor);
    line = static_cast<int>(start - line_starts.begin());
    column = ImTextCountCharsFromUtf8(content.data() + start[-1], content.data() + cursor) + 1;
  }

  void Documents::Tab::content_changed() {
    static uint64_t edits = 0;
    revision = ++edits;
    index_lines();
    history_pending = true;
#ifndef __EMSCRIPTEN__
    if(material) material->needs_parse = true;
#endif
    modified = !same_text(std::string_view(original).substr(bom ? utf8_bom.size() : 0), content);
    if(!modified) save_error.clear();
  }

  bool Documents::dirty() const {
    return std::any_of(tabs_.begin(), tabs_.end(), [](const Tab &tab) { return tab.unsaved(); });
  }

  bool Documents::active_dirty(Panel panel) const {
    return std::any_of(tabs_.begin(), tabs_.end(), [&](const Tab &tab) { return tab.unsaved() && tab.path == panels_[panel].active; });
  }

  void Documents::save_active(Panel panel) {
    for(auto &tab : tabs_) if(tab.path == panels_[panel].active) save(tab);
  }

  void Documents::save_all() {
    for(auto &tab : tabs_) if(tab.unsaved()) save(tab);
  }

  bool Documents::can_history(Panel panel,bool redo) const {
    for(const auto &tab:tabs_) {
      if(tab.path!=panels_[panel].active) continue;
      if(tab.vfx) return tab.vfx->can_history(redo);
      if(tab.input) return tab.input->can_history(redo);
      return tab.history.can(redo, tab.content);
    }
    return false;
  }
  void Documents::history(Panel panel,bool redo) {
    for(auto &tab:tabs_) {
      if(tab.path!=panels_[panel].active) continue;
      const bool changed = tab.vfx ? tab.vfx->history(tab.content,redo) : tab.input ? tab.input->history(tab.content,redo)
                                                                        : tab.history.apply(redo, tab.content);
      if(!changed) continue;
      tab.content_changed();
      tab.update_cursor(tab.cursor);
      if(tab.own_history()) continue;
      if(tab.ui) tab.ui->invalidate();
      if(tab.audio) tab.audio->needs_parse = true;
      tab.reload_text = true;
    }
  }

  bool Documents::capture_event(const SDL_Event &event) {
    for(auto &tab : tabs_) if(tab.input && tab.input->capture_event(event)) return true;
    return false;
  }

  void Documents::reload_saved_file(const std::string &path) {
    for(auto &tab : tabs_) {
      if(tab.path != path) continue;
      if(tab.modified) {
        tab.save_error = "Project settings changed on disk. Keep your unsaved text before discarding and reopening it.";
        continue;
      }
      try {
        const auto file = resolve_project_file(root_, fs::u8path(path), true);
        std::string text;
        if(file.empty() || !read_file_limited(file, text_limit, text) || !is_utf8_text(text))
          throw std::runtime_error("Saved project settings are no longer readable UTF-8 text within the text editor's file limit.");
        tab.original = std::move(text);
        tab.load_text();
        tab.update_cursor(tab.cursor);
        tab.save_error.clear();
        tab.reload_text = true;
        if(tab.input) tab.input->invalidate();
      } catch(const std::exception &error) { tab.save_error = error.what(); }
    }
  }
#ifndef __EMSCRIPTEN__
  void Documents::check_scene_rename(const std::vector<SceneRenameFile> &files, bool undo) const {
    for(const auto &file : files) {
      const auto &expected = undo ? file.after : file.before;
      const auto &replacement = undo ? file.before : file.after;
      for(const auto &tab : tabs_) {
        if(tab.path != file.path) continue;
        if(tab.modified || tab.original != expected)
          throw std::runtime_error("Save or discard and reopen the affected text tab before renaming: " + file.path);
        if(replacement.size() > text_limit || !is_utf8_text(replacement))
          throw std::runtime_error("Renamed text exceeds the open text editor's limits: " + file.path);
      }
    }
  }

  void Documents::apply_scene_rename(const std::vector<SceneRenameFile> &files, bool undo) {
    check_scene_rename(files, undo);
    for(const auto &file : files) {
      for(auto &tab : tabs_) {
        if(tab.path != file.path) continue;
        tab.original = undo ? file.before : file.after;
        tab.load_text();
        tab.update_cursor(tab.cursor);
        tab.modified = false;
        tab.save_error.clear();
        tab.reload_text = true;
      }
    }
  }
#endif


  bool Documents::save(Tab &tab) {
    if(tab.vfx && tab.vfx->pending()) {tab.save_error="Correct or discard the invalid visual effect draft in VFX before saving. No invalid settings were saved.";return false;}
    if(!tab.modified) return true;
    try {
      const auto relative = fs::u8path(tab.path);
      const auto path = root_ / relative;
      const auto unchanged = [&] { return resolve_project_file(root_, relative, true) == path && matches_disk(path, tab.original); };
      const std::string changed = "File changed on disk or is no longer readable. Keep a copy of your edits before discarding and reopening it.";
      if(!unchanged()) throw std::runtime_error(changed);

      const auto size = (tab.bom ? utf8_bom.size() : 0) + tab.content.size() + (tab.line_starts.size() - 1) * (tab.line_ending.size() - 1);
      if(size > text_limit) throw std::runtime_error("Cannot save text larger than 256 KiB.");
      std::string output = encode_text(tab.content, tab.bom, tab.line_ending);

#ifndef __EMSCRIPTEN__
      check_three_d_descriptor(root_, relative, output);
#endif
      StagedFile staged(path, output);
      if(!unchanged()) throw std::runtime_error(changed);
      staged.publish();
      tab.original = std::move(output);
      tab.modified = false;
      tab.save_error.clear();
#ifndef __EMSCRIPTEN__
      if(is_three_d_descriptor(relative) || is_vfx3d_descriptor(tab.path)) three_d_refresh_ = true;
#endif
      return true;
    } catch(const std::exception &error) {
      tab.save_error = error.what();
      return false;
    }
  }

  bool Documents::open(const std::string &name, bool source) {
    const auto path = fs::u8path(name).lexically_normal();
    const auto kind = file_kind(path);
    if(kind == FileKind::Hidden || kind == FileKind::Asset) { error_ = "Choose an openable project file."; return false; }
    const auto target = resolve_project_file(root_, path, true);
    if(target.empty()) { error_ = "Cannot open a file outside the project or a file that does not exist."; return false; }
    const auto key = path.generic_u8string();
    if(!source && (kind == FileKind::Viewport || is_tileset(key) ||
       (path.extension() == ".json" && (path.stem().extension() == ".sprite" || path.stem().extension() == ".mesh")))) {
      asset_request_ = key;
      error_.clear();
      return true;
    }
    if(kind == FileKind::Text && target != root_ / path) {
      error_ = "Open the original project file to edit it, not a symbolic link or alias.";
      return false;
    }
    error_.clear();
    const auto panel = kind == FileKind::Png ? Images : kind == FileKind::Font ? Fonts : is_ui_layout(key) ? UI :
      is_audio_descriptor(key) ? Audio : is_vfx_descriptor(key) || is_vfx3d_descriptor(key) ? Vfx : is_input_bindings(key) ? Input : Text;
    const auto select = [&] {
      panels_[panel].active = key;
      panels_[panel].select = true;
      panel_request_ = panel;
      return true;
    };
    for(auto &tab : tabs_) if(tab.path == key) { if(source) tab.show_source = true; return select(); }
    Tab tab;
    tab.show_source = source;
    tab.panel = panel;
    tab.path = key;
    tab.label = path.filename().u8string() + "###" + key;
    if(kind == FileKind::Font) tab.font.emplace();
    else if(kind == FileKind::Png) {
      try { error_ = tab.image.load_png(renderer_, read_png(target)); }
      catch(const std::exception &error) { error_ = error.what(); }
      if(!error_.empty()) return false;
    } else {
      if(!read_file_limited(target, text_limit, tab.original) || !is_utf8_text(tab.original)) {
        error_ = "File is not readable UTF-8 text of at most 256 KiB.";
        return false;
      }
      tab.load_text();
      if(panel == UI) tab.ui.emplace();
      else if(panel == Audio) tab.audio.emplace();
      else if(panel == Input) tab.input.emplace();
      else if(is_vfx_descriptor(key)) {
        tab.vfx = make_vfx_editor(renderer_, root_);
        tab.label = "2D: " + tab.label;
      } else if(is_vfx3d_descriptor(key)) {
        tab.vfx = make_vfx3d_editor(root_, key, draw_effect_3d_);
        tab.label = "3D: " + tab.label;
      }
      #ifndef __EMSCRIPTEN__
      else if(path.extension() == ".json" && path.stem().extension() == ".material") tab.material.emplace();
      #endif
    }
    tabs_.push_back(std::move(tab));
    return select();
  }

  void Documents::draw_document(Tab &tab) {
    ImGui::TextDisabled("%s", tab.path.c_str());
    if(!tab.ui) toolbar_next("Save");
    ImGui::BeginDisabled(!tab.unsaved());
    if(compact_button("Save")) save(tab);
    ImGui::EndDisabled();
    bool visual_editor = bool(tab.ui || tab.audio || tab.vfx || tab.input);
#ifndef __EMSCRIPTEN__
    visual_editor = visual_editor || bool(tab.material);
#endif
    if(visual_editor) {
      const char *visual = tab.audio ? "Show Cues" : tab.input ? "Show Bindings" : "Show Preview";
      toolbar_next(tab.show_source ? visual : "Show Text");
      ImGui::BeginDisabled(tab.vfx && tab.vfx->pending());
      if(compact_button(tab.show_source ? visual : "Show Text")) tab.show_source = !tab.show_source;
      ImGui::EndDisabled();
      if(tab.vfx && tab.vfx->pending()) item_tooltip("Correct or discard the invalid visual draft before switching editors.");
    }
    if(!tab.save_error.empty()) ImGui::TextWrapped("%s", tab.save_error.c_str());
    ImGui::Separator();

    if(tab.ui && !tab.show_source) {
      if(tab.ui->draw(tab.content, renderer_, root_, font_paths_)) {
        tab.content_changed();
        tab.update_cursor(tab.cursor);
      }
    } else if(tab.audio && !tab.show_source) draw_audio(tab);
    else if(tab.input && !tab.show_source) {
      if(tab.input->draw(tab.content, registry_)) {
        tab.content_changed();
        tab.update_cursor(tab.cursor);
      }
    }
    else if(tab.vfx && !tab.show_source) draw_vfx(tab);
#ifndef __EMSCRIPTEN__
    else if(tab.material && !tab.show_source) draw_material(tab);
#endif
    else draw_text(tab);
    // A drag, or typing in one box, is one Undo step, recorded when it ends.
    if(tab.history_pending && !tab.own_history() && !ImGui::IsAnyItemActive()) {
      tab.history.settle(tab.content);
      tab.history_pending = false;
    }
  }

  void Documents::draw_vfx(Tab &tab) {
#ifndef __EMSCRIPTEN__
    const auto audition = [&](const std::string &wav) {
      return is_relative_wav(wav) ? play_audio(tab.path, wav) : std::string("Expected a project-relative WAV path.");
    };
#else
    const std::function<std::string(const std::string &)> audition;
#endif
    const auto new_sprite_layer = [&] { vfx_sprite_request_ = tab.path; };
    const auto files = [this](const char *suffix) {
      refresh_files(true);
      return files_ending({suffix});
    };
    if(tab.vfx->draw(tab.content, {sprite_stems_, audio_paths_, files, audition, new_sprite_layer})) {
      tab.content_changed();
      tab.update_cursor(tab.cursor);
    }
  }

  std::string Documents::take_vfx_sprite_request() { return std::exchange(vfx_sprite_request_, {}); }

  std::string Documents::bind_vfx_layer(const std::string &effect, const std::string &sprite,
                                        std::string_view clip, unsigned cell) {
    for(auto &tab : tabs_) {
      if(tab.path != effect || !tab.open || !tab.vfx) continue;
      auto error = tab.vfx->add_sprite_layer(tab.content, sprite, clip, cell);
      if(!error.empty()) return error;
      tab.content_changed();
      tab.update_cursor(tab.cursor);
      tab.show_source = false;
      panels_[Vfx] = {tab.path, true};
      panel_request_ = Vfx;
      return {};
    }
    return "Reopen the effect before binding its sprite layer.";
  }

  void Documents::draw_audio(Tab &tab) {
    auto &audio = *tab.audio;
    if(audio.needs_parse) audio.parse(tab.content);
    if(!audio.parse_error.empty()) {
      ImGui::TextWrapped("%s Select Show Text to fix the cue file.", audio.parse_error.c_str());
      return;
    }

    if(ImGui::BeginCombo("Cue", audio.selected < audio.cues.size() ? audio.cues[audio.selected].first.c_str() : "New cue")) {
      for(std::size_t i = 0; i < audio.cues.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        const bool selected = audio.selected == i;
        if(ImGui::Selectable(audio.cues[i].first.c_str(), selected) && !selected) audio.select(i);
        if(selected) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(audio.selected == std::string::npos);
    if(ImGui::Button("New Cue")) audio.select(std::string::npos);
    ImGui::EndDisabled();

    const bool existing = audio.selected < audio.cues.size();
    // Changes to an existing cue apply on Enter or when the box loses focus, and on choosing a WAV file.
    bool commit = ImGui::InputText("Cue ID", &audio.id, ImGuiInputTextFlags_EnterReturnsTrue) || ImGui::IsItemDeactivatedAfterEdit();
    item_tooltip("The name the game's code plays this sound by.");
    ImGui::BeginDisabled(wav_paths_.empty());
    if(begin_value_combo("WAV", audio.wav.empty() ? "Select a project WAV" : audio.wav.c_str(), ImGuiComboFlags_HeightLarge)) {
      for(std::size_t i = 0; i < wav_paths_.size(); ++i) {
        const auto &path = wav_paths_[i];
        ImGui::PushID(static_cast<int>(i));
        const bool selected = path == audio.wav;
        if(ImGui::Selectable(path.c_str(), selected)) {
          audio.wav = path;
          audio.playback_error.clear();
          commit = true;
        }
        if(selected) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    if(compact_button("Refresh WAV Files")) refresh_files();
    if(!browser_error_.empty()) ImGui::TextWrapped("%s", browser_error_.c_str());
    if(!scan_error_.empty()) ImGui::TextWrapped("%s", scan_error_.c_str());
    if(wav_paths_.empty()) ImGui::TextDisabled("No WAV files found in the project.");

    const bool valid_wav = is_relative_wav(audio.wav);
    const bool id_changed = !existing || audio.id != audio.cues[audio.selected].first;
    const bool id_in_use = id_changed && std::any_of(audio.cues.begin(), audio.cues.end(), [&](const auto &cue) {
      return cue.first == audio.id;
    });
    if(id_in_use) ImGui::TextWrapped("That cue ID is already in use.");
    if(!valid_wav && !audio.wav.empty()) ImGui::TextWrapped("Choose a project-relative .wav path.");

#ifndef __EMSCRIPTEN__
    ImGui::BeginDisabled(!valid_wav);
    if(ImGui::Button("Play Preview")) audio.playback_error = play_audio(tab.path, audio.wav);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(audio_device_ == 0);
    if(ImGui::Button("Stop")) stop_audio();
    ImGui::EndDisabled();
    if(!audio.playback_error.empty()) ImGui::TextWrapped("%s", audio.playback_error.c_str());
#else
    ImGui::TextDisabled("Audio preview is available in the desktop editor.");
#endif

    const bool changed = id_changed || audio.wav != audio.cues[audio.selected].second;
    const bool usable = changed && !audio.id.empty() && !id_in_use && valid_wav;
    bool apply = existing && commit && usable, remove = false;
    if(existing) remove = ImGui::Button("Remove Cue");
    else {
      ImGui::BeginDisabled(!usable);
      apply = ImGui::Button("Add Cue");
      ImGui::EndDisabled();
    }
    if(apply) {
      if(existing) {
        auto &cue = audio.cues[audio.selected];
        cue.first = audio.id;
        cue.second = audio.wav;
      } else {
        audio.cues.emplace_back(audio.id, audio.wav);
        audio.selected = audio.cues.size() - 1;
      }
    } else if(remove) {
      audio.cues.erase(audio.cues.begin() + audio.selected);
      audio.select(audio.cues.empty() ? std::string::npos : std::min(audio.selected, audio.cues.size() - 1));
    }
    if(apply || remove) {
      audio.write(tab.content);
      tab.content_changed();
      tab.update_cursor(tab.cursor);
    }
  }

#ifndef __EMSCRIPTEN__
  std::string Documents::play_audio(const std::string &tab_path, const std::string &wav) {
    stop_audio();
    std::error_code error;
    if(fs::canonical(root_, error) != root_ || error) return "Cannot resolve the project root.";
    const auto path = resolve_project_file(root_, fs::u8path(wav), true);
    if(path.empty()) return "WAV is missing or is not a regular file inside the project: " + wav;

    SDL_AudioSpec spec{};
    Uint8 *samples = nullptr;
    Uint32 size = 0;
    if(!SDL_LoadWAV(path.u8string().c_str(), &spec, &samples, &size))
      return std::string("Could not load WAV: ") + SDL_GetError();
    const std::unique_ptr<Uint8, decltype(&SDL_FreeWAV)> decoded(samples, SDL_FreeWAV);
    if(size == 0) return "WAV contains no audio samples.";

    if(!audio_initialized_) {
      if(SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return std::string("Could not initialize audio: ") + SDL_GetError();
      audio_initialized_ = true;
    }
    spec.samples = 1024;
    // With no allowed changes SDL preserves the WAV format for queueing and converts for the device.
    audio_device_ = SDL_OpenAudioDevice(nullptr, 0, &spec, nullptr, 0);
    if(!audio_device_) return std::string("Could not open an audio device: ") + SDL_GetError();
    if(SDL_QueueAudio(audio_device_, decoded.get(), size) != 0) {
      const std::string message = SDL_GetError();
      stop_audio();
      return "Could not queue WAV: " + message;
    }
    playing_tab_ = tab_path;
    SDL_PauseAudioDevice(audio_device_, 0);
    return {};
  }

  void Documents::stop_audio() {
    if(audio_device_) SDL_CloseAudioDevice(std::exchange(audio_device_, 0));
    playing_tab_.clear();
  }
#endif

  void Documents::draw_text(Tab &tab) {
    const auto &style = ImGui::GetStyle();
    const auto padding = style.FramePadding;
    const float row_height = ImGui::GetTextLineHeight();
    const auto available = ImGui::GetContentRegionAvail();
    const ImVec2 size(std::max(1.0f, available.x),
                      std::max(row_height + 2 * padding.y, available.y - ImGui::GetTextLineHeightWithSpacing()));
    const float gutter_width = std::min(ImGui::CalcTextSize("888888").x + 2 * padding.x, size.x * .4f);
    const auto origin = ImGui::GetCursorScreenPos();
    auto *parent = ImGui::GetCurrentWindow();
    const int children = parent->DC.ChildWindows.Size;
    auto *background = parent->DrawList;
    background->AddRectFilled(origin, {origin.x + size.x, origin.y + size.y}, ImGui::GetColorU32(ImGuiCol_WindowBg), style.FrameRounding);

    constexpr auto label = "##source";
    const auto id = ImGui::GetID(label);
    if(tab.reload_text) {
      if(auto *state = ImGui::GetInputTextState(id)) state->ReloadUserBufAndKeepSelection();
      tab.reload_text = false;
    }
    // The widget owns editing, selection and scrolling. Leave its background transparent
    // so the highlighted row can be drawn under its text, using the final scroll position.
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padding.x + gutter_width, padding.y));
    const bool edited = ImGui::InputTextMultiline(label, &tab.content, size, ImGuiInputTextFlags_AllowTabInput);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    if(edited) {
      tab.content_changed();
      if(tab.ui) tab.ui->invalidate();
      if(tab.audio) tab.audio->needs_parse = true;
      if(tab.input) tab.input->invalidate();
      if(tab.vfx) tab.vfx->invalidate();
    }
    const auto *state = ImGui::GetInputTextState(id);
    const int cursor = state && (edited || ImGui::IsItemActive()) ? state->GetCursorPos() : tab.cursor;
    if(edited || cursor != tab.cursor) tab.update_cursor(cursor);

    if(parent->DC.ChildWindows.Size > children) {
      // In the pinned ImGui version InputTextMultiline submits one scrolling child window.
      auto *child = parent->DC.ChildWindows[children];
      const auto &clip = child->InnerClipRect;
      if(child->ChildId == id && !child->SkipItems && clip.GetWidth() > 0 && clip.GetHeight() > 0) {
        const float top = child->Pos.y + padding.y - child->Scroll.y;
        const float active_y = top + (tab.line - 1) * row_height;
        const bool active_visible = active_y + row_height > clip.Min.y && active_y < clip.Max.y;
        const auto highlight = ImGui::GetColorU32(ImGuiCol_HeaderHovered);
        if(active_visible) {
          background->PushClipRect(clip.Min, clip.Max, true);
          background->AddRectFilled({clip.Min.x, active_y}, {clip.Max.x, active_y + row_height}, highlight);
          background->PopClipRect();
        }

        // Paint the gutter over the child, masking text that scrolls horizontally into it.
        auto *gutter = child->DrawList;
        const float left = child->Pos.x, right = std::min(left + gutter_width, child->InnerRect.Max.x);
        gutter->PushClipRect(clip.Min, clip.Max, true);
        gutter->AddRectFilled({left, child->Pos.y}, {right, child->Pos.y + child->Size.y}, ImGui::GetColorU32(ImGuiCol_FrameBg));
        if(active_visible) gutter->AddRectFilled({left, active_y}, {right, active_y + row_height}, highlight);
        gutter->AddLine({right, clip.Min.y}, {right, clip.Max.y}, ImGui::GetColorU32(ImGuiCol_Separator));
        const int first = std::max(0, static_cast<int>(std::floor((clip.Min.y - top) / row_height)));
        const int last = std::min(static_cast<int>(tab.line_starts.size()), static_cast<int>(std::ceil((clip.Max.y - top) / row_height)));
        const auto normal = ImGui::GetColorU32(ImGuiCol_TextDisabled), active = ImGui::GetColorU32(ImGuiCol_Text);
        for(int row = first; row < last; ++row) {
          char number[16];
          const int len = ImFormatString(number, sizeof(number), "%d", row + 1);
          const float x = right - padding.x - ImGui::CalcTextSize(number, number + len).x;
          gutter->AddText({x, top + row * row_height}, row + 1 == tab.line ? active : normal, number, number + len);
        }
        gutter->PopClipRect();
      }
    }
    ImGui::TextDisabled("Ln %d, Col %d%s", tab.line, tab.column, tab.modified ? "  |  Unsaved" : "");
  }

  void Documents::draw_close_prompt() {
    if(pending_close_.empty()) return;
    const auto tab = std::find_if(tabs_.begin(), tabs_.end(), [&](const Tab &entry) { return entry.path == pending_close_; });
    const auto choice = unsaved_close_prompt(tab->path, tab->save_error, [&] { return save(*tab); });
    if(choice == CloseChoice::Close) tab->open = false;
    if(choice != CloseChoice::Waiting) pending_close_.clear();
  }

  void Documents::draw(Panel panel) {
    if(root_.empty()) { ImGui::TextDisabled("Open the editor with --project to browse scene and source files."); return; }
    auto &state = panels_[panel];
    const auto in_panel = [panel](const Tab &tab) { return tab.panel == panel; };
    const bool create_panel = panel == Vfx || panel == Audio || panel == UI || panel == Fonts || panel == Input;
    const bool has_tabs = std::any_of(tabs_.begin(), tabs_.end(), [&](const Tab &tab) { return tab.open && in_panel(tab); });
    const auto failed = std::find_if(tabs_.begin(), tabs_.end(), [&](const Tab &tab) {
      return in_panel(tab) && tab.path != state.active && !tab.save_error.empty();
    });
    if(failed != tabs_.end()) ImGui::TextWrapped("Could not save %s: %s", failed->path.c_str(), failed->save_error.c_str());
    if(ImGui::BeginTabBar("documents", ImGuiTabBarFlags_Reorderable | ImGuiTabBarFlags_AutoSelectNewTabs | ImGuiTabBarFlags_FittingPolicyResizeDown)) {
      for(auto &tab : tabs_) {
        if(!tab.open || !in_panel(tab)) continue;
        ImGuiTabItemFlags flags = state.select && tab.path == state.active ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
        if(tab.unsaved()) flags |= ImGuiTabItemFlags_UnsavedDocument;
        const bool show = begin_tab(tab.label.c_str(), &tab.open, flags);
        if(!tab.open && tab.unsaved()) {
          pending_close_ = tab.path;
          tab.open = true;
        }
        if(show) {
          if(tab.open) {
            if(tab.path == state.active) state.select = false;
            else if(!state.select) state.active = tab.path;
            if(tab.font) {
              ImGui::TextDisabled("%s  |  Read-only",tab.path.c_str());
              ImGui::Separator();
              tab.font->draw(renderer_,root_,tab.path);
            } else if(tab.image.texture) draw_image(tab);
            else draw_document(tab);
          }
          ImGui::EndTabItem();
        }
      }
      if(create_panel && trailing_add_tab_button(panel == UI ? "Create a UI layout" : panel == Audio ? "Create an audio cue file" :
          panel == Vfx ? "Create a VFX effect" : panel == Input ? "Create an input bindings file" : "Import a bitmap font")) {
        if(panel == UI) request_new_ui_layout();
        else if(panel == Audio) request_new_audio();
        else if(panel == Vfx) request_new_vfx();
        else if(panel == Input) request_new_input_bindings();
        else request_import_font();
      }
      ImGui::EndTabBar();
    }
    if(!has_tabs) {
      if(create_panel) wrapped_hint("No %s open. Use + above to create one, or open a file from Project Files.", created_asset(panel));
      else wrapped_hint("%s", panel == Images ? "Open a PNG from Project Files or the File menu."
                           : "Open a file from Project Files or the File menu.");
    }
  }

  void Documents::draw_image(Tab &tab) {
    ImGui::TextDisabled("%s  |  %d × %d px  |  Read-only",tab.path.c_str(),tab.image.width,tab.image.height);
    // The buttons start from the zoom on screen, which is the fit scale measured by the last drawn frame.
    const float shown=tab.image_fit?tab.image_fit_scale:tab.image_zoom;
    if(compact_button("Fit")) tab.image_fit=true;
    item_tooltip("Fit the whole image in the panel.");
    toolbar_next("1:1");
    if(compact_button("1:1")) {tab.image_fit=false;tab.image_zoom=1.0f;}
    item_tooltip("Show one image pixel per screen pixel.");
    toolbar_next("-");
    if(compact_button("-")) {tab.image_zoom=std::max(.125f,shown/1.25f);tab.image_fit=false;}
    toolbar_next("+");
    if(compact_button("+")) {tab.image_zoom=std::min(16.0f,shown*1.25f);tab.image_fit=false;}
    ImGui::SameLine();
    float zoom=std::clamp(shown,.125f,16.0f);
    ImGui::SetNextItemWidth(ImGui::GetFontSize()*8);
    if(slider_field("##image zoom",zoom,.125f,16.0f,"%.2fx")) {tab.image_zoom=zoom;tab.image_fit=false;}
    item_tooltip("Image zoom. Fit and 1:1 also set it.");
    if(ImGui::BeginChild("Image preview",ImVec2(0,0),false,ImGuiWindowFlags_HorizontalScrollbar)) {
      const ImVec2 available=ImGui::GetContentRegionAvail();
      tab.image_fit_scale=std::min({1.0f,std::max(1.0f,available.x)/tab.image.width,std::max(1.0f,available.y)/tab.image.height});
      const float scale=tab.image_fit?tab.image_fit_scale:tab.image_zoom;
      const ImVec2 size{tab.image.width*scale,tab.image.height*scale};
      const ImVec2 cursor=ImGui::GetCursorPos();
      ImGui::SetCursorPos({cursor.x+std::max(0.0f,(available.x-size.x)*.5f),cursor.y+std::max(0.0f,(available.y-size.y)*.5f)});
      ImGui::Image(reinterpret_cast<ImTextureID>(tab.image.texture.get()),size);
    }
    ImGui::EndChild();
  }

  void Documents::erase_closed_tabs() {
    tabs_.erase(std::remove_if(tabs_.begin(), tabs_.end(), [&](const Tab &tab) {
      if(tab.open) return false;
#ifndef __EMSCRIPTEN__
      if(playing_tab_ == tab.path) stop_audio();
      if(close_effect_3d_ && is_vfx3d_descriptor(tab.path)) close_effect_3d_(tab.path);
#endif
      auto &state = panels_[tab.panel];
      if(tab.path == state.active) state = {};
      return true;
    }), tabs_.end());
  }

  void Documents::draw_dialogs() {
    // A tab closed in the modal may already have queued its texture for this frame.
    erase_closed_tabs();
    draw_close_prompt();
    for(auto &tab : tabs_) if(tab.vfx) tab.vfx->finish_frame();
    draw_new_audio();
    draw_new_vfx();
    draw_new_ui_layout();
    draw_new_input();
    draw_import_font();
#ifndef __EMSCRIPTEN__
    draw_import_model();
    draw_new_material();
#endif
    if(open_requested_) {
      open_requested_ = false;
      error_.clear();
      ImGui::OpenPopup("Open file");
    }
    if(ImGui::BeginPopup("Open file")) {
      if(ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
      const bool enter = ImGui::InputTextWithHint("##open path", "Project-relative path", &path_, ImGuiInputTextFlags_EnterReturnsTrue);
      if((ImGui::Button("Open") || enter) && open(path_)) ImGui::CloseCurrentPopup();
      if(!error_.empty()) ImGui::TextWrapped("%s", error_.c_str());
      ImGui::EndPopup();
    }
  }

  void Documents::request_new_vfx(std::optional<bool> three_d) {
    new_vfx_3d_ = three_d ? *three_d : scene_is_3d_ && scene_is_3d_();
    new_vfx_start_ = 0;
    new_vfx_source_.clear();
    suggest_new_vfx();
  }

  // Names the new effect after its starting point. A name the user typed stays.
  void Documents::suggest_new_vfx() {
    std::string stem = "effect";
    const auto &starts = effect_starts3d();
    if(new_vfx_3d_ && !new_vfx_source_.empty()) stem = fs::u8path(new_vfx_source_).stem().stem().u8string();
    else if(new_vfx_3d_ && new_vfx_start_ > 0 && new_vfx_start_ < starts.size()) {
      stem = starts[new_vfx_start_].name;
      for(auto &c : stem) c = c == ' ' ? '-' : char(std::tolower(static_cast<unsigned char>(c)));
    }
    new_vfx_.stem = stem;
    new_vfx_.suffix = new_vfx_3d_ ? ".vfx3d.json" : ".vfx.json";
    new_vfx_.request(root_);
    new_vfx_suggested_ = new_vfx_.path;
  }

  bool Documents::draw_new_vfx_choices() {
    bool again = false;
    const int before = new_vfx_3d_;
    int kind = before;
    ImGui::TextUnformatted("What kind of scene is it for?");
    ImGui::RadioButton("3D", &kind, 1);
    ImGui::SameLine(ImGui::GetFontSize() * 4);
    wrapped_hint("Particles, pictures, meshes and light in metres.");
    ImGui::RadioButton("2D", &kind, 0);
    ImGui::SameLine(ImGui::GetFontSize() * 4);
    wrapped_hint("Sprites and discs in pixels.");
    again = kind != before;
    new_vfx_3d_ = kind != 0;
    if(new_vfx_3d_) {
      ImGui::Spacing();
      ImGui::TextUnformatted("Start from");
      const auto &starts = effect_starts3d();
      const auto effects_2d = files_ending({".vfx.json"});
      const float row = ImGui::GetTextLineHeightWithSpacing();
      // The usual highlight has nearly the colour of the box.
      ImGui::PushStyleColor(ImGuiCol_Header, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
      if(ImGui::BeginListBox("##starting points", {-FLT_MIN, row * 9})) {
        for(size_t i = 0; i < starts.size(); ++i) {
          const bool chosen = new_vfx_source_.empty() && i == new_vfx_start_;
          if(ImGui::Selectable(starts[i].name, chosen)) {
            again = again || !chosen;
            new_vfx_start_ = i;
            new_vfx_source_.clear();
          }
          item_tooltip("%s", starts[i].hint);
        }
        if(!effects_2d.empty()) {
          ImGui::SeparatorText("A 2D effect of this project");
          for(const auto &path : effects_2d) if(ImGui::Selectable(path.c_str(), path == new_vfx_source_)) {
            again = again || path != new_vfx_source_;
            new_vfx_source_ = path;
          }
        }
        ImGui::EndListBox();
      }
      ImGui::PopStyleColor();
      if(!new_vfx_source_.empty()) {
        ImGui::TextUnformatted("Pixels per metre");
        ImGui::SameLine();
        numeric_edit<float>("##pixels per metre", sdk::FieldType::Float, new_vfx_pixels_, new_vfx_pixels_, ImGui::GetFontSize() * 7, 1, 1, 1000);
        wrapped_hint("Makes a new file. Pictures, particles, colours and sounds carry over, up to eight layers. Bouncing becomes resting on the ground. The 2D effect stays as it is.");
      } else wrapped_hint("%s", starts[new_vfx_start_].hint);
    }
    ImGui::Spacing();
    if(again) {
      // Only the suggestion follows the choice.
      const auto typed = new_vfx_.path != new_vfx_suggested_ ? std::optional<std::string>(new_vfx_.path) : std::nullopt;
      suggest_new_vfx();
      new_vfx_.keep_open();
      if(typed) new_vfx_.path = *typed;
    }
    return true;
  }

  void Documents::draw_new_vfx() {
    new_vfx_.draw(root_, [this] { return draw_new_vfx_choices(); }, [&](const fs::path &destination, const std::string &key) {
      std::string source;
      if(new_vfx_3d_) {
        if(!sdk::detail::is_vfx3d_path(key)) throw std::runtime_error("Use a project-relative .vfx3d.json path.");
        sdk::detail::Vfx3DDescriptor effect;
        if(new_vfx_source_.empty()) effect = make_effect_start3d(new_vfx_start_);
        else {
          const auto flat = sdk::detail::read_vfx_descriptor(nlohmann::json::parse(read_effect_file(root_, new_vfx_source_)));
          effect = make_effect_from_2d(flat, new_vfx_pixels_, [&](const std::string &stem) {
            const auto sprite = nlohmann::json::parse(read_effect_file(root_, stem + ".sprite.json"));
            return std::pair<float, float>(sprite.at("frame_width").get<float>(), sprite.at("frame_height").get<float>());
          });
        }
        add_effect_start_files(root_, effect_start_files3d(effect));
        source = sdk::detail::write_vfx3d_descriptor(effect).dump(2) + '\n';
      } else {
        if(!is_vfx_project_path(key)) throw std::runtime_error("Use a project-relative .vfx.json path.");
        sdk::detail::VfxDescriptor effect;
        effect.name = "Effect";
        source = sdk::detail::write_vfx_descriptor(effect).dump(2) + '\n';
      }
      write_new_file(destination, source.data(), source.size());
      refresh_files();
      if(!open(key)) throw std::runtime_error("The effect was created; open it from Project Files.");
    });
  }

  void Documents::draw_new_audio() {
    new_audio_.draw(root_, [] { ImGui::TextDisabled("WAV paths stay project-relative."); return true; },
                    [&](const fs::path &destination, const std::string &key) {
      constexpr std::string_view source = "{}\n";
      write_new_file(destination, source.data(), source.size());
      refresh_files();
      if(!open(key)) throw std::runtime_error("The audio cue file was created; open it from Project Files.");
    });
  }

  void Documents::draw_new_ui_layout() {
    new_ui_.draw(root_, [] { return true; }, [&](const fs::path &destination, const std::string &key) {
      sdk::ui::Layout layout;
      layout.width = 320;
      layout.height = 240;
      const auto json = sdk::ui::write_layout(layout).dump(2) + '\n';
      write_new_file(destination, json.data(), json.size());
      refresh_files();
      if(!open(key)) throw std::runtime_error("Created the UI layout but could not open it. Try opening it from Project Files.");
    });
  }

  void Documents::draw_new_input() {
    new_input_.draw(root_, [] { ImGui::TextDisabled("Games load assets/input.bindings by convention."); return true; },
                    [&](const fs::path &destination, const std::string &key) {
      constexpr std::string_view source = "# action device control - list an action again to add an alternative\n";
      write_new_file(destination, source.data(), source.size());
      refresh_files();
      if(!open(key)) throw std::runtime_error("The input bindings file was created; open it from Project Files.");
    });
  }

  void Documents::draw_import_font() {
    auto &draft = font_import_;
    const auto choose_sheet = [&](const std::string &source) {
      draft.source = source;
      draft.sheet.image = {};
      new_font_.error.clear();
      draft.source_error.clear();
      try {
        const auto relative = fs::u8path(source);
        auto suggested = suggested_project_file_path(root_, new_font_.folder, relative.filename().stem().u8string(), ".font");
        if(!sdk::is_project_font_path(suggested.generic_u8string()) || !is_utf8_text(suggested.generic_u8string()))
          suggested = suggested_project_file_path(root_, new_font_.folder, new_font_.stem, ".font");
        new_font_.path = project_file_input_name(suggested, ".font");
        const auto file = resolve_project_file(root_, relative, true);
        if(file.empty()) throw std::runtime_error("Choose a regular project PNG.");
        draft.source_error = draft.sheet.image.decode(read_png(file));
      } catch(const std::exception &error) { draft.source_error = error.what(); }
    };
    if(font_import_requested_) {
      font_import_requested_ = false;
      draft = {};
      refresh_files();
      draft.pngs = pngs();
      new_font_.request(root_);
      if(draft.pngs.size() == 1) choose_sheet(draft.pngs.front());
    }
    const auto inputs = [&] {
      ImGui::PushItemWidth(ImGui::GetFontSize() * 24);
      if(begin_value_combo("PNG sheet", draft.source.empty() ? "Choose a project PNG" : draft.source.c_str())) {
        if(draft.pngs.empty()) ImGui::TextDisabled("No PNGs in this project.");
        for(const auto &source : draft.pngs) {
          ImGui::PushID(source.c_str());
          if(ImGui::Selectable(source.c_str(), source == draft.source)) choose_sheet(source);
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      if(draft.pngs.empty()) ImGui::TextDisabled("Put a PNG sheet inside the project before importing.");
      ImGui::TextUnformatted("ASCII 32-127, left to right, then top to bottom.");
      ImGui::TextUnformatted("Transparent background; alpha of 128 or more becomes ink.");
      bool changed = false;
      ImGui::TextUnformatted("Frame width / height");
      changed |= numeric_pair<int>("##Font frame width","##Font frame height",sdk::FieldType::Int32,draft.sheet.frame,1.0f,1);
      ImGui::TextUnformatted("Sheet gap X / Y");
      changed |= numeric_pair<int>("##Font gap X","##Font gap Y",sdk::FieldType::Int32,draft.sheet.gap,1.0f,0);
      item_tooltip("Pixels between frames. No outer margin.");
      ImGui::TextUnformatted("Glyph spacing");ImGui::SameLine();
      changed |= numeric_edit<int>("##Font glyph spacing",sdk::FieldType::Int32,draft.sheet.glyph_spacing,draft.sheet.glyph_spacing,-1.0f,1.0f,0);
      item_tooltip("Extra pixels after each glyph, added to the frame width.");
      ImGui::TextUnformatted("Line spacing");ImGui::SameLine();
      changed |= numeric_edit<int>("##Font line spacing",sdk::FieldType::Int32,draft.sheet.line_spacing,draft.sheet.line_spacing,-1.0f,1.0f,0);
      if(changed) new_font_.error.clear();
      ImGui::PopItemWidth();
      int columns, rows;
      const auto *grid_error = draft.sheet.validate(columns, rows);
      if(!draft.source_error.empty()) ImGui::TextWrapped("%s", draft.source_error.c_str());
      else if(grid_error) ImGui::TextWrapped("%s", grid_error);
      else ImGui::TextDisabled("%d x %d px: %d x %d cells (first 96 imported).",
                               draft.sheet.image.width, draft.sheet.image.height, columns, rows);
      return grid_error == nullptr && draft.source_error.empty();
    };
    new_font_.draw(root_, inputs, [&](const fs::path &destination, const std::string &key) {
      if(!sdk::is_project_font_path(key) || !is_utf8_text(key))
        throw std::runtime_error("Use a project-relative .font path with / separators.");
      for(const auto &part : fs::u8path(key)) {
        const auto name = part.u8string();
        if(name.front() == '.' || skip_directory(name)) throw std::runtime_error("Choose a destination visible in Project Files.");
      }
      const auto bytes = draft.sheet.pack();
      write_new_file(destination, bytes.data(), bytes.size());
      refresh_files();
      if(!open(key)) throw std::runtime_error("Font was created; open it from Project Files.");
    });
  }

  void Documents::refresh_files(bool keep_message) {
    files_.clear();
    sprite_stems_.clear();
    scene_paths_.clear();
    wav_paths_.clear();
    font_paths_.clear();
    for(auto &tab : tabs_) {
      if(tab.ui) tab.ui->refresh_fonts();
      else if(tab.font) tab.font->invalidate();
    }
    if(!keep_message) browser_error_.clear();
    scan_error_.clear();
    audio_paths_.clear();
#ifndef __EMSCRIPTEN__
    model_paths_.clear();
    image_paths_.clear();
    material_assets_.reset();
    files_scanned_ = true;
#endif
    if(root_.empty()) return;
    std::error_code error;
    for(fs::recursive_directory_iterator it(root_, fs::directory_options::skip_permission_denied, error), end;
        !error && it != end; it.increment(error)) {
      const auto &entry = *it;
      const auto name = entry.path().filename().u8string();
      if(name.front() == '.' || skip_directory(name)) {
        it.disable_recursion_pending();
        continue;
      }
      std::error_code type_error;
      const auto status = entry.symlink_status(type_error);
      if(type_error || !plain_entry(entry.path(), status)) {
        it.disable_recursion_pending();
        continue;
      }
      if(fs::is_directory(status)) {
        // Keep empty folders selectable as paste targets. The trailing slash also marks the folder's range.
        files_.push_back({entry.path().lexically_relative(root_).generic_u8string() + '/', false});
        continue;
      }
      const auto kind = file_kind(entry.path());
      if(kind != FileKind::Hidden)
        files_.push_back({entry.path().lexically_relative(root_).generic_u8string(), kind != FileKind::Asset});
    }
    std::sort(files_.begin(), files_.end(), [](const auto &a, const auto &b) { return a.path < b.path; });
    constexpr std::string_view sprite_suffix = ".sprite.json";
    for(const auto &file : files_) {
      const std::string_view path = file.path;
      if(project_file_has_suffix(path, sprite_suffix))
        sprite_stems_.emplace_back(path.substr(0, path.size() - sprite_suffix.size()));
      else if(project_file_has_suffix(path, ".scene") && valid_relative_path(path))
        scene_paths_.emplace_back(path);
      if(is_relative_wav(path) && is_utf8_text(path)) wav_paths_.emplace_back(path);
      if(sdk::is_project_font_path(path) && is_utf8_text(path)) font_paths_.emplace_back(path);
      if(is_audio_descriptor(path) && is_utf8_text(path)) audio_paths_.emplace_back(path);
      #ifndef __EMSCRIPTEN__
      const auto extension = fs::u8path(path).extension();
      if(sdk::is_model_import_source(fs::u8path(path))) model_paths_.emplace_back(path);
      if(extension == ".png" || extension == ".jpg" || extension == ".jpeg") image_paths_.emplace_back(path);
      #endif
    }
    if(error) scan_error_ = "Could not finish scanning project files: " + error.message();
  }

  void Documents::reload_files() {
    refresh_files();
#ifndef __EMSCRIPTEN__
    three_d_refresh_ = true;
#endif
  }

  void Documents::draw_files(const std::function<bool(const std::filesystem::path &)> &is_asset_open) {
    if(root_.empty()) { ImGui::TextDisabled("Open the editor with --project to browse files."); return; }
    if(compact_button("Refresh files")) reload_files();
    if(!copied_path_.empty()) ImGui::TextWrapped("Copied: %s", copied_path_.c_str());
    if(files_.empty()) ImGui::TextDisabled("No project files found.");
    if(!browser_error_.empty()) ImGui::TextWrapped("%s", browser_error_.c_str());
    if(!scan_error_.empty()) ImGui::TextWrapped("%s", scan_error_.c_str());
    const auto padding = ImGui::GetStyle().FramePadding;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padding.x * .25f, padding.y));
    const bool expanded = disclosure_tree_row("Project root","Project root",ImGuiTreeNodeFlags_DefaultOpen |
      ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_NoTreePushOnOpen);
    draw_file_actions("", true);
    if(expanded) {
      ImGui::TreePush("project-children");
      draw_file_tree(0, files_.size(), 0);
      ImGui::TreePop();
    }
    ImGui::PopStyleVar();
    draw_file_operation(is_asset_open);
  }

  void Documents::draw_file_tree(std::size_t first, std::size_t last, std::size_t offset) {
    // Sorted paths sharing a folder prefix form a contiguous range.
    for(auto i = first; i < last;) {
      const auto &path = files_[i].path;
      const auto slash = path.find('/', offset);
      if(slash == path.npos) { ++i; continue; }
      auto end = i + 1;
      while(end < last && files_[end].path.compare(0, slash + 1, path, 0, slash + 1) == 0) ++end;
      ImGui::PushID(path.data() + offset, path.data() + slash);
      const bool expanded = disclosure_tree_row("folder",std::string_view(path).substr(offset,slash-offset),ImGuiTreeNodeFlags_SpanAvailWidth |
        ImGuiTreeNodeFlags_NoTreePushOnOpen);
      draw_file_actions(std::string_view(path).substr(0, slash), true);
      if(expanded) {
        ImGui::TreePush("children");
        draw_file_tree(i, end, slash + 1);
        ImGui::TreePop();
      }
      ImGui::PopID();
      i = end;
    }
    const float label_offset = ImGui::GetTreeNodeToLabelSpacing();
    ImGui::Indent(label_offset);
    for(auto i = first; i < last; ++i) {
      const auto &file = files_[i];
      if(offset == file.path.size() || file.path.find('/', offset) != file.path.npos) continue;
      const char *name = file.path.c_str() + offset;
      ImGui::PushID(name);
      if(!file.previewable) ImGui::TextDisabled("%s", name);
      else if(ImGui::Selectable(name)) {
        open(file.path);
        browser_error_.swap(error_);
        error_.clear();
      }
      constexpr std::string_view sprite_suffix = ".sprite.json";
      const std::string_view path(file.path);
      if(project_file_has_suffix(path, sprite_suffix)) {
        item_tooltip("Drag into a scene to place this sprite.");
        if(ImGui::BeginDragDropSource()) {
          ImGui::SetDragDropPayload("BLIT_SPRITE_STEM", path.data(), path.size() - sprite_suffix.size(), ImGuiCond_Once);
          ImGui::Text("Place %s", name);
          ImGui::EndDragDropSource();
        }
      }
#ifndef __EMSCRIPTEN__
      if(project_file_has_suffix(path, ".mesh.json")) {
        item_tooltip("Drop to add at the 3D view target (not under the pointer).");
        if(ImGui::BeginDragDropSource()) {
          ImGui::SetDragDropPayload("BLIT_MESH_PATH", path.data(), path.size(), ImGuiCond_Once);
          ImGui::Text("Place %s", name);
          ImGui::EndDragDropSource();
        }
      }
#endif
      draw_file_actions(file.path, false);
      ImGui::PopID();
    }
    ImGui::Unindent(label_offset);
  }

  void Documents::draw_file_actions(std::string_view path, bool directory) {
    if(!ImGui::BeginPopupContextItem("file-actions")) return;
    if(!path.empty() && ImGui::MenuItem("Copy")) {
      copied_path_.assign(path);
      browser_error_.clear();
    }
    if(directory && ImGui::MenuItem("Paste", nullptr, false, !copied_path_.empty())) {
      operation_path_.assign(path);
      file_action_ = FileAction::Paste;
    }
    if(!path.empty() && ImGui::MenuItem("Delete...")) {
      operation_path_.assign(path);
      delete_directory_ = directory;
      file_action_ = FileAction::ConfirmDelete;
    }
    ImGui::EndPopup();
  }

  void Documents::draw_file_operation(const std::function<bool(const fs::path &)> &is_asset_open) {
    const auto action = std::exchange(file_action_, FileAction::None);
    if(action == FileAction::ConfirmDelete) ImGui::OpenPopup("Delete Project Item");
    bool confirmed = false;
    if(ImGui::BeginPopupModal("Delete Project Item", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::TextWrapped("Permanently delete %s?", operation_path_.c_str());
      if(delete_directory_) ImGui::TextWrapped("This includes all contents, even files not shown in the tree.");
      if(ImGui::Button("Delete")) {
        confirmed = true;
        ImGui::CloseCurrentPopup();
      }
      ImGui::SameLine();
      if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
      ImGui::SetItemDefaultFocus();
      ImGui::EndPopup();
    }
    if(action != FileAction::Paste && !confirmed) return;

    std::string failure;
    try {
      if(confirmed) delete_file(is_asset_open);
      else paste_file();
    } catch(const std::exception &error) {
      failure = std::string(confirmed ? "Could not finish deleting: " : "Could not finish pasting: ") + error.what();
    }
    // Always rescan: a filesystem error partway through an operation can leave changes on disk.
    refresh_files();
    if(!failure.empty()) browser_error_ = std::move(failure);
  }

  void Documents::paste_file() {
    const auto source = fs::u8path(copied_path_);
    const auto folder = fs::u8path(operation_path_);
    if(source.empty() || !fs::is_directory(checked_entry(root_, folder)))
      throw std::runtime_error("Choose a project folder to paste into.");
    if(fs::is_directory(checked_entry(root_, source))) {
      for(auto ancestor = folder; !ancestor.empty(); ancestor = ancestor.parent_path()) {
        if(fs::equivalent(root_ / source, root_ / ancestor))
          throw std::runtime_error("A folder cannot be pasted into itself or one of its subfolders.");
      }
    }
    const auto source_parent = source.parent_path();
    auto entries=collect_entries(root_,source);
    if(!entries.front().directory && source.extension()==".map") {
      for(const auto *suffix:{".json",".props"}) {
        auto companion=source;companion+=suffix;
        if(!fs::exists(fs::symlink_status(root_/companion))) continue;
        if(!fs::is_regular_file(checked_entry(root_,companion))) throw std::runtime_error("Native map companions must be regular files.");
        entries.push_back({std::move(companion),false});
      }
      // Check the whole native family before publishing any part of it.
      for(const auto &entry:entries) {
        const auto destination=folder/entry.relative.lexically_relative(source_parent);
        if(fs::exists(fs::symlink_status(root_/destination))) throw std::runtime_error("The destination already exists: "+destination.u8string());
      }
    }
    for(const auto &entry : entries) {
      expect_kind(root_, entry);
      const auto destination = folder / entry.relative.lexically_relative(source_parent);
      if(!fs::is_directory(checked_entry(root_, destination.parent_path())))
        throw std::runtime_error("The paste folder is no longer available.");
      const auto path = root_ / destination;
      if(fs::exists(fs::symlink_status(path)) || !(entry.directory ? fs::create_directory(path) :
                                                 fs::copy_file(root_ / entry.relative, path)))
        throw std::runtime_error("The destination already exists: " + destination.u8string());
    }
  }

  void Documents::delete_file(const std::function<bool(const fs::path &)> &is_asset_open) {
    const auto relative = fs::u8path(operation_path_);
    if(relative.empty()) throw std::runtime_error("The project root cannot be deleted.");
    const auto entries = collect_entries(root_, relative);
    if(entries.front().directory != delete_directory_)
      throw std::runtime_error("The entry changed type. Refresh the file tree and try again.");
    #ifndef __EMSCRIPTEN__
    const auto references = scene_3d_references(root_, scene_paths_);
    #endif
    for(const auto &entry : entries) {
      const auto path = root_ / entry.relative;
      const bool open_document = !entry.directory && std::any_of(tabs_.begin(), tabs_.end(), [&](const Tab &tab) {
        std::error_code error;
        return fs::equivalent(path, root_ / fs::u8path(tab.path), error);
      });
      #ifndef __EMSCRIPTEN__
      std::error_code path_error;
      const auto canonical = fs::weakly_canonical(path, path_error);
      if(!path_error && references.count(canonical))
        throw std::runtime_error("The saved project references this scene or 3D asset: " + entry.relative.u8string());
      #endif
      if(open_document || (is_asset_open && is_asset_open(path)))
        throw std::runtime_error("Close the open document or asset first: " + entry.relative.u8string());
    }
    // Remove descendants explicitly, without following links or recursively removing any newly added files.
    for(auto it = entries.rbegin(); it != entries.rend(); ++it) {
      expect_kind(root_, *it);
      if(!fs::remove(root_ / it->relative))
        throw std::runtime_error("The entry has already been removed: " + it->relative.u8string());
    }
    if(!copied_path_.empty()) {
      const auto copied = fs::u8path(copied_path_).lexically_relative(relative);
      if(!copied.empty() && *copied.begin() != "..") copied_path_.clear();
    }
  }

  std::optional<Documents::Panel> Documents::take_panel_request() {
    return std::exchange(panel_request_, std::nullopt);
  }

  std::string Documents::take_asset_request() {
    return std::exchange(asset_request_, {});
  }

  std::vector<std::string> Documents::tilesets() const {
    std::vector<std::string> paths;
    for(const auto &file : files_) if(is_tileset(file.path)) paths.push_back(file.path);
    return paths;
  }

  std::vector<std::string> Documents::files_ending(const std::vector<std::string_view> &suffixes) const {
    std::vector<std::string> paths;
    for(const auto &file : files_)
      if(std::any_of(suffixes.begin(), suffixes.end(), [&](auto suffix) { return project_file_has_suffix(file.path, suffix); }))
        paths.push_back(file.path);
    return paths;
  }

  std::vector<std::string> Documents::pngs() const {
    std::vector<std::string> paths;
    for(const auto &file : files_) if(file_kind(fs::u8path(file.path)) == FileKind::Png) paths.push_back(file.path);
    return paths;
  }
}
