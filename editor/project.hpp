#pragma once
#ifndef __EMSCRIPTEN__
#include "process.hpp"
#endif
#include "../libs/world/render_profile.hpp"
#include "../libs/world/render_settings.hpp"
#include <filesystem>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace editor {
  class Project {
  public:
    explicit Project(const char *directory);
    bool loaded() const { return !root_.empty(); }
#ifndef __EMSCRIPTEN__
    bool build_configured() const { return !target_.empty(); }
    bool has_scene_preview() const { return render_profile_.selected() || !preview_exe_.empty(); }
    const std::string &scene_preview_executable() const { return preview_exe_; }
    const std::string &scene_preview_prerequisite() const { return preview_error_; }
    bool has_packaged_game() const { return !play_exe_.empty(); }
    bool active() const { return process_.active(); }
    bool running() const;
    bool scene_preview_running() const;
    enum class Launch { ScenePreview, PackagedGame, Build, Dev };
    void start(Launch mode, const std::string &address, std::string_view scene = {});
    void restart_scene_preview();
    const std::string &preview_scene() const { return preview_scene_; }
    void reconfigure();
    void stop();
    void tick();
    void draw_log();
#endif
    const std::string &status() const { return status_; }
    const std::string &name() const { return name_; }
    const std::filesystem::path &root() const { return root_; }
    const std::string &scene() const { return scene_; }
    const std::string &registry() const { return registry_; }
    const std::vector<std::string> &collision_categories() const { return collision_categories_; }
    sdk::RenderProfile3D render_profile3d() const { return render_profile_; }
    sdk::RenderSettings render_settings() const { return render_settings_; }
    // Call only after saving/discarding authoring edits and stopping external processes.
    void set_render_profile3d(sdk::RenderProfile3D profile);
    void set_render_settings(sdk::RenderSettings settings);
  private:
    void load_configuration(const nlohmann::json &config);
    void save_render_configuration(const sdk::RenderProfile3D *profile, const sdk::RenderSettings *settings);
    std::filesystem::path root_;
    std::string name_, scene_, registry_, status_;
    std::vector<std::string> collision_categories_;
    sdk::RenderProfile3D render_profile_;
    sdk::RenderSettings render_settings_;
#ifndef __EMSCRIPTEN__
    enum class Phase { Idle, Configure, Build, Play, Dev };
    void configure();
    void build_or_watch();
    void launch_play(const std::string &exe, const char *status);
    Process process_;
    Phase phase_ = Phase::Idle;
    Launch mode_ = Launch::Build;
    std::string preset_, build_, exe_, play_exe_, preview_exe_, target_, address_, log_, preview_scene_;
    std::string preview_error_;
    std::vector<std::string> scene_watch_;
    bool ready_ = false;
    bool configure_only_ = false;
    // Start offset of each log line, rebuilt only when log_ changes, so drawing touches visible lines only.
    std::vector<std::uint32_t> log_lines_;
    std::uint64_t log_revision_ = 0, indexed_revision_ = ~std::uint64_t(0);
#endif
  };
}
