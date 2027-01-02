#include "editor_app.hpp"
#include "project_file_publication.hpp"

#include <algorithm>

namespace editor {
  namespace {
    namespace fs = std::filesystem;
    using Json = nlohmann::json;
  }

  // Each project keeps its layout in .editor-layout.json at the project root. A project without one opens with the
  // default panels and its startup scene.
  Json Editor::layout_json() const {
    Json scenes = Json::array();
    for(const auto &scene : scenes_) scenes.push_back(scene->path());
    return Json{{"workspace", workspace_.to_json()}, {"scenes", scenes}, {"meshes", mesh_tabs_}, {"active_mesh", active_mesh_},
                {"documents", documents_.open_paths()}, {"active_documents", documents_.active_paths()}, {"tilesets", tilesets_.open_paths()}, {"sprites", sprites_.open_paths()},
                {"tool", tool_}};
  }

  void Editor::restore_layout() {
    const auto loaded = read_layout_file(project_.root() / ".editor-layout.json");
    if(!loaded) {
      open_scene(project_.scene());
      return;
    }
    const Json &layout = *loaded;
    const auto existing = [&](const char *key) {
      std::vector<std::string> out;
      for(const auto &item : layout.value(key, Json::array())) {
        if(!item.is_string()) continue;
        auto path = item.get<std::string>();
        if(fs::exists(project_.root() / fs::u8path(path))) out.push_back(std::move(path));
      }
      return out;
    };
    // Every value is read before anything is applied, so a hand-edited value of the wrong type keeps the default
    // layout and opens no saved tabs.
    std::vector<std::string> scenes, meshes, documents, active_documents, tilesets, sprites;
    std::string active_mesh;
    int tool = tool_;
    Workspace workspace = workspace_;
    try {
      scenes = existing("scenes");
      meshes = existing("meshes");
      documents = existing("documents");
      active_documents = existing("active_documents");
      tilesets = existing("tilesets");
      sprites = existing("sprites");
      active_mesh = layout.value("active_mesh", std::string());
      tool = layout.value("tool", tool_);
      workspace.apply_json(layout.value("workspace", Json::object()));
    } catch(const Json::exception &) {
      return;
    }
    for(const auto &path : scenes) open_scene(path);
    mesh_tabs_ = std::move(meshes);
    active_mesh_ = std::move(active_mesh);
    if(std::find(mesh_tabs_.begin(), mesh_tabs_.end(), active_mesh_) == mesh_tabs_.end()) active_mesh_ = mesh_tabs_.empty() ? std::string() : mesh_tabs_.front();
    select_mesh_ = active_mesh_;
    for(const auto &path : documents) documents_.open(path);
    // Opening a tab again selects it.
    for(const auto &path : active_documents)
      if(std::find(documents.begin(), documents.end(), path) != documents.end()) documents_.open(path);
    // Reopening documents queues their panels; the restored workspace keeps its own active Main tab instead.
    documents_.take_panel_request();
    for(const auto &path : tilesets) tilesets_.open(path);
    for(const auto &path : sprites) sprites_.open(path);
    tool_ = std::clamp(tool, 0, 1);
    workspace_ = workspace;
  }

  // Layout changes are not dirty documents, so Save All cannot carry them. The file is checked at most once a second.
  void Editor::persist_layout() {
    if(!project_.loaded() || !layout_pending_) return;
    const Uint64 now = SDL_GetTicks64();
    if(now < layout_checked_ + 1000) return;
    layout_checked_ = now;
    const std::string text = layout_json().dump(2) + '\n';
    if(text == layout_saved_) {
      layout_pending_ = false;
      return;
    }
    // Staged beside the layout and renamed over it, so a crash mid-write cannot leave half a file. A failed write is
    // retried on the next check, because layout_saved_ still holds the previous text.
    try {
      publish_file(project_.root() / ".editor-layout.json", text, [] { return true; }, {});
      layout_saved_ = text;
      layout_pending_ = false;
    } catch(const std::exception &) {}
  }
}
