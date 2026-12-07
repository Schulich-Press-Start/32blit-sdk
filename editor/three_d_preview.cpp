#include "three_d_preview.hpp"
#ifndef __EMSCRIPTEN__
#include "scene_preview.hpp"
#include "project.hpp"
#include "preview_image.hpp"
#include "three_d_grid.hpp"
#include "three_d_rotation.hpp"
#include "three_d_transform.hpp"
#include "three_d_game_frame.hpp"
#include "three_d_orientation.hpp"
#include "builtin_defaults.hpp"
#include "../libs/game_scene/scene_3d.hpp"
#include "../libs/game_scene/project_assets.hpp"
#include "../libs/game_scene/scene_3d_assets.hpp"
#include "../libs/game_scene/screen_ui.hpp"
#include "../libs/world/three_d_components.hpp"
#include "../libs/world/world.hpp"
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

namespace editor {
  namespace fs = std::filesystem;
  namespace {
    constexpr float pi = 3.14159265358979323846f;
    using V = sdk::Vec3D;
    V add(V a, V b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
    V sub(V a, V b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
    V mul(V a, float s) { return {a.x*s,a.y*s,a.z*s}; }
    float dot(V a, V b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
    V cross(V a, V b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
    float length(V a) { return std::sqrt(dot(a,a)); }
    V unit(V a) { const float n=length(a); return n>0 ? mul(a,1/n) : V{0,0,1}; }
    V rotate(V p, const sdk::Transform3D &t) {
      const V q{t.rotation_x,t.rotation_y,t.rotation_z};
      return add(p, mul(add(mul(cross(q,p),t.rotation_w),cross(q,cross(q,p))),2));
    }
    V world(V p, const sdk::Affine3D &t) {return sdk::affine3d_point(t,p);}
    const sdk::ComponentInfo *type_named(const sdk::SceneDocument &doc, std::string_view name) {
      for(uint16_t i=0; const auto *type=doc.type(i); ++i) if(name==type->name) return type;
      return nullptr;
    }
    bool drag_xyz(const char *label, float values[3], float speed, const char *format) {
      ImGui::TextUnformatted(label);
      ImGui::PushID(label);
      ImGui::SetNextItemWidth(-std::numeric_limits<float>::min());
      const bool changed=ImGui::DragFloat3("##xyz",values,speed,0,0,format);
      ImGui::PopID();
      return changed;
    }
    const sdk::SceneObject *base_for(const sdk::SceneDocument &doc, const sdk::SceneObject &object) {
      if(!*object.base) return nullptr;
      for(const auto &base:doc.objects()) if(base.prefab && std::string_view(base.key)==object.base) return &base;
      return nullptr;
    }
    const sdk::SceneComponent *component(const sdk::SceneDocument &doc, const sdk::SceneObject &object, uint16_t id) {
      for(auto i=object.first_component;i!=sdk::scene_end;i=doc.component(i).next)
        if(doc.component(i).type==id) return &doc.component(i);
      return nullptr;
    }
    const char *field_value(const sdk::SceneDocument &doc, const sdk::SceneComponent *c, uint8_t id) {
      if(c) for(auto i=c->first_field;i!=sdk::scene_end;i=doc.field(i).next)
        if(doc.field(i).field==id) return doc.field(i).value;
      return nullptr;
    }
    // Match reflection by names, never by the editor's display-order ids/offsets.
    template<class T> bool effective(const sdk::SceneDocument &doc, uint32_t index, const nlohmann::json &registry, T &out) {
      const auto *native=sdk::component_info<T>();
      if(!native) throw std::runtime_error("Native 3D component registration is unavailable.");
      const auto *type=type_named(doc,native->name);
      if(!type || index>=doc.objects().size()) return false;
      const auto &object=doc.objects()[index];
      const auto *local=component(doc,object,type->id);
      const auto *base=base_for(doc,object);
      const auto *inherited=base ? component(doc,*base,type->id) : nullptr;
      if(!local && !inherited) return false;
      T value{};
      for(uint8_t i=0;i<native->field_count;++i) {
        const auto &f=native->fields[i];
        const auto *authored=sdk::find_field(*type,f.name);
        if(!authored || authored->type!=f.type) throw std::runtime_error(std::string(native->name)+" registry field mismatch: "+f.name);
        const auto id=static_cast<uint8_t>(authored-type->fields);
        const char *text=field_value(doc,local,id);
        if(!text) text=field_value(doc,inherited,id);
        if(!text) {
          const auto defaults=registry.find("defaults");
          if(defaults!=registry.end() && defaults->is_object()) {
            const auto c=defaults->find(native->name);
            if(c!=defaults->end() && c->is_object()) {
              const auto v=c->find(f.name);
              if(v!=c->end() && v->is_string()) text=v->get_ref<const std::string &>().c_str();
            }
          }
        }
        if(text && !sdk::parse_value(f.type,text,reinterpret_cast<uint8_t *>(&value)+f.offset))
          throw std::runtime_error(std::string(native->name)+"."+f.name+" is invalid.");
      }
      out=value;
      return true;
    }
    template<class T> std::vector<std::pair<std::string,std::string>> fields_of(const T &value) {
      std::vector<std::pair<std::string,std::string>> fields;
      const auto *type=sdk::component_info<T>();
      if(!type) throw std::runtime_error("Native 3D component registration is unavailable.");
      fields.reserve(type->field_count);
      for(uint8_t i=0;i<type->field_count;++i) {
        const auto &field=type->fields[i];
        char text[sdk::max_value_text];
        const int n=sdk::format_value(field.type,reinterpret_cast<const uint8_t *>(&value)+field.offset,text,sizeof(text));
        if(n<0) throw std::runtime_error(std::string(type->name)+"."+field.name+" cannot be represented.");
        fields.emplace_back(field.name,std::string(text,static_cast<size_t>(n)));
      }
      return fields;
    }
    struct Bounds {
      V lo{},hi{}; bool valid=false;
      void include(V p) {
        if(!valid) {lo=hi=p;valid=true;return;}
        lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
        hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
      }
      V center() const {return mul(add(lo,hi),.5f);}
      float radius() const {return std::max(.25f,length(sub(hi,lo))*.5f);}
    };
    struct PickMesh { uint32_t object; sdk::Affine3D transform; std::shared_ptr<const sdk::MeshAsset3D> mesh; Bounds bounds; };
    struct PickBillboard { uint32_t object; sdk::SceneBillboardKind3D kind; Bounds bounds; };
    struct Navigation {
      V target{}; float yaw=.6f,pitch=.35f,distance=8;
      sdk::Camera3DValue camera() const {
        sdk::Camera3DValue c;
        c.target=target;
        c.position=add(target,mul({std::sin(yaw)*std::cos(pitch),std::sin(pitch),std::cos(yaw)*std::cos(pitch)},distance));
        if(std::fabs(std::sin(pitch))>.99f) c.up={0,0,pitch>0?-1.f:1.f};
        c.far_plane=1000000; c.near_plane=.01f;
        return c;
      }
      void frame(const Bounds &b) {
        target=b.valid?b.center():V{};
        distance=b.valid?std::clamp(b.radius()*2.5f,.1f,400000.f):8;
      }
    };
    sdk::Transform3D camera_transform(const sdk::Camera3DValue &camera) {
      sdk::Transform3D t;
      t.x=camera.position.x;t.y=camera.position.y;t.z=camera.position.z;
      const V z=unit(sub(camera.position,camera.target));
      const V x=unit(cross(camera.up,z)), y=cross(z,x);
      const float trace=x.x+y.y+z.z;
      if(trace>0) {
        const float s=std::sqrt(trace+1)*2;
        t.rotation_w=s*.25f;t.rotation_x=(y.z-z.y)/s;t.rotation_y=(z.x-x.z)/s;t.rotation_z=(x.y-y.x)/s;
      } else if(x.x>y.y && x.x>z.z) {
        const float s=std::sqrt(1+x.x-y.y-z.z)*2;
        t.rotation_w=(y.z-z.y)/s;t.rotation_x=s*.25f;t.rotation_y=(y.x+x.y)/s;t.rotation_z=(z.x+x.z)/s;
      } else if(y.y>z.z) {
        const float s=std::sqrt(1+y.y-x.x-z.z)*2;
        t.rotation_w=(z.x-x.z)/s;t.rotation_x=(y.x+x.y)/s;t.rotation_y=s*.25f;t.rotation_z=(z.y+y.z)/s;
      } else {
        const float s=std::sqrt(1+z.z-x.x-y.y)*2;
        t.rotation_w=(x.y-y.x)/s;t.rotation_x=(z.x+x.z)/s;t.rotation_y=(z.y+y.z)/s;t.rotation_z=s*.25f;
      }
      sdk::normalize_quaternion3d(t.rotation_x,t.rotation_y,t.rotation_z,t.rotation_w);
      return t;
    }
    struct Inspector {
      uint32_t object=sdk::scene_end; uint64_t revision=UINT64_MAX,epoch=UINT64_MAX;
      sdk::Transform3D transform{}; sdk::MeshRenderer3D mesh{}; sdk::Camera3D camera{}; sdk::Light3D light{}; sdk::Motion3D motion{};
      bool has_transform=false,has_mesh=false,has_camera=false,has_light=false,has_motion=false;
      sdk::Sprite3D sprite{};sdk::Ui3D ui{};
      bool has_sprite=false,has_ui=false;
      std::shared_ptr<const sdk::SpriteAsset3D> sprite_asset;
      float degrees[3]{};
    };
    struct PreviewView {
      std::unique_ptr<sdk::Scene3D> scene;
      PreviewImage image;
      Navigation navigation;
      std::vector<PickMesh> meshes;
      std::vector<PickBillboard> billboards;
      Bounds bounds;
      ImVec2 left_start{};
      bool left_dragged=false;
      std::string selected_mesh;
      std::string selected_sprite, selected_ui;
      std::set<fs::path> dependencies;
      uint64_t revision=UINT64_MAX,epoch=UINT64_MAX,generation=UINT64_MAX;
      uint64_t queued_frame=UINT64_MAX;
      bool attempted=false, image_dirty=true,framed=false;
      std::string error;
      std::string render_error;
      std::map<uint32_t,Inspector> inspectors;
      Grid3D grid{};
      RotationGizmo3D rotator{};
      LinearGizmo3D linear{};
      RotationResult3D transform_result{};
      sdk::Transform3D transform_start{};
      uint32_t gizmo_object=sdk::scene_end;
      int gizmo_mode=0;
      bool gizmo_enabled=true;
      char transform_key[sdk::scene_key_size]{};
      bool game_frame=true;
      int game_width=sdk::Renderer3D::render_width(),game_height=sdk::Renderer3D::render_height();
      float view_aspect=0;
      OrientationGizmo3D orientation{};
      // Game-sized screen-UI overlay, rebuilt only when this key changes.
      bool show_screen_ui=true;
      PreviewImage screen_ui;
      std::string screen_ui_error;
      uint64_t screen_ui_revision=UINT64_MAX,screen_ui_generation=UINT64_MAX;
      uint32_t screen_ui_selected=sdk::scene_end;
      int screen_ui_width=0,screen_ui_height=0;
    };
    bool suffix(std::string_view value, std::string_view ending) {
      return value.size()>=ending.size() && value.substr(value.size()-ending.size())==ending;
    }
    void property_label(const char *label) {
      ImGui::TextUnformatted(label);ImGui::SetNextItemWidth(-std::numeric_limits<float>::min());
    }
    bool asset_combo(const char *label,const std::vector<std::string> &choices,char *value,size_t capacity,bool allow_empty) {
      bool changed=false;ImGui::PushID(label);property_label(label);
      if(ImGui::BeginCombo("##asset",*value?value:allow_empty?"Primitive materials":"Choose asset")) {
        if(allow_empty && ImGui::Selectable("Primitive materials",!*value)) {value[0]=0;changed=true;}
        for(const auto &choice:choices) {
          const bool fits=choice.size()<capacity;
          ImGui::BeginDisabled(!fits);
          if(ImGui::Selectable(choice.c_str(),choice==value)) {std::copy(choice.begin(),choice.end(),value);value[choice.size()]=0;changed=true;}
          ImGui::EndDisabled();
          if(!fits) ImGui::SetItemTooltip("Path exceeds the component's UTF-8 path capacity.");
        }
        ImGui::EndCombo();
      }
      ImGui::PopID();
      return changed;
    }
    template<class T> void billboard_controls(T &value) {
      float dimensions[]{value.width,value.height};
      property_label("Size (metres)");
      if(ImGui::DragFloat2("##size",dimensions,.02f,0,0,"%.6g")) {value.width=dimensions[0];value.height=dimensions[1];}
      float pivot[]{value.pivot_x,value.pivot_y};
      property_label("Pivot XY");
      if(ImGui::DragFloat2("##pivot",pivot,.01f,0,1,"%.3f")) {value.pivot_x=pivot[0];value.pivot_y=pivot[1];}
      int mode=int(value.billboard);property_label("Facing");if(ImGui::Combo("##facing",&mode,"Fixed\0Upright billboard\0Camera billboard\0")) value.billboard=uint32_t(mode);
      int blend=int(value.blend);property_label("Transparency");if(ImGui::Combo("##blend",&blend,"Cutout\0Alpha blend\0")) value.blend=uint32_t(blend);
      int opacity=int(value.opacity);property_label("Opacity");if(ImGui::SliderInt("##opacity",&opacity,0,255)) value.opacity=uint32_t(opacity);
      int cutoff=int(value.alpha_cutoff);property_label("Alpha cutoff");if(ImGui::SliderInt("##cutoff",&cutoff,0,255)) value.alpha_cutoff=uint32_t(cutoff);
      ImGui::Checkbox("Visible",&value.visible);ImGui::Checkbox("Lit",&value.lit);
    }
  }

  struct ThreeDPreviewContext::Impl {
    explicit Impl(SDL_Renderer *r):renderer(r) {}
    SDL_Renderer *renderer;
    std::shared_ptr<sdk::Scene3DSession> session;
    std::shared_ptr<sdk::ProjectAssets> assets;
    fs::path root;
    uint64_t generation=0;
    uint64_t frame=0;
    std::map<const ScenePreview *,PreviewView> scenes;
    std::map<std::string,PreviewView,std::less<>> meshes;
    std::vector<PreviewImage> retired;
    std::vector<uint32_t> surface_pixels;
    std::vector<uint8_t> rgba;
    std::unique_ptr<blit::Surface> surface;
    std::vector<std::string> mesh_choices,material_choices,sprite_choices,ui_choices;
    bool choices_ready=false;
    ThreeDFrameTiming timing{};
    bool profiling=SDL_getenv("BLIT_EDITOR_PROFILE")!=nullptr;
    void project(const fs::path &new_root) {
      if(assets && root==new_root) return;
      root=new_root; assets=std::make_shared<sdk::ProjectAssets>(root);++generation;choices_ready=false;
    }
    sdk::Scene3D &scene(PreviewView &v) {
      if(!v.scene) {
        v.scene=session?std::make_unique<sdk::Scene3D>(session):std::make_unique<sdk::Scene3D>();
        if(!session) session=v.scene->session();
      }
      return *v.scene;
    }
    void choices() {
      if(choices_ready) return;
      choices_ready=true;mesh_choices.clear();material_choices.clear();sprite_choices.clear();ui_choices.clear();
      std::error_code error;
      fs::recursive_directory_iterator it(root,fs::directory_options::skip_permission_denied,error),end;
      for(;!error && it!=end;it.increment(error)) {
        if(it->is_symlink(error)) {if(it->is_directory(error)) it.disable_recursion_pending();continue;}
        if(it->is_directory(error)) {
          const auto name=it->path().filename().u8string();
          if(!name.empty() && (name[0]=='.' || name=="build" || name=="generated" || name=="Runtime")) it.disable_recursion_pending();
          continue;
        }
        if(!it->is_regular_file(error)) continue;
        const auto name=it->path().lexically_relative(root).generic_u8string();
        if(suffix(name,".mesh.json")) mesh_choices.push_back(name);
        else if(suffix(name,".material.json")) material_choices.push_back(name);
        else if(suffix(name,".sprite.json")) sprite_choices.push_back(name.substr(0,name.size()-12));
        else if(suffix(name,".ui.json")) ui_choices.push_back(name);
      }
      std::sort(mesh_choices.begin(),mesh_choices.end());std::sort(material_choices.begin(),material_choices.end());
      std::sort(sprite_choices.begin(),sprite_choices.end());std::sort(ui_choices.begin(),ui_choices.end());
    }
    void dependency(PreviewView &v,std::string_view name) {
      if(!name.empty()) v.dependencies.insert(assets->path(name));
    }
    void material_dependencies(PreviewView &v,std::string_view name) {
      if(name.empty()) return;
      dependency(v,name);
      const auto json=assets->json(name);
      if(const auto texture=json->find("texture");texture!=json->end() && texture->is_string()) dependency(v,texture->get_ref<const std::string &>());
    }
    void mesh_dependencies(PreviewView &v,std::string_view name) {
      dependency(v,name);
      const auto json=assets->json(name);
      for(const auto &primitive:json->at("primitives"))
        if(const auto material=primitive.find("material");material!=primitive.end() && material->is_string())
          material_dependencies(v,material->get_ref<const std::string &>());
    }
    void describe(PreviewView &v,const sdk::SceneDocument &doc,const nlohmann::json &registry,sdk::Scene3D &prepared,bool include_sources=true) {
      v.meshes.clear();v.billboards.clear();v.bounds={};v.dependencies.clear();
      if(include_sources) for(const auto &source:doc.sources()) dependency(v,source.path);
      for(uint32_t i=0;i<doc.objects().size();++i) {
        if(doc.objects()[i].prefab) continue;
        sdk::Collider3D collider;
        if(effective(doc,i,registry,collider)&&*collider.convex_mesh) mesh_dependencies(v,collider.convex_mesh);
        sdk::Sprite3D sprite;sdk::Ui3D panel;
        const bool sprite_present=effective(doc,i,registry,sprite)&&*sprite.asset;
        const bool ui_present=effective(doc,i,registry,panel)&&*panel.asset;
        if(sprite_present) {
          dependency(v,std::string(sprite.asset)+".sprite.json");
          const auto asset=assets->sprite3d(sprite.asset);dependency(v,asset->sprite->clips.image);
        }
        if(ui_present) {
          dependency(v,panel.asset);const auto layout=assets->json(panel.asset);
          if(const auto font=layout->find("font");font!=layout->end()&&font->is_string()&&!font->get_ref<const std::string&>().empty()) dependency(v,font->get_ref<const std::string&>());
        }
        if((sprite_present&&sprite.visible)||(ui_present&&panel.visible)) {
          const auto include=[&](sdk::SceneBillboardKind3D kind) {
            sdk::Vec3D corners[4];
            if(!prepared.billboard_corners(i,kind,v.navigation.camera(),corners)) throw std::runtime_error("Cannot resolve billboard bounds.");
            PickBillboard pick{i,kind,{}};for(const auto corner:corners) {pick.bounds.include(corner);v.bounds.include(corner);}
            v.billboards.push_back(pick);
          };
          if(sprite_present&&sprite.visible) include(sdk::SceneBillboardKind3D::Sprite);
          if(ui_present&&panel.visible) include(sdk::SceneBillboardKind3D::Ui);
        }
        sdk::Transform3D transform; sdk::MeshRenderer3D renderer;
        if(!effective(doc,i,registry,transform) || !effective(doc,i,registry,renderer) || !*renderer.mesh) continue;
        if(const auto *error=sdk::validate_transform3d(transform)) throw std::runtime_error(error);
        mesh_dependencies(v,renderer.mesh);material_dependencies(v,renderer.material);
        if(!renderer.visible) continue;
        sdk::Affine3D affine;
        if(!prepared.world_transform(i,affine)) throw std::runtime_error("Cannot resolve prepared world transform.");
        PickMesh pick{i,affine,assets->mesh3d(renderer.mesh),{}};
        for(const auto &vertex:pick.mesh->vertices) {
          const V p=world(vertex.position,affine);pick.bounds.include(p);v.bounds.include(p);
        }
        v.meshes.push_back(std::move(pick));
      }
      if(!v.framed) {v.navigation.frame(v.bounds);v.framed=true;}
      v.image_dirty=true;
    }
    void refresh_bounds(PreviewView &v) {
      v.bounds={};v.image_dirty=true;
      for(auto &mesh:v.meshes) {
        sdk::Affine3D next;
        if(!scene(v).world_transform(mesh.object,next)) {v.error="Cannot resolve preview world transform.";return;}
        if(mesh.transform.m!=next.m) {
          mesh.transform=next;mesh.bounds={};
          for(const auto &vertex:mesh.mesh->vertices) mesh.bounds.include(world(vertex.position,next));
        }
        if(mesh.bounds.valid) {v.bounds.include(mesh.bounds.lo);v.bounds.include(mesh.bounds.hi);}
      }
      for(auto &billboard:v.billboards) {
        sdk::Vec3D corners[4];billboard.bounds={};
        if(!scene(v).billboard_corners(billboard.object,billboard.kind,v.navigation.camera(),corners)) {v.error="Cannot resolve billboard bounds.";return;}
        for(const auto corner:corners) {billboard.bounds.include(corner);v.bounds.include(corner);}
      }
    }
    Bounds object_bounds(const PreviewView &v,uint32_t object) const {
      Bounds result;
      for(const auto &mesh:v.meshes) if(mesh.object==object&&mesh.bounds.valid) {result.include(mesh.bounds.lo);result.include(mesh.bounds.hi);}
      for(const auto &billboard:v.billboards) if(billboard.object==object&&billboard.bounds.valid) {result.include(billboard.bounds.lo);result.include(billboard.bounds.hi);}
      return result;
    }
    bool prepare(PreviewView &v,const sdk::SceneDocument &doc,const nlohmann::json &registry,bool include_sources=true) {
      PreviewView description;
      description.navigation=v.navigation;
      description.framed=v.framed;
      sdk::SceneError error;
      if(!scene(v).prepare(doc,assets,error,false)) {
        scene(v).finish(false);v.error=std::string(error.file)+(*error.file?": ":"")+error.message;return false;
      }
      try {describe(description,doc,registry,scene(v),include_sources);}
      catch(const std::exception &e) {scene(v).finish(false);v.error=e.what();return false;}
      scene(v).finish(true);
      v.meshes=std::move(description.meshes);
      v.billboards=std::move(description.billboards);
      v.bounds=description.bounds;
      v.dependencies=std::move(description.dependencies);
      v.navigation=description.navigation;
      v.framed=description.framed;
      v.image_dirty=true;
      v.error.clear();return true;
    }
    void render(PreviewView &v) {
      if(!v.image_dirty || !v.scene) return;
      const int width=sdk::Renderer3D::render_width(),height=sdk::Renderer3D::render_height();
      if(!surface) {
        surface_pixels.resize((size_t(width)*height+1)/2);
        rgba.resize(size_t(width)*height*4);
        surface=std::make_unique<blit::Surface>(reinterpret_cast<uint8_t *>(surface_pixels.data()),blit::PixelFormat::RGB565,blit::Size(width,height));
      }
      sdk::Error3D error;
      auto camera=v.navigation.camera();
      camera.aspect_ratio=v.view_aspect;
      const auto started=profiling?SDL_GetPerformanceCounter():0;
      if(!v.scene->render(*surface,error,&camera)) {v.render_error=sdk::error_text(error);v.image_dirty=false;return;}
      const auto rendered=profiling?SDL_GetPerformanceCounter():0;
      if(profiling) {timing.raster_us+=(rendered-started)*1000000/SDL_GetPerformanceFrequency();++timing.passes;}
      const auto *pixels=reinterpret_cast<const uint16_t *>(surface_pixels.data());
      for(size_t i=0;i<size_t(width)*height;++i) {
        const auto p=pixels[i]; // SDK RGB565 has red LOW, unlike SDL RGB565.
        const auto r=p&31,g=(p>>5)&63,b=(p>>11)&31;
        rgba[4*i]=uint8_t((r<<3)|(r>>2));rgba[4*i+1]=uint8_t((g<<2)|(g>>4));rgba[4*i+2]=uint8_t((b<<3)|(b>>2));rgba[4*i+3]=255;
      }
      // A second visible use of this view must not mutate an already queued image.
      if(v.image.texture && v.queued_frame==frame) retired.push_back(std::move(v.image));
      if(!v.image.texture) {
        v.image.texture.reset(SDL_CreateTexture(renderer,SDL_PIXELFORMAT_RGBA32,SDL_TEXTUREACCESS_STREAMING,width,height));
        v.image.width=width;v.image.height=height;
        if(v.image.texture) {SDL_SetTextureBlendMode(v.image.texture.get(),SDL_BLENDMODE_NONE);SDL_SetTextureScaleMode(v.image.texture.get(),SDL_ScaleModeNearest);}
      }
      if(!v.image.texture || SDL_UpdateTexture(v.image.texture.get(),nullptr,rgba.data(),width*4)!=0) {v.render_error=std::string("3D SDL upload: ")+SDL_GetError();v.image_dirty=false;return;}
      if(profiling) timing.upload_us+=(SDL_GetPerformanceCounter()-rendered)*1000000/SDL_GetPerformanceFrequency();
      v.render_error.clear();v.image_dirty=false;
    }
    // The runtime ScreenUiStack draws the visible layouts, and the selected one even if
    // hidden, into a transparent game-sized image shown inside the game-frame guide.
    void screen_ui(PreviewView &v,const sdk::SceneDocument &doc,const nlohmann::json &registry,uint32_t selected) {
      if(v.screen_ui.texture) retired.push_back(std::move(v.screen_ui));
      v.screen_ui_error.clear();
      std::vector<sdk::ScreenUi> values;
      try {
        for(uint32_t i=0;i<doc.objects().size() && values.size()<UINT16_MAX;++i) {
          sdk::ScreenUi value;
          if(doc.objects()[i].prefab || !effective(doc,i,registry,value)) continue;
          if(i==selected) value.visible=true;
          values.push_back(value);
        }
      } catch(const std::exception &e) {v.screen_ui_error=e.what();return;}
      if(values.empty() || v.game_width<=0 || v.game_height<=0) return;
      sdk::World world(uint16_t(values.size()));
      sdk::ComponentPool<sdk::ScreenUi> pool(world,world.capacity());
      for(const auto &value:values) pool.emplace(world.create(),value);
      sdk::ScreenUiStack stack;sdk::SceneError error;
      if(!stack.load(doc,nullptr,*assets,error)) {
        v.screen_ui_error=std::string("Screen UI: ")+error.file+(error.line?":"+std::to_string(error.line):"")+": "+error.message;
        return;
      }
      const int width=v.game_width,height=v.game_height;
      std::vector<uint8_t> pixels(size_t(width)*height*4,0);
      blit::Surface surface(pixels.data(),blit::PixelFormat::RGBA,blit::Size(width,height));
      stack.draw(world,surface);
      v.screen_ui.texture.reset(SDL_CreateTexture(renderer,SDL_PIXELFORMAT_RGBA32,SDL_TEXTUREACCESS_STATIC,width,height));
      v.screen_ui.width=width;v.screen_ui.height=height;
      if(!v.screen_ui.texture || SDL_UpdateTexture(v.screen_ui.texture.get(),nullptr,pixels.data(),width*4)!=0) {
        v.screen_ui.texture.reset();v.screen_ui_error=std::string("Screen UI SDL upload: ")+SDL_GetError();return;
      }
      SDL_SetTextureBlendMode(v.screen_ui.texture.get(),SDL_BLENDMODE_BLEND);
      SDL_SetTextureScaleMode(v.screen_ui.texture.get(),SDL_ScaleModeNearest);
    }
    uint32_t canvas(PreviewView &v,uint32_t selected,ImGuiKey frame_key,ImGuiKey pan_key,bool selection_enabled,const sdk::Transform3D *transform=nullptr,const sdk::Affine3D *parent=nullptr) {
      ImVec2 available=ImGui::GetContentRegionAvail();
      v.transform_result={};
      if(available.x<32 || available.y<32) {
        const view3d::Frame hidden{v.navigation.camera(),{}, {}};
        const sdk::Transform3D identity{};const sdk::Affine3D parent{};
        v.transform_result=draw_rotation3d(nullptr,hidden,sdk::scene_end,identity,parent,v.rotator);
        v.gizmo_object=v.rotator.object;v.transform_start=v.rotator.start;
        if(!v.transform_result.captured) {
          v.transform_result=draw_linear3d(nullptr,hidden,sdk::scene_end,identity,parent,LinearGizmoMode3D::Move,v.linear);
          v.gizmo_object=v.linear.object;v.transform_start=v.linear.start;
        }
        return selected;
      }
      const float aspect=available.x/available.y;
      if(v.view_aspect!=aspect) {v.view_aspect=aspect;v.image_dirty=true;}
      const ImVec2 size=available;
      const ImVec2 origin=ImGui::GetCursorScreenPos();
      const ImVec2 top=origin;
      ImGui::InvisibleButton("3D canvas",available,ImGuiButtonFlags_MouseButtonLeft|ImGuiButtonFlags_MouseButtonRight|ImGuiButtonFlags_MouseButtonMiddle);
      ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
      const bool hovered=ImGui::IsItemHovered(),active=ImGui::IsItemActive();
      const auto &io=ImGui::GetIO();
      auto *draw=ImGui::GetWindowDrawList();
      draw->ChannelsSplit(2);
      draw->ChannelsSetCurrent(1);
      const view3d::Frame projection{v.navigation.camera(),top,size};
      const auto orientation=draw_orientation3d(draw,projection,v.navigation.yaw,v.navigation.pitch,v.orientation);
      if(orientation.changed) {v.navigation.yaw=orientation.yaw;v.navigation.pitch=orientation.pitch;v.image_dirty=true;}
      const sdk::Transform3D identity{};
      const sdk::Affine3D identity_parent{};
      const auto &parent_world=parent?*parent:identity_parent;
      const auto object=!orientation.captured&&selection_enabled&&v.gizmo_enabled&&transform?selected:sdk::scene_end;
      const auto mode=v.gizmo_mode==2?LinearGizmoMode3D::Scale:LinearGizmoMode3D::Move;
      if(v.gizmo_mode==1) {
        v.transform_result=draw_linear3d(draw,projection,sdk::scene_end,identity,identity_parent,mode,v.linear);
        v.gizmo_object=v.linear.object;v.transform_start=v.linear.start;
        if(!v.transform_result.captured) {
          v.transform_result=draw_rotation3d(draw,projection,object,transform?*transform:identity,parent_world,v.rotator);
          v.gizmo_object=v.rotator.object;v.transform_start=v.rotator.start;
        }
      } else {
        v.transform_result=draw_rotation3d(draw,projection,sdk::scene_end,identity,identity_parent,v.rotator);
        v.gizmo_object=v.rotator.object;v.transform_start=v.rotator.start;
        if(!v.transform_result.captured) {
          v.transform_result=draw_linear3d(draw,projection,object,transform?*transform:identity,parent_world,mode,v.linear);
          v.gizmo_object=v.linear.object;v.transform_start=v.linear.start;
        }
      }
      draw->ChannelsSetCurrent(0);
      const bool captured=orientation.captured||v.transform_result.captured;
      if(hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {v.left_start=io.MousePos;v.left_dragged=false;}
      if(active && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const float dx=io.MousePos.x-v.left_start.x,dy=io.MousePos.y-v.left_start.y;
        if(dx*dx+dy*dy>io.MouseDragThreshold*io.MouseDragThreshold) v.left_dragged=true;
      }
      if(!captured && hovered && ImGui::IsKeyPressed(frame_key)) {
        const auto selected_bounds=object_bounds(v,selected);
        v.navigation.frame(selected_bounds.valid?selected_bounds:v.bounds);v.image_dirty=true;
      }
      if(!captured && hovered && io.MouseWheel!=0) {v.navigation.distance=std::clamp(v.navigation.distance*std::exp(-io.MouseWheel*.15f),.02f,400000.f);v.image_dirty=true;}
      if(!captured && active && (io.MouseDelta.x!=0 || io.MouseDelta.y!=0)) {
        const bool pan=ImGui::IsMouseDown(ImGuiMouseButton_Middle) || ImGui::IsKeyDown(pan_key) || io.KeyShift;
        if(pan) {
          const auto camera=v.navigation.camera();
          const V forward=unit(sub(camera.target,camera.position)),right=unit(cross(forward,camera.up)),up=cross(right,forward);
          const float scale=2*v.navigation.distance*std::tan(camera.fov_degrees*pi/360)/size.y;
          v.navigation.target=add(v.navigation.target,add(mul(right,-io.MouseDelta.x*scale),mul(up,io.MouseDelta.y*scale)));
          v.image_dirty=true;
        } else if(ImGui::IsMouseDown(ImGuiMouseButton_Right) || (ImGui::IsMouseDown(ImGuiMouseButton_Left) && io.KeyAlt)) {
          v.navigation.yaw-=io.MouseDelta.x*.008f;v.navigation.pitch=std::clamp(v.navigation.pitch+io.MouseDelta.y*.008f,-1.55f,1.55f);v.image_dirty=true;
        }
      }
      if(!captured && selection_enabled && hovered && ImGui::IsMouseHoveringRect(top,{top.x+size.x,top.y+size.y}) && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !io.KeyAlt && !io.KeyShift && !ImGui::IsKeyDown(pan_key) && !v.left_dragged) {
        auto camera=v.navigation.camera();camera.aspect_ratio=aspect;
        sdk::ScenePick3D hit;sdk::Error3D error;
        selected=scene(v).pick(camera,io.MousePos.x-top.x,io.MousePos.y-top.y,uint16_t(size.x),uint16_t(size.y),hit,error)?hit.document_index:sdk::scene_end;
        if(error!=sdk::Error3D::None) v.error=sdk::error_text(error);
      }
      if(v.image_dirty&&!v.billboards.empty()) refresh_bounds(v);
      render(v);
      draw->AddRectFilled(origin,{origin.x+available.x,origin.y+available.y},IM_COL32(32,39,52,255));
      if(v.image.texture) {
        draw->AddImage(reinterpret_cast<ImTextureID>(v.image.texture.get()),top,{top.x+size.x,top.y+size.y});
        v.queued_frame=frame;
      }
      draw_grid3d(draw,{v.navigation.camera(),top,size},v.grid);
      ImVec2 game_start,game_end;
      if(v.show_screen_ui && v.screen_ui.texture && game_frame_rect3d({v.navigation.camera(),top,size},v.game_width,v.game_height,game_start,game_end))
        draw->AddImage(reinterpret_cast<ImTextureID>(v.screen_ui.texture.get()),game_start,game_end);
      draw_game_frame3d(draw,{v.navigation.camera(),top,size},v.game_frame,v.game_width,v.game_height);
      draw->AddRect(origin,{origin.x+available.x,origin.y+available.y},IM_COL32(90,100,120,255));
      if(!v.render_error.empty()) draw->AddText({top.x+8,top.y+8},IM_COL32(255,180,100,255),v.render_error.c_str());
      else if(v.show_screen_ui && !v.screen_ui_error.empty()) draw->AddText({top.x+8,top.y+8},IM_COL32(255,180,100,255),v.screen_ui_error.c_str());
      const auto selection_bounds=object_bounds(v,selected);
      if(selected!=sdk::scene_end&&selection_bounds.valid) {
        const auto camera=v.navigation.camera();const V forward=unit(sub(camera.target,camera.position)),right=unit(cross(forward,camera.up)),up=cross(right,forward);
        const V p=sub(selection_bounds.center(),camera.position);const float depth=dot(p,forward),k=std::tan(camera.fov_degrees*pi/360);
        if(depth>camera.near_plane) {
          const ImVec2 center{top.x+size.x*(.5f+dot(p,right)/(2*depth*k*aspect)),top.y+size.y*(.5f-dot(p,up)/(2*depth*k))};
          draw->PushClipRect(top,{top.x+size.x,top.y+size.y},true);
          draw->AddCircle(center,8,IM_COL32(255,200,70,255),16,2);draw->PopClipRect();
        }
      }
      draw->ChannelsMerge();
      return selected;
    }
  };

  ThreeDPreviewContext::ThreeDPreviewContext(SDL_Renderer *renderer):impl_(std::make_unique<Impl>(renderer)) {}
  ThreeDPreviewContext::~ThreeDPreviewContext()=default;
  void ThreeDPreviewContext::finish_frame() {impl_->retired.clear();impl_->timing={};++impl_->frame;}
  ThreeDFrameTiming ThreeDPreviewContext::frame_timing() const noexcept {return impl_->timing;}
  void ThreeDPreviewContext::invalidate(bool textures) {
    auto assets=impl_->assets;
    if(!impl_->root.empty()) assets=std::make_shared<sdk::ProjectAssets>(impl_->root);
    impl_->assets=std::move(assets);
    ++impl_->generation;impl_->choices_ready=false;
    const auto reset=[&](PreviewView &v) {
      if(textures && v.image.texture) impl_->retired.push_back(std::move(v.image));
      if(textures && v.screen_ui.texture) impl_->retired.push_back(std::move(v.screen_ui));
      v.image_dirty=true;v.attempted=false;v.inspectors.clear();
    };
    for(auto &entry:impl_->scenes) reset(entry.second);
    for(auto &entry:impl_->meshes) reset(entry.second);
  }
  void ThreeDPreviewContext::forget_scene(const ScenePreview *scene) {
    const auto it=impl_->scenes.find(scene);if(it==impl_->scenes.end()) return;
    if(it->second.image.texture) impl_->retired.push_back(std::move(it->second.image));
    if(it->second.screen_ui.texture) impl_->retired.push_back(std::move(it->second.screen_ui));
    impl_->scenes.erase(it);
  }
  void ThreeDPreviewContext::forget_mesh(std::string_view descriptor) {
    const auto it=impl_->meshes.find(descriptor);if(it==impl_->meshes.end()) return;
    if(it->second.image.texture) impl_->retired.push_back(std::move(it->second.image));impl_->meshes.erase(it);
  }
  bool ThreeDPreviewContext::depends_on(const fs::path &file) const {
    std::error_code error;const auto canonical=fs::weakly_canonical(file,error);if(error) return false;
    for(const auto &entry:impl_->scenes) if(entry.second.dependencies.count(canonical)) return true;
    for(const auto &entry:impl_->meshes) if(entry.second.dependencies.count(canonical)) return true;
    return false;
  }

  void ThreeDPreviewContext::draw_mesh(const Project &project,std::string_view descriptor) {
    impl_->project(project.root());
    auto found=impl_->meshes.find(descriptor);
    if(found==impl_->meshes.end()) found=impl_->meshes.try_emplace(std::string(descriptor)).first;
    auto &view=found->second;
    if(!view.attempted || view.generation!=impl_->generation) {
      view.attempted=true;view.generation=impl_->generation;
      try {
        // A genuine authored SceneDocument drives the same Scene3D preparation.
        sdk::SceneDocument doc(sdk::SceneLimits{});sdk::SceneError error;
        const std::string_view text="scene 1 MeshPreview\nentity mesh\n  Transform3D\n  MeshRenderer3D\nentity light\n  Transform3D rotation_x=-0.25 rotation_y=0.35 rotation_w=0.9027735\n  Light3D\n";
        if(!sdk::read_scene(doc,text,"preview.scene",{},error)) throw std::runtime_error(error.message);
        const auto *type=type_named(doc,"MeshRenderer3D");
        const auto *field=type?sdk::find_field(*type,"mesh"):nullptr;
        if(!field) throw std::runtime_error("MeshRenderer3D.mesh metadata is unavailable.");
        if(!doc.edit_field(0,type->id,static_cast<uint8_t>(field-type->fields),&descriptor,error)) throw std::runtime_error(error.message);
        if(!impl_->prepare(view,doc,nlohmann::json::object(),false)) throw std::runtime_error(view.error);
      } catch(const std::exception &error) {view.error=error.what();}
    }
    if(ImGui::Button("Frame Mesh")) {view.navigation.frame(view.bounds);view.image_dirty=true;}
    ImGui::SetItemTooltip("Right-drag or Alt-left: orbit. Middle/Shift-drag: pan. Wheel: dolly.");
    ImGui::SameLine();
    if(!view.error.empty()) ImGui::TextWrapped("%s",view.error.c_str());
    if(ImGui::TreeNode("Dependencies")) {for(const auto &file:view.dependencies) ImGui::TextWrapped("%s",file.lexically_relative(project.root()).generic_u8string().c_str());ImGui::TreePop();}
    impl_->canvas(view,sdk::scene_end,ImGuiKey_F,ImGuiKey_Space,false);
  }

  bool ScenePreview::commit_three_d(uint32_t index,std::string_view name,const std::vector<std::pair<std::string,std::string>> &values) {
    if(!three_d_context_ || index>=scene_.objects().size() || !writable_ || scene_.objects()[index].source!=0) return false;
    auto &context=*three_d_context_->impl_;auto &view=context.scenes[this];
    const auto *type=type_named(scene_,name);
    if(!type) {notice_="Missing native 3D component metadata.";return false;}
    const bool ok=edit([&](sdk::SceneError &error) {
      for(const auto &value:values) {
        const auto *field=sdk::find_field(*type,value.first.c_str());
        if(!field) {std::snprintf(error.message,sizeof(error.message),"Missing field %s",value.first.c_str());return false;}
        const std::string_view text=value.second;
        if(!scene_.edit_field(index,type->id,static_cast<uint8_t>(field-type->fields),&text,error)) return false;
      }
      const bool prepared=context.scene(view).prepare(scene_,context.assets,error,false);
      context.scene(view).finish(prepared);
      return prepared;
    });
    if(ok) {
      view.revision=revision_;view.epoch=three_d_epoch_;view.generation=context.generation;view.attempted=true;
      try {context.describe(view,scene_,registry_,context.scene(view));view.error.clear();} catch(const std::exception &e) {view.error=e.what();}
    }
    view.inspectors[index].revision=UINT64_MAX;
    return ok;
  }

  void ScenePreview::place_three_d(const Project &project,std::string_view asset,int kind) {
    if(!three_d_context_ || !writable_) return;
    auto &context=*three_d_context_->impl_;context.project(project.root());auto &view=context.scenes[this];
    const bool has_asset=kind==0||kind==4||kind==5||kind==6;
    if(has_asset && (!sdk::valid_project_relative_path(asset)||asset.size()>=sdk::path_field_size)) {notice_="Choose a project-relative asset path with at most 63 UTF-8 bytes.";return;}
    const auto *transform=type_named(scene_,"Transform3D");
    const auto *type=type_named(scene_,kind==0?"MeshRenderer3D":kind==1?"Camera3D":kind==4?"Sprite3D":kind==5?"Ui3D":kind==6?"ScreenUi":"Light3D");
    if(!transform || !type) {notice_="Missing native 3D component metadata.";return;}
    std::string base=has_asset?fs::u8path(asset).stem().stem().u8string():kind==1?"camera":kind==2?"directional":"point";
    for(char &c:base) if(!((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='_')) c='_';
    if(base.empty()) base="mesh";
    std::string key=base.substr(0,sdk::string_field_size-1);
    for(unsigned n=2;std::any_of(scene_.objects().begin(),scene_.objects().end(),[&](const auto &o){return !o.prefab && (key==o.key || key==o.name);});++n) {const auto s=std::to_string(n);key=base.substr(0,sdk::string_field_size-1-s.size())+s;}
    const auto index=static_cast<uint32_t>(scene_.objects().size());
    const bool ok=edit([&](sdk::SceneError &error) {
      try {
      if(!scene_.add_object(key,{},false,error) || (kind!=6 && !scene_.edit_component(index,transform->id,true,error)) ||
         !scene_.edit_component(index,type->id,true,error)) return false;
      const auto apply=[&](const sdk::ComponentInfo &info,const auto &values) {
        for(const auto &v:values) {const auto *field=sdk::find_field(info,v.first.c_str());if(!field) return false;const std::string_view text=v.second;if(!scene_.edit_field(index,info.id,static_cast<uint8_t>(field-info.fields),&text,error)) return false;}return true;
      };
      sdk::Transform3D t;
      if(kind==1 || kind==2) t=camera_transform(view.navigation.camera());
      else {t.x=view.navigation.target.x;t.y=view.navigation.target.y;t.z=view.navigation.target.z;}
      if(kind!=6 && !apply(*transform,fields_of(t))) return false;
      if(kind==6) {
        sdk::ScreenUi menu;std::copy(asset.begin(),asset.end(),menu.asset);menu.asset[asset.size()]=0;
        menu.modal=true;menu.dim=128;
        if(!apply(*type,fields_of(menu))) return false;
      } else if(kind==0) {sdk::MeshRenderer3D m;std::copy(asset.begin(),asset.end(),m.mesh);m.mesh[asset.size()]=0;if(!apply(*type,fields_of(m))) return false;}
      else if(kind==4) {sdk::Sprite3D sprite;std::copy(asset.begin(),asset.end(),sprite.asset);sprite.asset[asset.size()]=0;if(!apply(*type,fields_of(sprite))) return false;}
      else if(kind==5) {sdk::Ui3D panel;std::copy(asset.begin(),asset.end(),panel.asset);panel.asset[asset.size()]=0;if(!apply(*type,fields_of(panel))) return false;}
      else if(kind==1) {
        // New saved camera takes ownership of the single active-camera slot.
        sdk::Camera3D c;
        for(uint32_t i=0;i<index;++i) if(!scene_.objects()[i].prefab && effective(scene_,i,registry_,c) && c.active) {
          if(scene_.objects()[i].source!=0) {std::snprintf(error.message,sizeof(error.message),"Active camera belongs to an include; edit its source first.");return false;}
          const auto *active=sdk::find_field(*type,"active");const std::string_view off="false";
          if(!scene_.edit_field(i,type->id,static_cast<uint8_t>(active-type->fields),&off,error)) return false;
        }
        c=sdk::Camera3D{};if(!apply(*type,fields_of(c))) return false;
      } else {sdk::Light3D light;light.kind=kind==2?0:1;if(!apply(*type,fields_of(light))) return false;}
      const bool prepared=context.scene(view).prepare(scene_,context.assets,error,false);context.scene(view).finish(prepared);return prepared;
      } catch(const std::exception &exception) {
        std::snprintf(error.message,sizeof(error.message),"%s",exception.what());
        return false;
      }
    });
    if(ok) {
      selected_=index;view.revision=revision_;view.epoch=three_d_epoch_;view.generation=context.generation;view.attempted=true;
      try {context.describe(view,scene_,registry_,context.scene(view));view.error.clear();} catch(const std::exception &e) {view.error=e.what();}
    }
    view.inspectors[index].revision=UINT64_MAX;
  }

  void ScenePreview::draw_three_d_inspector(const fs::path &root,uint32_t index) {
    if(!three_d_context_ || index>=scene_.objects().size()) return;
    auto &context=*three_d_context_->impl_;context.project(root);context.choices();auto &view=context.scenes[this];auto &draft=view.inspectors[index];
    if(draft.object!=index || draft.revision!=revision_ || draft.epoch!=three_d_epoch_) {
      draft=Inspector{};draft.object=index;draft.revision=revision_;draft.epoch=three_d_epoch_;
      try {
        draft.has_transform=effective(scene_,index,registry_,draft.transform);draft.has_mesh=effective(scene_,index,registry_,draft.mesh);
        draft.has_camera=effective(scene_,index,registry_,draft.camera);draft.has_light=effective(scene_,index,registry_,draft.light);draft.has_motion=effective(scene_,index,registry_,draft.motion);
        draft.has_sprite=effective(scene_,index,registry_,draft.sprite);draft.has_ui=effective(scene_,index,registry_,draft.ui);
        if(draft.has_sprite&&*draft.sprite.asset) draft.sprite_asset=context.assets->sprite3d(draft.sprite.asset);
        if(draft.has_transform) quaternion_to_xyz_degrees(draft.transform,draft.degrees);
      } catch(const std::exception &e) {notice_=e.what();return;}
    }
    const auto &object=scene_.objects()[index];
    ImGui::PushID("native 3D inspector");
    ImGui::TextWrapped("%s — %s:%u",*object.name?object.name:object.key,scene_.sources()[object.source].path,object.line);
    const bool editable=writable_ && object.source==0;
    if(!editable) ImGui::TextDisabled("Read-only include. Open the source scene to edit this entity.");
    else if(*object.base) ImGui::TextDisabled("Prefab values are inherited; Apply writes overrides to this entity only.");
    ImGui::BeginDisabled(!editable);
    const auto commit=[&](const auto &value) {
      try {return commit_three_d(index,sdk::component_info<std::decay_t<decltype(value)>>()->name,fields_of(value));}
      catch(const std::exception &e) {notice_=e.what();draft.revision=UINT64_MAX;return false;}
    };
    if(draft.has_transform && ImGui::TreeNodeEx("Transform (metres)",ImGuiTreeNodeFlags_DefaultOpen)) {
      float xyz[]{draft.transform.x,draft.transform.y,draft.transform.z};
      if(drag_xyz("Position XYZ",xyz,.05f,"%.6g")) {draft.transform.x=xyz[0];draft.transform.y=xyz[1];draft.transform.z=xyz[2];}
      float scale[]{draft.transform.scale_x,draft.transform.scale_y,draft.transform.scale_z};
      if(drag_xyz("Scale XYZ",scale,.01f,"%.6g")) {draft.transform.scale_x=scale[0];draft.transform.scale_y=scale[1];draft.transform.scale_z=scale[2];}
      if(drag_xyz("Rotation XYZ (degrees)",draft.degrees,.5f,"%.3f")) xyz_degrees_to_quaternion(draft.degrees,draft.transform);
      if(ImGui::TreeNode("Quaternion — advanced")) {
        float q[]{draft.transform.rotation_x,draft.transform.rotation_y,draft.transform.rotation_z,draft.transform.rotation_w};
        if(ImGui::DragFloat4("XYZW",q,.005f,0,0,"%.6g")) {
          draft.transform.rotation_x=q[0];draft.transform.rotation_y=q[1];draft.transform.rotation_z=q[2];draft.transform.rotation_w=q[3];
          quaternion_to_xyz_degrees(draft.transform,draft.degrees);
        }
        ImGui::TextDisabled("Fixed-axis degrees apply X, then Y, then Z. Stored quaternion stays authoritative.");
        ImGui::TreePop();
      }
      if(ImGui::Button("Apply Transform")) {
        if(const auto *error=sdk::validate_transform3d(draft.transform)) {notice_=error;draft.revision=UINT64_MAX;}
        else {sdk::normalize_quaternion3d(draft.transform.rotation_x,draft.transform.rotation_y,draft.transform.rotation_z,draft.transform.rotation_w);commit(draft.transform);}
      }
      ImGui::SameLine();if(ImGui::Button("Restore Transform")) draft.revision=UINT64_MAX;
      if(draft.has_camera) {
        if(ImGui::Button("Set Saved Camera From View")) commit(camera_transform(view.navigation.camera()));
        ImGui::SetItemTooltip("Writes the camera entity's Transform3D. Navigation stays independent of the saved camera.");
      }
      ImGui::TreePop();
    }
    if(draft.has_mesh && ImGui::TreeNodeEx("Mesh Renderer",ImGuiTreeNodeFlags_DefaultOpen)) {
      asset_combo("Mesh",context.mesh_choices,draft.mesh.mesh,sizeof(draft.mesh.mesh),false);
      asset_combo("Material override",context.material_choices,draft.mesh.material,sizeof(draft.mesh.material),true);
      const auto *type = type_named(scene_, "MeshRenderer3D");
      const auto option = [&](const char *name, auto &value) {
        const auto *field = type ? sdk::find_field(*type, name) : nullptr;
        if(!field || !field->choice_count) return;
        const auto number = static_cast<uint32_t>(value);
        char text[sdk::max_value_text];
        sdk::format_value(sdk::FieldType::UInt32, &number, text, sizeof(text));
        ImGui::PushID(name);
        ImGui::TextUnformatted(name);
        if(const auto selected = pick_field_choice(*field, text))
          value = static_cast<std::decay_t<decltype(value)>>(*selected);
        ImGui::PopID();
      };
      option("lighting", draft.mesh.lighting);
      option("texture_mapping", draft.mesh.texture_mapping);
      option("filter", draft.mesh.filter);
      ImGui::Checkbox("Double sided", &draft.mesh.double_sided);
      ImGui::SetItemTooltip("Unchecked: cull back-facing triangles. Checked by default.");
      ImGui::Checkbox("Visible",&draft.mesh.visible);
      ImGui::Checkbox("Cast ground shadows",&draft.mesh.cast_shadows);
      ImGui::SetItemTooltip("Requires an enabled directional light's ground shadows. Does not cast onto raised surfaces.");
      if(ImGui::Button("Apply Mesh / Material")) commit(draft.mesh);
      ImGui::SameLine();if(ImGui::Button("Restore Mesh")) draft.revision=UINT64_MAX;
      ImGui::TreePop();
    }
    if(draft.has_sprite&&ImGui::TreeNodeEx("Sprite3D",ImGuiTreeNodeFlags_DefaultOpen)) {
      if(asset_combo("Sprite asset",context.sprite_choices,draft.sprite.asset,sizeof(draft.sprite.asset),false)) {
        try {draft.sprite_asset=context.assets->sprite3d(draft.sprite.asset);draft.sprite.clip[0]=0;}
        catch(const std::exception &error) {notice_=error.what();draft.sprite_asset.reset();}
      }
      property_label("Clip");
      if(ImGui::BeginCombo("##clip",*draft.sprite.clip?draft.sprite.clip:"First clip")) {
        if(ImGui::Selectable("First clip",!*draft.sprite.clip)) draft.sprite.clip[0]=0;
        if(draft.sprite_asset) for(const auto &[name,clip]:draft.sprite_asset->sprite->clips.clips) {
          ImGui::BeginDisabled(name.size()>=sizeof(draft.sprite.clip));
          if(ImGui::Selectable(name.c_str(),name==draft.sprite.clip)) std::snprintf(draft.sprite.clip,sizeof(draft.sprite.clip),"%s",name.c_str());
          ImGui::EndDisabled();
        }
        ImGui::EndCombo();
      }
      billboard_controls(draft.sprite);ImGui::Checkbox("Flip X",&draft.sprite.flip_x);
      int filter=int(draft.sprite.filter);property_label("Sampling");
      if(ImGui::Combo("##sampling",&filter,"Nearest\0Pixel-art footprint\0")) draft.sprite.filter=uint32_t(filter);
      float rgb[]{draft.sprite.r/255.f,draft.sprite.g/255.f,draft.sprite.b/255.f};
      property_label("Tint");
      if(ImGui::ColorEdit3("##tint",rgb)) {draft.sprite.r=uint32_t(std::lround(std::clamp(rgb[0],0.f,1.f)*255));draft.sprite.g=uint32_t(std::lround(std::clamp(rgb[1],0.f,1.f)*255));draft.sprite.b=uint32_t(std::lround(std::clamp(rgb[2],0.f,1.f)*255));}
      if(ImGui::Button("Apply")) {if(const auto *error=sdk::validate_sprite3d(draft.sprite)) notice_=error;else commit(draft.sprite);}
      ImGui::SameLine();if(ImGui::Button("Restore")) draft.revision=UINT64_MAX;
      ImGui::TreePop();
    }
    if(draft.has_ui&&ImGui::TreeNodeEx("World UI",ImGuiTreeNodeFlags_DefaultOpen)) {
      asset_combo("UI layout",context.ui_choices,draft.ui.asset,sizeof(draft.ui.asset),false);
      billboard_controls(draft.ui);ImGui::Checkbox("Interactive",&draft.ui.interactive);
      if(ImGui::Button("Apply")) {if(const auto *error=sdk::validate_ui3d(draft.ui)) notice_=error;else commit(draft.ui);}
      ImGui::SameLine();if(ImGui::Button("Restore")) draft.revision=UINT64_MAX;
      ImGui::TreePop();
    }
    if(draft.has_camera && ImGui::TreeNodeEx("Saved Camera",ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::DragFloat("FOV degrees",&draft.camera.fov,.25f,0,0,"%.6g");
      float clip[]{draft.camera.near_plane,draft.camera.far_plane};
      if(ImGui::DragFloat2("Near / Far",clip,.05f,0,0,"%.6g")) {draft.camera.near_plane=clip[0];draft.camera.far_plane=clip[1];}
      ImGui::Checkbox("Active camera",&draft.camera.active);
      if(ImGui::Button("Apply Camera")) {if(const auto *error=sdk::validate_camera3d(draft.camera)) {notice_=error;draft.revision=UINT64_MAX;} else commit(draft.camera);}
      ImGui::SameLine();if(ImGui::Button("Restore Camera")) draft.revision=UINT64_MAX;
      ImGui::TreePop();
    }
    if(draft.has_light && ImGui::TreeNodeEx("Light",ImGuiTreeNodeFlags_DefaultOpen)) {
      int kind=static_cast<int>(draft.light.kind);
      if(ImGui::Combo("Kind",&kind,"Directional\0Point\0")) {
        draft.light.kind=static_cast<uint32_t>(kind);
        if(kind!=0) draft.light.cast_shadows=false;
      }
      float rgb[]{draft.light.r/255.f,draft.light.g/255.f,draft.light.b/255.f};
      if(ImGui::ColorEdit3("Color",rgb)) {draft.light.r=static_cast<uint32_t>(std::lround(std::clamp(rgb[0],0.f,1.f)*255));draft.light.g=static_cast<uint32_t>(std::lround(std::clamp(rgb[1],0.f,1.f)*255));draft.light.b=static_cast<uint32_t>(std::lround(std::clamp(rgb[2],0.f,1.f)*255));}
      ImGui::DragFloat("Intensity",&draft.light.intensity,.02f,0,0,"%.6g");ImGui::DragFloat("Range metres",&draft.light.range,.05f,0,0,"%.6g");ImGui::Checkbox("Enabled light",&draft.light.enabled);
      ImGui::BeginDisabled(draft.light.kind!=0);
      ImGui::Checkbox("Directional ground shadows",&draft.light.cast_shadows);
      ImGui::EndDisabled();
      ImGui::SetItemTooltip("Projected onto one horizontal plane, not general shadow maps. Enable Cast ground shadows on the meshes.");
      if(draft.light.cast_shadows) {
        ImGui::DragFloat("Shadow plane Y",&draft.light.shadow_plane_y,.02f,0,0,"%.6g");
        ImGui::SliderFloat("Shadow opacity",&draft.light.shadow_opacity,0.f,1.f,"%.2f");
      }
      if(ImGui::Button("Apply Light")) {if(const auto *error=sdk::validate_light3d(draft.light)) {notice_=error;draft.revision=UINT64_MAX;} else commit(draft.light);}
      ImGui::SameLine();if(ImGui::Button("Restore Light")) draft.revision=UINT64_MAX;
      ImGui::TreePop();
    }
    if(draft.has_motion && ImGui::TreeNode("Motion (player Update only)")) {
      float velocity[]{draft.motion.velocity_x,draft.motion.velocity_y,draft.motion.velocity_z},angular[]{draft.motion.angular_x,draft.motion.angular_y,draft.motion.angular_z};
      if(ImGui::DragFloat3("Velocity m/s",velocity,.05f,0,0,"%.6g")) {draft.motion.velocity_x=velocity[0];draft.motion.velocity_y=velocity[1];draft.motion.velocity_z=velocity[2];}
      if(ImGui::DragFloat3("Angular deg/s",angular,.25f,0,0,"%.6g")) {draft.motion.angular_x=angular[0];draft.motion.angular_y=angular[1];draft.motion.angular_z=angular[2];}
      ImGui::Checkbox("Enabled motion",&draft.motion.enabled);
      if(ImGui::Button("Apply Motion")) {if(const auto *error=sdk::validate_motion3d(draft.motion)) {notice_=error;draft.revision=UINT64_MAX;} else commit(draft.motion);}
      ImGui::TreePop();
    }
    ImGui::EndDisabled();
    if(!notice_.empty()) ImGui::TextWrapped("%s",notice_.c_str());
    ImGui::PopID();
  }

  void ScenePreview::draw_three_d(const Project &project,ImGuiKey frame_key,ImGuiKey pan_key) {
    auto &context=*three_d_context_->impl_;context.project(project.root());context.choices();auto &view=context.scenes[this];
    if(!view.attempted || view.revision!=revision_ || view.epoch!=three_d_epoch_ || view.generation!=context.generation) {
      view.attempted=true;view.revision=revision_;view.epoch=three_d_epoch_;view.generation=context.generation;
      context.prepare(view,scene_,registry_);
    }
    const auto profile=project.render_profile3d();
    view.game_width=profile.selected()?profile.width:sdk::Renderer3D::render_width();
    view.game_height=profile.selected()?profile.height:sdk::Renderer3D::render_height();
    if(view.screen_ui_revision!=revision_ || view.screen_ui_generation!=context.generation || view.screen_ui_selected!=selected_ ||
       view.screen_ui_width!=view.game_width || view.screen_ui_height!=view.game_height) {
      view.screen_ui_revision=revision_;view.screen_ui_generation=context.generation;view.screen_ui_selected=selected_;
      view.screen_ui_width=view.game_width;view.screen_ui_height=view.game_height;
      context.screen_ui(view,scene_,registry_,selected_);
    }
    ImGui::SameLine();if(ImGui::SmallButton("Frame Selection")) {
      Bounds b=context.object_bounds(view,selected_);bool found=b.valid;
      if(!found) b=view.bounds;
      if(!found && selected_<scene_.objects().size()) {
        sdk::Affine3D t;if(view.scene&&view.scene->world_transform(selected_,t)) {b={};b.include({t.m[3],t.m[7],t.m[11]});}
      }
      view.navigation.frame(b);view.image_dirty=true;
    }
    ImGui::SameLine();if(ImGui::SmallButton("Frame Scene")) {view.navigation.frame(view.bounds);view.image_dirty=true;}
    ImGui::SameLine();if(ImGui::SmallButton("Reload 3D Assets")) three_d_context_->invalidate();
    ImGui::SetItemTooltip("Refresh project resources without changing authored values.");
    const bool tools_open=ImGui::TreeNodeEx("Scene tools",ImGuiTreeNodeFlags_SpanLabelWidth|ImGuiTreeNodeFlags_FramePadding);
    ImGui::SameLine();ImGui::Checkbox("Grid",&view.grid.enabled);
    ImGui::SameLine();ImGui::Checkbox("Gizmo",&view.gizmo_enabled);
    ImGui::SameLine();ImGui::SetNextItemWidth(85);ImGui::Combo("##gizmo mode",&view.gizmo_mode,"Move\0Rotate\0Scale\0");
    ImGui::SameLine();ImGui::Checkbox("Game frame",&view.game_frame);
    ImGui::SameLine();ImGui::Checkbox("Screen UI",&view.show_screen_ui);
    ImGui::SetItemTooltip("Show visible ScreenUi layouts, and the selected one, in the game frame as the game draws them.");
    if(tools_open) {
      ImGui::TextDisabled("Right-drag / Alt-left: orbit; middle / Shift-drag: pan; wheel: dolly.");
      ImGui::TextDisabled("Navigation is separate from the saved camera.");
      ImGui::BeginDisabled(!writable_);
      if(ImGui::BeginCombo("Place mesh",view.selected_mesh.empty()?"Choose imported mesh":view.selected_mesh.c_str())) {
        for(const auto &mesh:context.mesh_choices) if(ImGui::Selectable(mesh.c_str(),view.selected_mesh==mesh)) view.selected_mesh=mesh;
        ImGui::EndCombo();
      }
      ImGui::BeginDisabled(!suffix(view.selected_mesh,".mesh.json"));
      if(ImGui::Button("Place At View Target")) place_three_d(project,view.selected_mesh,0);
      ImGui::EndDisabled();
      if(ImGui::BeginCombo("Place sprite",view.selected_sprite.empty()?"Choose sprite asset":view.selected_sprite.c_str())) {
        for(const auto &asset:context.sprite_choices) if(ImGui::Selectable(asset.c_str(),view.selected_sprite==asset)) view.selected_sprite=asset;
        ImGui::EndCombo();
      }
      ImGui::BeginDisabled(view.selected_sprite.empty());if(ImGui::Button("Place Sprite3D")) place_three_d(project,view.selected_sprite,4);ImGui::EndDisabled();
      if(ImGui::BeginCombo("UI layout",view.selected_ui.empty()?"Choose UI layout":view.selected_ui.c_str())) {
        for(const auto &asset:context.ui_choices) if(ImGui::Selectable(asset.c_str(),view.selected_ui==asset)) view.selected_ui=asset;
        ImGui::EndCombo();
      }
      ImGui::BeginDisabled(view.selected_ui.empty());if(ImGui::Button("Place World UI")) place_three_d(project,view.selected_ui,5);
      ImGui::SameLine();if(ImGui::Button("Add Screen UI")) place_three_d(project,view.selected_ui,6);ImGui::EndDisabled();
      ImGui::SetItemTooltip("Full-screen menu over the game: visible, modal and dimming the world. Uncheck visible to open it from code or MENU.");
      if(ImGui::Button("Camera From View")) place_three_d(project,{},1);
      ImGui::SameLine();if(ImGui::Button("Directional Light")) place_three_d(project,{},2);
      ImGui::SameLine();if(ImGui::Button("Point Light")) place_three_d(project,{},3);
      ImGui::EndDisabled();
      if(ImGui::BeginCombo("Entity",selected_<scene_.objects().size()?scene_.objects()[selected_].key:"Select entity")) {
        for(uint32_t i=0;i<scene_.objects().size();++i) if(!scene_.objects()[i].prefab && ImGui::Selectable(scene_.objects()[i].key,selected_==i)) selected_=i;
        ImGui::EndCombo();
      }
      ImGui::SetNextItemWidth(ImGui::GetFontSize()*7);
      ImGui::DragFloat("Grid metres",&view.grid.spacing,.1f,.01f,1000.f,"%.2f");
      ImGui::TreePop();
    }
    if(!view.error.empty()) ImGui::TextWrapped("%s",view.error.c_str());
    if(!notice_.empty()) ImGui::TextWrapped("%s",notice_.c_str());
    sdk::Transform3D selected_transform;
    sdk::Affine3D selected_parent;
    const sdk::Transform3D *editable_transform=nullptr;
    if(writable_&&selected_<scene_.objects().size()&&scene_.objects()[selected_].source==0) {
      try {if(effective(scene_,selected_,registry_,selected_transform)&&!sdk::validate_transform3d(selected_transform)&&view.scene&&view.scene->parent_transform(selected_,selected_parent)) editable_transform=&selected_transform;}
      catch(const std::exception &exception) {notice_=exception.what();}
    }
    selected_=context.canvas(view,selected_,frame_key,pan_key,true,editable_transform,&selected_parent);
    const auto &transform=view.transform_result;
    if(transform.began&&view.gizmo_object<scene_.objects().size())
      std::snprintf(view.transform_key,sizeof(view.transform_key),"%s",scene_.objects()[view.gizmo_object].key);
    const auto transformed_object=view.gizmo_object;
    const bool same_object=transformed_object<scene_.objects().size()&&std::string_view(view.transform_key)==scene_.objects()[transformed_object].key;
    if(same_object&&(transform.changed||transform.cancelled)) {
      sdk::Transform3DValue value;sdk::Error3D error;
      if(!sdk::to_transform3d_value(transform.transform,value)&&view.scene&&view.scene->preview_transform(transformed_object,value,error)) {
        context.refresh_bounds(view);
      }
    }
    if(same_object&&transform.committed) {
      const auto &before=view.transform_start;const auto &after=transform.transform;
      const bool changed=before.x!=after.x||before.y!=after.y||before.z!=after.z||
        before.rotation_x!=after.rotation_x||before.rotation_y!=after.rotation_y||before.rotation_z!=after.rotation_z||before.rotation_w!=after.rotation_w||
        before.scale_x!=after.scale_x||before.scale_y!=after.scale_y||before.scale_z!=after.scale_z;
      if(changed&&!commit_three_d(transformed_object,"Transform3D",fields_of(after))) {
        sdk::Transform3DValue value;sdk::Error3D error;
        if(!sdk::to_transform3d_value(before,value)&&view.scene&&view.scene->preview_transform(transformed_object,value,error)) context.refresh_bounds(view);
      }
    }
    if(ImGui::BeginDragDropTarget()) {
      if(const auto *payload=ImGui::AcceptDragDropPayload("BLIT_MESH_PATH")) {
        if(writable_ && payload->DataSize>0) {
          const auto *data=static_cast<const char *>(payload->Data);size_t size=static_cast<size_t>(payload->DataSize);
          if(data[size-1]==0) --size;
          place_three_d(project,std::string_view(data,size),0);
        }
      }
      ImGui::EndDragDropTarget();
    }
  }
}
#endif
