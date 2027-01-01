#include "documents.hpp"
#include "component_help.hpp"
#include "toolbar.hpp"
#include "windows_png_picker.hpp"
#include "numeric_field.hpp"
#include "../libs/game_scene/model_import.hpp"
#include "../libs/game_scene/project_assets.hpp"
#include "../libs/world/component_choices_3d.hpp"
#include "../libs/world/registry.hpp"
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace editor {
namespace fs = std::filesystem;
std::string import_diagnostics(const sdk::ModelImportResult &result) {
    std::string text;
    for(const auto &entry : result.diagnostics) {
        if(!text.empty()) text += '\n';
        text += entry.file.u8string();
        if(entry.line) text += ':' + std::to_string(entry.line);
        text += ": " + entry.message;
    }
    return text;
}
namespace {
using Json = nlohmann::json;
// Descriptor paths are stored in fixed-size scene fields.
void check_descriptor_size(const std::string &key) {
    if(key.size() >= sdk::path_field_size) throw std::runtime_error("Use a shorter project-relative path.");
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
// The importer picks its reader from the extension; show the user which one applies.
const char *model_format(const std::string &source) {
    auto extension = fs::u8path(source).extension().u8string();
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if(extension == ".obj") return "Wavefront OBJ/MTL";
    if(extension == ".gltf") return "glTF 2.0 (JSON)";
    if(extension == ".glb") return "glTF 2.0 binary (GLB)";
    if(extension == ".fbx") return "FBX";
    return nullptr;
}
}

void Documents::MaterialEditor::parse(const std::string &source) {
    needs_parse = false;
    valid = false;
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
        reflection = sdk::ProjectAssets::material_reflection3d(descriptor, "material");
        valid = true;
    } catch(const std::exception &exception) { error = exception.what(); }
}

namespace {
// What a material mirrors. Returns true when a value changed. `refresh` lists `images` again.
template<class Refresh> bool reflection_controls(sdk::MaterialReflection3D &value, const std::vector<std::string> &images, const Refresh &refresh) {
    using sdk::ReflectionLook3D;
    const auto help = [](const char *field) { item_tooltip("%s", field_help("MeshRenderer3D", field)); };
    bool changed = false;
    const auto &looks = sdk::detail::field_choices_of<ReflectionLook3D>::values;
    ImGui::SetNextItemWidth(labelled_item_width("Reflection"));
    if(begin_value_combo("Reflection", looks[uint32_t(value.look)].name)) {
        for(const auto &look : looks) {
            // A material has no other material to follow.
            if(ReflectionLook3D(look.value) == ReflectionLook3D::Material) continue;
            if(ImGui::Selectable(look.name, look.value == uint32_t(value.look))) { value.look = ReflectionLook3D(look.value); changed = true; }
        }
        ImGui::EndCombo();
    } else item_tooltip("Shiny metal. Sky mirrors the scene's sky and Picture an image of yours. Other objects never appear in it.");
    if(value.look == ReflectionLook3D::None) return changed;
    if(value.look == ReflectionLook3D::Picture) {
        ImGui::SetNextItemWidth(labelled_item_width("Reflected picture"));
        if(begin_value_combo("Reflected picture", value.picture.empty() ? "Choose a picture" : value.picture.c_str())) {
            if(ImGui::IsWindowAppearing()) refresh();
            for(const auto &path : images)
                if(ImGui::Selectable(path.c_str(), path == value.picture)) { value.picture = path; changed = true; }
            ImGui::EndCombo();
        } else help("reflection_picture");
    }
    float strength = value.strength;
    if(numeric_edit<float>("##Reflection strength", sdk::FieldType::Float, value.strength, strength, labelled_item_width("Reflection strength"), .01f, 0, 1)) {
        value.strength = strength;
        changed = true;
    }
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Reflection strength");
    help("reflection_strength");
    float tint[] = {value.tint.r / 255.f, value.tint.g / 255.f, value.tint.b / 255.f};
    if(color_edit_button("##Reflection tint", tint)) {
        const auto byte = [](float channel) { return uint8_t(std::lround(std::clamp(channel, 0.f, 1.f) * 255.f)); };
        value.tint = {byte(tint[0]), byte(tint[1]), byte(tint[2])};
        changed = true;
    }
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::TextUnformatted("Reflection tint");
    return changed;
}
}

void Documents::draw_material(Tab &tab) {
    auto &draft = *tab.material;
    if(draft.needs_parse) draft.parse(tab.content);
    if(!draft.valid) {
        ImGui::TextWrapped("%s Select Show Text to fix the material.", draft.error.c_str());
        return;
    }
    bool changed = color_edit_button("##Diffuse RGB", draft.color);
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::TextUnformatted("Diffuse RGB");
    auto texture = draft.texture;
    ImGui::SetNextItemWidth(labelled_item_width("Texture"));
    if(begin_value_combo("Texture", texture.empty() ? "Untextured" : texture.c_str())) {
        if(ImGui::IsWindowAppearing()) refresh_files();
        if(ImGui::Selectable("Untextured", texture.empty())) { texture.clear(); changed = true; }
        for(const auto &path : image_paths_)
            if(ImGui::Selectable(path.c_str(), path == draft.texture)) { texture = path; changed = true; }
        ImGui::EndCombo();
    }
    wrapped_hint("PNG or JPEG. Each side must be a power of two, such as 64 or 128, and at most 2048. See-through PNG pixels cut holes.");
    auto reflection = draft.reflection;
    const bool reflection_edited = reflection_controls(reflection, image_paths_, [this] { refresh_files(); });
    // Picture waits here until an image is chosen, so the text never names a look it cannot show.
    const bool picture_missing = reflection.look == sdk::ReflectionLook3D::Picture && reflection.picture.empty();
    if(reflection_edited) {
        if(picture_missing) draft.reflection = reflection;
        else changed = true;
    }
    if(changed) {
        try {
            auto color = Json::array();
            for(float channel : draft.color) color.push_back(static_cast<unsigned>(std::lround(std::clamp(channel, 0.f, 1.f) * 255.f)));
            if(!texture.empty()) {
                if(texture.size() >= sdk::path_field_size || !sdk::valid_project_relative_path(texture))
                    throw std::runtime_error("Choose a project-relative texture path of at most 63 UTF-8 bytes.");
                if(!material_assets_) material_assets_ = std::make_shared<sdk::ProjectAssets>(root_);
                material_assets_->texture3d(texture);
            }
            auto candidate = draft.descriptor;
            candidate["color"] = std::move(color);
            candidate["texture"] = texture;
            if(!picture_missing) {
                sdk::ProjectAssets::set_material_reflection3d(candidate, reflection);
                if(reflection.look == sdk::ReflectionLook3D::Picture) {
                    if(!material_assets_) material_assets_ = std::make_shared<sdk::ProjectAssets>(root_);
                    material_assets_->texture3d(reflection.picture);
                }
            }
            tab.content = candidate.dump(2) + '\n';
            tab.content_changed();
            tab.update_cursor(tab.cursor);
        } catch(const std::exception &exception) { draft.error = exception.what(); }
    }
    if(!draft.error.empty()) ImGui::TextWrapped("%s", draft.error.c_str());
}

namespace {
constexpr const char *model_axis_names[] = {"+X", "-X", "+Y", "-Y", "+Z", "-Z"};

// One source-axis choice; the editor stores sdk::ModelImportAxis as its index.
bool model_axis_combo(const char *label, int &axis) {
    bool changed = false;
    if(ImGui::BeginCombo(label, model_axis_names[axis])) {
        for(int index = 0; index < 6; ++index)
            if(ImGui::Selectable(model_axis_names[index], index == axis)) { axis = index; changed = true; }
        ImGui::EndCombo();
    }
    return changed;
}
}

void Documents::draw_import_model() {
    if(model_import_requested_) {
        model_import_requested_ = false;
        refresh_files();
        model_source_ = model_paths_.size() == 1 ? model_paths_.front() : std::string();
        new_mesh_.request(root_);
        try { new_mesh_.path = suggested_mesh_path(root_, model_source_); }
        catch(const std::exception &exception) { new_mesh_.error = exception.what(); }
    }
    const auto inputs = [&] {
        bool source_changed = ImGui::InputText("Model source", &model_source_);
#ifdef _WIN32
        ImGui::SameLine();
        if(ImGui::Button("Browse...")) {
            try {
                const auto chosen = browse_project_file(root_, L"3D models (*.obj;*.gltf;*.glb;*.fbx)\0*.obj;*.gltf;*.glb;*.fbx\0");
                if(!chosen.empty()) { model_source_ = chosen; source_changed = true; }
            } catch(const std::exception &exception) { new_mesh_.error = exception.what(); }
        }
#endif
        if(begin_value_combo("Project model", model_source_.empty() ? "Choose a source" : model_source_.c_str())) {
            for(const auto &path : model_paths_)
                if(ImGui::Selectable(path.c_str(), path == model_source_)) { model_source_ = path; source_changed = true; }
            ImGui::EndCombo();
        }
        if(source_changed) {
            try { new_mesh_.path = suggested_mesh_path(root_, model_source_); new_mesh_.error.clear(); }
            catch(const std::exception &exception) { new_mesh_.error = exception.what(); }
        }
        const auto format = model_format(model_source_);
        if(!model_source_.empty()) ImGui::TextDisabled("Format: %s", format ? format : "unsupported; choose .obj, .gltf, .glb or .fbx");
        ImGui::TextDisabled("Diffuse colour/texture and vertex colours. glTF/GLB also imports skins and animations (.skel.json/.anim3d.json); morphs are skipped.");
        ImGui::TextUnformatted("Scale");
        ImGui::SameLine();
        float scale = float(model_scale_), next = scale;
        if(numeric_edit<float>("##Model import scale", sdk::FieldType::Float, scale, next, ImGui::GetFontSize() * 6, .01f, 1e-6, 1e6)) {
            // Record the typed decimal (0.01), not the nearest float's longer expansion.
            char text[32];
            std::snprintf(text, sizeof(text), "%.7g", double(next));
            model_scale_ = std::strtod(text, nullptr);
        }
        item_tooltip("Multiplies every position. Use 0.01 for a model made in centimetres.");
        model_axis_combo("Source up axis", model_up_);
        item_tooltip("The source axis that points up. Blender OBJ/FBX exports without axis conversion use +Z.");
        model_axis_combo("Source forward axis", model_forward_);
        item_tooltip("The source axis the model faces, which becomes +Z. Blender models face -Y.");
        const bool axes_valid = model_up_ / 2 != model_forward_ / 2;
        if(!axes_valid) ImGui::TextWrapped("Choose two different source axes for up and forward.");
        ImGui::TextDisabled("First import never replaces existing files. Edit the recorded source, then Reimport; it repeats this scale and these axes.");
        if(dirty()) ImGui::TextDisabled("Save source/material documents before importing.");
        return format && !dirty() && axes_valid;
    };
    new_mesh_.draw(root_, inputs, [&](const fs::path &, const std::string &key) {
        check_descriptor_size(key);
        const auto relative = fs::u8path(model_source_);
        const auto source = relative.is_absolute() ? relative : root_ / relative;
        sdk::ModelImportOptions options;
        options.transform = sdk::ModelImportTransform{model_scale_, sdk::ModelImportAxis(model_up_), sdk::ModelImportAxis(model_forward_)};
        const auto result = sdk::import_model(source, root_, key, options);
        if(!result) throw std::runtime_error(import_diagnostics(result));
        refresh_files();
        browser_error_ = import_diagnostics(result);
        if(!open(result.mesh_path)) throw std::runtime_error("Imported mesh; open it from Project Files.");
        three_d_refresh_ = true;
    });
}

void Documents::draw_new_material() {
    new_material_.draw(root_, [] { return true; }, [&](const fs::path &destination, const std::string &key) {
        check_descriptor_size(key);
        const auto text = Json{{"version",1},{"color",{255,255,255}},{"texture",""}}.dump(2) + '\n';
        write_new_file(destination, text.data(), text.size());
        refresh_files();
        if(!open(key)) throw std::runtime_error("Material created; open it from Project Files.");
        three_d_refresh_ = true;
    });
}
}
