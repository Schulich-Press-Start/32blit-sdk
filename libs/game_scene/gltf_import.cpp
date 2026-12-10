#include "source_import.hpp"

#include <algorithm>
#include <cstring>

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

namespace sdk::model_import {
  namespace {
    struct Data {
      cgltf_data *value=nullptr;
      ~Data() { if(value) cgltf_free(value); }
    };

    // glTF colours are linear; native materials and vertex colours are sRGB bytes.
    int srgb_byte(double linear) {
      linear=std::clamp(std::isfinite(linear)?linear:0.0,0.0,1.0);
      const double encoded=linear<=0.0031308?linear*12.92:1.055*std::pow(linear,1/2.4)-0.055;
      return int(std::lround(encoded*255));
    }

    std::shared_ptr<const std::string> base64(std::string_view text,const fs::path &model,const std::string &what) {
      auto bytes=std::make_shared<std::string>();
      bytes->reserve(text.size()/4*3);
      uint32_t bits=0;
      int count=0;
      for(const char c : text) {
        int value;
        if(c>='A' && c<='Z') value=c-'A';
        else if(c>='a' && c<='z') value=c-'a'+26;
        else if(c>='0' && c<='9') value=c-'0'+52;
        else if(c=='+') value=62;
        else if(c=='/') value=63;
        else if(c=='=') break;
        else fail(model,0,"Invalid base64 data URI in "+what+".");
        bits=(bits<<6)|uint32_t(value);
        if((count+=6)>=8) { count-=8; bytes->push_back(char((bits>>count)&0xff)); }
      }
      return bytes;
    }

    class Reader {
    public:
      Reader(SourceFiles &files,cgltf_data &data):files(files),model(files.model()),data(data) {}

      SourceMesh read() {
        load_buffers();
        if(cgltf_validate(&data)!=cgltf_result_success)
          fail(model,0,"glTF accessors, buffer views or buffers are inconsistent; re-export the model.");
        for(size_t i=0;i<data.extensions_required_count;++i) {
          const std::string_view name=data.extensions_required[i];
          if(name=="KHR_draco_mesh_compression" || name=="EXT_meshopt_compression")
            fail(model,0,"Compressed glTF ("+std::string(name)+") is unsupported; export without mesh compression.");
        }
        if(data.skins_count) mesh.diagnostics.push_back({model,0,"Skins are skipped; skinned meshes import as static geometry."});
        if(data.animations_count) mesh.diagnostics.push_back({model,0,"Animations are skipped; the model imports in its rest pose."});
        for(size_t i=0;i<data.materials_count;++i) add_material(data.materials[i]);
        const cgltf_scene *scene=data.scene?data.scene:data.scenes_count?&data.scenes[0]:nullptr;
        if(scene) for(size_t i=0;i<scene->nodes_count;++i) add_node(*scene->nodes[i]);
        else for(size_t i=0;i<data.nodes_count;++i) if(!data.nodes[i].parent) add_node(data.nodes[i]);
        if(morphs) mesh.diagnostics.push_back({model,0,"Morph targets are skipped; meshes import in their base shape."});
        if(non_triangles) mesh.diagnostics.push_back({model,0,"Point and line primitives are skipped; only triangle geometry is imported."});
        if(mesh.triangles.empty()) fail(model,0,"glTF scene contains no triangle geometry.");
        return std::move(mesh);
      }

    private:
      SourceFiles &files;
      const fs::path &model;
      cgltf_data &data;
      SourceMesh mesh;
      std::vector<std::shared_ptr<const std::string>> owned; // Keeps decoded buffer bytes alive.
      std::vector<int> texcoords;                            // TEXCOORD set per material.
      std::map<const cgltf_image *,int> textures;
      std::map<const cgltf_material *,uint32_t> slots;
      bool morphs=false,non_triangles=false;

      // Data URIs are decoded here; relative URIs go through SourceFiles so the
      // files are confined to the model folder and snapshotted for reimport.
      std::shared_ptr<const std::string> uri_bytes(const char *uri,const std::string &what) {
        const std::string_view text=uri;
        if(text.compare(0,5,"data:")==0) {
          const auto comma=text.find(',');
          if(comma==text.npos || text.substr(0,comma).find(";base64")==text.npos)
            fail(model,0,"Only base64 data URIs are supported in "+what+".");
          return base64(text.substr(comma+1),model,what);
        }
        std::string decoded(text);
        decoded.resize(cgltf_decode_uri(decoded.data()));
        return files.read(files.dependency(model,decoded,0));
      }
      void load_buffers() {
        for(size_t i=0;i<data.buffers_count;++i) {
          auto &buffer=data.buffers[i];
          const auto what="buffer "+std::to_string(i);
          if(!buffer.uri) {
            if(!data.bin || data.bin_size<buffer.size) fail(model,0,"GLB binary chunk is missing or shorter than "+what+".");
            buffer.data=const_cast<void *>(data.bin);
          } else {
            owned.push_back(uri_bytes(buffer.uri,what));
            if(owned.back()->size()<buffer.size) fail(model,0,"glTF "+what+" is shorter than its declared byteLength.");
            buffer.data=const_cast<char *>(owned.back()->data());
          }
          // The bytes belong to this reader or to cgltf's own GLB chunk; cgltf_free must not release them.
          buffer.data_free_method=cgltf_data_free_method_none;
        }
        for(size_t i=0;i<data.buffer_views_count;++i)
          if(data.buffer_views[i].has_meshopt_compression)
            fail(model,0,"Compressed glTF (EXT_meshopt_compression) is unsupported; export without mesh compression.");
      }
      int texture(const cgltf_texture *texture,const std::string &material) {
        const cgltf_image *image=texture?texture->image:nullptr;
        if(!image) {
          mesh.diagnostics.push_back({model,0,"Material '"+material+"' uses a texture without a PNG/JPEG image; it imports untextured."});
          return -1;
        }
        if(const auto found=textures.find(image);found!=textures.end()) return found->second;
        std::string mime=image->mime_type?image->mime_type:"";
        std::shared_ptr<const std::string> bytes;
        std::string origin;
        if(image->buffer_view) {
          const auto *view=cgltf_buffer_view_data(image->buffer_view);
          if(!view) fail(model,0,"Embedded image for material '"+material+"' has no data.");
          bytes=std::make_shared<const std::string>(reinterpret_cast<const char *>(view),image->buffer_view->size);
          origin=model.u8string()+" (embedded image "+std::to_string(cgltf_image_index(&data,image))+")";
        } else if(image->uri) {
          const std::string_view uri=image->uri;
          if(uri.compare(0,5,"data:")==0) {
            mime=std::string(uri.substr(5,uri.find_first_of(";,")-5));
            origin=model.u8string()+" (data URI image "+std::to_string(cgltf_image_index(&data,image))+")";
          } else {
            std::string decoded(uri);
            decoded.resize(cgltf_decode_uri(decoded.data()));
            const auto extension=lower_extension(fs::u8path(decoded));
            mime=extension==".png"?"image/png":extension==".jpg" || extension==".jpeg"?"image/jpeg":extension;
            origin=decoded;
          }
          bytes=uri_bytes(image->uri,"image '"+origin+"'");
        }
        int index=-1;
        if(bytes && (mime=="image/png" || mime=="image/jpeg")) {
          index=int(mesh.textures.size());
          mesh.textures.push_back({bytes,mime=="image/png"?".png":".jpg",origin});
        } else {
          mesh.diagnostics.push_back({model,0,"Material '"+material+"' texture is not PNG or JPEG; it imports untextured."});
        }
        textures.emplace(image,index);
        return index;
      }
      void add_material(const cgltf_material &source) {
        const std::string name=source.name?source.name:"material "+std::to_string(mesh.materials.size());
        SourceMaterial material;
        material.file=model;
        int texcoord=0;
        if(source.has_pbr_metallic_roughness) {
          const auto &pbr=source.pbr_metallic_roughness;
          for(size_t i=0;i<3;++i) material.color[i]=srgb_byte(pbr.base_color_factor[i]);
          if(pbr.base_color_texture.texture) {
            material.texture=texture(pbr.base_color_texture.texture,name);
            texcoord=pbr.base_color_texture.texcoord;
            if(pbr.base_color_texture.has_transform)
              mesh.diagnostics.push_back({model,0,"Material '"+name+"' texture transform is ignored."});
          }
        }
        if(source.alpha_mode!=cgltf_alpha_mode_opaque)
          mesh.diagnostics.push_back({model,0,"Material '"+name+"' transparency is ignored; imported materials are opaque."});
        texcoords.push_back(texcoord);
        mesh.materials.push_back(material);
      }
      uint32_t slot(const cgltf_material *material) {
        if(const auto found=slots.find(material);found!=slots.end()) return found->second;
        const auto index=material?int(cgltf_material_index(&data,material)):-1;
        std::string name=material && material->name?material->name:material?"material "+std::to_string(index):"default";
        slots.emplace(material,uint32_t(mesh.slots.size()));
        mesh.slots.push_back({std::move(name),index});
        return uint32_t(mesh.slots.size()-1);
      }
      std::vector<float> floats(const cgltf_accessor &accessor,cgltf_type type,const char *what) {
        if(accessor.type!=type) fail(model,0,std::string("glTF ")+what+" accessor has an unexpected type.");
        std::vector<float> values(accessor.count*cgltf_num_components(type));
        if(cgltf_accessor_unpack_floats(&accessor,values.data(),values.size())!=values.size())
          fail(model,0,std::string("Cannot read glTF ")+what+" data.");
        return values;
      }
      void add_node(const cgltf_node &node) {
        if(node.mesh) {
          float matrix[16];
          cgltf_node_transform_world(&node,matrix);
          for(size_t i=0;i<node.mesh->primitives_count;++i) add_primitive(node.mesh->primitives[i],matrix);
        }
        for(size_t i=0;i<node.children_count;++i) add_node(*node.children[i]);
      }
      void add_primitive(const cgltf_primitive &primitive,const float m[16]) {
        if(primitive.targets_count) morphs=true;
        if(primitive.type!=cgltf_primitive_type_triangles && primitive.type!=cgltf_primitive_type_triangle_strip &&
           primitive.type!=cgltf_primitive_type_triangle_fan) { non_triangles=true; return; }
        if(primitive.has_draco_mesh_compression)
          fail(model,0,"Compressed glTF (KHR_draco_mesh_compression) is unsupported; export without mesh compression.");
        const int texcoord=primitive.material?texcoords[cgltf_material_index(&data,primitive.material)]:0;
        const cgltf_accessor *position=nullptr,*normal=nullptr,*uv=nullptr,*color=nullptr;
        for(size_t i=0;i<primitive.attributes_count;++i) {
          const auto &attribute=primitive.attributes[i];
          if(attribute.type==cgltf_attribute_type_position) position=attribute.data;
          else if(attribute.type==cgltf_attribute_type_normal) normal=attribute.data;
          else if(attribute.type==cgltf_attribute_type_texcoord && attribute.index==texcoord) uv=attribute.data;
          else if(attribute.type==cgltf_attribute_type_color && attribute.index==0) color=attribute.data;
        }
        if(!position) fail(model,0,"glTF triangle primitive has no POSITION attribute.");
        const size_t count=position->count;
        const auto positions=floats(*position,cgltf_type_vec3,"POSITION");
        const auto normals=normal?floats(*normal,cgltf_type_vec3,"NORMAL"):std::vector<float>{};
        const auto uvs=uv?floats(*uv,cgltf_type_vec2,"TEXCOORD"):std::vector<float>{};
        const size_t channels=color?cgltf_num_components(color->type):0;
        if(color && channels!=3 && channels!=4) fail(model,0,"glTF COLOR_0 must be VEC3 or VEC4.");
        const auto colors=color?floats(*color,color->type,"COLOR_0"):std::vector<float>{};
        if((normal && normal->count!=count) || (uv && uv->count!=count) || (color && color->count!=count))
          fail(model,0,"glTF primitive attributes have different vertex counts.");

        // Normals use the inverse-transpose; the cofactor matrix is that times the
        // determinant, so its sign is restored and the writer normalises the length.
        const double det=m[0]*(m[5]*m[10]-m[9]*m[6])-m[4]*(m[1]*m[10]-m[9]*m[2])+m[8]*(m[1]*m[6]-m[5]*m[2]);
        const double sign=det<0?-1:1;
        const double cofactor[9]={
          sign*(m[5]*m[10]-m[9]*m[6]),sign*(m[9]*m[2]-m[1]*m[10]),sign*(m[1]*m[6]-m[5]*m[2]),
          sign*(m[8]*m[6]-m[4]*m[10]),sign*(m[0]*m[10]-m[8]*m[2]),sign*(m[4]*m[2]-m[0]*m[6]),
          sign*(m[4]*m[9]-m[8]*m[5]),sign*(m[8]*m[1]-m[0]*m[9]),sign*(m[0]*m[5]-m[4]*m[1])};
        // The first coloured primitive pads earlier vertices white; later uncoloured ones stay white.
        if(color && mesh.colors.empty()) mesh.colors.resize(mesh.positions.size(),Rgb{{255,255,255}});
        const auto base=uint32_t(mesh.positions.size());
        for(size_t i=0;i<count;++i) {
          const double x=positions[i*3],y=positions[i*3+1],z=positions[i*3+2];
          mesh.positions.push_back({m[0]*x+m[4]*y+m[8]*z+m[12],m[1]*x+m[5]*y+m[9]*z+m[13],m[2]*x+m[6]*y+m[10]*z+m[14]});
          Vec n{};
          if(normal) {
            const double nx=normals[i*3],ny=normals[i*3+1],nz=normals[i*3+2];
            n={cofactor[0]*nx+cofactor[1]*ny+cofactor[2]*nz,cofactor[3]*nx+cofactor[4]*ny+cofactor[5]*nz,cofactor[6]*nx+cofactor[7]*ny+cofactor[8]*nz};
          }
          mesh.normals.push_back(n);
          mesh.uvs.push_back(uv?Vec{uvs[i*2],uvs[i*2+1],0}:Vec{});
          if(color) mesh.colors.push_back(Rgb{{uint8_t(srgb_byte(colors[i*channels])),uint8_t(srgb_byte(colors[i*channels+1])),
                                               uint8_t(srgb_byte(colors[i*channels+2]))}});
          else if(!mesh.colors.empty()) mesh.colors.push_back(Rgb{{255,255,255}});
        }
        std::vector<uint32_t> indices;
        if(primitive.indices) {
          if(primitive.indices->is_sparse) fail(model,0,"Sparse glTF index accessors are unsupported.");
          indices.resize(primitive.indices->count);
          for(size_t i=0;i<indices.size();++i) {
            const auto index=cgltf_accessor_read_index(primitive.indices,i);
            if(index>=count) fail(model,0,"glTF index "+std::to_string(index)+" is outside its primitive's vertices.");
            indices[i]=uint32_t(index);
          }
        } else {
          indices.resize(count);
          for(size_t i=0;i<count;++i) indices[i]=uint32_t(i);
        }
        const auto target=slot(primitive.material);
        const auto add=[&](size_t a,size_t b,size_t c) {
          SourceTriangle triangle;
          // A mirroring transform turns counter-clockwise faces clockwise.
          triangle.corners=det<0?std::array<uint32_t,3>{{base+indices[a],base+indices[c],base+indices[b]}}
                                :std::array<uint32_t,3>{{base+indices[a],base+indices[b],base+indices[c]}};
          triangle.slot=target;
          mesh.triangles.push_back(triangle);
        };
        if(primitive.type==cgltf_primitive_type_triangles) {
          for(size_t i=0;i+2<indices.size();i+=3) add(i,i+1,i+2);
        } else if(primitive.type==cgltf_primitive_type_triangle_strip) {
          // Odd strip triangles swap their first two corners to keep one winding.
          for(size_t i=0;i+2<indices.size();++i) {
            if(i%2) add(i+1,i,i+2);
            else add(i,i+1,i+2);
          }
        } else {
          for(size_t i=1;i+1<indices.size();++i) add(0,i,i+1);
        }
      }
    };
  }

  SourceMesh read_gltf(SourceFiles &files) {
    const auto &model=files.model();
    const auto &bytes=*files.read(model);
    cgltf_options options{};
    Data data;
    const auto parsed=cgltf_parse(&options,bytes.data(),bytes.size(),&data.value);
    if(parsed!=cgltf_result_success)
      fail(model,0,parsed==cgltf_result_unknown_format?"File is neither glTF JSON nor binary GLB.":
                   parsed==cgltf_result_legacy_gltf?"glTF 1.0 is unsupported; export glTF 2.0.":
                   "Cannot parse glTF; the file is invalid or truncated.");
    return Reader(files,*data.value).read();
  }
}
