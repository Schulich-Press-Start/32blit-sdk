#include "documents.hpp"
#include "asset_folders.hpp"
#include "project_file_publication.hpp"
#include "asset_path_ui.hpp"
#include "toolbar.hpp"
#include "windows_png_picker.hpp"
#include "../libs/game_scene/obj_import.hpp"
#include "../libs/game_scene/project_assets.hpp"
#include "../libs/world/registry.hpp"
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <stdexcept>

namespace editor {
namespace fs = std::filesystem;
namespace {
using Json = nlohmann::json;
bool descriptor_path(std::string_view value, std::string_view suffix) {
    if(value.empty() || value.size() >= sdk::path_field_size || !sdk::valid_project_relative_path(value)) return false;
    const auto filename = fs::u8path(value).filename();
    return project_file_has_suffix(filename.generic_u8string(), suffix) || !filename.has_extension();
}
std::string import_diagnostics(const sdk::ObjImportResult &result) {
    std::string text;
    for(const auto &entry : result.diagnostics) {
        if(!text.empty()) text += '\n';
        text += entry.file.u8string();
        if(entry.line) text += ':' + std::to_string(entry.line);
        text += ": " + entry.message;
    }
    return text;
}
std::string suggested_mesh_path(const fs::path &root, const std::string &source) {
    const auto stem = fs::u8path(source).stem().u8string();
    std::string name;
    for(unsigned char c : stem) {
        if(name.size() == 24) break;
        name += c < 128 && (std::isalnum(c) || c == '-' || c == '_') ? char(c) : '_';
    }
    if(name.empty()) name = source.empty() ? "model" : "mesh";
    return project_file_input_name(suggested_project_file_path(root, fs::path("assets/mesh"), name, ".mesh.json"), ".mesh.json");
}
}

void Documents::MaterialEditor::parse(const std::string &source) {
    needs_parse = false;
    changed = valid = false;
    error.clear();
    descriptor = Json::parse(source, nullptr, false);
    try {
        if(!descriptor.is_object() || !descriptor.contains("version") ||
           !descriptor["version"].is_number_integer() || descriptor["version"] != 1)
            throw std::runtime_error("Expected a version-1 material JSON object.");
        const auto color_value = descriptor.value("color", Json::array({255,255,255}));
        if(!color_value.is_array() || color_value.size() != 3) throw std::runtime_error("Material color must contain three integer RGB channels.");
        for(size_t i = 0; i < 3; ++i) {
            const auto &channel = color_value[i];
            if(!channel.is_number_integer() || channel < 0 || channel > 255)
                throw std::runtime_error("Material RGB channels must be integers from 0 to 255.");
            color[i] = float(channel.get<unsigned>()) / 255.f;
        }
        texture = descriptor.value("texture", std::string());
        if(!texture.empty() && (texture.size() >= sdk::path_field_size || !sdk::valid_project_relative_path(texture)))
            throw std::runtime_error("Choose a project-relative texture path of at most 63 UTF-8 bytes.");
        valid = true;
    } catch(const std::exception &exception) { error = exception.what(); }
}

void Documents::draw_material(Tab &tab) {
    auto &draft = *tab.material;
    if(draft.needs_parse) draft.parse(tab.content);
    if(!draft.valid) {
        ImGui::TextWrapped("%s Select Show Text to fix the material.", draft.error.c_str());
        return;
    }
    draft.changed |= color_edit_button("Diffuse RGB", draft.color);
    draft.changed |= ImGui::InputText("Texture path", &draft.texture);
    if(ImGui::BeginCombo("Project texture", draft.texture.empty() ? "Untextured" : draft.texture.c_str())) {
        if(ImGui::Selectable("Untextured", draft.texture.empty())) { draft.texture.clear(); draft.changed = true; }
        for(const auto &path : image_paths_) {
            if(ImGui::Selectable(path.c_str(), path == draft.texture)) { draft.texture = path; draft.changed = true; }
        }
        ImGui::EndCombo();
    }
    ImGui::TextDisabled("Opaque PNG/JPEG; power-of-two dimensions, at most 2048. RGB565 output.");
    ImGui::BeginDisabled(!draft.changed);
    if(ImGui::Button("Apply Material")) {
        try {
            auto candidate = draft.descriptor;
            auto color = Json::array();
            for(float channel : draft.color) {
                if(!std::isfinite(channel)) throw std::runtime_error("Material colors must be finite.");
                color.push_back(static_cast<unsigned>(std::lround(std::clamp(channel, 0.f, 1.f) * 255.f)));
            }
            if(!draft.texture.empty()) {
                if(draft.texture.size() >= sdk::path_field_size || !sdk::valid_project_relative_path(draft.texture))
                    throw std::runtime_error("Choose a project-relative texture path of at most 63 UTF-8 bytes.");
                if(!material_assets_) material_assets_ = std::make_shared<sdk::ProjectAssets>(root_);
                material_assets_->texture3d(draft.texture);
            }
            candidate["color"] = std::move(color);
            candidate["texture"] = draft.texture;
            tab.content = candidate.dump(2) + '\n';
            tab.content_changed();
            tab.update_cursor(tab.cursor);
            draft.error.clear();
        } catch(const std::exception &exception) { draft.error = exception.what(); }
    }
    ImGui::EndDisabled();
    if(!draft.error.empty()) ImGui::TextWrapped("%s", draft.error.c_str());
}

void Documents::draw_import_obj() {
    constexpr const char *title = "Import Static OBJ";
    if(obj_import_requested_) {
        obj_import_requested_ = false;
        refresh_files();
        obj_error_.clear();
        obj_source_ = obj_paths_.size() == 1 ? obj_paths_.front() : std::string();
        obj_output_ = suggested_mesh_path(root_, obj_source_);
        ImGui::OpenPopup(title);
    }
    if(ImGui::IsPopupOpen(title)) center_creation_popup(44.0f);
    if(!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    bool source_changed = ImGui::InputText("OBJ source", &obj_source_);
#ifdef _WIN32
    ImGui::SameLine();
    if(ImGui::Button("Browse...")) {
        try {
            const auto chosen = browse_project_file(root_, L"Wavefront OBJ (*.obj)\0*.obj\0");
            if(!chosen.empty()) { obj_source_ = chosen; source_changed = true; }
        } catch(const std::exception &exception) { obj_error_ = exception.what(); }
    }
#endif
    if(ImGui::BeginCombo("Project OBJ", obj_source_.empty() ? "Choose a source" : obj_source_.c_str())) {
        for(const auto &path : obj_paths_)
            if(ImGui::Selectable(path.c_str(), path == obj_source_)) { obj_source_ = path; source_changed = true; }
        ImGui::EndCombo();
    }
    if(source_changed) {
        try { obj_output_ = suggested_mesh_path(root_, obj_source_); obj_error_.clear(); }
        catch(const std::exception &exception) { obj_error_ = exception.what(); }
    }
    input_asset_path("Name and path", obj_output_, false);
    ImGui::SetItemTooltip("Project-relative folder and name. .mesh.json is added automatically.");
    ImGui::TextDisabled("Static OBJ/MTL, all groups/materials, opaque textures. No glTF or skinning.");
    ImGui::TextDisabled("First import never replaces existing files. Edit the recorded OBJ source, then Reimport.");
    ImGui::BeginDisabled(obj_source_.empty() || !descriptor_path(obj_output_, ".mesh.json") || dirty());
    if(ImGui::Button("Import")) {
        try {
            const auto relative = fs::u8path(obj_source_);
            const auto source = relative.is_absolute() ? relative : root_ / relative;
            const auto output = project_file_with_suffix(fs::u8path(obj_output_), ".mesh.json").generic_u8string();
            if(!descriptor_path(output, ".mesh.json")) throw std::runtime_error("Use a project-relative .mesh.json path.");
            const auto result = sdk::import_obj(source, root_, output);
            obj_error_ = import_diagnostics(result);
            if(result) {
                refresh_files();
                browser_error_ = obj_error_;
                if(!open(result.mesh_path)) throw std::runtime_error("Imported mesh; open it from Project Files.");
                three_d_refresh_ = true;
                ImGui::CloseCurrentPopup();
            }
        } catch(const std::exception &exception) { obj_error_ = exception.what(); }
    }
    ImGui::EndDisabled();
    if(dirty()) ImGui::TextDisabled("Save source/material documents before importing.");
    ImGui::SameLine();
    if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    if(!obj_error_.empty()) ImGui::TextWrapped("%s", obj_error_.c_str());
    ImGui::EndPopup();
}

void Documents::draw_new_material() {
    constexpr const char *title = "New Material";
    if(material_create_requested_) {
        material_create_requested_ = false;
        material_path_ = project_file_input_name(suggested_project_file_path(root_, fs::path("assets/material"), "new", ".material.json"), ".material.json");
        material_error_.clear();
        ImGui::OpenPopup(title);
    }
    if(ImGui::IsPopupOpen(title)) center_creation_popup();
    if(!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    input_asset_path("Name and path", material_path_, ImGui::IsWindowAppearing());
    ImGui::SetItemTooltip("Project-relative folder and name. .material.json is added automatically.");
    ImGui::BeginDisabled(!descriptor_path(material_path_, ".material.json"));
    if(ImGui::Button("Create")) {
        try {
            const auto relative = project_file_with_suffix(fs::u8path(material_path_), ".material.json");
            if(relative.parent_path() == "assets/material") ensure_asset_folder(root_, relative.parent_path());
            const auto key = relative.generic_u8string();
            if(!descriptor_path(key, ".material.json")) throw std::runtime_error("Use a project-relative .material.json path.");
            const auto target = new_project_file(root_, relative);
            const auto text = Json{{"version",1},{"color",{255,255,255}},{"texture",""}}.dump(2) + '\n';
            write_new_file(target, text.data(), text.size());
            refresh_files();
            if(!open(key)) throw std::runtime_error("Material created; open it from Project Files.");
            three_d_refresh_ = true;
            ImGui::CloseCurrentPopup();
        } catch(const std::exception &exception) { material_error_ = exception.what(); }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    if(!material_error_.empty()) ImGui::TextWrapped("%s", material_error_.c_str());
    ImGui::EndPopup();
}
}
