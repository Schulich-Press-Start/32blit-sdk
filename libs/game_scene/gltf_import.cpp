#include "source_import.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <set>

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

namespace sdk::model_import {
  namespace {
    struct Data {
      cgltf_data *value=nullptr;
      ~Data() { if(value) cgltf_free(value); }
    };

    // glTF stores matrices column-major with a fourth row; the runtime's Affine3D is
    // row-major 3x4, and cgltf_validate already insists the dropped row is [0,0,0,1].
    Matrix3x4 cg_matrix(const cgltf_float *source) {
      return {source[0],source[4],source[8],source[12],
              source[1],source[5],source[9],source[13],
              source[2],source[6],source[10],source[14]};
    }
    Matrix3x4 matrix_identity() {
      Matrix3x4 out{};
      out[0]=out[5]=out[10]=1;
      return out;
    }
    std::array<double,10> pose_identity() { return {0,0,0,0,0,0,1,1,1,1}; }

    // glTF node transforms are translate-then-rotate-then-scale, exactly the order the
    // runtime's affine3d() builds, so a rest or animated pose agrees with it directly.
    Matrix3x4 trs_matrix(const std::array<double,3> &translation,const std::array<double,4> &rotation,
                         const std::array<double,3> &scale) {
      const double x=rotation[0],y=rotation[1],z=rotation[2],w=rotation[3];
      const double norm=x*x+y*y+z*z+w*w;
      if(!(norm>0)) return matrix_identity();
      const double inverse=1/std::sqrt(norm),qx=x*inverse,qy=y*inverse,qz=z*inverse,qw=w*inverse;
      return {(1-2*(qy*qy+qz*qz))*scale[0],2*(qx*qy-qz*qw)*scale[1],2*(qx*qz+qy*qw)*scale[2],translation[0],
              2*(qx*qy+qz*qw)*scale[0],(1-2*(qx*qx+qz*qz))*scale[1],2*(qy*qz-qx*qw)*scale[2],translation[1],
              2*(qx*qz-qy*qw)*scale[0],2*(qy*qz+qx*qw)*scale[1],(1-2*(qx*qx+qy*qy))*scale[2],translation[2]};
    }
    void node_local(const cgltf_node &node,Matrix3x4 &out) {
      if(node.has_matrix) { out=cg_matrix(node.matrix); return; }
      const std::array<double,3> translation{node.has_translation?double(node.translation[0]):0.0,
                                             node.has_translation?double(node.translation[1]):0.0,
                                             node.has_translation?double(node.translation[2]):0.0};
      const std::array<double,4> rotation{node.has_rotation?double(node.rotation[0]):0.0,
                                          node.has_rotation?double(node.rotation[1]):0.0,
                                          node.has_rotation?double(node.rotation[2]):0.0,
                                          node.has_rotation?double(node.rotation[3]):1.0};
      const std::array<double,3> scale{node.has_scale?double(node.scale[0]):1.0,
                                       node.has_scale?double(node.scale[1]):1.0,
                                       node.has_scale?double(node.scale[2]):1.0};
      out=trs_matrix(translation,rotation,scale);
    }
    void node_world(const cgltf_node &node,Matrix3x4 &out) {
      node_local(node,out);
      for(const cgltf_node *parent=node.parent;parent;parent=parent->parent) {
        Matrix3x4 above{};
        node_local(*parent,above);
        out=matrix_multiply(above,out);
      }
    }
    bool node_local_trs(const cgltf_node &node,std::array<double,3> &translation,std::array<double,4> &rotation,
                        std::array<double,3> &scale) {
      if(node.has_matrix) {
        std::array<double,10> pose{};
        if(!matrix_pose(cg_matrix(node.matrix),pose)) return false;
        translation={pose[0],pose[1],pose[2]};
        rotation={pose[3],pose[4],pose[5],pose[6]};
        scale={pose[7],pose[8],pose[9]};
        return true;
      }
      translation={node.has_translation?double(node.translation[0]):0.0,
                   node.has_translation?double(node.translation[1]):0.0,
                   node.has_translation?double(node.translation[2]):0.0};
      rotation={node.has_rotation?double(node.rotation[0]):0.0,node.has_rotation?double(node.rotation[1]):0.0,
                node.has_rotation?double(node.rotation[2]):0.0,node.has_rotation?double(node.rotation[3]):1.0};
      scale={node.has_scale?double(node.scale[0]):1.0,node.has_scale?double(node.scale[1]):1.0,
             node.has_scale?double(node.scale[2]):1.0};
      return true;
    }
    // Quaternion shortest-arc blend, matching the runtime's slerp so sampling an intermediate
    // time across channels turns the same way the player does.
    void slerp(const std::array<double,4> &a,const std::array<double,4> &b,double factor,std::array<double,4> &out) {
      double dot=a[0]*b[0]+a[1]*b[1]+a[2]*b[2]+a[3]*b[3];
      std::array<double,4> right=b;
      if(dot<0) { for(double &component:right) component=-component; dot=-dot; }
      double scale_from=1-factor,scale_to=factor;
      if(dot<0.9999) {
        const double theta=std::acos(std::clamp(dot,-1.0,1.0)),sine=std::sin(theta);
        if(sine>1e-9) { scale_from=std::sin((1-factor)*theta)/sine; scale_to=std::sin(factor*theta)/sine; }
      }
      for(size_t component=0;component<4;++component) out[component]=scale_from*a[component]+scale_to*right[component];
      const double norm=std::sqrt(out[0]*out[0]+out[1]*out[1]+out[2]*out[2]+out[3]*out[3]);
      if(norm>0) for(double &component:out) component/=norm;
    }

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

    struct ChannelData {
      cgltf_animation_path_type path=cgltf_animation_path_type_invalid;
      cgltf_interpolation_type interpolation=cgltf_interpolation_type_linear;
      std::vector<float> times;
      std::vector<float> values;
      size_t components=0;
    };

    void sample_channel(const ChannelData &channel,double time,double *out) {
      const size_t count=channel.times.size();
      const size_t stride=channel.interpolation==cgltf_interpolation_type_cubic_spline?channel.components*3:channel.components;
      const size_t value_offset=channel.interpolation==cgltf_interpolation_type_cubic_spline?channel.components:0;
      const auto copy_key=[&](size_t key) {
        const float *src=channel.values.data()+key*stride+value_offset;
        for(size_t i=0;i<channel.components;++i) out[i]=src[i];
      };
      if(count==1 || time<=double(channel.times.front())) { copy_key(0); return; }
      if(time>=double(channel.times.back())) { copy_key(count-1); return; }
      size_t index=0;
      while(index+1<count && double(channel.times[index+1])<time) ++index;
      if(channel.interpolation==cgltf_interpolation_type_step || index+1>=count) { copy_key(index); return; }
      const double t0=channel.times[index],t1=channel.times[index+1];
      if(!(t1>t0)) { copy_key(index); return; }
      const double factor=std::clamp((time-t0)/(t1-t0),0.0,1.0);
      const float *a=channel.values.data()+index*stride+value_offset;
      const float *b=channel.values.data()+(index+1)*stride+value_offset;
      if(channel.path==cgltf_animation_path_type_rotation) {
        std::array<double,4> qa{a[0],a[1],a[2],a[3]},qb{b[0],b[1],b[2],b[3]},blended{};
        slerp(qa,qb,factor,blended);
        for(size_t i=0;i<4;++i) out[i]=blended[i];
      } else {
        for(size_t i=0;i<channel.components;++i) out[i]=a[i]+(b[i]-a[i])*factor;
      }
    }

    class Reader {
    public:
      Reader(SourceFiles &files,cgltf_data &data,const ModelImportTransform &transform)
        :files(files),model(files.model()),data(data),placed(placement(transform,model)) {}

      SourceMesh read() {
        load_buffers();
        if(cgltf_validate(&data)!=cgltf_result_success)
          fail(model,0,"glTF accessors, buffer views or buffers are inconsistent; re-export the model.");
        for(size_t i=0;i<data.extensions_required_count;++i) {
          const std::string_view name=data.extensions_required[i];
          if(name=="KHR_draco_mesh_compression" || name=="EXT_meshopt_compression")
            fail(model,0,"Compressed glTF ("+std::string(name)+") is unsupported; export without mesh compression.");
        }
        build_rig();
        for(size_t i=0;i<data.materials_count;++i) add_material(data.materials[i]);
        const cgltf_scene *scene=data.scene?data.scene:data.scenes_count?&data.scenes[0]:nullptr;
        if(scene) for(size_t i=0;i<scene->nodes_count;++i) add_node(*scene->nodes[i]);
        else for(size_t i=0;i<data.nodes_count;++i) if(!data.nodes[i].parent) add_node(data.nodes[i]);
        if(rig) add_clips();
        if(morphs) mesh.diagnostics.push_back({model,0,"Morph targets are skipped; meshes import in their base shape."});
        if(non_triangles) mesh.diagnostics.push_back({model,0,"Point and line primitives are skipped; only triangle geometry is imported."});
        if(mesh.triangles.empty()) fail(model,0,"glTF scene contains no triangle geometry.");
        return std::move(mesh);
      }

    private:
      SourceFiles &files;
      const fs::path &model;
      cgltf_data &data;
      const Placement placed;
      SourceMesh mesh;
      // The one skin this import drives; null when the model imports as static geometry.
      const cgltf_skin *rig=nullptr;
      // glTF joint node to bone slot; every joint is a bone, so skin rows resolve directly.
      std::map<const cgltf_node *,int> joints;
      // Bone slot to its glTF joint node (excludes any synthetic rigid bone).
      std::vector<const cgltf_node *> bone_nodes;
      // Slot of the always-identity bone rigid vertices follow, created on first use.
      int rigid_slot=-1;
      // Keeps decoded buffer bytes alive.
      std::vector<std::shared_ptr<const std::string>> owned;
      // TEXCOORD set per material.
      std::vector<int> texcoords;
      std::map<const cgltf_image *,int> textures;
      std::map<const cgltf_material *,uint32_t> slots;
      bool morphs=false,non_triangles=false;

      static std::string node_name(const cgltf_node &node) {
        return node.name && *node.name?std::string(node.name):"(unnamed node)";
      }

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
        if(source.alpha_mode==cgltf_alpha_mode_blend)
          mesh.diagnostics.push_back({model,0,"Material '"+name+"' uses blending; mesh textures use PNG alpha cutout instead."});
        if(source.alpha_mode==cgltf_alpha_mode_mask && source.alpha_cutoff!=0.5f)
          mesh.diagnostics.push_back({model,0,"Material '"+name+"' uses a custom alpha cutoff; mesh textures use 0.5."});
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
        if(accessor.is_sparse) fail(model,0,std::string("Sparse glTF ")+what+" accessors are unsupported.");
        if(accessor.type!=type) fail(model,0,std::string("glTF ")+what+" accessor has an unexpected type.");
        std::vector<float> values(accessor.count*cgltf_num_components(type));
        if(cgltf_accessor_unpack_floats(&accessor,values.data(),values.size())!=values.size())
          fail(model,0,std::string("Cannot read glTF ")+what+" data.");
        return values;
      }

      // Build the one skeleton this import drives. One .mesh.json holds one skin stream and one
      // .skel.json beside it, so multiple skins in one file are refused; unsupported rig shapes
      // (>32 joints, shear or negative-scale joint chains) report and fall back to static import.
      void build_rig() {
        const cgltf_skin *candidate=nullptr;
        std::set<const cgltf_skin *> referenced;
        for(size_t i=0;i<data.nodes_count;++i) {
          if(data.nodes[i].mesh && data.nodes[i].skin) {
            referenced.insert(data.nodes[i].skin);
            if(!candidate) candidate=data.nodes[i].skin;
          }
        }
        if(!candidate) {
          if(data.skins_count) mesh.diagnostics.push_back({model,0,"No mesh references a skin; the model imports as static geometry."});
          if(data.animations_count) mesh.diagnostics.push_back({model,0,"Animations are skipped; the model imports in its rest pose."});
          return;
        }
        if(referenced.size()>1)
          fail(model,0,"More than one skin drives this model; export one skinned mesh per file, since one .mesh.json holds one skeleton.");
        if(candidate->joints_count==0)
          fail(model,0,"A skinned mesh names a skin with no joints; re-export the rig.");

        std::set<const cgltf_node *> joint_set;
        for(size_t j=0;j<candidate->joints_count;++j) {
          if(!candidate->joints[j]) fail(model,0,"glTF skin contains a null joint reference.");
          joint_set.insert(candidate->joints[j]);
        }
        if(joint_set.size()>rig_max_bones) {
          mesh.diagnostics.push_back({model,0,"glTF skin has "+std::to_string(joint_set.size())+
            " joints (at most "+std::to_string(rig_max_bones)+" supported); the model imports as static geometry."});
          if(data.animations_count) mesh.diagnostics.push_back({model,0,"Animations are skipped; the model imports in its rest pose."});
          return;
        }

        std::vector<float> binds;
        if(candidate->inverse_bind_matrices) {
          binds=floats(*candidate->inverse_bind_matrices,cgltf_type_mat4,"inverseBindMatrices");
          if(binds.size()<candidate->joints_count*16)
            fail(model,0,"glTF inverseBindMatrices has fewer matrices than joints.");
        }

        // Order bones parent-first so the runtime builds the palette in one forward pass.
        std::vector<SourceBone> temp_bones;
        std::vector<const cgltf_node *> temp_nodes;
        std::map<const cgltf_node *,int> temp_joints;
        std::function<int(const cgltf_node *)> ensure_bone=[&](const cgltf_node *node) -> int {
          if(const auto found=temp_joints.find(node);found!=temp_joints.end()) return found->second;
          int parent=-1;
          for(const cgltf_node *above=node->parent;above;above=above->parent)
            if(joint_set.count(above)) { parent=ensure_bone(above); break; }
          SourceBone bone;
          bone.name=node->name && *node->name?std::string(node->name):"bone_"+std::to_string(temp_bones.size());
          bone.parent=parent;
          bone.rest=pose_identity();
          bone.bind=matrix_identity();
          const int slot=int(temp_bones.size());
          temp_bones.push_back(std::move(bone));
          temp_nodes.push_back(node);
          temp_joints.emplace(node,slot);
          return slot;
        };
        for(size_t j=0;j<candidate->joints_count;++j) ensure_bone(candidate->joints[j]);

        // Compute rest poses relative to parent bone, conjugated by the import placement A:
        // palette[b] = (A * G_b * A^-1) * (A * IBM_b * A^-1) = A * (G_b * IBM_b) * A^-1.
        std::vector<Matrix3x4> rest_worlds(temp_bones.size());
        for(size_t b=0;b<temp_bones.size();++b) node_world(*temp_nodes[b],rest_worlds[b]);
        for(size_t b=0;b<temp_bones.size();++b) {
          Matrix3x4 local=rest_worlds[b];
          if(temp_bones[b].parent>=0) {
            Matrix3x4 parent_inv{};
            if(!matrix_inverse(rest_worlds[size_t(temp_bones[b].parent)],parent_inv)) {
              mesh.diagnostics.push_back({model,0,"glTF joint '"+node_name(*temp_nodes[b])+
                "' sits under a flat ancestor transform; the model imports as static geometry."});
              if(data.animations_count) mesh.diagnostics.push_back({model,0,"Animations are skipped; the model imports in its rest pose."});
              return;
            }
            local=matrix_multiply(parent_inv,rest_worlds[b]);
          }
          if(!matrix_pose(place_matrix(local,placed),temp_bones[b].rest)) {
            mesh.diagnostics.push_back({model,0,"glTF joint '"+node_name(*temp_nodes[b])+
              "' sits under a non-TRS transform (shear, zero scale or negative scale); the model imports as static geometry."});
            if(data.animations_count) mesh.diagnostics.push_back({model,0,"Animations are skipped; the model imports in its rest pose."});
            return;
          }
        }

        // Fill inverse bind matrices (glTF 2.0 §5.28.1: identity when absent).
        for(size_t j=0;j<candidate->joints_count;++j) {
          const int slot=temp_joints.at(candidate->joints[j]);
          if(!binds.empty()) {
            const Matrix3x4 source=cg_matrix(binds.data()+j*16);
            Matrix3x4 check{};
            if(!matrix_inverse(source,check))
              fail(model,0,"glTF inverseBindMatrices for joint '"+node_name(*candidate->joints[j])+"' is flat; re-export the rig.");
            temp_bones[size_t(slot)].bind=place_matrix(source,placed);
          } else {
            temp_bones[size_t(slot)].bind=matrix_identity();
          }
        }

        rig=candidate;
        mesh.bones=std::move(temp_bones);
        bone_nodes=std::move(temp_nodes);
        joints=std::move(temp_joints);
      }

      // Synthetic always-identity bone for rigid/unskinned geometry inside a skinned model.
      int rigid_bone_slot() {
        if(rigid_slot>=0) return rigid_slot;
        if(mesh.bones.size()>=rig_max_bones)
          fail(model,0,"glTF skin already uses all "+std::to_string(rig_max_bones)+
                       " bones and also has unskinned geometry needing a static bone; reduce the rig to at most "+
                       std::to_string(rig_max_bones-1)+" joints or weight every vertex.");
        SourceBone bone;
        bone.name="static";
        bone.parent=-1;
        bone.rest=pose_identity();
        bone.bind=matrix_identity();
        rigid_slot=int(mesh.bones.size());
        mesh.bones.push_back(std::move(bone));
        return rigid_slot;
      }
      std::array<uint8_t,4> rigid_row() {
        const auto slot=uint8_t(rigid_bone_slot());
        return {slot,255,slot,0};
      }
      // Reduce glTF's up to four influences to the runtime's two heaviest, summing to 255.
      std::array<uint8_t,4> skin_row(size_t vertex,const std::vector<float> &joint_ids,const std::vector<float> &weights) {
        const size_t base=vertex*4;
        std::array<std::pair<double,int>,4> influences{};
        size_t count=0;
        for(size_t k=0;k<4;++k) {
          const double weight=weights[base+k];
          const double raw_index=joint_ids[base+k];
          if(!std::isfinite(weight) || weight<0)
            fail(model,0,"glTF WEIGHTS_0 contains a negative or non-finite weight.");
          if(!(weight>0)) continue;
          if(!std::isfinite(raw_index) || raw_index!=std::floor(raw_index) || raw_index<0 || size_t(raw_index)>=rig->joints_count)
            fail(model,0,"glTF JOINTS_0 index "+std::to_string(raw_index)+" is outside the skin's "+
                         std::to_string(rig->joints_count)+" joints.");
          const int bone=joints.at(rig->joints[size_t(raw_index)]);
          // Merge duplicate joint references on the same vertex so both slots are distinct.
          bool merged=false;
          for(size_t existing=0;existing<count;++existing) {
            if(influences[existing].second==bone) { influences[existing].first+=weight; merged=true; break; }
          }
          if(!merged) influences[count++]={weight,bone};
        }
        if(count==0) return rigid_row();
        std::sort(influences.begin(),influences.begin()+ptrdiff_t(count),
                  [](const auto &a,const auto &b) { return a.first>b.first; });
        if(count==1 || !(influences[1].first>0)) {
          const auto slot=uint8_t(influences[0].second);
          return {slot,255,slot,0};
        }
        const double total=influences[0].first+influences[1].first;
        long heaviest=std::lround(255.0*influences[0].first/total);
        if(heaviest<=0) {
          const auto slot=uint8_t(influences[1].second);
          return {slot,255,slot,0};
        }
        if(heaviest>=255) {
          const auto slot=uint8_t(influences[0].second);
          return {slot,255,slot,0};
        }
        return {uint8_t(influences[0].second),uint8_t(heaviest),uint8_t(influences[1].second),uint8_t(255-heaviest)};
      }

      // Per the glTF 2.0 skinning-joint-hierarchy spec: "Only the joint transforms are applied to
      // the skinned mesh; the transform of the skinned mesh node MUST be ignored."
      void add_node(const cgltf_node &node) {
        if(node.mesh) {
          static const float identity[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
          const bool skinned=rig && node.skin==rig;
          float matrix[16];
          if(skinned) std::memcpy(matrix,identity,sizeof(matrix));
          else cgltf_node_transform_world(&node,matrix);
          for(size_t i=0;i<node.mesh->primitives_count;++i) add_primitive(node.mesh->primitives[i],matrix,skinned);
        }
        for(size_t i=0;i<node.children_count;++i) add_node(*node.children[i]);
      }
      void add_primitive(const cgltf_primitive &primitive,const float m[16],bool skinned) {
        if(primitive.targets_count) morphs=true;
        if(primitive.type!=cgltf_primitive_type_triangles && primitive.type!=cgltf_primitive_type_triangle_strip &&
           primitive.type!=cgltf_primitive_type_triangle_fan) { non_triangles=true; return; }
        if(primitive.has_draco_mesh_compression)
          fail(model,0,"Compressed glTF (KHR_draco_mesh_compression) is unsupported; export without mesh compression.");
        const int texcoord=primitive.material?texcoords[cgltf_material_index(&data,primitive.material)]:0;
        const cgltf_accessor *position=nullptr,*normal=nullptr,*uv=nullptr,*color=nullptr,*joints_acc=nullptr,*weights_acc=nullptr;
        for(size_t i=0;i<primitive.attributes_count;++i) {
          const auto &attribute=primitive.attributes[i];
          if(attribute.type==cgltf_attribute_type_position) position=attribute.data;
          else if(attribute.type==cgltf_attribute_type_normal) normal=attribute.data;
          else if(attribute.type==cgltf_attribute_type_texcoord && attribute.index==texcoord) uv=attribute.data;
          else if(attribute.type==cgltf_attribute_type_color && attribute.index==0) color=attribute.data;
          else if(skinned && attribute.type==cgltf_attribute_type_joints && attribute.index==0) joints_acc=attribute.data;
          else if(skinned && attribute.type==cgltf_attribute_type_weights && attribute.index==0) weights_acc=attribute.data;
        }
        if(!position) fail(model,0,"glTF triangle primitive has no POSITION attribute.");
        const size_t count=position->count;
        const auto positions=floats(*position,cgltf_type_vec3,"POSITION");
        const auto normals=normal?floats(*normal,cgltf_type_vec3,"NORMAL"):std::vector<float>{};
        const auto uvs=uv?floats(*uv,cgltf_type_vec2,"TEXCOORD"):std::vector<float>{};
        const size_t channels=color?cgltf_num_components(color->type):0;
        if(color && channels!=3 && channels!=4) fail(model,0,"glTF COLOR_0 must be VEC3 or VEC4.");
        const auto colors=color?floats(*color,color->type,"COLOR_0"):std::vector<float>{};
        if(skinned && ((joints_acc!=nullptr)!=(weights_acc!=nullptr)))
          fail(model,0,"glTF skinned primitive must provide both JOINTS_0 and WEIGHTS_0.");
        if(joints_acc && joints_acc->normalized)
          fail(model,0,"glTF JOINTS_0 accessor must not be normalized.");
        const auto joint_ids=joints_acc?floats(*joints_acc,cgltf_type_vec4,"JOINTS_0"):std::vector<float>{};
        const auto weights=weights_acc?floats(*weights_acc,cgltf_type_vec4,"WEIGHTS_0"):std::vector<float>{};
        if((normal && normal->count!=count) || (uv && uv->count!=count) || (color && color->count!=count) ||
           (joints_acc && joints_acc->count!=count) || (weights_acc && weights_acc->count!=count))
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
          if(rig) {
            if(skinned && !joint_ids.empty()) mesh.skin.push_back(skin_row(i,joint_ids,weights));
            else mesh.skin.push_back(rigid_row());
          }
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

      void add_clips() {
        if(data.animations_count==0) return;
        // Precompute the set of nodes contributing to each bone so intermediate non-joint
        // nodes animated between two joints fold cleanly onto the child bone's track.
        std::vector<std::vector<const cgltf_node *>> bone_chains(bone_nodes.size());
        std::set<const cgltf_node *> skeleton_nodes;
        for(size_t b=0;b<bone_nodes.size();++b) {
          const cgltf_node *stop=mesh.bones[b].parent>=0?bone_nodes[size_t(mesh.bones[b].parent)]:nullptr;
          for(const cgltf_node *walk=bone_nodes[b];walk && walk!=stop;walk=walk->parent) {
            bone_chains[b].push_back(walk);
            skeleton_nodes.insert(walk);
          }
        }

        std::set<std::string> used_names;
        bool step_noted=false,cubic_noted=false,morph_anim_noted=false,unmapped_noted=false,clip_cap_noted=false,name_clamped=false;

        for(size_t a=0;a<data.animations_count;++a) {
          if(mesh.clips.size()>=rig_max_clips) {
            if(!clip_cap_noted) {
              mesh.diagnostics.push_back({model,0,"glTF has more than "+std::to_string(rig_max_clips)+
                " animations; only the first "+std::to_string(rig_max_clips)+" clips are imported."});
              clip_cap_noted=true;
            }
            break;
          }
          const cgltf_animation &animation=data.animations[a];
          std::string base_name=animation.name && *animation.name?std::string(animation.name):"clip_"+std::to_string(a);
          // An Animator3D names a clip in 63 bytes, so a longer source name is shortened at a
          // UTF-8 boundary rather than writing a file the runtime could never select.
          if(base_name.size()>63) {
            size_t cut=63;
            while(cut>0 && (uint8_t(base_name[cut])&0xc0)==0x80) --cut;
            base_name.resize(cut);
            name_clamped=true;
          }
          std::string name=base_name;
          for(size_t suffix=2;used_names.count(name);++suffix) {
            const std::string tail="_"+std::to_string(suffix);
            std::string stem=base_name;
            if(stem.size()+tail.size()>63) {
              size_t cut=63-tail.size();
              while(cut>0 && (uint8_t(stem[cut])&0xc0)==0x80) --cut;
              stem.resize(cut);
            }
            name=stem+tail;
          }

          std::map<const cgltf_node *,std::vector<ChannelData>> by_node;
          for(size_t c=0;c<animation.channels_count;++c) {
            const cgltf_animation_channel &channel=animation.channels[c];
            if(!channel.target_node || !channel.sampler || !channel.sampler->input || !channel.sampler->output) continue;
            if(channel.target_path==cgltf_animation_path_type_weights) { morph_anim_noted=true; continue; }
            if(channel.target_path!=cgltf_animation_path_type_translation &&
               channel.target_path!=cgltf_animation_path_type_rotation &&
               channel.target_path!=cgltf_animation_path_type_scale) continue;
            if(!skeleton_nodes.count(channel.target_node)) { unmapped_noted=true; continue; }

            const cgltf_type value_type=channel.target_path==cgltf_animation_path_type_rotation?cgltf_type_vec4:cgltf_type_vec3;
            ChannelData parsed;
            parsed.path=channel.target_path;
            parsed.interpolation=channel.sampler->interpolation;
            parsed.components=cgltf_num_components(value_type);
            parsed.times=floats(*channel.sampler->input,cgltf_type_scalar,"animation input");
            parsed.values=floats(*channel.sampler->output,value_type,"animation output");
            if(parsed.times.empty()) continue;
            const size_t multiplier=parsed.interpolation==cgltf_interpolation_type_cubic_spline?3:1;
            if(parsed.values.size()<parsed.times.size()*parsed.components*multiplier)
              fail(model,0,"glTF animation '"+name+"' output accessor has fewer entries than its input timestamps.");
            if(parsed.interpolation==cgltf_interpolation_type_step) step_noted=true;
            if(parsed.interpolation==cgltf_interpolation_type_cubic_spline) cubic_noted=true;
            by_node[channel.target_node].push_back(std::move(parsed));
          }

          if(by_node.empty()) continue;

          // Keep all tracks in a clip aligned if any channel starts before t = 0.
          double min_time=std::numeric_limits<double>::infinity();
          for(const auto &[node,channels] : by_node) {
            (void)node;
            for(const auto &ch : channels)
              for(const float t : ch.times)
                if(std::isfinite(t) && double(t)<min_time) min_time=double(t);
          }
          if(!std::isfinite(min_time)) continue;
          const double time_offset=min_time<0.0?min_time:0.0;

          const auto animated_local=[&](const cgltf_node &node,double time,Matrix3x4 &out) -> bool {
            const auto found=by_node.find(&node);
            if(found==by_node.end()) { node_local(node,out); return true; }
            std::array<double,3> translation{},scale{};
            std::array<double,4> rotation{};
            if(!node_local_trs(node,translation,rotation,scale)) return false;
            for(const auto &ch : found->second) {
              if(ch.path==cgltf_animation_path_type_translation) sample_channel(ch,time,translation.data());
              else if(ch.path==cgltf_animation_path_type_rotation) sample_channel(ch,time,rotation.data());
              else if(ch.path==cgltf_animation_path_type_scale) sample_channel(ch,time,scale.data());
            }
            out=trs_matrix(translation,rotation,scale);
            return true;
          };
          const auto animated_world=[&](const cgltf_node &node,double time,Matrix3x4 &out) -> bool {
            if(!animated_local(node,time,out)) return false;
            for(const cgltf_node *parent=node.parent;parent;parent=parent->parent) {
              Matrix3x4 above{};
              if(!animated_local(*parent,time,above)) return false;
              out=matrix_multiply(above,out);
            }
            return true;
          };

          SourceClip clip;
          clip.name=name;
          bool track_cap_noted=false;
          for(size_t b=0;b<bone_nodes.size();++b) {
            std::vector<double> raw_times;
            for(const cgltf_node *node : bone_chains[b]) {
              const auto found=by_node.find(node);
              if(found==by_node.end()) continue;
              for(const auto &ch : found->second)
                for(const float t : ch.times)
                  if(std::isfinite(t)) raw_times.push_back(double(t));
            }
            if(raw_times.empty()) continue;
            if(clip.tracks.size()>=rig_max_tracks) {
              if(!track_cap_noted) {
                mesh.diagnostics.push_back({model,0,"Animation '"+name+"' has more than "+std::to_string(rig_max_tracks)+
                  " tracks; extra bone tracks are skipped."});
                track_cap_noted=true;
              }
              break;
            }
            std::sort(raw_times.begin(),raw_times.end());
            // Deduplicate after casting shifted times to float so ProjectAssets' strictly-increasing
            // float check always passes.
            std::vector<std::pair<double,float>> sample_times;
            for(const double t : raw_times) {
              const float shifted=float(t-time_offset);
              if(shifted<0.0f || !std::isfinite(shifted)) continue;
              if(!sample_times.empty() && shifted<=sample_times.back().second) continue;
              sample_times.push_back({t,shifted});
            }
            if(sample_times.empty()) continue;
            if(sample_times.size()>rig_max_keys) {
              mesh.diagnostics.push_back({model,0,"Animation '"+name+"' bone '"+mesh.bones[b].name+"' has "+
                std::to_string(sample_times.size())+" keyframes (at most "+std::to_string(rig_max_keys)+
                " supported); keys beyond the limit are dropped."});
              sample_times.resize(rig_max_keys);
            }

            SourceTrack track;
            track.bone=int(b);
            track.keys.reserve(sample_times.size());
            const cgltf_node *parent_node=mesh.bones[b].parent>=0?bone_nodes[size_t(mesh.bones[b].parent)]:nullptr;
            bool ok=true;
            for(const auto &[source_time,shifted_time] : sample_times) {
              Matrix3x4 world{};
              if(!animated_world(*bone_nodes[b],source_time,world)) { ok=false; break; }
              Matrix3x4 local=world;
              if(parent_node) {
                Matrix3x4 parent_world{},parent_inv{};
                if(!animated_world(*parent_node,source_time,parent_world) || !matrix_inverse(parent_world,parent_inv)) {
                  ok=false;
                  break;
                }
                local=matrix_multiply(parent_inv,world);
              }
              SourceKey key;
              key.time=double(shifted_time);
              if(!matrix_pose(place_matrix(local,placed),key.pose)) { ok=false; break; }
              track.keys.push_back(key);
            }
            if(!ok) {
              mesh.diagnostics.push_back({model,0,"Animation '"+name+"' bone '"+mesh.bones[b].name+
                "' has a non-TRS keyframe (zero/negative scale or shear) and is skipped."});
              continue;
            }
            clip.tracks.push_back(std::move(track));
          }
          if(!clip.tracks.empty()) {
            used_names.insert(clip.name);
            mesh.clips.push_back(std::move(clip));
          }
        }

        if(name_clamped) mesh.diagnostics.push_back({model,0,"Animation names longer than 63 bytes are shortened; an Animator3D names a clip in that space."});
        if(step_noted) mesh.diagnostics.push_back({model,0,"STEP keyframes import with linear blending; poses ease instead of popping."});
        if(cubic_noted) mesh.diagnostics.push_back({model,0,"CUBICSPLINE keyframes import at their values only; tangents are ignored."});
        if(morph_anim_noted) mesh.diagnostics.push_back({model,0,"Morph target animation channels are skipped."});
        if(unmapped_noted) mesh.diagnostics.push_back({model,0,"Animation channels targeting non-skeleton nodes are skipped."});
      }
    };
  }

  SourceMesh read_gltf(SourceFiles &files,const ModelImportTransform &transform) {
    const auto &model=files.model();
    const auto &bytes=*files.read(model);
    cgltf_options options{};
    Data data;
    const auto parsed=cgltf_parse(&options,bytes.data(),bytes.size(),&data.value);
    if(parsed!=cgltf_result_success)
      fail(model,0,parsed==cgltf_result_unknown_format?"File is neither glTF JSON nor binary GLB.":
                   parsed==cgltf_result_legacy_gltf?"glTF 1.0 is unsupported; export glTF 2.0.":
                   "Cannot parse glTF; the file is invalid or truncated.");
    return Reader(files,*data.value,transform).read();
  }
}
