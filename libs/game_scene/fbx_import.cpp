#include "source_import.hpp"

#include <algorithm>

#include <ufbx.h>

namespace sdk::model_import {
  namespace {
    struct Scene {
      ufbx_scene *value=nullptr;
      ~Scene() { if(value) ufbx_free_scene(value); }
    };

    std::string text(const ufbx_string &value) { return std::string(value.data,value.length); }
    uint8_t byte(double channel) { return uint8_t(std::lround(std::clamp(std::isfinite(channel)?channel:0.0,0.0,1.0)*255)); }

    class Reader {
    public:
      Reader(SourceFiles &files,const ufbx_scene &scene):files(files),model(files.model()),scene(scene) {}

      SourceMesh read() {
        if(scene.skin_deformers.count) mesh.diagnostics.push_back({model,0,"Skins are skipped; skinned meshes import as static geometry."});
        if(scene.blend_deformers.count) mesh.diagnostics.push_back({model,0,"Morph targets are skipped; meshes import in their base shape."});
        if(scene.anim_curves.count) mesh.diagnostics.push_back({model,0,"Animations are skipped; the model imports in its rest pose."});
        for(size_t i=0;i<scene.meshes.count;++i) {
          const auto &source=*scene.meshes.data[i];
          for(size_t j=0;j<source.instances.count;++j) add_instance(source,*source.instances.data[j]);
        }
        if(mesh.triangles.empty()) fail(model,0,"FBX scene contains no triangle geometry.");
        return std::move(mesh);
      }

    private:
      SourceFiles &files;
      const fs::path &model;
      const ufbx_scene &scene;
      SourceMesh mesh;
      std::map<const ufbx_material *,uint32_t> slots;
      std::map<const ufbx_texture *,int> textures;

      // Authoring tools often store absolute or backslash paths; try the stored
      // relative path, then the bare file name beside the model.
      std::shared_ptr<const std::string> texture_file(const ufbx_texture &texture,std::string &origin) {
        std::string relative=text(texture.relative_filename);
        if(relative.empty()) relative=text(texture.filename);
        std::replace(relative.begin(),relative.end(),'\\','/');
        const auto name=fs::u8path(relative).filename().u8string();
        for(const auto &candidate : {relative,name}) {
          if(candidate.empty()) continue;
          try {
            const auto path=files.dependency(model,candidate,0);
            origin=path.u8string();
            return files.read(path);
          } catch(const ImportFailure &) {}
        }
        origin=relative;
        return {};
      }
      int texture(const ufbx_texture *texture,const std::string &material) {
        if(const auto found=textures.find(texture);found!=textures.end()) return found->second;
        int index=-1;
        std::string origin=text(texture->relative_filename);
        std::shared_ptr<const std::string> bytes;
        if(texture->type!=UFBX_TEXTURE_FILE) {
          mesh.diagnostics.push_back({model,0,"Material '"+material+"' uses a layered or procedural texture; it imports untextured."});
        } else if(texture->content.size) {
          bytes=std::make_shared<const std::string>(static_cast<const char *>(texture->content.data),texture->content.size);
          origin=model.u8string()+" (embedded "+fs::u8path(origin).filename().u8string()+")";
        } else if(!(bytes=texture_file(*texture,origin))) {
          mesh.diagnostics.push_back({model,0,"Material '"+material+"' texture '"+origin+"' was not found beside the model; it imports untextured."});
        }
        if(bytes) {
          auto extension=lower_extension(fs::u8path(text(texture->filename).empty()?text(texture->relative_filename):text(texture->filename)));
          if(extension==".png" || extension==".jpg" || extension==".jpeg") {
            index=int(mesh.textures.size());
            mesh.textures.push_back({bytes,extension,origin});
          } else {
            mesh.diagnostics.push_back({model,0,"Material '"+material+"' texture is not PNG or JPEG; it imports untextured."});
          }
        }
        textures.emplace(texture,index);
        return index;
      }
      uint32_t slot(const ufbx_material *material) {
        if(const auto found=slots.find(material);found!=slots.end()) return found->second;
        std::string name=material?text(material->name):"default";
        int index=-1;
        if(material) {
          if(name.empty()) name="material "+std::to_string(mesh.materials.size());
          SourceMaterial converted;
          converted.file=model;
          const auto &diffuse=material->fbx.diffuse_color;
          if(diffuse.has_value)
            for(size_t i=0;i<3;++i) converted.color[i]=byte(diffuse.value_vec3.v[i]);
          if(diffuse.texture) converted.texture=texture(diffuse.texture,name);
          index=int(mesh.materials.size());
          mesh.materials.push_back(converted);
        }
        slots.emplace(material,uint32_t(mesh.slots.size()));
        mesh.slots.push_back({std::move(name),index});
        return uint32_t(mesh.slots.size()-1);
      }
      void add_instance(const ufbx_mesh &source,const ufbx_node &node) {
        const auto &m=node.geometry_to_world;
        const auto normals=ufbx_matrix_for_normals(&m);
        const double det=m.m00*(m.m11*m.m22-m.m12*m.m21)-m.m01*(m.m10*m.m22-m.m12*m.m20)+m.m02*(m.m10*m.m21-m.m11*m.m20);
        const bool colored=source.vertex_color.exists;
        if(colored && mesh.colors.empty()) mesh.colors.resize(mesh.positions.size(),Rgb{{255,255,255}});
        const auto base=uint32_t(mesh.positions.size());
        // One source vertex per face corner; the writer merges identical ones.
        for(size_t i=0;i<source.num_indices;++i) {
          const auto position=ufbx_transform_position(&m,ufbx_get_vertex_vec3(&source.vertex_position,i));
          mesh.positions.push_back({position.x,position.y,position.z});
          Vec normal{};
          if(source.vertex_normal.exists) {
            const auto n=ufbx_transform_direction(&normals,ufbx_get_vertex_vec3(&source.vertex_normal,i));
            normal={n.x,n.y,n.z};
          }
          mesh.normals.push_back(normal);
          if(source.vertex_uv.exists) {
            const auto uv=ufbx_get_vertex_vec2(&source.vertex_uv,i);
            // FBX UVs start bottom-left; native textures start top-left.
            mesh.uvs.push_back({uv.x,1-uv.y,0});
          } else mesh.uvs.push_back({});
          if(colored) {
            const auto c=ufbx_get_vertex_vec4(&source.vertex_color,i);
            mesh.colors.push_back(Rgb{{byte(c.x),byte(c.y),byte(c.z)}});
          } else if(!mesh.colors.empty()) mesh.colors.push_back(Rgb{{255,255,255}});
        }
        std::vector<uint32_t> corners(source.max_face_triangles*3);
        for(size_t f=0;f<source.faces.count;++f) {
          if(source.face_hole.count && source.face_hole.data[f]) continue;
          const auto material_index=source.face_material.count?source.face_material.data[f]:0u;
          const ufbx_material *material=material_index<node.materials.count?node.materials.data[material_index]:nullptr;
          const auto target=slot(material);
          const auto count=ufbx_triangulate_face(corners.data(),corners.size(),&source,source.faces.data[f]);
          for(uint32_t t=0;t<count;++t) {
            SourceTriangle triangle;
            const uint32_t a=base+corners[t*3],b=base+corners[t*3+1],c=base+corners[t*3+2];
            // A mirroring transform turns counter-clockwise faces clockwise.
            triangle.corners=det<0?std::array<uint32_t,3>{{a,c,b}}:std::array<uint32_t,3>{{a,b,c}};
            triangle.slot=target;
            mesh.triangles.push_back(triangle);
          }
        }
      }
    };
  }

  SourceMesh read_fbx(SourceFiles &files) {
    const auto &model=files.model();
    const auto &bytes=*files.read(model);
    ufbx_load_opts options{};
    // Match glTF: right-handed, Y up, metres.
    options.target_axes=ufbx_axes_right_handed_y_up;
    options.target_unit_meters=1;
    ufbx_error error{};
    Scene scene;
    scene.value=ufbx_load_memory(bytes.data(),bytes.size(),&options,&error);
    if(!scene.value) {
      char message[512];
      ufbx_format_error(message,sizeof(message),&error);
      fail(model,0,"Cannot read FBX: "+std::string(message));
    }
    return Reader(files,*scene.value).read();
  }
}
