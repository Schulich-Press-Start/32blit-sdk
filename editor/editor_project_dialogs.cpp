#include "editor_app.hpp"
#include "project_file_publication.hpp"

#include <SDL.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <memory>
#include <stdexcept>
#ifdef _WIN32
#include <shlobj.h>
#include <shobjidl.h>
#endif

namespace editor {
  namespace {
    namespace fs = std::filesystem;
    using Json = nlohmann::json;

#ifdef _WIN32
    // What a new 3D project starts with: a 12 m floor of 1 m tiles, seen from eye height, in sunlight.
    constexpr std::string_view starter_scene =
      "scene 1 main\n"
      "entity camera\n"
      "  Transform3D y=2.2 z=6 rotation_x=-0.1305262 rotation_w=0.9914449\n"
      "  Camera3D\n"
      "entity sun\n"
      "  Transform3D y=4 rotation_x=-0.4 rotation_y=0.3 rotation_w=0.8660254\n"
      "  Light3D\n"
      "entity floor\n"
      "  Transform3D\n"
      "  MeshRenderer3D mesh=assets/floor.mesh.json texture=assets/floor.png\n"
      "  Collider3D size_x=12 size_y=0.2 size_z=12 offset_y=-0.1\n";
    constexpr std::string_view starter_floor =
      "{\"version\": 1, \"vertices\": [\n"
      "  [-6, 0, -6, 0, 1, 0, 0, 0],\n"
      "  [-6, 0, 6, 0, 1, 0, 0, 6],\n"
      "  [6, 0, 6, 0, 1, 0, 6, 6],\n"
      "  [6, 0, -6, 0, 1, 0, 6, 0]],\n"
      " \"primitives\": [{\"indices\": [0, 1, 2, 0, 2, 3]}]}\n";
    // A 16x16 PNG with two tiles in each direction.
    constexpr unsigned char starter_tiles[] = {
      0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52,
      0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x10, 0x01, 0x03, 0x00, 0x00, 0x00, 0x25, 0x3d, 0x6d,
      0x22, 0x00, 0x00, 0x00, 0x06, 0x50, 0x4c, 0x54, 0x45, 0xce, 0xc6, 0xb4, 0xa6, 0xac, 0xa0, 0x73,
      0x51, 0x73, 0x62, 0x00, 0x00, 0x00, 0x15, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0x60, 0xf8,
      0xcf, 0xc4, 0xc0, 0x80, 0x89, 0x18, 0xfe, 0x33, 0x60, 0x15, 0x07, 0x00, 0x47, 0x8b, 0x02, 0x1b,
      0x0d, 0x96, 0x7e, 0xa3, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};
#endif
  }

#ifdef _WIN32
  // The name becomes the project folder and CMake project name. The 80-character cap keeps deep build paths under
  // Windows' MAX_PATH, and Windows silently strips a trailing space or dot from folder names, so they are refused
  // rather than producing a folder whose name differs from the project's.
  void check_project_name(const std::string &name) {
    if(name.empty() || name.size() > 80 || name.front() == ' ' || name.back() == ' ' || name.back() == '.' ||
       !std::all_of(name.begin(), name.end(), [](unsigned char c) {
         return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_';
       })) throw std::runtime_error("Use 1-80 letters, digits, spaces, hyphens or underscores for the project name.");
  }

  // The user's Documents folder, where New Project suggests a project when none is open.
  fs::path documents_folder() {
    PWSTR path = nullptr;
    if(FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &path))) {
      CoTaskMemFree(path);
      return {};
    }
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> name(path, CoTaskMemFree);
    return fs::path(name.get());
  }

  fs::path pick_project_folder(HWND owner, bool creating) {
    if(FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
      throw std::runtime_error("Could not initialize the Windows folder picker.");
    struct Uninitialize { ~Uninitialize() { CoUninitialize(); } } uninitialize;
    IFileOpenDialog *dialog = nullptr;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
      throw std::runtime_error("Could not create the Windows folder picker.");
    const auto release = [](auto *item) { item->Release(); };
    std::unique_ptr<IFileOpenDialog, decltype(release)> picker(dialog, release);
    FILEOPENDIALOGOPTIONS options;
    if(FAILED(picker->GetOptions(&options)) || FAILED(picker->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM)))
      throw std::runtime_error("Could not configure the Windows folder picker.");
    picker->SetTitle(creating ? L"Choose where to create your project" : L"Open 32blit project folder (contains blit-project.json)");
    const auto shown = picker->Show(owner);
    if(shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    IShellItem *selection = nullptr;
    if(FAILED(shown) || FAILED(picker->GetResult(&selection))) throw std::runtime_error("Could not open the selected folder.");
    std::unique_ptr<IShellItem, decltype(release)> item(selection, release);
    PWSTR path = nullptr;
    if(FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) throw std::runtime_error("Could not resolve the selected folder.");
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> name(path, CoTaskMemFree);
    return fs::path(name.get());
  }

  fs::path create_native_project(const fs::path &parent, const std::string &name,
                                 const fs::path &editor_dir, const fs::path &sdk_dir, bool three_d) {
    check_project_name(name);
    const auto packaged_seed = editor_dir / "SceneStarter";
    const bool packaged = !editor_dir.empty() && fs::is_directory(packaged_seed);
    const auto seed = packaged ? packaged_seed : sdk_dir / "templates/scene-game";
    if(!packaged && (sdk_dir.empty() || !fs::is_directory(seed)))
      throw std::runtime_error("Scene starter not found. Extract the entire editor kit (including Editor/SceneStarter), "
                               "or set 32BLIT_DIR to an SDK containing templates/scene-game and restart the editor.");
    constexpr const char *sources[] = {"game.cpp", "CMakeLists.txt", "CMakePresets.json"};
    for(const auto file : sources) {
      if(!fs::is_regular_file(seed / file))
        throw std::runtime_error("Missing starter file: " + (seed / file).u8string() + ". Restore the complete scene starter.");
    }
    const bool preview = fs::is_regular_file(seed / "Runtime/game.exe");
    auto preview_profiles = Json::object();
    for(const auto profile : sdk::render_profiles3d) {
      const auto key = sdk::render_profile3d_key(profile);
      const auto relative = fs::path("Runtime/profiles") / key / "game.exe";
      if(fs::is_regular_file(seed / relative)) preview_profiles[key] = relative.generic_u8string();
    }
    const bool runtime = preview || !preview_profiles.empty();
    if(packaged && !runtime)
      throw std::runtime_error("Missing generic preview players in " + (seed / "Runtime").u8string() +
                               ". Extract the entire kit, including its runtime profile executables and DLLs.");

    const auto root = parent / fs::u8path(name);
    if(!fs::create_directory(root)) throw std::runtime_error("A folder with that project name already exists.");
    constexpr char scene[] = "scenes/main.scene";
    const auto write_text = [&](const fs::path &path, std::string_view text) {
      write_new_file(root / path, text.data(), text.size());
    };
    try {
      fs::create_directory(root / "scenes");
      fs::create_directory(root / "assets");
      for(const auto file : sources) fs::copy_file(seed / file, root / file);
      Json manifest{{"name", name}, {"scene", scene}, {"scene3d", three_d}, {"registry", "registry.json"}, {"target", "game"},
                    {"windows", {{"preset", "windows"}, {"build_dir", "build-windows"}, {"exe", "build-windows/Debug/game.exe"}}},
                    {"linux", {{"preset", "linux"}, {"build_dir", "build-linux"}, {"exe", "build-linux/game"}}}};
      if(three_d) {
        sdk::write_render_profile3d(manifest, {320, 240});
        manifest["mipmaps"] = true;
      }
      if(runtime) {
        fs::copy(seed / "Runtime", root / "Runtime", fs::copy_options::recursive);
        if(preview) manifest["windows"]["preview_exe"] = "Runtime/game.exe";
        if(!preview_profiles.empty()) manifest["windows"]["preview_profiles"] = std::move(preview_profiles);
      }
      auto components = Json::object();
      for(uint16_t i = 0; i < sdk::component_count(); ++i) {
        const auto &type = *sdk::component_by_id(i);
        auto fields = Json::object();
        for(uint8_t j = 0; j < type.field_count; ++j)
          fields[type.fields[j].name] = sdk::field_type_name(type.fields[j].type);
        components[type.name] = std::move(fields);
      }
      write_text("registry.json", Json{{"version", 1}, {"components", std::move(components)}}.dump(2) + '\n');
      write_text(scene, three_d ? starter_scene : "scene 1 main\n");
      if(three_d) {
        write_text("assets/floor.mesh.json", starter_floor);
        write_new_file(root / "assets/floor.png", starter_tiles, sizeof(starter_tiles));
      }
      write_text("blit-project.json", manifest.dump(2) + '\n');
      write_text(".gitignore", "/build-*/\n/CMakeUserPresets.json\n/.editor-layout.json\n/.editor-layout.json.editor-save/\n");
    } catch(...) {
      std::error_code error;
      fs::remove_all(root, error);
      throw;
    }
    return root;
  }
#endif

  void Editor::draw_import_tiled() {
    if(std::exchange(show_tiled_import_, false)) {
      prepare_host_tools();
      tiled_dialog_.request(project_.root());
    }
    tiled_dialog_.busy = tiled_import_.active();
    tiled_dialog_.draw(project_.root(), [this] {
      ImGui::TextWrapped("One-way host conversion to SDK-native assets. Copy the Tiled source and all external dependencies into this project first. Existing authored or modified outputs are never overwritten.");
      ImGui::InputText("SDK folder",&host_sdk_);
      ImGui::InputText("Python executable",&host_python_);
      ImGui::InputTextWithHint("Tiled renderer (optional)","Discover tmxrasterizer from installed Tiled",&tiled_rasterizer_);
      ImGui::TextWrapped("Only text/SVG assets require the host Tiled/Qt rasterizer. Text uses this host's installed fonts; substitution cannot be verified automatically. Original metadata is retained; the SDK / browser consume PNGs, not vector graphics.");
      ImGui::Checkbox("I acknowledge local font resolution; I will inspect baked text",&tiled_fonts_);
      return true;
    }, [this](const fs::path &, const std::string &source) {
      tiled_import_.start(project_.root(),fs::u8path(host_sdk_),source,host_python_,tiled_rasterizer_,tiled_fonts_);
    }, [this] {
      if(tiled_import_.active()) ImGui::TextDisabled("Converting... keep this editor open.");
      if(!tiled_import_.message().empty()) {ImGui::BeginChild("Converter diagnostics",ImVec2(0,ImGui::GetFontSize()*10),ImGuiChildFlags_Borders);ImGui::TextWrapped("%s",tiled_import_.message().c_str());ImGui::EndChild();}
      ImGui::TextWrapped("Browser: open converted native assets using the project ZIP workflow. Raw Tiled conversion runs only on the host.");
    });
  }
}
