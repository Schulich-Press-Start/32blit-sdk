#include "project_references.hpp"
#include "scene_metadata.hpp"
#include "scene.hpp"
#include "../libs/game_scene/project_assets.hpp"
#include <memory>
#include <stdexcept>

namespace editor {
namespace {
struct Sources {
    sdk::ProjectAssets &assets;
    std::vector<std::shared_ptr<const std::string>> owners;
    static bool read(void *context, std::string_view name, std::string_view &text) {
        auto &source = *static_cast<Sources *>(context);
        source.owners.push_back(source.assets.text(name, 1024 * 1024));
        text = *source.owners.back();
        return true;
    }
};
}
std::set<std::filesystem::path> scene_3d_references(const std::filesystem::path &root,
                                                  const std::vector<std::string> &scenes) {
    sdk::ProjectAssets assets(root);
    const auto manifest = assets.json("blit-project.json", 1024 * 1024);
    auto registry = *assets.json(manifest->value("registry", std::string("registry.json")), 1024 * 1024);
    SceneMetadataTypes types{};
    SceneMetadataFields fields{};
    SceneMetadataChoices choices;
    const auto count = read_scene_metadata(registry, types, fields, choices);
    std::set<std::filesystem::path> references, visited_meshes, visited_materials;
    const auto material = [&](std::string_view name) {
        if(name.empty()) return;
        const auto path = assets.path(name);
        references.insert(path);
        if(!visited_materials.insert(path).second) return;
        const auto descriptor = assets.json(name);
        for(const char *field : {"texture", "reflection_picture"}) {
            const auto image = descriptor->find(field);
            if(image == descriptor->end() || !image->is_string()) continue;
            const auto &value = image->get_ref<const std::string &>();
            if(!value.empty()) references.insert(assets.path(value));
        }
    };
    const auto mesh = [&](std::string_view name) {
        if(name.empty()) return;
        const auto path = assets.path(name);
        references.insert(path);
        if(!visited_meshes.insert(path).second) return;
        const auto descriptor = assets.json(name);
        for(const auto &primitive : descriptor->at("primitives")) {
            if(const auto value = primitive.find("material"); value != primitive.end() && value->is_string())
                material(value->get_ref<const std::string &>());
        }
    };
    for(const auto &name : scenes) {
        sdk::SceneDocument document(scene_authoring_limits(types.data(), count));
        Sources sources{assets, {}};
        sdk::SceneError error;
        if(!sdk::read_scene_authoring(document, name, {&sources, Sources::read}, error, types.data(), count))
            throw std::runtime_error(std::string("Cannot verify saved scene dependencies: ") + error.file + ": " + error.message);
        for(const auto &source : document.sources()) references.insert(assets.path(source.path));
        for(const auto &object : document.objects()) {
            for(auto component = object.first_component; component != sdk::scene_end; component = document.component(component).next) {
                const auto &entry = document.component(component);
                const auto *type = document.type(entry.type);
                if(!type) continue;
                const std::string_view type_name=type->name;
                for(auto field = entry.first_field; field != sdk::scene_end; field = document.field(field).next) {
                    const auto &value = document.field(field);
                    const std::string_view key = type->fields[value.field].name;
                    if(type_name=="MeshRenderer3D"&&key=="mesh") mesh(value.value);
                    else if(type_name=="MeshRenderer3D"&&key=="material") material(value.value);
                    else if(type_name=="MeshRenderer3D"&&(key=="texture"||key=="reflection_picture")&&*value.value) references.insert(assets.path(value.value));
                    else if(type_name=="Sky3D"&&(key=="picture"||key=="cloud_picture")&&*value.value) references.insert(assets.path(value.value));
                    // A Decal3D image is loaded with the scene, so deleting the file breaks the scene.
                    else if(type_name=="Decal3D"&&key=="texture"&&*value.value) references.insert(assets.path(value.value));
                    else if(type_name=="AudioEmitter3D"&&key=="clip"&&*value.value) references.insert(assets.path(value.value));
                    else if(type_name=="Collider3D"&&key=="convex_mesh") mesh(value.value);
                    // A Lod3D level mesh is loaded with the scene, so deleting the file breaks
                    // the scene the same way MeshRenderer3D::mesh does.
                    else if(type_name=="Lod3D"&&(key=="mesh_1"||key=="mesh_2")&&*value.value) mesh(value.value);
                    // A rig's skeleton and clip file are loaded with the scene, so deleting either
                    // breaks the scene exactly like deleting its mesh does.
                    else if(type_name=="Animator3D"&&key=="skeleton"&&*value.value) references.insert(assets.path(value.value));
                    else if(type_name=="Animator3D"&&key=="animations"&&*value.value) references.insert(assets.path(value.value));
                    else if(type_name=="Sprite3D"&&key=="asset"&&*value.value) {
                        const auto sprite=assets.sprite(value.value);
                        references.insert(assets.path(std::string(value.value)+".sprite.json"));references.insert(assets.path(sprite->clips.image));
                    } else if(type_name=="Ui3D"&&key=="asset"&&*value.value) {
                        references.insert(assets.path(value.value));const auto layout=assets.json(value.value);
                        if(const auto font=layout->find("font");font!=layout->end()&&font->is_string()&&!font->get_ref<const std::string&>().empty()) references.insert(assets.path(font->get_ref<const std::string&>()));
                    }
                }
            }
        }
    }
    return references;
}
}
