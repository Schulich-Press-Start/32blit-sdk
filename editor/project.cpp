#include "project.hpp"
#include "frame_pacing.hpp"
#include "project_file_publication.hpp"
#include "project_paths.hpp"
#include "../libs/game_scene/sprite_preloads.hpp"
#include "../libs/world/registry.hpp"
#ifndef __EMSCRIPTEN__
#include <imgui.h>
#include <imgui_internal.h>
#include <cfloat>
#endif
#include <nlohmann/json.hpp>
#include <fstream>
#include <stdexcept>
#include <iterator>
#include <set>


#include "log_level.hpp"
#include "toolbar.hpp"
#include <algorithm>
#include <cstdlib>
#include <thread>

namespace editor {
  namespace fs = std::filesystem;
  using Json = nlohmann::json;

  static std::string get_text(const Json &object, const char *key) {
    auto value = object.at(key).get<std::string>();
    if(value.empty() || value.find('\0') != value.npos) throw std::runtime_error(std::string("Invalid project setting: ") + key);
    return value;
  }

  static std::string get_path(const Json &object, const char *key) {
    auto value = get_text(object, key);
    if(!valid_relative_path(value)) throw std::runtime_error(std::string("Expected a project-relative path: ") + key);
    return value;
  }

  static std::string read_manifest(const fs::path &path) {
    std::ifstream input(path, std::ios::binary);
    if(!input) throw std::runtime_error("Cannot open " + path.u8string());
    std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if(input.bad()) throw std::runtime_error("Cannot read " + path.u8string());
    return text;
  }

  static nlohmann::ordered_json parse_manifest(const std::string &text) {
    using Ordered = nlohmann::ordered_json;
    std::vector<std::set<std::string>> keys;
    auto config = Ordered::parse(text, [&](int depth, Ordered::parse_event_t event, Ordered &value) {
      if(event == Ordered::parse_event_t::object_start) {
        if(keys.size() <= static_cast<size_t>(depth + 1)) keys.resize(static_cast<size_t>(depth + 2));
        keys[static_cast<size_t>(depth + 1)].clear();
      } else if(event == Ordered::parse_event_t::key && !keys[static_cast<size_t>(depth)].insert(value.get<std::string>()).second)
        throw std::runtime_error("Duplicate project setting: " + value.get<std::string>());
      return true;
    });
    if(!config.is_object()) throw std::runtime_error("Expected a project manifest object.");
    return config;
  }

#ifndef __EMSCRIPTEN__
  // Whether a project without a saved "scene3d" builds 3D scenes. Its CMakeLists.txt then has the BLIT_SCENE_3D option of
  // the scene starter, whose value a configured build folder remembers, or decides in its own way.
  static Scenes3D built_scenes_3d(const fs::path &root, const fs::path &build) {
    constexpr std::string_view option = "BLIT_SCENE_3D";
    const auto read = [&](const fs::path &name) {
      std::ifstream input(root / name, std::ios::binary);
      return std::string{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    };
    const auto on = [](std::string_view value) { return value == "ON" || value == "TRUE" || value == "YES" || value == "1"; };
    const auto lists = read("CMakeLists.txt");
    if(lists.find(option) == lists.npos) return Scenes3D::Fixed;
    for(const auto *presets : {"CMakePresets.json", "CMakeUserPresets.json"})
      if(read(presets).find(option) != std::string::npos) return Scenes3D::Fixed;
    const auto cache = read(build / "CMakeCache.txt");
    if(const auto at = cache.find("\nBLIT_SCENE_3D:"); at != cache.npos) {
      const auto value = cache.find('=', at) + 1;
      return on(std::string_view(cache).substr(value, cache.find_first_of("\r\n", value) - value)) ? Scenes3D::On : Scenes3D::Off;
    }
    const auto declared = lists.find("option(BLIT_SCENE_3D");
    if(declared == lists.npos) return Scenes3D::Fixed;
    const auto text = std::string_view(lists).substr(declared, lists.find(')', declared) - declared);
    return on(text.substr(text.find_last_of(" \t\r\n") + 1)) ? Scenes3D::On : Scenes3D::Off;
  }
#endif

  Project::Project(const char *directory) {
    if(!directory) return;
    root_ = fs::canonical(fs::u8path(directory));
    load_configuration(parse_manifest(read_manifest(root_ / "blit-project.json")));
    name_ = root_.filename().u8string();
    status_ = "Ready";
  }

  void Project::load_configuration(const Json &config) {
    const auto &root = root_;
    render_profile_ = sdk::read_render_profile3d(config);
    render_settings_ = sdk::read_render_settings(config);
    scene_ = get_path(config, "scene");
    const auto scene3d = config.find("scene3d");
    if(scene3d != config.end()) {
      if(!scene3d->is_boolean()) throw std::runtime_error("scene3d must be true or false.");
      scenes_3d_ = scene3d->get<bool>() ? Scenes3D::On : Scenes3D::Off;
    }
    sdk::detail::visit_sprite_preloads(config, root, [](const auto &, const auto &) {});
    if(const auto categories = config.find("collision_categories"); categories != config.end()) {
      if(!categories->is_array() || categories->size() > 32)
        throw std::runtime_error("Expected a collision_categories array of up to 32 strings.");
      for(const auto &entry : *categories) {
        auto label = entry.get<std::string>();
        if(label.find('\0') != label.npos) throw std::runtime_error("Invalid collision category label.");
        collision_categories_.push_back(std::move(label));
      }
    }
#ifdef __EMSCRIPTEN__
    if(!fs::is_regular_file(root / fs::u8path(scene_)))
      throw std::runtime_error("Missing startup scene: " + scene_);
    if(config.contains("registry")) registry_ = get_path(config, "registry");
    else {
      registry_ = "registry.json";
      if(!fs::is_regular_file(root / registry_)) {
        for(const auto *key : {"windows", "linux"}) {
          const auto platform = config.find(key);
          if(platform == config.end() || !platform->contains("build_dir")) continue;
          const auto candidate = fs::u8path(get_path(*platform, "build_dir")) / "registry.json";
          if(!fs::is_regular_file(root / candidate)) continue;
          registry_ = candidate.generic_u8string();
          break;
        }
      }
    }
#else
#ifdef _WIN32
    const auto platform = config.find("windows");
#else
    const auto platform = config.find("linux");
#endif
    if(platform != config.end() && !platform->is_object())
      throw std::runtime_error("Expected a platform settings object.");
    if(platform != config.end() && platform->contains("play_exe"))
      play_exe_ = get_path(*platform, "play_exe");
    if(render_profile_.selected()) {
      const auto key = sdk::render_profile3d_key(render_profile_);
      const auto prerequisite = "Preview requires the " + key + " generic player at platform preview_profiles[\"" + key + "\"].";
      try {
        if(platform == config.end() || !platform->contains("preview_profiles") ||
           !platform->at("preview_profiles").is_object() || !platform->at("preview_profiles").contains(key))
          throw std::runtime_error("Install the matching runtime profile bundle and configure its project-relative executable path.");
        preview_exe_ = get_path(platform->at("preview_profiles"), key.c_str());
      } catch(const std::exception &error) { preview_error_ = prerequisite + " " + error.what(); }
    } else if(platform != config.end() && platform->contains("preview_exe"))
      preview_exe_ = get_path(*platform, "preview_exe");
    preview_configured_ = platform != config.end() && (platform->contains("preview_exe") || platform->contains("preview_profiles"));
    const bool plays = has_packaged_game() || render_profile_.selected() || !preview_exe_.empty();
    if(platform != config.end() && (!plays || platform->contains("preset") ||
                                    platform->contains("build_dir") || platform->contains("exe"))) {
      preset_ = get_text(*platform, "preset");
      build_ = get_path(*platform, "build_dir");
      exe_ = get_path(*platform, "exe");
      target_ = get_text(config, "target");
      if(const auto watch = config.find("scene_watch"); watch != config.end()) {
        if(!watch->is_array()) throw std::runtime_error("Expected a scene_watch path array.");
        for(const auto &entry : *watch) scene_watch_.push_back(get_path(Json{{"scene_watch", entry}}, "scene_watch"));
      }
      if(scene3d == config.end()) scenes_3d_ = built_scenes_3d(root, fs::u8path(build_));
    }
    registry_ = config.contains("registry") ? get_path(config, "registry")
      : (fs::u8path(build_) / "registry.json").generic_u8string();
#endif
  }

  std::string collision_categories_error(const std::vector<std::string> &names) {
    if(names.size() > max_collision_categories) return "A project can name at most 32 collision categories.";
    for(size_t i = 0; i < names.size(); ++i) {
      const auto &name = names[i];
      if(name.find_first_not_of(" \t") == name.npos) return "Category " + std::to_string(i) + " needs a name.";
      if(name.find('\0') != name.npos) return "Category " + std::to_string(i) + " has an invalid name.";
      for(size_t j = 0; j < i; ++j)
        if(names[j] == name) return "Categories " + std::to_string(j) + " and " + std::to_string(i) + " are both named \"" + name + "\".";
    }
    return {};
  }

  void Project::set_startup_scene(const std::string &scene) {
    if(!valid_relative_path(scene) || fs::u8path(scene).extension() != ".scene" ||
       resolve_project_file(root_, fs::u8path(scene), true).empty())
      throw std::runtime_error("Choose a scene file inside the project: " + scene);
    Changes changes;
    changes.scene = &scene;
    save_configuration(changes);
    status_ = "Startup scene: " + scene;
  }

#ifndef __EMSCRIPTEN__
  void Project::set_scenes_3d(bool enabled) {
    Changes changes;
    changes.scenes_3d = &enabled;
    save_configuration(changes);
    status_ = enabled ? "3D is on; the next Run builds it." : "3D is off; the next Run builds a 2D game.";
  }
#endif

  void Project::set_render_profile3d(sdk::RenderProfile3D profile) {
    Changes changes;
    changes.profile = &profile;
    save_configuration(changes);
    status_ = "Project game/preview 3D resolution saved; next build reconfigures.";
  }

  void Project::set_render_settings(sdk::RenderSettings settings) {
    Changes changes;
    changes.settings = &settings;
    save_configuration(changes);
    status_ = "Project rendering saved; restart the game or Preview to apply it.";
  }

  void Project::set_collision_categories(const std::vector<std::string> &names) {
    if(const auto error = collision_categories_error(names); !error.empty()) throw std::runtime_error(error);
    Changes changes;
    changes.categories = &names;
    save_configuration(changes);
    status_ = "Collision categories saved.";
  }

  void Project::save_configuration(const Changes &changes) {
    if(!loaded()) throw std::runtime_error("Open a project before changing its settings.");
    const auto [profile, settings, categories, scene, scenes_3d] = changes;
    const bool rendering = profile || settings;
#ifndef __EMSCRIPTEN__
    if(rendering && active()) throw std::runtime_error("Stop the game or Preview before changing project rendering.");
#endif
    const auto path = root_ / "blit-project.json";
    const auto original = read_manifest(path);
    auto config = parse_manifest(original);
    if(rendering) {
      const auto current = sdk::read_render_profile3d(config);
      const auto current_settings = sdk::read_render_settings(config);
      if(current.width != render_profile_.width || current.height != render_profile_.height ||
         current.guard_band != render_profile_.guard_band || current.output_scale != render_profile_.output_scale ||
         current_settings.render_fps != render_settings_.render_fps || current_settings.frame_mode != render_settings_.frame_mode ||
         current_settings.motion_interpolation != render_settings_.motion_interpolation || current_settings.mipmaps != render_settings_.mipmaps)
        throw std::runtime_error("Project rendering changed on disk. Reopen the project before saving; saved settings were not overwritten.");
    }
    if(categories) {
      const auto saved = config.find("collision_categories");
      if((saved == config.end() ? std::vector<std::string>() : saved->get<std::vector<std::string>>()) != collision_categories_)
        throw std::runtime_error("Collision categories changed on disk. Reopen the project before saving; saved categories were not overwritten.");
      if(categories->empty()) config.erase("collision_categories");
      else config["collision_categories"] = *categories;
    }
    if(scene) {
      if(get_path(config, "scene") != scene_)
        throw std::runtime_error("The startup scene changed on disk. Reopen the project before saving; the saved scene was not overwritten.");
      config["scene"] = *scene;
    }
    if(scenes_3d) {
      config["scene3d"] = *scenes_3d;
      // The screen keeps the size a 2D game has. The SDK's own 3D default is smaller.
      if(*scenes_3d && !config.contains("render3d")) sdk::write_render_profile3d(config, {320, 240});
    }
    if(profile) sdk::write_render_profile3d(config, *profile);
    if(settings) sdk::write_render_settings(config, *settings);
    // Validate every refreshed setting before publishing anything or mutating this Project.
    Project candidate(nullptr);
    candidate.root_ = root_;
    candidate.load_configuration(config);
    std::string output = config.dump(2) + '\n';
    if(original.find("\r\n") != original.npos) {
      std::string crlf;
      crlf.reserve(output.size() + config.size());
      for(const char ch : output) { if(ch == '\n') crlf += '\r'; crlf += ch; }
      output.swap(crlf);
    }
    if(original.compare(0, 3, "\xef\xbb\xbf") == 0) output.insert(0, "\xef\xbb\xbf");
    const auto unchanged = [&] { return fs::canonical(path) == path && read_manifest(path) == original; };
    const std::string changed = "Project manifest changed on disk or is an alias. Reopen the project before saving project settings.";
    if(!unchanged()) throw std::runtime_error(changed);
    publish_file(path, output, unchanged, changed);
    render_profile_ = candidate.render_profile_;
    render_settings_ = candidate.render_settings_;
    scene_.swap(candidate.scene_);
    scenes_3d_ = candidate.scenes_3d_;
    registry_.swap(candidate.registry_);
    collision_categories_.swap(candidate.collision_categories_);
#ifndef __EMSCRIPTEN__
    preset_.swap(candidate.preset_);
    build_.swap(candidate.build_);
    exe_.swap(candidate.exe_);
    play_exe_.swap(candidate.play_exe_);
    preview_exe_.swap(candidate.preview_exe_);
    preview_error_.swap(candidate.preview_error_);
    preview_configured_ = candidate.preview_configured_;
    target_.swap(candidate.target_);
    scene_watch_.swap(candidate.scene_watch_);
#endif
  }

#ifndef __EMSCRIPTEN__
  bool Project::running() const { return phase_ == Phase::Play || (phase_ == Phase::Dev && ready_); }

  bool Project::scene_preview_running() const {
    return active() && phase_ == Phase::Play && mode_ == Launch::ScenePreview;
  }

  void Project::start(Launch mode, const std::string &address, std::string_view scene) {
    if(active()) return;
    mode_ = mode;
    configure_only_ = false;
    ready_ = false;
    address_ = address;
    begin_log();
    try {
      preview_scene_ = mode == Launch::ScenePreview ? std::string(scene.empty() ? std::string_view(scene_) : scene) : std::string();
      if(mode == Launch::ScenePreview && !sdk::valid_project_relative_path(preview_scene_))
        throw std::runtime_error("Preview requires a saved project-relative scene.");
      switch(mode) {
        case Launch::ScenePreview:
          if(!preview_error_.empty()) throw std::runtime_error(preview_error_);
          if(preview_exe_.empty()) throw std::runtime_error("Preview requires a generic player configured in the project manifest.");
          launch_play(preview_exe_, "Playing the saved scene (no custom C++)"); break;
        case Launch::PackagedGame: launch_play(play_exe_, "Playing (packaged game)"); break;
        case Launch::Build:
        case Launch::Dev:
          plan_build();
          if(plan_.configure) configure();
          else build_or_watch();
          break;
      }
    } catch(const std::exception &error) { fail(error.what()); }
  }

  void Project::begin_log() {
    log_.clear();
    ++log_revision_;
    failed_ = failure_pending_ = scroll_to_error_ = false;
  }

  void Project::fail(std::string message) {
    log_ += (log_.empty() || log_.back() == '\n' ? "ERROR: " : "\nERROR: ") + message + '\n';
    ++log_revision_;
    status_ = std::move(message);
    failed_ = failure_pending_ = scroll_to_error_ = true;
  }

  void Project::restart_scene_preview() {
    if(!scene_preview_running()) return;
    tick();
    if(!scene_preview_running()) return;
    const auto selected_scene = preview_scene_;
    stop();
    start(Launch::ScenePreview, address_, selected_scene);
    if(scene_preview_running()) status_ = "Preview restarted";
  }

  void Project::plan_build() {
    build_state_.emplace(root_, build_, target_, exe_, preset_);
    plan_ = build_state_->plan();
  }

  void Project::configure() {
    process_.start(root_, {"cmake", "--preset", preset_, "-B", build_});
    phase_ = Phase::Configure;
    status_ = "Configuring...";
  }

  void Project::reconfigure() {
    if(!build_configured() || active()) return;
    configure_only_ = true;
    begin_log();
    try {
      plan_build();
      configure();
    }
    catch(const std::exception &error) { fail(error.what()); }
  }

  void Project::build_or_watch() {
    if(mode_ == Launch::Dev) watch();
    else if(plan_.stage) {
      process_.start(root_, {"cmake", "-P", build_state_->stage_script().u8string()});
      phase_ = Phase::Stage;
      status_ = "Copying project data...";
    } else if(plan_.build == BuildPlan::Build::None) launch_play(exe_, "Playing (already built)");
    else build();
  }

  void Project::build() {
    std::vector<std::string> args{"cmake", "--build", build_, "--config", "Debug", "--target", target_};
    // MSBuild otherwise compiles one file at a time. CMAKE_BUILD_PARALLEL_LEVEL is CMake's own way to choose.
    const char *chosen = std::getenv("CMAKE_BUILD_PARALLEL_LEVEL");
    const auto jobs = chosen && *chosen ? std::string(chosen) : std::to_string(std::max(1u, std::thread::hardware_concurrency()));
    args.insert(args.end(), {"--parallel", jobs});
#ifdef _WIN32
    if(fs::is_regular_file(root_ / fs::u8path(build_) / fs::u8path(target_ + ".vcxproj"))) {
      // With --parallel, CMake limits each target to one compiler.
      args.insert(args.end(), {"--", "/p:CL_MPCount=" + jobs});
      if(plan_.build == BuildPlan::Build::GameOnly) args.push_back("/p:BuildProjectReferences=false");
    }
#endif
    progress_.begin(build_state_->sources_to_compile(plan_.build));
    process_.start(root_, args);
    phase_ = Phase::Build;
    status_ = progress_.status();
  }

  void Project::watch() {
    // The SDK's own copy, as for map import and light baking, so an installed `blit` can neither be missing nor out of date.
    const auto script = host_sdk_ / "tools/blit-tools/blit_tools.py";
    if(!fs::is_regular_file(script))
      throw std::runtime_error("Live Run needs the 32blit SDK folder, with tools/blit-tools/blit_tools.py in it. Set 32BLIT_DIR to that folder and restart the editor.");
    std::vector<std::string> args{host_python_, script.u8string(), "dev", "--build-dir", build_, "--target", target_, "--exe", exe_,
                                  "--connect", address_, "--build-on-save", "--scene", scene_};
    auto map = fs::u8path(scene_);
    map.replace_extension(".map");
    if(fs::is_regular_file(root_ / map)) {
      args.insert(args.end(), {"--scene-watch", map.generic_u8string()});
      map += ".json";
      if(std::ifstream association(root_ / map); association) {
        args.insert(args.end(), {"--scene-watch", map.generic_u8string()});
        const auto metadata = Json::parse(association, nullptr, false);
        if(metadata.is_object() && metadata.contains("tileset") && metadata["tileset"].is_string()) {
          const auto tileset = get_path(metadata, "tileset");
          args.insert(args.end(), {"--scene-watch", tileset});
        }
      }
    }
    for(const auto &path : scene_watch_) args.insert(args.end(), {"--scene-watch", path});
    add_panel(args);
    process_.start(root_, args);
    phase_ = Phase::Dev;
    status_ = "Starting Live Run...";
  }

  // The desktop runtime rejects framebuffers larger than its emulated panel. Games and players built with an older SDK
  // start with 320x240, whatever their 3D screen is.
  void Project::add_panel(std::vector<std::string> &args) const {
    if(render_profile_.selected()) args.insert(args.end(), {"--panel", sdk::render_profile3d_panel(render_profile_)});
  }

  void Project::launch_play(const std::string &exe, const char *status) {
    const auto path = root_ / fs::u8path(exe);
    if(!fs::is_regular_file(path)) {
      if(mode_ == Launch::ScenePreview)
        throw std::runtime_error("Preview executable not found: " + path.u8string() +
          (render_profile_.selected() ? ". Install the matching " + sdk::render_profile3d_key(render_profile_) + " runtime profile bundle at preview_profiles; no legacy player is used."
                                      : ". Install the generic player at the manifest's preview_exe path or use Run."));
      throw std::runtime_error("Game executable not found: " + path.u8string());
    }
    std::vector<std::string> args{path.u8string()};
    if(mode_ == Launch::Build || mode_ == Launch::ScenePreview) args.insert(args.end(), {"--bridge", address_});
    if(mode_ == Launch::ScenePreview) args.insert(args.end(), {"--launch_path", preview_scene_});
    add_panel(args);
    process_.start(root_, args);
    phase_ = Phase::Play;
    status_ = status;
  }

  void Project::tick() {
    if(!active()) return;
    auto text = process_.read_log();
    log_ += text;
    if(log_.size() > 32768) log_.erase(0, log_.size() - 32768);
    if(!text.empty()) ++log_revision_;
    if(phase_ == Phase::Build && progress_.feed(text)) status_ = progress_.status();
    if(phase_ == Phase::Dev && !ready_ && log_.find("Connected:") != log_.npos) {
      ready_ = true;
      status_ = "Live Run is on";
    }
    // Drain queued output before releasing the process and its pipe.
    if(text.size() == 8192) return;
    const auto result = process_.poll();
    if(!result) return;
    const auto previous = phase_;
    phase_ = Phase::Idle;
    if(*result != 0) {
      const char *what = previous == Phase::Configure ? "CMake setup failed" : previous == Phase::Stage ? "Copying project data failed" : previous == Phase::Build ? "Build failed" :
        previous == Phase::Dev ? "Live Run stopped" : mode_ == Launch::ScenePreview ? "Preview stopped with an error" : "The game stopped with an error";
      fail(std::string(what) + " (code " + std::to_string(*result) + ')');
      return;
    }
    try {
      if(previous == Phase::Configure) {
        build_state_->configured();
        if(configure_only_) status_ = "Configured";
        else build_or_watch();
      } else if(previous == Phase::Stage) {
        plan_.stage = false;
        if(plan_.build == BuildPlan::Build::None) build_state_->built(plan_.build);
        build_or_watch();
      } else if(previous == Phase::Build) {
        launch_play(exe_, "Playing (fresh game)");
        // After the launch, so the game does not wait for it.
        build_state_->built(plan_.build);
      } else status_ = mode_ == Launch::ScenePreview ? "Preview exited" : "Game exited";
    } catch(const std::exception &error) { fail(error.what()); }
  }

  void Project::stop() {
    process_.stop();
    phase_ = Phase::Idle;
    status_ = mode_ == Launch::ScenePreview ? "Preview stopped" : "Stopped";
  }

  namespace {
    // Draws the visible log lines over the read-only input, in the colour of each line's level. The input lays text out
    // from its child's position plus frame padding, one font size per line, so the colours land on its glyphs.
    void draw_log_colours(const std::string &log, const std::vector<std::uint32_t> &lines, ImGuiWindow &child, ImGuiID id) {
      const auto &style = ImGui::GetStyle();
      const float line_height = ImGui::GetFontSize();
      ImVec2 origin{child.Pos.x + style.FramePadding.x - child.Scroll.x, child.Pos.y + style.FramePadding.y - child.Scroll.y};
      if(const auto *state = ImGui::GetInputTextState(id)) origin.x -= state->Scroll.x;
      const ImVec4 frame = ImGui::GetStyleColorVec4(ImGuiCol_FrameBg);
      const bool light = frame.x + frame.y + frame.z > 1.5f;
      const ImU32 colours[] = {ImGui::GetColorU32(ImGuiCol_Text),
                               light ? IM_COL32(150, 100, 0, 255) : IM_COL32(240, 200, 70, 255),
                               light ? IM_COL32(190, 30, 30, 255) : IM_COL32(245, 100, 90, 255)};
      const size_t first = size_t(std::max(0.0f, (child.Scroll.y - style.FramePadding.y) / line_height));
      const size_t last = std::min(lines.size(), size_t((child.Scroll.y + child.Size.y) / line_height) + 2);
      auto &draw = *child.DrawList;
      draw.PushClipRect(child.InnerClipRect.Min, child.InnerClipRect.Max, true);
      for(size_t line = first; line < last; ++line) {
        const char *begin = log.data() + lines[line];
        const char *end = line + 1 < lines.size() ? log.data() + lines[line + 1] - 1 : log.data() + log.size();
        if(end > begin && end[-1] == '\r') --end;
        const auto level = log_level(std::string_view(begin, size_t(end - begin)));
        draw.AddText({origin.x, origin.y + float(line) * line_height}, colours[int(level)], begin, end);
      }
      draw.PopClipRect();
    }
  }

  void Project::draw_log() {
    if(indexed_revision_ != log_revision_) {
      indexed_revision_ = log_revision_;
      log_lines_.assign(1, 0);
      for(size_t i = 0; i < log_.size(); ++i) if(log_[i] == '\n') log_lines_.push_back(std::uint32_t(i + 1));
      error_count_ = 0;
      for(size_t line = 0; line < log_lines_.size(); ++line) {
        const size_t begin = log_lines_[line], end = line + 1 < log_lines_.size() ? log_lines_[line + 1] : log_.size();
        if(log_level(std::string_view(log_).substr(begin, end - begin)) != LogLevel::Error) continue;
        if(!error_count_++) first_error_ = line;
      }
      // Following the log, or showing its first error, scrolls one frame after the text changed.
      request_frame(50);
    }
    if(error_count_) {
      if(compact_button("Show first error")) scroll_to_error_ = true;
      ImGui::SameLine();
      ImGui::TextDisabled("%zu %s", error_count_, error_count_ == 1 ? "error line" : "error lines");
    }
    auto *parent = ImGui::GetCurrentWindow();
    const int child_index = parent->DC.ChildWindows.Size;
    const auto id = ImGui::GetID("##project log");
    // The read-only input keeps selection and copy. Its own glyphs are transparent; draw_log_colours redraws them.
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0, 0, 0, 0));
    ImGui::InputTextMultiline("##project log", log_.data(), log_.size() + 1,
                              ImVec2(-FLT_MIN, -FLT_MIN), ImGuiInputTextFlags_ReadOnly);
    ImGui::PopStyleColor();
    if(child_index >= parent->DC.ChildWindows.Size) return;
    // The pinned ImGui multiline input uses a scrolling child (including selection and copy).
    auto *child = parent->DC.ChildWindows[child_index];
    if(child->ChildId != id) return;
    draw_log_colours(log_, log_lines_, *child, id);
    // ScrollMax is from the previously laid out text. Pin to the new end on the next frame
    // only if the reader is still at that end; wheel/scrollbar changes take precedence.
    if(std::exchange(scroll_to_error_, false) && error_count_)
      ImGui::SetScrollY(child, std::max(0.0f, (float(first_error_) - 1.0f) * ImGui::GetTextLineHeight()));
    else if(child->ScrollTarget.y == FLT_MAX && child->Scroll.y >= child->ScrollMax.y - 1.0f)
      ImGui::SetScrollY(child, float(log_.size()) * ImGui::GetTextLineHeight() + child->Size.y);
  }
#endif
}
