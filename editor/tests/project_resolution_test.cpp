#include "../project.hpp"
#include "check.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <thread>
#include <utility>

namespace {
  using Json = nlohmann::json;
  namespace fs = std::filesystem;

  struct TemporaryProject : editor::test::TemporaryFolder {
    TemporaryProject() : TemporaryFolder("blit-project-resolution") {}
    void put(std::string_view text) const {
      std::ofstream out(root / "blit-project.json", std::ios::binary);
      out.write(text.data(), static_cast<std::streamsize>(text.size()));
      out.close();
      CHECK(bool(out));
    }
    void put(const Json &manifest) const { put(std::string_view(manifest.dump(2) + '\n')); }
    std::string text() const {
      std::ifstream input(root / "blit-project.json", std::ios::binary);
      return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    }
    Json read() const { return Json::parse(text()); }
  };

  const char *platform_key() {
#ifdef _WIN32
    return "windows";
#else
    return "linux";
#endif
  }
  Json manifest() {
    Json config{{"scene", "scenes/main.scene"}, {"registry", "registry.json"},
                {"collision_categories", {"actors", "walls"}}, {"custom", {{"numbers", {1, 2, 3}}, {"enabled", false}}}};
    auto platform = Json{{"preview_exe", "legacy-player/game"}, {"custom_setting", "retained"}};
    for(const auto profile : sdk::render_profiles3d)
      platform["preview_profiles"][sdk::render_profile3d_key(profile)] = "profiles/" + sdk::render_profile3d_key(profile) + "/game";
    config[platform_key()] = std::move(platform);
    return config;
  }
  template<typename Action> bool rejects(Action action, std::string_view expected) {
    try { action(); }
    catch(const std::exception &error) { return std::string_view(error.what()).find(expected) != std::string_view::npos; }
    return false;
  }

  void saving_and_launch_selection() {
    TemporaryProject files;
    const auto initial = manifest();
    files.put(initial);
    editor::Project project(files.root.u8string().c_str());
    CHECK(!project.render_profile3d().selected());
    CHECK(project.scene_preview_executable() == "legacy-player/game");
    for(const auto profile : sdk::render_profiles3d) {
      project.set_render_profile3d(profile);
      const auto saved = files.read();
      CHECK(saved["custom"] == initial["custom"]);
      CHECK(saved["collision_categories"] == initial["collision_categories"]);
      CHECK(saved[platform_key()] == initial[platform_key()]);
      editor::Project reopened(files.root.u8string().c_str());
      CHECK(reopened.render_profile3d().width == profile.width);
      CHECK(reopened.render_profile3d().height == profile.height);
      CHECK(project.render_profile3d().width == reopened.render_profile3d().width);
      CHECK(project.scene_preview_executable() == "profiles/" + sdk::render_profile3d_key(profile) + "/game");
      CHECK(project.scene_preview_executable() == reopened.scene_preview_executable());
      CHECK(project.scene_preview_prerequisite().empty());
      // No executable is fabricated: the real launch consumer must name this exact missing prerequisite.
      reopened.start(editor::Project::Launch::ScenePreview, "127.0.0.1:8765", "scenes/selected.scene");
      CHECK(!reopened.active());
      CHECK(reopened.preview_scene() == "scenes/selected.scene");
      CHECK(reopened.status().find(reopened.scene_preview_executable()) != std::string::npos ||
            reopened.status().find(fs::u8path(reopened.scene_preview_executable()).make_preferred().u8string()) != std::string::npos);
      CHECK(reopened.status().find(sdk::render_profile3d_key(profile)) != std::string::npos);
      CHECK(reopened.status().find("legacy-player") == std::string::npos);
    }
    project.set_render_profile3d({});
    CHECK(files.read() == initial);
    CHECK(!project.render_profile3d().selected());
    CHECK(project.scene_preview_executable() == "legacy-player/game");
  }

  void missing_and_malformed_profile_never_use_legacy_player() {
    TemporaryProject files;
    for(const auto &profiles : Json::array({nullptr, false, "profiles/game", Json::array(), Json::object(),
        Json{{"480x272", nullptr}}, Json{{"480x272", 7}}, Json{{"480x272", ""}},
        Json{{"480x272", "../outside/game"}}, Json{{"480x272", "/absolute/game"}}})) {
      auto config = manifest();
      config["render3d"] = {{"width", 480}, {"height", 272}};
      config[platform_key()]["preview_profiles"] = profiles;
      files.put(config);
      editor::Project project(files.root.u8string().c_str());
      CHECK(project.has_scene_preview());
      CHECK(project.scene_preview_executable().empty());
      CHECK(project.scene_preview_prerequisite().find("480x272") != std::string::npos);
      project.start(editor::Project::Launch::ScenePreview, "127.0.0.1:8765");
      CHECK(!project.active());
      CHECK(project.status().find("preview_profiles") != std::string::npos);
      CHECK(project.status().find("legacy-player") == std::string::npos);
    }
    auto config = manifest();
    config["render3d"] = {{"width", 640}, {"height", 480}};
    config[platform_key()].erase("preview_profiles");
    files.put(config);
    editor::Project project(files.root.u8string().c_str());
    CHECK(project.scene_preview_prerequisite().find("640x480") != std::string::npos);
  }

  void conflicts_and_rejected_mutations_preserve_saved_json() {
    TemporaryProject files;
    auto config = manifest();
    files.put(config);
    editor::Project project(files.root.u8string().c_str());
    const auto baseline = files.text();
    CHECK(rejects([&] { project.set_render_profile3d({480, 240}); }, "supported"));
    CHECK(files.text() == baseline);
    CHECK(!project.render_profile3d().selected());
    // Unrelated external edits survive and are refreshed, not replaced with the startup manifest.
    config["custom"]["new_setting"] = "outside editor";
    files.put(config);
    project.set_render_profile3d({320, 240});
    CHECK(files.read()["custom"] == config["custom"]);
    config = files.read();
    config["render3d"] = {{"width", 640}, {"height", 480}};
    files.put(config);
    const auto external = files.text();
    CHECK(rejects([&] { project.set_render_profile3d({160, 120}); }, "changed on disk"));
    CHECK(files.text() == external);
    CHECK(project.render_profile3d().width == 320);
    config["render3d"] = {{"width", 320}, {"height", 240}};
    files.put(config);
    const auto directory = files.root / "blit-project.json.editor-save";
    CHECK(fs::create_directory(directory));
    const auto unstaged = files.text();
    CHECK(rejects([&] { project.set_render_profile3d({160, 120}); }, "staging"));
    CHECK(files.text() == unstaged);
    CHECK(project.render_profile3d().width == 320);
    CHECK(fs::remove(directory));
  }

  void malformed_manifest_and_saved_format_boundaries() {
    TemporaryProject files;
    for(const auto &selection : Json::array({nullptr, false, Json{{"width", "320"}, {"height", 240}},
        Json{{"width", 320.0}, {"height", 240}}, Json{{"width", 480}, {"height", 240}}})) {
      auto config = manifest(); config["render3d"] = selection; files.put(config);
      CHECK(rejects([&] { editor::Project project(files.root.u8string().c_str()); }, "render3d"));
    }
    files.put(std::string_view("{\"scene\":\"main.scene\",\"render3d\":{\"width\":320,\"width\":640,\"height\":480}}"));
    CHECK(rejects([&] { editor::Project project(files.root.u8string().c_str()); }, "Duplicate"));
    auto config = manifest();
    config["render3d"] = {{"width", 320}, {"height", 240}, {"future", {{"keep", true}}}};
    std::string text = "\xef\xbb\xbf";
    for(const char ch : config.dump(2)) { if(ch == '\n') text += '\r'; text += ch; }
    text += "\r\n";
    files.put(std::string_view(text));
    editor::Project project(files.root.u8string().c_str());
    project.set_render_profile3d({480, 272});
    CHECK(files.text().compare(0, 3, "\xef\xbb\xbf") == 0);
    CHECK(files.text().find("\r\n") != std::string::npos);
    CHECK(files.read()["render3d"]["future"] == config["render3d"]["future"]);
    CHECK(files.read()["custom"] == config["custom"]);
  }

  void render_settings_persist_and_refresh_without_losing_other_settings() {
    TemporaryProject files;
    auto config = manifest();
    config["render3d"] = {{"width", 320}, {"height", 240}, {"future", {{"preserved", true}}}};
    files.put(config);
    editor::Project project(files.root.u8string().c_str());
    CHECK(project.render_settings().render_fps == 60);
    CHECK(!project.render_settings().motion_interpolation);
    config["custom"]["external"] = "kept";
    config["collision_categories"] = {"fresh", "labels"};
    files.put(config);
    project.set_render_settings({30, true});
    auto saved = files.read();
    CHECK(saved["render_fps"] == 30);
    CHECK(saved["motion_interpolation"] == true);
    CHECK(saved["custom"] == config["custom"]);
    CHECK(saved["render3d"] == config["render3d"]);
    CHECK(saved[platform_key()] == config[platform_key()]);
    CHECK(project.collision_categories() == std::vector<std::string>({"fresh", "labels"}));
    editor::Project reopened(files.root.u8string().c_str());
    CHECK(reopened.render_settings().render_fps == 30);
    CHECK(reopened.render_settings().motion_interpolation);
    project.set_render_profile3d({480, 272});
    saved = files.read();
    CHECK(saved["render_fps"] == 30 && saved["motion_interpolation"] == true);
    CHECK(saved["render3d"]["future"] == config["render3d"]["future"]);
    project.set_render_settings({240, false});
    CHECK(files.read()["render_fps"] == 240 && files.read()["motion_interpolation"] == false);
    project.set_render_settings({1, true});
    CHECK(files.read()["render_fps"] == 1);
    CHECK(!files.read().contains("frame_mode"));
    project.set_render_settings({60, false, sdk::ReprojectionMode3D::Overlap});
    CHECK(files.read()["frame_mode"] == "overlap");
    CHECK(editor::Project(files.root.u8string().c_str()).render_settings().frame_mode == sdk::ReprojectionMode3D::Overlap);
    project.set_render_settings({60, false});
    CHECK(!files.read().contains("frame_mode"));
    // A project that never chose keeps what its code says, whatever else is saved.
    CHECK(!files.read().contains("mipmaps"));
    for(const bool enabled : {true, false}) {
      auto settings = project.render_settings();
      settings.mipmaps = enabled;
      project.set_render_settings(settings);
      project.set_render_profile3d({320, 240});
      CHECK(files.read()["mipmaps"] == enabled);
      CHECK(editor::Project(files.root.u8string().c_str()).render_settings().mipmaps == enabled);
    }
  }

  void render_settings_conflicts_are_transactional() {
    TemporaryProject files;
    auto config = manifest();
    files.put(config);
    editor::Project project(files.root.u8string().c_str());
    const auto original = files.text();
    for(const auto fps : {uint16_t(0), uint16_t(241)}) {
      CHECK(rejects([&] { project.set_render_settings({fps, true}); }, "render_fps"));
      CHECK(files.text() == original);
      CHECK(project.render_settings().render_fps == 60 && !project.render_settings().motion_interpolation);
    }
    config["render_fps"] = 45;
    files.put(config);
    const auto external = files.text();
    CHECK(rejects([&] { project.set_render_settings({30, true}); }, "changed on disk"));
    CHECK(rejects([&] { project.set_render_profile3d({320, 240}); }, "changed on disk"));
    CHECK(files.text() == external);
    config.erase("render_fps");
    config["motion_interpolation"] = true;
    files.put(config);
    const auto interpolation_edit = files.text();
    CHECK(rejects([&] { project.set_render_settings({30, false}); }, "changed on disk"));
    CHECK(files.text() == interpolation_edit);
    config.erase("motion_interpolation");
    config["render3d"] = {{"width", 320}, {"height", 240}};
    files.put(config);
    const auto profile_edit = files.text();
    CHECK(rejects([&] { project.set_render_settings({30, true}); }, "changed on disk"));
    CHECK(files.text() == profile_edit);
    config.erase("render3d");
    files.put(config);
    const auto directory = files.root / "blit-project.json.editor-save";
    CHECK(fs::create_directory(directory));
    CHECK(rejects([&] { project.set_render_settings({30, true}); }, "staging"));
    CHECK(files.read() == config);
    CHECK(project.render_settings().render_fps == 60 && !project.render_settings().motion_interpolation);
    CHECK(fs::remove(directory));
  }

  void malformed_render_settings_never_overwrite_disk() {
    TemporaryProject files;
    files.put(manifest());
    editor::Project project(files.root.u8string().c_str());
    for(const auto &invalid : Json::array({nullptr, false, "60", 0, -1, 241, 60.0, UINT64_MAX})) {
      auto config = manifest();
      config["render_fps"] = invalid;
      files.put(config);
      const auto original = files.text();
      CHECK(rejects([&] { editor::Project reopened(files.root.u8string().c_str()); }, "render_fps"));
      CHECK(rejects([&] { project.set_render_settings({30, true}); }, "render_fps"));
      CHECK(rejects([&] { project.set_render_profile3d({320, 240}); }, "render_fps"));
      CHECK(files.text() == original);
    }
    for(const auto &invalid : Json::array({nullptr, 0, 1, "false", Json::array(), Json::object()})) {
      auto config = manifest();
      config["motion_interpolation"] = invalid;
      files.put(config);
      const auto original = files.text();
      CHECK(rejects([&] { editor::Project reopened(files.root.u8string().c_str()); }, "motion_interpolation"));
      CHECK(rejects([&] { project.set_render_settings({30, false}); }, "motion_interpolation"));
      CHECK(files.text() == original);
    }
    files.put(std::string_view("{\"scene\":\"main.scene\",\"render_fps\":60,\"render_fps\":30}"));
    const auto duplicate = files.text();
    CHECK(rejects([&] { project.set_render_settings({30, true}); }, "Duplicate"));
    CHECK(files.text() == duplicate);
  }

  void render_settings_save_preserves_manifest_encoding() {
    TemporaryProject files;
    auto config = manifest();
    std::string text = "\xef\xbb\xbf";
    for(const char ch : config.dump(2)) { if(ch == '\n') text += '\r'; text += ch; }
    text += "\r\n";
    files.put(std::string_view(text));
    editor::Project project(files.root.u8string().c_str());
    project.set_render_settings({50, true});
    CHECK(files.text().compare(0, 3, "\xef\xbb\xbf") == 0);
    CHECK(files.text().find("\r\n") != std::string::npos);
    CHECK(files.read()["custom"] == config["custom"]);
    CHECK(files.read()[platform_key()] == config[platform_key()]);
  }

  void collision_categories_save_preserves_other_settings() {
    TemporaryProject files;
    auto config = manifest();
    config["render_fps"] = 45;
    files.put(config);
    editor::Project project(files.root.u8string().c_str());
    const std::vector<std::string> renamed{"Player", "Wall", "Enemy"};
    project.set_collision_categories(renamed);
    CHECK(project.collision_categories() == renamed);
    auto saved = files.read();
    CHECK(saved["collision_categories"] == Json(renamed));
    for(const auto &key : {"scene", "registry", "custom", "render_fps"}) CHECK(saved[key] == config[key]);
    CHECK(saved[platform_key()] == config[platform_key()]);
    CHECK(editor::Project(files.root.u8string().c_str()).collision_categories() == renamed);

    const auto before = files.text();
    for(const auto &invalid : {std::vector<std::string>{"Player", ""}, std::vector<std::string>{"Wall", "Wall"},
                               std::vector<std::string>(33, "x")}) {
      CHECK(!editor::collision_categories_error(invalid).empty());
      CHECK(rejects([&] { project.set_collision_categories(invalid); }, "ategor"));
    }
    CHECK(files.text() == before);
    CHECK(project.collision_categories() == renamed);

    saved["collision_categories"] = Json::array({"Outside"});
    files.put(saved);
    const auto external = files.text();
    CHECK(rejects([&] { project.set_collision_categories({"Mine"}); }, "changed on disk"));
    CHECK(files.text() == external);

    editor::Project reopened(files.root.u8string().c_str());
    reopened.set_collision_categories({});
    saved = files.read();
    CHECK(!saved.contains("collision_categories"));
    CHECK(saved["custom"] == config["custom"]);
  }

  // Project Rendering > Guard band: saved inside render3d, kept across resolution changes, removed with
  // Build default, rejected when malformed, and a conflicting disk change is never overwritten.
  void guard_band_saves_with_the_resolution() {
    TemporaryProject files;
    auto config = manifest();
    config["render3d"] = {{"width", 320}, {"height", 240}, {"future", {{"keep", true}}}};
    files.put(config);
    editor::Project project(files.root.u8string().c_str());
    CHECK(project.render_profile3d().guard_band == 0);
    project.set_render_profile3d({320, 240, 16});
    CHECK(files.read()["render3d"]["guard_band"] == 16);
    CHECK(files.read()["render3d"]["future"] == config["render3d"]["future"]);
    editor::Project reopened(files.root.u8string().c_str());
    CHECK(reopened.render_profile3d().guard_band == 16);
    project.set_render_profile3d({480, 272, project.render_profile3d().guard_band});
    CHECK(files.read()["render3d"]["guard_band"] == 16 && files.read()["render3d"]["width"] == 480);
    project.set_render_profile3d({480, 272, 0});
    CHECK(!files.read()["render3d"].contains("guard_band"));
    project.set_render_profile3d({320, 240, 32});
    project.set_render_profile3d({});
    CHECK(!files.read().contains("render3d"));
    const auto baseline = files.text();
    CHECK(rejects([&] { project.set_render_profile3d({320, 240, 8}); }, "guard band"));
    CHECK(files.text() == baseline);
    for(const auto &band : Json::array({8, -16, "16", 16.0, nullptr})) {
      auto bad = manifest();
      bad["render3d"] = {{"width", 320}, {"height", 240}, {"guard_band", band}};
      files.put(bad);
      CHECK(rejects([&] { editor::Project rejected(files.root.u8string().c_str()); }, "guard_band"));
    }
    config["render3d"] = {{"width", 320}, {"height", 240}};
    files.put(config);
    editor::Project stale(files.root.u8string().c_str());
    config["render3d"]["guard_band"] = 16;
    files.put(config);
    const auto external = files.text();
    CHECK(rejects([&] { stale.set_render_profile3d({320, 240, 32}); }, "changed on disk"));
    CHECK(files.text() == external);
  }

  // Project Rendering > Sharp text and HUD (2x): saved like the guard band, and kept only by sizes that support it.
  void output_scale_saves_with_the_resolution() {
    TemporaryProject files;
    auto config = manifest();
    config["render3d"] = {{"width", 320}, {"height", 240}, {"guard_band", 16}};
    files.put(config);
    editor::Project project(files.root.u8string().c_str());
    editor::Project stale(files.root.u8string().c_str());
    CHECK(project.render_profile3d().output_scale == 1);
    project.set_render_profile3d({320, 240, 16, 2});
    CHECK(files.read()["render3d"]["output_scale"] == 2);
    const auto external = files.text();
    CHECK(rejects([&] { stale.set_render_profile3d({320, 240, 32}); }, "changed on disk"));
    CHECK(files.text() == external);

    project.set_render_profile3d(sdk::resize_render_profile3d(project.render_profile3d(), {160, 120}));
    CHECK(files.read()["render3d"] == Json({{"width", 160}, {"height", 120}, {"guard_band", 16}, {"output_scale", 2}}));
    editor::Project reopened(files.root.u8string().c_str());
    CHECK(reopened.render_profile3d().output_scale == 2);
    project.set_render_profile3d(sdk::resize_render_profile3d(project.render_profile3d(), {480, 272}));
    CHECK(files.read()["render3d"] == Json({{"width", 480}, {"height", 272}, {"guard_band", 16}}));
    project.set_render_profile3d(sdk::resize_render_profile3d(project.render_profile3d(), {}));
    CHECK(!files.read().contains("render3d"));
  }

  void startup_scene_saves_without_losing_other_settings() {
    TemporaryProject files;
    fs::create_directories(files.root / "scenes");
    for(const char *name : {"main", "cave"}) std::ofstream(files.root / "scenes" / (std::string(name) + ".scene")) << "scene 1 Scene\n";
    auto config = manifest();
    files.put(config);
    editor::Project project(files.root.u8string().c_str()), stale(files.root.u8string().c_str());
    project.set_startup_scene("scenes/cave.scene");
    config["scene"] = "scenes/cave.scene";
    CHECK(project.scene() == "scenes/cave.scene" && files.read() == config);
    for(const char *wrong : {"scenes/none.scene", "../main.scene", "blit-project.json"})
      CHECK(rejects([&] { project.set_startup_scene(wrong); }, "Choose a scene file"));
    CHECK(rejects([&] { stale.set_startup_scene("scenes/cave.scene"); }, "changed on disk"));
    CHECK(files.read() == config && stale.scene() == "scenes/main.scene");
  }

  // The saved scene3d decides; a project made before it existed builds what its CMake files say.
  void a_project_knows_whether_it_builds_3d() {
    using editor::Scenes3D;
    TemporaryProject files;
    auto config = manifest();
    config["target"] = "game";
    config[platform_key()]["preset"] = "test";
    config[platform_key()]["build_dir"] = "build";
    config[platform_key()]["exe"] = "game.exe";
    const auto write = [&](const char *name, const char *text) { std::ofstream(files.root / name) << text; };
    const auto setting = [&] {
      files.put(config);
      return editor::Project(files.root.u8string().c_str()).scenes_3d();
    };
    fs::create_directories(files.root / "build");
    CHECK(setting() == Scenes3D::Fixed);
    write("CMakeLists.txt", "blit_scene_game(game THREE_D SOURCES game.cpp)\n");
    CHECK(setting() == Scenes3D::Fixed);
    write("CMakeLists.txt", "option(BLIT_SCENE_3D \"Enable 3D\" OFF)\nif(BLIT_SCENE_3D)\nendif()\n");
    CHECK(setting() == Scenes3D::Off);
    write("CMakeLists.txt", "option(BLIT_SCENE_3D \"Enable 3D\" ON)\n");
    CHECK(setting() == Scenes3D::On);
    write("build/CMakeCache.txt", "# cache\nBLIT_SCENE_3D:BOOL=OFF\n");
    CHECK(setting() == Scenes3D::Off);

    files.put(config);
    editor::Project project(files.root.u8string().c_str());
    project.set_scenes_3d(true);
    CHECK(project.scenes_3d() == Scenes3D::On && project.render_profile3d().width == 320);
    auto saved = files.read();
    CHECK(saved["scene3d"] == true && saved["custom"] == config["custom"]);
    project.set_render_profile3d({160, 120});
    project.set_scenes_3d(false);
    project.set_scenes_3d(true);
    CHECK(files.read()["render3d"]["width"] == 160);
    config["scene3d"] = false;
    CHECK(setting() == Scenes3D::Off);
    config["scene3d"] = "yes";
    CHECK(rejects(setting, "scene3d"));
  }

  // A project with a 3D resolution but no player to preview with offers Run, not a Preview that cannot start.
  void preview_needs_a_configured_player() {
    TemporaryProject files;
    auto config = manifest();
    config["render3d"] = {{"width", 320}, {"height", 240}};
    config[platform_key()].erase("preview_exe");
    CHECK((files.put(config), editor::Project(files.root.u8string().c_str()).has_scene_preview()));
    config[platform_key()].erase("preview_profiles");
    CHECK((files.put(config), !editor::Project(files.root.u8string().c_str()).has_scene_preview()));
  }

  // This program stands in for everything a start command runs: it writes the arguments it got.
  int record_arguments(int argc, char **argv) {
    std::ofstream out(fs::u8path(argv[0]).stem().u8string() + ".arguments");
    for(int i = 1; i < argc; ++i) out << argv[i] << '\n';
    return out ? EXIT_SUCCESS : EXIT_FAILURE;
  }

  std::string panel_of(const fs::path &arguments) {
    std::ifstream input(arguments);
    for(std::string line; std::getline(input, line);)
      if(line == "--panel") { std::getline(input, line); return line; }
    return "none";
  }

  // Preview, the packaged game, Run and Live Run all open a panel that fits the doubled screen.
  void every_start_command_fits_the_panel_to_the_screen(const char *self) {
    TemporaryProject files;
    fs::create_directories(files.root / "scenes");
    fs::create_directories(files.root / "build");
    std::ofstream(files.root / "scenes/main.scene") << "scene 1 Main\n";
    for(const char *name : {"preview.exe", "packaged.exe", "game.exe", "python.exe", "cmake.exe", "python", "cmake"})
      fs::copy_file(fs::u8path(self), files.root / name);
    fs::create_directories(files.root / "sdk/tools/blit-tools");
    std::ofstream(files.root / "sdk/tools/blit-tools/blit_tools.py") << "# stand-in\n";
#ifdef _WIN32
    _putenv_s("PATH", files.root.string().c_str());
#else
    setenv("PATH", files.root.c_str(), 1);
#endif
    auto config = manifest();
    config["target"] = "game";
    config[platform_key()] = {{"preview_profiles", {{"320x240", "preview.exe"}}}, {"play_exe", "packaged.exe"},
                              {"preset", "test"}, {"build_dir", "build"}, {"exe", "game.exe"}};
    using Launch = editor::Project::Launch;
    const std::pair<Launch, const char *> launches[] = {{Launch::ScenePreview, "preview"}, {Launch::PackagedGame, "packaged"},
                                                        {Launch::Build, "game"}, {Launch::Dev, "python"}};
    for(const int scale : {1, 2})
      for(const auto &[mode, program] : launches) {
        config["render3d"] = {{"width", 320}, {"height", 240}, {"output_scale", scale}};
        files.put(config);
        const auto arguments = files.root / (std::string(program) + ".arguments");
        fs::remove(arguments);
        editor::Project project(files.root.u8string().c_str());
        project.set_host_tools(files.root / "sdk", "python");
        project.start(mode, "127.0.0.1:8765");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while(project.active() && std::chrono::steady_clock::now() < deadline) {
          project.tick();
          std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        if(project.failed()) std::fprintf(stderr, "%s: %s\n", program, project.status().c_str());
        CHECK(!project.active() && !project.failed());
        CHECK(panel_of(arguments) == (scale == 2 ? "640x480" : "320x240"));
      }

    // Without the SDK's tools, Live Run says what is missing instead of looking for an installed `blit`.
    editor::Project without_tools(files.root.u8string().c_str());
    without_tools.start(Launch::Dev, "127.0.0.1:8765");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while(without_tools.active() && std::chrono::steady_clock::now() < deadline) {
      without_tools.tick();
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(without_tools.failed() && without_tools.status().find("32BLIT_DIR") != std::string::npos);
  }
}

int main(int argc, char **argv) {
  if(argc > 1) return record_arguments(argc, argv);
  saving_and_launch_selection();
  missing_and_malformed_profile_never_use_legacy_player();
  conflicts_and_rejected_mutations_preserve_saved_json();
  malformed_manifest_and_saved_format_boundaries();
  render_settings_persist_and_refresh_without_losing_other_settings();
  render_settings_conflicts_are_transactional();
  malformed_render_settings_never_overwrite_disk();
  render_settings_save_preserves_manifest_encoding();
  collision_categories_save_preserves_other_settings();
  guard_band_saves_with_the_resolution();
  output_scale_saves_with_the_resolution();
  startup_scene_saves_without_losing_other_settings();
  a_project_knows_whether_it_builds_3d();
  preview_needs_a_configured_player();
  every_start_command_fits_the_panel_to_the_screen(argv[0]);
  std::puts("Project rendering persistence and exact preview selection tests passed");
  return EXIT_SUCCESS;
}
