#include "three_d_preview.hpp"
#ifndef __EMSCRIPTEN__
#include "animation_preview.hpp"
#include "scene_preview.hpp"
#include "scene_field_widgets.hpp"
#include "project.hpp"
#include "preview_image.hpp"
#include "three_d_grid.hpp"
#include "three_d_near_plane.hpp"
#include "three_d_zone_overlay.hpp"
#include "collision_tools_3d.hpp"
#include "prefab_scene.hpp"
#include "three_d_rotation.hpp"
#include "three_d_transform.hpp"
#include "three_d_game_frame.hpp"
#include "three_d_orientation.hpp"
#include "project_file_publication.hpp"
#include "project_paths.hpp"
#include "toolbar.hpp"
#include "frame_pacing.hpp"
#include "numeric_field.hpp"
#include <cstring>
#include "component_draft.hpp"
#include "component_help.hpp"
#include "documents.hpp"
#include "entity_placement.hpp"
#include "component_setup.hpp"
#include "ragdoll_inspector.hpp"
#include "shapes_3d.hpp"
#include "sky_inspector.hpp"
#include "scene_field_widgets.hpp"
#include <misc/cpp/imgui_stdlib.h>
#include "builtin_defaults.hpp"
#include "three_d_variant.hpp"
#include "asset_folders.hpp"
#include "vfx3d_starts.hpp"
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
    using namespace view3d;
    using V = Vec;
    float length(V a) { return std::sqrt(dot(a,a)); }
    V world(V p, const sdk::Affine3D &t) {return sdk::affine3d_point(t,p);}
    const sdk::ComponentInfo *type_named(const sdk::SceneDocument &doc, std::string_view name) {
      for(uint16_t i=0; const auto *type=doc.type(i); ++i) if(name==type->name) return type;
      return nullptr;
    }
    bool input_xyz(const char *label, float values[3], bool set_here) {
      field_label(label,0.0f,set_here);
      ImGui::PushID(label);
      const auto &style=ImGui::GetStyle();
      const float width=std::max(0.0f,(ImGui::GetContentRegionAvail().x-2.0f*style.ItemInnerSpacing.x)/3.0f);
      bool changed=false;
      for(int axis=0;axis<3;++axis) {
        if(axis) ImGui::SameLine(0,style.ItemInnerSpacing.x);
        ImGui::PushID(axis);
        float next=values[axis];
        if(numeric_edit<float>("##axis",sdk::FieldType::Float,values[axis],next,width)) {values[axis]=next;changed=true;}
        ImGui::PopID();
      }
      ImGui::PopID();
      return changed;
    }
    // Edits one numeric value stored in an inspector field's byte buffer. Commits write back with memcpy, so the
    // buffer does not have to be aligned for T.
    // A hint supplies the drag speed and range.
    template <class T> bool numeric_bytes(const char *id, char *bytes, sdk::FieldType type, float width, const FieldHint *hint) {
      T value{};
      std::memcpy(&value,bytes,sizeof(T));
      T next=value;
      if(!(hint?numeric_edit<T>(id,type,value,next,width,hint->speed,hint->minimum,hint->maximum):numeric_edit<T>(id,type,value,next,width))) return false;
      std::memcpy(bytes,&next,sizeof(T));
      return true;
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
        // A reference stays text in the document. As in SceneDocument::decode, its handle is left invalid.
        if(f.type==sdk::FieldType::Entity) continue;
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
        // Registries export a blank string default as "", which parse_value refuses and scene loading accepts.
        if(text && !*text && f.type==sdk::FieldType::String) {reinterpret_cast<char *>(&value)[f.offset]=0;continue;}
        if(text && !sdk::parse_value(f.type,text,reinterpret_cast<uint8_t *>(&value)+f.offset))
          throw std::runtime_error(std::string(native->name)+"."+f.name+" is invalid.");
      }
      out=value;
      return true;
    }
    template<class T> ComponentFields fields_of(const T &value) { return component_fields(value); }
    template<class T> ComponentFields changed_fields(const T &before, const T &after) {
      ComponentDraft<T> draft;
      draft.refresh(before);
      draft.value = after;
      return draft.changes();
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
    struct PickBillboard { uint32_t object; sdk::SceneBillboardKind3D kind; Bounds bounds; sdk::Vec3D corners[4]{}; };
    struct Navigation {
      V target{}; float yaw=.6f,pitch=.35f,distance=8;
      bool flat=false;
      // The scene that a flat view must hold between its clip planes.
      V middle{}; float radius=0;
      // The near plane may not lie beyond this depth, so that it cuts nothing off.
      float clear=std::numeric_limits<float>::max();
      void surround(const Bounds &b) {middle=b.valid?b.center():V{};radius=b.valid?b.radius():0;}
      sdk::Camera3DValue camera() const {return flat?view3d::flat_view(eye(),middle,radius):eye();}
      // Where the view looks from, also while it is flat.
      sdk::Camera3DValue eye() const {
        sdk::Camera3DValue c;
        c.target=target;
        c.position=add(target,mul({std::sin(yaw)*std::cos(pitch),std::sin(pitch),std::cos(yaw)*std::cos(pitch)},distance));
        if(std::fabs(std::sin(pitch))>.99f) c.up={0,0,pitch>0?-1.f:1.f};
        c.far_plane=1000000; c.near_plane=std::max(.01f,std::min(distance*near_share,clear));
        return c;
      }
      // With the near plane at this share of the distance, a surface that is looked at and one a few centimetres behind
      // it keep different depths, also far beyond.
      static constexpr float near_share=.05f;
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
      std::string key;
      uint64_t revision=UINT64_MAX,epoch=UINT64_MAX;
      ComponentDraft<sdk::Transform3D> transform;
      ComponentDraft<sdk::MeshRenderer3D> mesh;
      ComponentDraft<sdk::Camera3D> camera;
      ComponentDraft<sdk::Light3D> light;
      ComponentDraft<sdk::Motion3D> motion;
      ComponentDraft<sdk::Ragdoll3D> ragdoll;
      ComponentDraft<sdk::Sky3D> sky;
      SkyChoices sky_choices;
      ComponentDraft<sdk::Sprite3D> sprite;
      ComponentDraft<sdk::Ui3D> ui;
      bool has_transform=false,has_mesh=false,has_camera=false,has_light=false,has_motion=false,has_ragdoll=false,has_sky=false,has_sprite=false,has_ui=false,flat_scene=false;
      std::shared_ptr<const sdk::SpriteAsset3D> sprite_asset;
      std::string sprite_asset_path,sprite_error;
      bool sprite_attempted=false;
      template<class F> void each(F &&f) {
        if(has_transform) f(transform);
        if(has_mesh) f(mesh);
        if(has_camera) f(camera);
        if(has_light) f(light);
        if(has_motion) f(motion);
        if(has_ragdoll) f(ragdoll);
        if(has_sky) f(sky);
        if(has_sprite) f(sprite);
        if(has_ui) f(ui);
      }
      template<class F> void each(F &&f) const {
        if(has_transform) f(transform);
        if(has_mesh) f(mesh);
        if(has_camera) f(camera);
        if(has_light) f(light);
        if(has_motion) f(motion);
        if(has_ragdoll) f(ragdoll);
        if(has_sky) f(sky);
        if(has_sprite) f(sprite);
        if(has_ui) f(ui);
      }
    };
    // Calls visit(object, type) for each component on a placed entity that still misses something.
    template<class Visit> void each_unfinished(const sdk::SceneDocument &scene,const Visit &visit) {
      for(uint32_t i=0;i<scene.objects().size();++i) {
        const auto &object=scene.objects()[i];
        if(object.prefab) continue;
        for(auto c=object.first_component;c!=sdk::scene_end;c=scene.component(c).next) {
          const auto *type=scene.type(scene.component(c).type);
          if(type && component_need(scene,i,type->name)) visit(i,*type);
        }
      }
    }
    struct PreviewView {
      std::unique_ptr<PreviewScene3D> scene;
      PreviewImage image;
      Navigation navigation;
      std::vector<PickMesh> meshes;
      std::vector<PickBillboard> billboards;
      // Spot lights by object, for the cone of the selected one.
      std::map<uint32_t,sdk::Light3D> spots;
      Bounds bounds;
      ImVec2 left_start{};
      bool left_dragged=false;
      std::set<fs::path> dependencies;
      uint64_t revision=UINT64_MAX,epoch=UINT64_MAX,generation=UINT64_MAX;
      uint64_t queued_frame=UINT64_MAX;
      bool attempted=false, image_dirty=true,framed=false;
      std::string error;
      // The part of error that names unfinished components.
      std::string unfinished;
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
      int game_width=0,game_height=0;
      float view_aspect=0;
      OrientationGizmo3D orientation{};
      // Zone3D / Portal3D wireframes, collected for the overlay whenever the view is drawn.
      bool show_zones=true;
      // Particle effects move while this view is shown.
      bool play_particles=true;
      // An effect being edited is shown at this moment instead; below 0 in every other view.
      int64_t effect_time=-1;
      const sdk::Light3DValue *effect_spot=nullptr;
      std::string effect_name;
      bool effect_floor=true,effect_light=false;
      uint64_t particles_ms=0;
      AnimationPreview animation;
      std::vector<sdk::ZoneDebug3D> zone_boxes;
      // Game-sized screen-UI overlay, rebuilt only when this key changes.
      bool show_screen_ui=true;
      PreviewImage screen_ui;
      std::string screen_ui_error;
      uint64_t screen_ui_revision=UINT64_MAX,screen_ui_generation=UINT64_MAX;
      uint32_t screen_ui_selected=sdk::scene_end;
      int screen_ui_width=0,screen_ui_height=0;
    };
    void property_label(const char *label,float trailing_width=0.0f,const char *help=nullptr,bool set_here=false) {
      field_label(label,trailing_width,set_here);
      if(help) item_tooltip("%s",help);
    }
    bool asset_combo(const char *label,const std::vector<std::string> &choices,char *value,size_t capacity,bool allow_empty,
                     bool set_here,const char *empty_label="None",const char *help=nullptr) {
      bool changed=false;ImGui::PushID(label);property_label(label,0,help,set_here);
      if(begin_value_combo("##asset",*value?value:allow_empty?empty_label:"Choose asset")) {
        if(allow_empty && ImGui::Selectable(empty_label,!*value)) {value[0]=0;changed=true;}
        for(const auto &choice:choices) {
          const bool fits=choice.size()<capacity;
          ImGui::BeginDisabled(!fits);
          if(ImGui::Selectable(choice.c_str(),choice==value)) {std::copy(choice.begin(),choice.end(),value);value[choice.size()]=0;changed=true;}
          ImGui::EndDisabled();
          if(!fits) item_tooltip("Path exceeds the component's UTF-8 path capacity.");
        }
        ImGui::EndCombo();
      }
      ImGui::PopID();
      return changed;
    }
    // The Drop, Hit and Stand up buttons. They act on the running game's live component, so they work with unsaved
    // tuning and never touch the document.
    void ragdoll_buttons(RunningRagdolls &running,const sdk::SceneObject &object,const sdk::Ragdoll3D &tuning,bool has_animator,
                         const std::optional<RagdollHit> &hit,float &strength) {
      const std::string name=*object.name?object.name:object.key;
      const std::string blocker=!has_animator?"Add an Animator3D first."
        :object.prefab?"Place this prefab in the scene, then drop the placed entity.":running.blocker(name);
      ImGui::BeginDisabled(!blocker.empty());
      if(ImGui::Button("Drop")) running.drop(name,tuning);
      if(blocker.empty()) item_tooltip("Let this character fall in the running game, with the values shown here.\nNothing is saved.");
      ImGui::SameLine();
      if(ImGui::Button("Stand up")) running.stand_up(name);
      if(blocker.empty()) item_tooltip("Give this character back to its clip in the running game.");
      ImGui::BeginDisabled(!hit);
      if(ImGui::Button("Hit") && hit) running.hit(name,tuning,*hit,strength);
      if(blocker.empty() && hit) item_tooltip("Push this character at %s in the running game, the way this view looks.\n"
        "To hit another bone, turn on Skeleton below the view and click it.",hit->bone.c_str());
      ImGui::SameLine();
      ImGui::SetNextItemWidth(-1);
      slider_field("##strength",strength,0,20,"Strength %.1f m/s");
      if(blocker.empty()) item_tooltip("Speed the hit adds where it lands. Only for trying: it is not saved, and your code sets its own.");
      ImGui::EndDisabled();
      ImGui::EndDisabled();
      const auto status=running.status(name);
      const std::string_view message=blocker.empty()?status.empty()?std::string_view("Drop and Hit try these values in the running game, saved or not."):status:blocker;
      if(has_animator) wrapped_hint("%.*s",int(message.size()),message.data());
    }
    // `set_here` tells whether the entity itself sets a named field.
    template<class T,class SetHere> bool billboard_controls(T &value,const SetHere &set_here) {
      const auto help=[](const char *field) {return field_help(sdk::component_info<T>()->name,field);};
      bool changed=false;float dimensions[]{value.width,value.height};property_label("Size (metres)",0,nullptr,set_here("width")||set_here("height"));
      if(numeric_pair<float>("##size width","##size height",sdk::FieldType::Float,dimensions,.02f,0)) {value.width=dimensions[0];value.height=dimensions[1];changed=true;}
      float pivot[]{value.pivot_x,value.pivot_y};property_label("Pivot XY",0,"The point held at the entity's position. 0, 0 is the bottom left and 1, 1 the top right.",set_here("pivot_x")||set_here("pivot_y"));
      if(numeric_pair<float>("##pivot x","##pivot y",sdk::FieldType::Float,pivot,.01f,0,1)) {value.pivot_x=pivot[0];value.pivot_y=pivot[1];changed=true;}
      int mode=int(value.billboard);property_label("Facing",0,help("billboard"),set_here("billboard"));if(ImGui::Combo("##facing",&mode,"Fixed\0Upright billboard\0Camera billboard\0")) {value.billboard=decltype(value.billboard)(mode);changed=true;}
      int blend=int(value.blend);property_label("Transparency",0,help("blend"),set_here("blend"));if(ImGui::Combo("##blend",&blend,"Cutout\0Alpha blend\0")) {value.blend=decltype(value.blend)(blend);changed=true;}
      uint32_t opacity=value.opacity;property_label("Opacity",0,help("opacity"),set_here("opacity"));if(numeric_edit<uint32_t>("##opacity",sdk::FieldType::UInt32,value.opacity,opacity,-1.0f,1.0f,0,255)) {value.opacity=opacity;changed=true;}
      int cutoff=int(value.alpha_cutoff);property_label("Alpha cutoff",0,help("alpha_cutoff"),set_here("alpha_cutoff"));if(slider_field("##cutoff",cutoff,0,255)) {value.alpha_cutoff=uint32_t(cutoff);changed=true;}
      changed|=ImGui::Checkbox("Visible",&value.visible);changed|=ImGui::Checkbox("Lit",&value.lit);item_tooltip("%s",help("lit"));return changed;
    }
    // One swatch for three channels of a component, so a colour is one choice and one Undo step.
    bool color_swatch(const char *label,const char *id,uint32_t &r,uint32_t &g,uint32_t &b,bool set_here) {
      float rgb[]{float(std::min(r,255u))/255.f,float(std::min(g,255u))/255.f,float(std::min(b,255u))/255.f};
      field_label(label,0.0f,set_here);
      if(!color_edit_button(id,rgb)) return false;
      const auto byte=[](float channel) {return uint32_t(std::lround(std::clamp(channel,0.f,1.f)*255.f));};
      r=byte(rgb[0]);g=byte(rgb[1]);b=byte(rgb[2]);
      return true;
    }
    template<class T,class SetHere> bool tint_swatch(T &value,const SetHere &set_here) {
      return color_swatch("Color","##color",value.r,value.g,value.b,set_here("r")||set_here("g")||set_here("b"));
    }
    // What a mesh mirrors, next to its other appearance. Everything but the look only shows once it does something.
    template<class SetHere> bool reflection_controls(const std::vector<std::string> &images,sdk::MeshRenderer3D &value,const SetHere &set_here) {
      const auto help=[](const char *field) {return field_help("MeshRenderer3D",field);};
      const auto &look=*sdk::find_field(*sdk::component_info<sdk::MeshRenderer3D>(),"reflection");
      bool changed=false;
      property_label("Reflection",0,help("reflection"),set_here("reflection"));
      if(const auto choice=pick_field_choice(look,std::to_string(uint32_t(value.reflection)).c_str(),"##reflection")) {value.reflection=sdk::ReflectionLook3D(*choice);changed=true;}
      if(value.reflection==sdk::ReflectionLook3D::None) return changed;
      if(value.reflection==sdk::ReflectionLook3D::Picture)
        changed|=asset_combo("Reflected picture",images,value.reflection_picture,sizeof(value.reflection_picture),false,set_here("reflection_picture"),"",help("reflection_picture"));
      float strength=value.reflection_strength;
      property_label("Reflection strength",0,help("reflection_strength"),set_here("reflection_strength"));
      if(numeric_edit<float>("##reflection strength",sdk::FieldType::Float,value.reflection_strength,strength,-1.0f,.01f,0,1)) {value.reflection_strength=strength;changed=true;}
      changed|=color_swatch("Reflection tint","##reflection tint",value.reflection_r,value.reflection_g,value.reflection_b,
        set_here("reflection_r")||set_here("reflection_g")||set_here("reflection_b"));
      return changed;
    }
    // Whether the scene is seen through a flat camera, for which some settings have no meaning.
    bool flat_scene(const sdk::SceneDocument &doc,const nlohmann::json &registry) {
      for(uint32_t i=0;i<doc.objects().size();++i) {
        sdk::Camera3D camera;
        if(!doc.objects()[i].prefab && effective(doc,i,registry,camera) && camera.active) return camera.projection==sdk::Projection3D::Flat;
      }
      return false;
    }
  }

  namespace {
    // A list whose entries each explain themselves. Returns the chosen one, or -1.
    template<size_t N> int choice_combo(const char *id,const char *shown,int current,const char *const (&names)[N],const char *const (&helps)[N]) {
      int chosen=-1;
      if(!begin_value_combo(id,shown)) return chosen;
      for(int i=0;i<int(N);++i) {
        if(ImGui::Selectable(names[i],i==current)) chosen=i;
        item_tooltip("%s",helps[i]);
        if(i==current) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
      return chosen;
    }
    // Sky3D by what the author wants to see. Only fields that change something now are shown; `show_image` draws a
    // small picture of an image file.
    template<class SetHere,class ShowImage> bool sky_controls(const std::vector<std::string> &images,sdk::Sky3D &value,SkyChoices &choices,
                                                              const SetHere &set_here,const ShowImage &show_image) {
      const auto help=[](const char *field) {return field_help("Sky3D",field);};
      bool changed=false;
      const auto check=[&](const char *label,const char *field,bool &target) {
        changed|=ImGui::Checkbox(label,&target);item_tooltip("%s",help(field));
      };
      const auto number=[&](const char *label,const char *field,float &target,float speed,double low,double high) {
        property_label(label,0,help(field),set_here(field));ImGui::PushID(field);
        float next=target;
        if(numeric_edit<float>("##value",sdk::FieldType::Float,target,next,-1.0f,speed,low,high)) {target=next;changed=true;}
        ImGui::PopID();
      };
      const auto swatch=[&](const char *label,const char *id,const char *red,uint32_t &r,uint32_t &g,uint32_t &b) {
        changed|=color_swatch(label,id,r,g,b,set_here(red));item_tooltip("White keeps the normal colour. A strong colour replaces it.");
      };
      const auto time=[&] {
        number("Time of day (hours)","time",value.time,.02f,0,24);
        number("Day length (seconds)","day_seconds",value.day_seconds,1,0,1000000);
        number("Sunset direction (degrees)","sunset_yaw",value.sunset_yaw,1,-1000000,1000000);
      };
      choices.settle(value);
      check("Draw the sky","enabled",value.enabled);
      if(!value.enabled) return changed;

      const char *names[sky_preset_count],*helps[sky_preset_count];
      for(int i=0;i<sky_preset_count;++i) {names[i]=sky_presets[i].name;helps[i]=sky_presets[i].help;}
      const int preset=choices.choosing_picture||choices.choosing_shape?-1:matching_sky_preset(value);
      property_label("Preset",0,"Sets the time, colours and clouds in one step. A picture is switched off; Undo brings it back.");
      if(const int chosen=choice_combo("##preset",preset<0?"Custom":names[preset],preset,names,helps);chosen>=0) {choices.apply(value,sky_presets[chosen]);changed=true;}

      ImGui::SeparatorText("Background");
      static constexpr const char *backgrounds[]={"Built-in","Picture"};
      static constexpr const char *background_helps[]={"A sky for the time of day, in your colours.","Your own painted picture, all around the scene."};
      const auto background=choices.background(value);
      property_label("Type",0,"What fills the sky. Switching keeps the other one's values.",set_here("picture"));
      if(const int chosen=choice_combo("##background",backgrounds[int(background)],int(background),backgrounds,background_helps);chosen>=0) {
        choices.set_background(value,SkyBackground(chosen));changed=true;
      }
      const bool painted=choices.background(value)==SkyBackground::Picture;
      if(painted) {
        changed|=asset_combo("Sky picture",images,value.picture,sizeof(value.picture),false,set_here("picture"),"",help("picture"));
        if(*value.picture) show_image(value.picture);
        number("Starting angle (degrees)","picture_yaw",value.picture_yaw,1,-1000000,1000000);
        number("Turning speed (degrees/s)","picture_speed",value.picture_speed,.05f,-360,360);
        check("Smooth","picture_smooth",value.picture_smooth);
      } else {
        time();
        swatch("Sky tint","##sky tint","sky_r",value.sky_r,value.sky_g,value.sky_b);
        swatch("Horizon tint","##horizon tint","horizon_r",value.horizon_r,value.horizon_g,value.horizon_b);
        swatch("Ground tint","##ground tint","ground_r",value.ground_r,value.ground_g,value.ground_b);
      }

      // Clouds over a picture need the picture first.
      if(!painted || *value.picture) {
        ImGui::SeparatorText("Clouds");
        static constexpr const char *kinds[]={"None","Built-in","My shape"};
        static constexpr const char *kind_helps[]={"No moving clouds; the fastest.","Clouds the SDK makes.","Clouds in the shape of a small image of yours that repeats."};
        const auto kind=choices.clouds_shown(value);
        property_label("Type",0,"Clouds that drift across the sky, also over a picture.",set_here("clouds")||set_here("cloud_picture")||set_here("picture_clouds"));
        if(const int chosen=choice_combo("##clouds",kinds[int(kind)],int(kind),kinds,kind_helps);chosen>=0) {choices.set_clouds(value,SkyClouds(chosen));changed=true;}
        const auto shown=choices.clouds_shown(value);
        if(shown==SkyClouds::Shape) {
          changed|=asset_combo("Cloud shape",images,value.cloud_picture,sizeof(value.cloud_picture),false,set_here("cloud_picture"),"",help("cloud_picture"));
          if(*value.cloud_picture) show_image(value.cloud_picture);
        }
        if(shown!=SkyClouds::None) {
          // 0 is None, which the list above chooses.
          number("Amount","clouds",value.clouds,.005f,.01,1);
          number("Speed","cloud_speed",value.cloud_speed,.02f,-1000,1000);
          number("Size","cloud_size",value.cloud_size,.01f,.1,4);
          swatch("Cloud tint","##cloud tint","cloud_r",value.cloud_r,value.cloud_g,value.cloud_b);
          swatch("Shaded parts","##cloud shade","cloud_shade_r",value.cloud_shade_r,value.cloud_shade_g,value.cloud_shade_b);
          number("Edge softness","cloud_softness",value.cloud_softness,.005f,0,1);
          number("Detail","cloud_detail",value.cloud_detail,.005f,0,1);
        }
      }

      ImGui::SeparatorText("Light");
      // A picture looks the same at every hour, but the light still comes from the sun.
      if(painted) time();
      check("Sun lights the scene","drive_light",value.drive_light);
      number("Lens flare","lens_flare",value.lens_flare,.005f,0,1);
      return changed;
    }
  }

  struct ThreeDPreviewContext::Impl {
    explicit Impl(SDL_Renderer *r):renderer(r) {}
    SDL_Renderer *renderer;
    // One renderer session, shared by every view, at the size views currently render at.
    std::unique_ptr<PreviewSession3D> session;
    // The editor session's chosen size; 0x0 (Auto) follows the open project's saved 3D resolution.
    sdk::RenderProfile3D requested{};
    sdk::RenderProfile3D project_size{};
    // The project's mipmaps setting, and the one the session was created with.
    bool project_mipmaps=false,session_mipmaps=false;
    std::shared_ptr<sdk::ProjectAssets> assets;
    fs::path root;
    uint64_t generation=0;
    uint64_t frame=0;
    std::map<const ScenePreview *,PreviewView> scenes;
    // The scene drawn last; another one starts its animation preview over.
    const ScenePreview *shown_scene=nullptr;
    RunningRagdolls ragdolls;
    // Strength of the inspector's Hit, in metres per second. Never saved.
    float hit_strength=4;
    std::map<std::string,PreviewView,std::less<>> meshes,effects;
    // Each edit of an effect gets a name of its own, because loaded assets are kept by name.
    uint64_t effect_names=0;
    std::vector<PreviewImage> retired;
    // Small pictures of image files for the inspector.
    struct Thumbnail {uint64_t generation=UINT64_MAX;PreviewImage image;std::string error;};
    std::map<std::string,Thumbnail,std::less<>> thumbnails;
    void show_thumbnail(const char *path) {
      auto &entry=thumbnails[path];
      if(entry.generation!=generation) {
        entry.generation=generation;
        if(entry.image.texture) retired.push_back(std::move(entry.image));
        try {
          const auto source=assets->image(path);
          const auto size=source->surface.bounds;
          entry.error=entry.image.load_rgba(renderer,source->pixels.get(),size.w,size.h);
        } catch(const std::exception &error) {entry.error=error.what();}
      }
      if(!entry.image.texture) {wrapped_hint("%s",entry.error.c_str());return;}
      // Under the list it belongs to.
      ImGui::SetCursorScreenPos({std::max(ImGui::GetItemRectMin().x,ImGui::GetCursorScreenPos().x),ImGui::GetCursorScreenPos().y});
      const float scale=std::min(ImGui::GetContentRegionAvail().x/float(entry.image.width),ImGui::GetFontSize()*5/float(entry.image.height));
      const ImVec2 size(float(entry.image.width)*scale,float(entry.image.height)*scale);
      ImGui::Image(reinterpret_cast<ImTextureID>(entry.image.texture.get()),size);
      item_tooltip("%s, %d x %d pixels",path,entry.image.width,entry.image.height);
    }
    std::vector<uint32_t> surface_pixels;
    std::vector<uint8_t> rgba;
    std::unique_ptr<blit::Surface> surface;
    std::vector<std::string> mesh_choices,material_choices,sprite_choices,ui_choices,texture_choices;
    bool choices_ready=false;
    ThreeDFrameTiming timing{};
    bool profiling=SDL_getenv("BLIT_EDITOR_PROFILE")!=nullptr;
    void project(const fs::path &new_root) {
      if(assets && root==new_root) return;
      root=new_root; assets=std::make_shared<sdk::ProjectAssets>(root);++generation;choices_ready=false;
    }
    sdk::RenderProfile3D automatic_size() const noexcept {return project_size.selected()?project_size:default_preview_size3d();}
    sdk::RenderProfile3D target_size() const noexcept {return requested.selected()?requested:automatic_size();}
    sdk::RenderProfile3D active_size() const noexcept {return session?session->size():target_size();}
    PreviewScene3D &scene(PreviewView &v) {
      if(!session) {session=create_preview_session3d(target_size(),project_mipmaps);session_mipmaps=project_mipmaps;}
      if(!v.scene) v.scene=session->create_scene();
      return *v.scene;
    }
    // A new target size or mipmaps setting swaps the session: every view drops its scene and image, the old renderer is
    // destroyed before any view creates the new one, and the views prepare again from the same loaded project assets.
    void follow_project() {
      const auto target=target_size(),current=active_size();
      if(target.width==current.width && target.height==current.height && (!session || session_mipmaps==project_mipmaps)) return;
      const auto release=[&](PreviewView &v) {
        v.scene.reset();v.image_dirty=true;
        if(v.image.texture) retired.push_back(std::move(v.image));
      };
      for(auto &entry:scenes) release(entry.second);
      for(auto &entry:meshes) release(entry.second);
      for(auto &entry:effects) release(entry.second);
      session.reset();surface.reset();++generation;
    }
    void use(const Project &value) {
      project(value.root());project_size=value.render_profile3d();
      project_mipmaps=value.render_settings().mipmaps.value_or(false);follow_project();
    }
    void choices() {
      if(choices_ready) return;
      choices_ready=true;mesh_choices.clear();material_choices.clear();sprite_choices.clear();ui_choices.clear();texture_choices.clear();
      std::error_code error;
      fs::recursive_directory_iterator it(root,fs::directory_options::skip_permission_denied,error),end;
      for(;!error && it!=end;it.increment(error)) {
        if(it->is_symlink(error)) {if(it->is_directory(error)) it.disable_recursion_pending();continue;}
        if(it->is_directory(error)) {
          const auto name=it->path().filename().u8string();
          if(!name.empty() && (name[0]=='.' || skip_directory(name) || name=="generated" || name=="Runtime")) it.disable_recursion_pending();
          continue;
        }
        if(!it->is_regular_file(error)) continue;
        const auto name=it->path().lexically_relative(root).generic_u8string();
        if(project_file_has_suffix(name,".mesh.json")) mesh_choices.push_back(name);
        else if(project_file_has_suffix(name,".material.json")) material_choices.push_back(name);
        else if(project_file_has_suffix(name,".sprite.json")) sprite_choices.push_back(name.substr(0,name.size()-12));
        else if(project_file_has_suffix(name,".ui.json")) ui_choices.push_back(name);
        else if(project_file_has_suffix(name,".png") || project_file_has_suffix(name,".jpg") || project_file_has_suffix(name,".jpeg")) texture_choices.push_back(name);
      }
      std::sort(mesh_choices.begin(),mesh_choices.end());std::sort(material_choices.begin(),material_choices.end());
      std::sort(sprite_choices.begin(),sprite_choices.end());std::sort(ui_choices.begin(),ui_choices.end());
      std::sort(texture_choices.begin(),texture_choices.end());
    }
    void dependency(PreviewView &v,std::string_view name) {
      if(!name.empty()) v.dependencies.insert(assets->path(name));
    }
    void material_dependencies(PreviewView &v,std::string_view name) {
      if(name.empty()) return;
      dependency(v,name);
      const auto json=assets->json(name);
      for(const char *field:{"texture","reflection_picture"})
        if(const auto image=json->find(field);image!=json->end() && image->is_string()) dependency(v,image->get_ref<const std::string &>());
    }
    void mesh_dependencies(PreviewView &v,std::string_view name) {
      dependency(v,name);
      const auto json=assets->json(name);
      for(const auto &primitive:json->at("primitives"))
        if(const auto material=primitive.find("material");material!=primitive.end() && material->is_string())
          material_dependencies(v,material->get_ref<const std::string &>());
    }
    void effect_dependencies(PreviewView &v,const nlohmann::json &effect) {
      if(const auto audio=effect.find("audio");audio!=effect.end() && audio->is_string()) dependency(v,audio->get_ref<const std::string &>());
      for(const auto &layer:effect.value("layers",nlohmann::json::array())) {
        if(const auto name=layer.find("texture");name!=layer.end()) dependency(v,name->get<std::string>());
        if(const auto name=layer.find("mesh");name!=layer.end()) mesh_dependencies(v,name->get<std::string>());
        if(const auto name=layer.find("sprite");name!=layer.end()) {
          const auto stem=name->get<std::string>();
          dependency(v,stem+".sprite.json");dependency(v,assets->sprite(stem)->clips.image);
        }
      }
    }
    void describe(PreviewView &v,const sdk::SceneDocument &doc,const nlohmann::json &registry,PreviewScene3D &prepared,bool include_sources=true) {
      v.meshes.clear();v.billboards.clear();v.spots.clear();v.bounds={};v.dependencies.clear();
      if(include_sources) for(const auto &source:doc.sources()) dependency(v,source.path);
      for(uint32_t i=0;i<doc.objects().size();++i) {
        if(doc.objects()[i].prefab) continue;
        if(sdk::Vfx3D effect;effective(doc,i,registry,effect)&&*effect.asset) {
          dependency(v,effect.asset);effect_dependencies(v,*assets->json(effect.asset));
        }
        sdk::Collider3D collider;
        if(effective(doc,i,registry,collider)&&*collider.convex_mesh) mesh_dependencies(v,collider.convex_mesh);
        if(sdk::Light3D light;effective(doc,i,registry,light)&&light.kind==sdk::LightKind3D::Spot) v.spots[i]=light;
        sdk::Sprite3D sprite;sdk::Ui3D panel;sdk::Decal3D decal;sdk::LightBeam3D beam;sdk::Water3D water;
        if(sdk::Sky3D sky;effective(doc,i,registry,sky)) {dependency(v,sky.picture);dependency(v,sky.cloud_picture);}
        const bool sprite_present=effective(doc,i,registry,sprite)&&*sprite.asset;
        const bool ui_present=effective(doc,i,registry,panel)&&*panel.asset;
        const bool decal_present=effective(doc,i,registry,decal)&&*decal.texture;
        if(decal_present) dependency(v,decal.texture);
        if(sprite_present) {
          dependency(v,std::string(sprite.asset)+".sprite.json");
          const auto asset=assets->sprite3d(sprite.asset);dependency(v,asset->sprite->clips.image);
        }
        if(ui_present) {
          dependency(v,panel.asset);const auto layout=assets->json(panel.asset);
          if(const auto font=layout->find("font");font!=layout->end()&&font->is_string()&&!font->get_ref<const std::string&>().empty()) dependency(v,font->get_ref<const std::string&>());
        }
        const auto include=[&](sdk::SceneBillboardKind3D kind) {
          sdk::Vec3D corners[4];
          if(!prepared.billboard_corners(i,kind,v.navigation.camera(),corners)) throw std::runtime_error("Cannot resolve billboard bounds.");
          PickBillboard pick{i,kind,{}};std::copy(std::begin(corners),std::end(corners),pick.corners);for(const auto corner:corners) {pick.bounds.include(corner);v.bounds.include(corner);}
          v.billboards.push_back(pick);
        };
        if(sprite_present&&sprite.visible) include(sdk::SceneBillboardKind3D::Sprite);
        if(ui_present&&panel.visible) include(sdk::SceneBillboardKind3D::Ui);
        if(decal_present&&decal.visible) include(sdk::SceneBillboardKind3D::Decal);
        if(effective(doc,i,registry,beam)&&beam.visible) include(sdk::SceneBillboardKind3D::Beam);
        if(effective(doc,i,registry,water)&&water.visible) include(sdk::SceneBillboardKind3D::Water);
        sdk::Transform3D transform; sdk::MeshRenderer3D renderer;
        if(!effective(doc,i,registry,transform) || !effective(doc,i,registry,renderer) || !*renderer.mesh) continue;
        if(const auto *error=sdk::validate_transform3d(transform)) throw std::runtime_error(error);
        mesh_dependencies(v,renderer.mesh);material_dependencies(v,renderer.material);dependency(v,renderer.texture);dependency(v,renderer.reflection_picture);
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
      v.navigation.surround(v.bounds);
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
        std::copy(std::begin(corners),std::end(corners),billboard.corners);
        for(const auto corner:corners) {billboard.bounds.include(corner);v.bounds.include(corner);}
      }
      v.navigation.surround(v.bounds);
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
      if(!scene(v).prepare(doc,assets,error)) {
        scene(v).finish(false);v.error=std::string(error.file)+(*error.file?": ":"")+error.message;return false;
      }
      try {describe(description,doc,registry,scene(v),include_sources);}
      catch(const std::exception &e) {scene(v).finish(false);v.error=e.what();return false;}
      scene(v).finish(true);
      v.meshes=std::move(description.meshes);
      v.billboards=std::move(description.billboards);
      v.spots=std::move(description.spots);
      v.bounds=description.bounds;
      v.dependencies=std::move(description.dependencies);
      v.navigation=description.navigation;
      v.framed=description.framed;
      v.image_dirty=true;
      v.error.clear();return true;
    }
    // Moves the near plane as far out as the surfaces in the picture allow. Particles and ropes do not count.
    void place_near_plane(PreviewView &v) const {
      auto &navigation=v.navigation;
      navigation.clear=std::numeric_limits<float>::max();
      if(navigation.flat) return;
      const auto eye=navigation.eye();
      view3d::NearestSurface surface(eye,v.view_aspect>0?v.view_aspect:1,eye.near_plane);
      for(const auto &pick:v.meshes) {
        if(!pick.bounds.valid) continue;
        if(!pick.mesh->skin.empty()) {
          // An animated mesh leaves the pose its bounds were measured in.
          const float room=pick.bounds.radius();
          surface.include_box(sub(pick.bounds.lo,{room,room,room}),add(pick.bounds.hi,{room,room,room}));
          continue;
        }
        if(!surface.could_hide(pick.bounds.lo,pick.bounds.hi)) continue;
        for(const auto &primitive:pick.mesh->primitives)
          for(size_t i=0;i+2<primitive.indices.size();i+=3) {
            V corners[3];
            for(size_t k=0;k<3;++k) corners[k]=world(pick.mesh->vertices[primitive.indices[i+k]].position,pick.transform);
            surface.include(corners);
          }
      }
      for(const auto &pick:v.billboards) surface.include(pick.corners);
      // The effect view draws its floor without listing it.
      if(!v.effect_name.empty() && v.effect_floor) surface.include<4>({{-4,0,-4},{-4,0,4},{4,0,4},{4,0,-4}});
      navigation.clear=surface.depth()*.9f;
    }
    void render(PreviewView &v) {
      if(!v.image_dirty || !v.scene) return;
      const auto size=session->size();
      const int width=size.width,height=size.height;
      if(!surface) {
        surface_pixels.resize((size_t(width)*height+1)/2);
        rgba.resize(size_t(width)*height*4);
        surface=std::make_unique<blit::Surface>(reinterpret_cast<uint8_t *>(surface_pixels.data()),blit::PixelFormat::RGB565,blit::Size(width,height));
      }
      sdk::Error3D error;
      place_near_plane(v);
      auto camera=v.navigation.camera();
      camera.aspect_ratio=v.view_aspect;
      const auto started=profiling?SDL_GetPerformanceCounter():0;
      if(!v.scene->render(*surface,error,&camera)) {v.render_error=session->error_text(error);v.image_dirty=false;return;}
      const auto rendered=profiling?SDL_GetPerformanceCounter():0;
      if(profiling) {timing.raster_us+=(rendered-started)*1000000/SDL_GetPerformanceFrequency();++timing.passes;}
      const auto *pixels=reinterpret_cast<const uint16_t *>(surface_pixels.data());
      for(size_t i=0;i<size_t(width)*height;++i) {
        // SDK RGB565 has red LOW, unlike SDL RGB565.
        const auto p=pixels[i];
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
    uint32_t canvas(PreviewView &v,uint32_t selected,ImGuiKey frame_key,ImGuiKey pan_key,bool selection_enabled,const sdk::Transform3D *transform=nullptr,const sdk::Affine3D *parent=nullptr,bool mouse_taken=false) {
      ImVec2 available=ImGui::GetContentRegionAvail();
      available.y-=v.animation.controls_height();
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
      if(hovered && !io.WantTextInput) {
        if(ImGui::IsKeyPressed(ImGuiKey_W)) v.gizmo_mode=0;
        if(ImGui::IsKeyPressed(ImGuiKey_E)) v.gizmo_mode=1;
        if(ImGui::IsKeyPressed(ImGuiKey_R)) v.gizmo_mode=2;
      }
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
      const bool captured=mouse_taken||orientation.captured||v.transform_result.captured;
      v.animation.hover(projection,io.MousePos,hovered&&!captured);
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
          const auto basis=view3d::camera_basis(camera);const V right=basis.right,up=basis.up;
          const float scale=2*v.navigation.distance*std::tan(camera.fov_degrees*pi/360)/size.y;
          v.navigation.target=add(v.navigation.target,add(mul(right,-io.MouseDelta.x*scale),mul(up,io.MouseDelta.y*scale)));
          v.image_dirty=true;
        } else if(ImGui::IsMouseDown(ImGuiMouseButton_Right) || (ImGui::IsMouseDown(ImGuiMouseButton_Left) && io.KeyAlt)) {
          v.navigation.yaw-=io.MouseDelta.x*.008f;v.navigation.pitch=std::clamp(v.navigation.pitch+io.MouseDelta.y*.008f,-1.55f,1.55f);v.image_dirty=true;
        }
      }
      if(!captured && selection_enabled && hovered && ImGui::IsMouseHoveringRect(top,{top.x+size.x,top.y+size.y}) && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !io.KeyAlt && !io.KeyShift && !ImGui::IsKeyDown(pan_key) && !v.left_dragged && !v.animation.click()) {
        auto camera=v.navigation.camera();camera.aspect_ratio=aspect;
        sdk::ScenePick3D hit;sdk::Error3D error;
        selected=scene(v).pick(camera,io.MousePos.x-top.x,io.MousePos.y-top.y,uint16_t(size.x),uint16_t(size.y),hit,error)?hit.document_index:sdk::scene_end;
        if(error!=sdk::Error3D::None) v.error=session->error_text(error);
      }
      if(v.image_dirty&&!v.billboards.empty()) refresh_bounds(v);
      if(v.play_particles && v.scene && v.effect_time<0) {
        // A view that was hidden for a while carries on instead of catching up.
        constexpr uint64_t longest_step_ms=100;
        constexpr double frame_ms=1000.0/30;
        const uint64_t now=SDL_GetTicks64();
        if(v.scene->preview_particles(uint32_t(std::min(now-v.particles_ms,longest_step_ms)))) {v.image_dirty=true;request_frame(frame_ms);}
        v.particles_ms=now;
      }
      render(v);
      draw->AddRectFilled(origin,{origin.x+available.x,origin.y+available.y},IM_COL32(32,39,52,255));
      if(v.image.texture) {
        draw->AddImage(reinterpret_cast<ImTextureID>(v.image.texture.get()),top,{top.x+size.x,top.y+size.y});
        v.queued_frame=frame;
      }
      if(v.effect_spot) {
        const auto &l=*v.effect_spot;
        draw_spot_cone3d(draw,projection,{l.position,l.direction,{},l.range,l.intensity,l.angle,l.softness});
      }
      draw_grid3d(draw,{v.navigation.camera(),top,size},v.grid);
      v.animation.draw_skeleton(draw,{v.navigation.camera(),top,size});
      // Rooms and doors, drawn as the exact boxes the visibility pass tested so the overlay
      // cannot disagree with the renderer. The view's own camera is the question being asked,
      // which is what an author orbiting around a level wants answered.
      if(v.show_zones && v.scene) {
        auto zones_camera=v.navigation.camera();
        zones_camera.aspect_ratio=aspect;
        if(v.zone_boxes.size()<128) v.zone_boxes.resize(128);
        const auto written=v.scene->zone_debug(&zones_camera,v.zone_boxes.data(),v.zone_boxes.size());
        draw_zone_overlay3d(draw,projection,v.zone_boxes.data(),written,selected);
      }
      if(const auto spot=v.spots.find(selected);spot!=v.spots.end() && v.scene) {
        // The live pose, so the cone follows the gizmo while it is dragged.
        sdk::Affine3D pose;
        const auto &light=spot->second;
        if(v.scene->world_transform(selected,pose))
          draw_spot_cone3d(draw,projection,{{pose.m[3],pose.m[7],pose.m[11]},{-pose.m[2],-pose.m[6],-pose.m[10]},
                                            {},light.range,light.intensity,light.angle,light.softness});
      }
      ImVec2 game_start,game_end;
      if(v.show_screen_ui && v.screen_ui.texture && game_frame_rect3d({v.navigation.camera(),top,size},v.game_width,v.game_height,game_start,game_end))
        draw->AddImage(reinterpret_cast<ImTextureID>(v.screen_ui.texture.get()),game_start,game_end);
      draw_game_frame3d(draw,{v.navigation.camera(),top,size},v.game_frame,v.game_width,v.game_height);
      draw->AddRect(origin,{origin.x+available.x,origin.y+available.y},IM_COL32(90,100,120,255));
      if(!v.render_error.empty()) draw->AddText({top.x+8,top.y+8},IM_COL32(255,180,100,255),v.render_error.c_str());
      else if(v.show_screen_ui && !v.screen_ui_error.empty()) draw->AddText({top.x+8,top.y+8},IM_COL32(255,180,100,255),v.screen_ui_error.c_str());
      const auto selection_bounds=object_bounds(v,selected);
      ImVec2 selection_center;
      if(selected!=sdk::scene_end&&selection_bounds.valid&&view3d::Projection(projection).project(selection_bounds.center(),selection_center)) {
        draw->PushClipRect(top,{top.x+size.x,top.y+size.y},true);
        draw->AddCircle(selection_center,8,IM_COL32(255,200,70,255),16,2);draw->PopClipRect();
      }
      draw->ChannelsMerge();
      return selected;
    }
  };

  ThreeDPreviewContext::ThreeDPreviewContext(SDL_Renderer *renderer):impl_(std::make_unique<Impl>(renderer)) {}
  ThreeDPreviewContext::~ThreeDPreviewContext()=default;
  void ThreeDPreviewContext::finish_frame() {impl_->retired.clear();impl_->timing={};++impl_->frame;}
  ThreeDFrameTiming ThreeDPreviewContext::frame_timing() const noexcept {return impl_->timing;}
  RunningRagdolls &ThreeDPreviewContext::running_ragdolls() {return impl_->ragdolls;}
  void ThreeDPreviewContext::set_viewport_size(sdk::RenderProfile3D size) {impl_->requested=size;impl_->follow_project();}
  sdk::RenderProfile3D ThreeDPreviewContext::viewport_size() const noexcept {return impl_->requested;}
  void ThreeDPreviewContext::draw_viewport_size_menu(const Project &project) {
    if(!ImGui::BeginMenu("Viewport resolution")) return;
    impl_->project_size=project.render_profile3d();
    const auto requested=impl_->requested;
    const auto automatic="Auto ("+sdk::render_profile3d_key(impl_->automatic_size())+")";
    if(ImGui::MenuItem(automatic.c_str(),nullptr,!requested.selected())) set_viewport_size({});
    item_tooltip("Render 3D viewports at the project's 3D Resolution setting.");
    for(const auto size:sdk::render_profiles3d) {
      const auto key=sdk::render_profile3d_key(size);
      if(ImGui::MenuItem(key.c_str(),nullptr,requested.width==size.width && requested.height==size.height)) set_viewport_size(size);
    }
    ImGui::EndMenu();
  }
  void ThreeDPreviewContext::refresh_file_lists() {impl_->choices_ready=false;}
  void ThreeDPreviewContext::invalidate(bool textures) {
    auto assets=impl_->assets;
    if(!impl_->root.empty()) assets=std::make_shared<sdk::ProjectAssets>(impl_->root);
    impl_->assets=std::move(assets);
    ++impl_->generation;impl_->choices_ready=false;
    const auto reset=[&](PreviewView &v) {
      if(textures && v.image.texture) impl_->retired.push_back(std::move(v.image));
      if(textures && v.screen_ui.texture) impl_->retired.push_back(std::move(v.screen_ui));
      v.image_dirty=true;v.attempted=false;
      for(auto &[index,inspector]:v.inspectors) {inspector.sprite_asset.reset();inspector.sprite_attempted=false;}
    };
    for(auto &entry:impl_->scenes) reset(entry.second);
    for(auto &entry:impl_->meshes) reset(entry.second);
    for(auto &entry:impl_->effects) reset(entry.second);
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
    for(const auto &entry:impl_->effects) if(entry.second.dependencies.count(canonical)) return true;
    return false;
  }

  void ThreeDPreviewContext::draw_mesh(const Project &project,std::string_view descriptor) {
    impl_->use(project);
    auto found=impl_->meshes.find(descriptor);
    if(found==impl_->meshes.end()) found=impl_->meshes.try_emplace(std::string(descriptor)).first;
    auto &view=found->second;
    const auto size=impl_->active_size();
    view.game_width=size.width;view.game_height=size.height;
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
    if(compact_button("Frame Mesh")) {view.navigation.frame(view.bounds);view.image_dirty=true;}
    item_tooltip("Right-drag or Alt-left: orbit. Middle/Shift-drag: pan. Wheel: dolly.");
    ImGui::SameLine();
    if(!view.error.empty()) ImGui::TextWrapped("%s",view.error.c_str());
    if(ImGui::TreeNode("Dependencies")) {for(const auto &file:view.dependencies) ImGui::TextWrapped("%s",file.lexically_relative(project.root()).generic_u8string().c_str());ImGui::TreePop();}
    impl_->canvas(view,sdk::scene_end,ImGuiKey_F,ImGuiKey_Space,false);
  }

  void ThreeDPreviewContext::forget_effect(std::string_view path) {
    const auto it=impl_->effects.find(path);if(it==impl_->effects.end()) return;
    if(impl_->assets && !it->second.effect_name.empty()) impl_->assets->substitute(it->second.effect_name,{});
    if(it->second.image.texture) impl_->retired.push_back(std::move(it->second.image));
    impl_->effects.erase(it);
  }

  namespace {
    constexpr const char *effect_floor_mesh="effect-preview-floor.mesh.json",*effect_floor_dark="effect-preview-dark.material.json",
                         *effect_floor_light="effect-preview-light.material.json";
    // Small squares, because a point light gives each one a single brightness.
    std::string effect_floor() {
      constexpr int cells=32;
      auto vertices=nlohmann::json::array(),indices=nlohmann::json::array();
      for(int z=0;z<=cells;++z) for(int x=0;x<=cells;++x) vertices.push_back({(x-cells/2)*.25,0,(z-cells/2)*.25,0,1,0,0,0});
      for(int z=0;z<cells;++z) for(int x=0;x<cells;++x) {
        const int a=z*(cells+1)+x,b=a+cells+1;
        for(const int corner:{a,b,a+1,a+1,b,b+1}) indices.push_back(corner);
      }
      return nlohmann::json{{"version",1},{"vertices",vertices},{"primitives",{{{"indices",indices}}}}}.dump();
    }
  }

  EffectResult3D ThreeDPreviewContext::draw_effect(const Project &project,const EffectView3D &effect) {
    auto &context=*impl_;context.use(project);
    if(effect.reload) invalidate();
    auto found=context.effects.find(effect.path);
    if(found==context.effects.end()) {
      found=context.effects.try_emplace(std::string(effect.path)).first;
      found->second.grid.enabled=false;
      found->second.navigation.pitch=.3f;
      found->second.framed=true;
    }
    auto &view=found->second;
    const auto size=context.active_size();
    view.game_frame=false;view.show_zones=false;view.gizmo_enabled=false;
    const float reach=std::clamp(effect.reach,.2f,200.0f);
    view.bounds={};view.bounds.include({-reach*.35f,0,-reach*.35f});view.bounds.include({reach*.35f,reach*.6f,reach*.35f});
    if(effect.fit || !view.attempted) {view.navigation.frame(view.bounds);view.image_dirty=true;}
    if(!view.attempted || view.generation!=context.generation || view.revision!=effect.revision || view.effect_floor!=effect.floor || view.effect_light!=effect.bright) {
      view.attempted=true;view.generation=context.generation;view.revision=effect.revision;view.effect_floor=effect.floor;view.effect_light=effect.bright;
      try {
        if(!view.effect_name.empty()) context.assets->substitute(view.effect_name,{});
        view.effect_name="effect-preview-"+std::to_string(++context.effect_names)+".vfx3d.json";
        context.assets->substitute(view.effect_name,*effect.text);
        if(effect.floor) {
          context.assets->substitute(effect_floor_mesh,effect_floor());
          context.assets->substitute(effect_floor_dark,"{\"version\":1,\"color\":[70,74,82]}");
          context.assets->substitute(effect_floor_light,"{\"version\":1,\"color\":[200,205,212]}");
        }
        std::string text="scene 1 EffectPreview\nentity effect\n  Transform3D\n  Vfx3D asset="+view.effect_name+
          "\nentity light\n  Transform3D rotation_x=-0.45 rotation_y=0.25 rotation_w=0.857\n  Light3D intensity="+(effect.bright?"0.9":"0.35")+" ambient=0.35\n";
        if(effect.floor) text+=std::string("entity floor\n  Transform3D\n  MeshRenderer3D lighting=1 mesh=")+effect_floor_mesh+" material="+(effect.bright?effect_floor_light:effect_floor_dark)+"\n";
        sdk::SceneDocument doc(sdk::SceneLimits{});sdk::SceneError error;
        if(!sdk::read_scene(doc,text,"preview.scene",{},error)) throw std::runtime_error(error.message);
        auto &scene=context.scene(view);
        if(!scene.prepare(doc,context.assets,error)) {
          scene.finish(false);
          // The name in the message is the temporary one.
          throw std::runtime_error((*error.file && view.effect_name!=error.file?std::string(error.file)+": ":std::string())+error.message);
        }
        scene.finish(true);
        view.error.clear();view.dependencies.clear();
        context.dependency(view,effect.path);context.effect_dependencies(view,nlohmann::json::parse(*effect.text));
      } catch(const std::exception &error) {view.error=error.what();}
      view.image_dirty=true;view.effect_time=-1;
    }
    if(view.scene && view.effect_time!=int64_t(effect.time_ms)) {
      view.effect_time=effect.time_ms;
      view.scene->preview_effect(0,effect.time_ms);
      view.image_dirty=true;
    }
    view.effect_time=effect.time_ms;
    view.effect_spot=effect.spot;
    context.canvas(view,sdk::scene_end,ImGuiKey_F,ImGuiKey_Space,false);
    view.effect_spot=nullptr;
    EffectResult3D result;
    result.error=view.error;
    if(view.scene && view.error.empty()) {
      const auto counts=view.scene->effect_counts();
      result.particles=counts.particles;
      const auto in_320x240=[&](uint32_t pixels) {return uint32_t(uint64_t(pixels)*(320*240)/(uint64_t(size.width)*size.height));};
      result.pixels=in_320x240(counts.pixels);result.image_pixels=in_320x240(counts.image_pixels);
      result.triangles=counts.triangles;
    }
    return result;
  }

  bool ScenePreview::refresh_three_d() {
    auto &context=*three_d_context_->impl_;context.project(maps_.root_);auto &view=context.scenes[this];
    if(!view.attempted || view.revision!=revision_ || view.epoch!=three_d_epoch_ || view.generation!=context.generation) {
      view.attempted=true;view.revision=revision_;view.epoch=three_d_epoch_;view.generation=context.generation;
      if(!context.prepare(view,scene_,registry_)) {
        // The renderer names one problem, sometimes in its own terms. List what is unfinished, so it can be found.
        std::string names;unsigned more=0;
        each_unfinished(scene_,[&](uint32_t i,const sdk::ComponentInfo &type) {
          if(names.size()>120) ++more;
          else names+=(names.empty()?"":", ")+std::string(scene_.objects()[i].key)+" ("+type.name+")";
        });
        view.unfinished=names.empty()?names:"Unfinished: "+names+(more?" and "+std::to_string(more)+" more":std::string())+".";
        if(!names.empty()) view.error=view.unfinished+"\n"+view.error;
      } else view.unfinished.clear();
    }
    return view.error.empty();
  }

  std::string ScenePreview::unfinished() {
    return !three_d_context_ || refresh_three_d()?std::string():three_d_context_->impl_->scenes[this].unfinished;
  }

  bool ScenePreview::prepared_world_transform(uint32_t object,sdk::Affine3D &output) {
    if(!three_d_context_ || !three_d()) return false;
    try {
      return refresh_three_d() && three_d_context_->impl_->scenes[this].scene->world_transform(object,output);
    } catch(const std::exception &) { return false; }
  }

  // Prepares the edited scene. Refuses an edit that breaks a working scene, but lets one through when the scene did
  // not prepare before it or the component is still missing something: otherwise a component that needs two files, or
  // one broken entity, would refuse the very edits that repair it. The viewport then shows what is still wrong.
  bool ScenePreview::accept_three_d_edit(uint32_t index,std::string_view name,bool was_ready,bool &prepared,sdk::SceneError &error) {
    const bool unfinished=component_need(scene_,index,name).has_value();
    prepared=validate_three_d_edit(index,name,error);
    if(!prepared) return unfinished;
    try {
      auto &context=*three_d_context_->impl_;auto &target=context.scene(context.scenes[this]);
      prepared=target.prepare(scene_,context.assets,error);target.finish(prepared);
    } catch(const std::exception &failure) {prepared=false;std::snprintf(error.message,sizeof(error.message),"%s",failure.what());}
    return prepared || !was_ready || unfinished;
  }

  std::shared_ptr<sdk::ProjectAssets> ScenePreview::assets_3d(const fs::path &root) {
    auto &context=*three_d_context_->impl_;context.project(root);
    return context.assets;
  }

  std::vector<std::string> ScenePreview::rig_names(std::string_view path, const char *list) const {
    std::vector<std::string> names;
    if(path.empty()) return names;
    try {
      const auto file=three_d_context_->impl_->assets->json(path);
      // A bone may be left without a name, and then nothing can refer to it.
      for(const auto &entry:file->at(list)) if(auto name=entry.value("name",std::string());!name.empty()) names.push_back(std::move(name));
    } catch(const std::exception &) {
      // The viewport reports a file that cannot be read; here it only means there is nothing to list.
      names.clear();
    }
    return names;
  }

  void ScenePreview::point_at_bone(uint32_t object,std::string_view name) {
    if(three_d_context_) three_d_context_->impl_->scenes[this].animation.point_at_bone(object,name);
  }

  // Describes the scene a successful prepare just built, so the next draw does not prepare it again.
  void ScenePreview::adopt_prepared_three_d() {
    auto &context=*three_d_context_->impl_;auto &view=context.scenes[this];
    view.revision=revision_;view.epoch=three_d_epoch_;view.generation=context.generation;view.attempted=true;
    try {context.describe(view,scene_,registry_,context.scene(view));view.error.clear();view.unfinished.clear();} catch(const std::exception &e) {view.error=e.what();}
  }

  bool ScenePreview::validate_three_d_edit(uint32_t index,std::string_view name,sdk::SceneError &error) {
    const char *failure=nullptr;
    try {
      const auto validate=[&](auto value,auto validator) {if(effective(scene_,index,registry_,value)) failure=validator(value);};
      if(name=="Transform3D") validate(sdk::Transform3D{},sdk::validate_transform3d);
      else if(name=="MeshRenderer3D") validate(sdk::MeshRenderer3D{},sdk::validate_mesh_renderer3d);
      else if(name=="Camera3D") validate(sdk::Camera3D{},sdk::validate_camera3d);
      else if(name=="Light3D") validate(sdk::Light3D{},sdk::validate_light3d);
      else if(name=="Motion3D") validate(sdk::Motion3D{},sdk::validate_motion3d);
      else if(name=="Sprite3D") validate(sdk::Sprite3D{},sdk::validate_sprite3d);
      else if(name=="Ui3D") validate(sdk::Ui3D{},sdk::validate_ui3d);
      // Zone3D and Lod3D hold only numbers and paths, so effective() reads them and the SDK's
      // own message names the bad value. Portal3D and ZoneMember3D name entities, which the
      // document keeps as text and SceneDocument::decode leaves as invalid handles, so their
      // authored rules (two different rooms, a sized opening, a room that exists) are caught by
      // the prepare below - which is where the scene reports them with file and line anyway.
      else if(name=="Zone3D") validate(sdk::Zone3D{},sdk::validate_zone3d);
      else if(name=="Lod3D") validate(sdk::Lod3D{},sdk::validate_lod3d);
      // Decal3D is one path and plain numbers, so the SDK's validator judges a bad size,
      // cutoff or bias as the field is typed; the prepare below reports a missing image.
      else if(name=="Decal3D") validate(sdk::Decal3D{},sdk::validate_decal3d);
      else if(name=="Vfx3D") validate(sdk::Vfx3D{},sdk::validate_vfx3d);
      else if(name=="ParticleEmitter3D") validate(sdk::ParticleEmitter3D{},sdk::validate_particle_emitter3d);
      else if(name=="UvScroll3D") validate(sdk::UvScroll3D{},sdk::validate_uvscroll3d);
      else if(name=="PostFx3D") validate(sdk::PostFx3D{},sdk::validate_post_fx3d);
      else if(name=="Sky3D") validate(sdk::Sky3D{},sdk::validate_sky3d);
      else if(name=="Fog3D") validate(sdk::Fog3D{},sdk::validate_fog3d);
      else if(name=="Weather3D") validate(sdk::Weather3D{},sdk::validate_weather3d);
      else if(name=="LightBeam3D") validate(sdk::LightBeam3D{},sdk::validate_light_beam3d);
      else if(name=="Water3D") validate(sdk::Water3D{},sdk::validate_water3d);
      else if(name=="AudioEmitter3D") validate(sdk::AudioEmitter3D{},sdk::validate_audio_emitter3d);
      else if(name=="AudioZone3D") validate(sdk::AudioZone3D{},sdk::validate_audio_zone3d);
      // Animator3D names two rig files and a clip name, all of which the SDK's own validator can
      // judge; whether the named clips and bones line up is caught by the prepare below, which
      // reports it with file and line.
      else if(name=="Animator3D") validate(sdk::Animator3D{},sdk::validate_animator3d);
      else if(name=="Ragdoll3D") validate(sdk::Ragdoll3D{},sdk::validate_ragdoll3d);
      else if(name=="RoundShadow3D") validate(sdk::RoundShadow3D{},sdk::validate_round_shadow3d);
      // CharacterController3D and TriggerVolume3D hold only numbers, so the SDK's own validator
      // catches a bad capsule or volume as the field is typed, rather than at the prepare below.
      else if(name=="CharacterController3D") validate(sdk::CharacterController3D{},sdk::validate_character_controller3d);
      else if(name=="TriggerVolume3D") validate(sdk::TriggerVolume3D{},sdk::validate_trigger_volume3d);
      // CameraRig3D is all numbers and one entity reference, so the SDK's validator catches a crossed
      // pitch window or a wild orbit distance as the field is typed.
      else if(name=="CameraRig3D") validate(sdk::CameraRig3D{},sdk::validate_camerarig3d);
      else if(name=="RigidBody3D") validate(sdk::RigidBody3D{},sdk::validate_rigidbody3d);
      else if(name=="Collider3D") validate(sdk::Collider3D{},sdk::validate_collider3d);
      else if(name=="Velocity3D") validate(sdk::Velocity3D{},sdk::validate_velocity3d);
      else if(name=="Joint3D") validate(sdk::Joint3D{},sdk::validate_joint3d);
      else if(name=="Rope3D") validate(sdk::Rope3D{},sdk::validate_rope3d);
      else if(name=="BuoyancyZone3D") validate(sdk::BuoyancyZone3D{},sdk::validate_buoyancyzone3d);
      if(failure) {std::snprintf(error.message,sizeof(error.message),"%s",failure);return false;}
      return true;
    } catch(const std::exception &failure) {std::snprintf(error.message,sizeof(error.message),"%s",failure.what());return false;}
  }
  bool ScenePreview::reset_three_d(uint32_t index,uint16_t component_id,uint8_t field) {
    const auto *type=scene_.type(component_id);if(!type) return false;
    const bool was_ready=refresh_three_d();
    bool prepared=false;
    return edit([&](auto &error) {
      return scene_.edit_field(index,component_id,field,nullptr,error) && accept_three_d_edit(index,type->name,was_ready,prepared,error);
    });
  }

  bool ScenePreview::write_three_d_fields(uint32_t index,std::string_view name,const std::vector<std::pair<std::string,std::string>> &values,sdk::SceneError &error) {
    const auto *type=type_named(scene_,name);
    if(!type) {std::snprintf(error.message,sizeof(error.message),"Missing native 3D component metadata.");return false;}
    for(const auto &[name,value]:values) {
      const auto *field=sdk::find_field(*type,name.c_str());
      if(!field) {std::snprintf(error.message,sizeof(error.message),"Missing field %s",name.c_str());return false;}
      const std::string_view text=value;
      if(!scene_.edit_field(index,type->id,uint8_t(field-type->fields),&text,error)) return false;
    }
    if(name=="Transform3D" && std::any_of(values.begin(),values.end(),[](const auto &field) {return field.first.compare(0,9,"rotation_")==0;})) {
      sdk::Transform3D value;if(!effective(scene_,index,registry_,value)) return false;
      if(const auto *failure=sdk::validate_transform3d(value)) {std::snprintf(error.message,sizeof(error.message),"%s",failure);return false;}
      auto normalized=value;sdk::normalize_quaternion3d(normalized.rotation_x,normalized.rotation_y,normalized.rotation_z,normalized.rotation_w);
      for(const auto &[name,text]:changed_fields(value,normalized)) {
        const auto *field=sdk::find_field(*type,name.c_str());const std::string_view formatted=text;
        if(!scene_.edit_field(index,type->id,uint8_t(field-type->fields),&formatted,error)) return false;
      }
    }
    return true;
  }

  bool ScenePreview::commit_three_d(uint32_t index,std::string_view name,const std::vector<std::pair<std::string,std::string>> &values) {
    if(!three_d_context_ || index>=scene_.objects().size() || !writable_ || scene_.objects()[index].source!=0) return false;
    const bool was_ready=refresh_three_d();
    bool prepared=false;
    const bool ok=edit([&](sdk::SceneError &error) {
      return write_three_d_fields(index,name,values,error) && accept_three_d_edit(index,name,was_ready,prepared,error);
    });
    if(ok && prepared) adopt_prepared_three_d();
    // Applying one component must not invalidate another component's draft.
    return ok;
  }

  // A shape is an ordinary mesh file of the project, so a game needs nothing new to draw it and users can replace it.
  void ScenePreview::add_shape(const Project &project,const ShapeChoice3D &choice,bool collider) {
    if(!three_d_context_ || !writable_) return;
    const auto file=project.root()/fs::u8path(choice.path);
    try {
      if(!fs::exists(file)) {
        const auto mesh=shape_mesh_json(choice.shape);
        fs::create_directories(file.parent_path());
        write_new_file(file,mesh.data(),mesh.size());
      }
    } catch(const std::exception &error) {notice_=error.what();return;}
    const auto fitting=shape_collider(choice.shape);
    place_three_d(project,Placement3D::Mesh,choice.path,collider?&fitting:nullptr);
  }

  void ScenePreview::place_three_d(const Project &project,Placement3D kind,std::string_view asset,const sdk::Collider3D *collider) {
    if(!three_d_context_ || !writable_) return;
    auto &context=*three_d_context_->impl_;context.project(project.root());auto &view=context.scenes[this];
    // The component each kind adds, and the key of an entity that is not named after a file.
    struct Kind {const char *component,*key;};
    const auto info=[&]()->Kind {
      switch(kind) {
        case Placement3D::Mesh: return {"MeshRenderer3D",nullptr};
        case Placement3D::Sprite: return {"Sprite3D",nullptr};
        case Placement3D::WorldUi: return {"Ui3D",nullptr};
        case Placement3D::ScreenUi: return {"ScreenUi",nullptr};
        case Placement3D::Camera: return {"Camera3D","camera"};
        case Placement3D::DirectionalLight: return {"Light3D","directional"};
        case Placement3D::PointLight: return {"Light3D","point"};
        case Placement3D::SpotLight: return {"Light3D","spot"};
        case Placement3D::Room: return {"Zone3D","room"};
        case Placement3D::Door: return {"Portal3D","door"};
        case Placement3D::Effect: return {"Vfx3D",nullptr};
      }
      return {};
    }();
    if(!info.key && (!sdk::valid_project_relative_path(asset)||asset.size()>=sdk::path_field_size)) {notice_="Choose a project-relative asset path with at most 63 UTF-8 bytes.";return;}
    const auto *transform=type_named(scene_,"Transform3D"),*type=type_named(scene_,info.component);
    const auto *collider_type=collider?type_named(scene_,"Collider3D"):nullptr;
    if(!transform || !type || (collider && !collider_type)) {notice_="Missing native 3D component metadata.";return;}
    const auto key=unique_entity_key(scene_,info.key?info.key:fs::u8path(asset).stem().stem().u8string());
    const auto index=static_cast<uint32_t>(scene_.objects().size());
    const bool was_ready=refresh_three_d();
    bool prepared=false;
    const bool ok=edit([&](sdk::SceneError &error) {
      try {
      if(!scene_.add_object(key,{},false,error)) return false;
      const auto add=[&](const sdk::ComponentInfo &component,const auto &value) {
        if(!scene_.edit_component(index,component.id,true,error)) return false;
        for(const auto &v:fields_of(value)) {const auto *field=sdk::find_field(component,v.first.c_str());if(!field) return false;const std::string_view text=v.second;if(!scene_.edit_field(index,component.id,static_cast<uint8_t>(field-component.fields),&text,error)) return false;}
        return true;
      };
      const auto camera=view.navigation.eye();
      const auto place=[&](const auto &value,const sdk::Transform3D &at) {return add(*transform,at) && add(*type,value);};
      const auto at=[](V point) {sdk::Transform3D t;t.x=point.x;t.y=point.y;t.z=point.z;return t;};
      bool added=false;
      switch(kind) {
        case Placement3D::Mesh: {
          sdk::MeshRenderer3D mesh;std::copy(asset.begin(),asset.end(),mesh.mesh);
          added=place(mesh,at(standing_point(camera,mesh_base_height(context.assets->mesh3d(asset)->vertices))));break;
        }
        case Placement3D::Sprite: {
          sdk::Sprite3D sprite;std::copy(asset.begin(),asset.end(),sprite.asset);
          added=place(sprite,at(standing_point(camera,sprite.height*sprite.pivot_y)));break;
        }
        case Placement3D::WorldUi: {
          sdk::Ui3D panel;std::copy(asset.begin(),asset.end(),panel.asset);
          added=place(panel,at(standing_point(camera,panel.height*panel.pivot_y)));break;
        }
        case Placement3D::ScreenUi: {
          sdk::ScreenUi menu;std::copy(asset.begin(),asset.end(),menu.asset);menu.modal=true;menu.dim=128;
          added=add(*type,menu);break;
        }
        case Placement3D::Camera: {
          // New saved camera takes ownership of the single active-camera slot.
          sdk::Camera3D c;
          for(uint32_t i=0;i<index;++i) if(!scene_.objects()[i].prefab && effective(scene_,i,registry_,c) && c.active) {
            if(scene_.objects()[i].source!=0) {std::snprintf(error.message,sizeof(error.message),"Active camera belongs to an include; edit its source first.");return false;}
            const auto *active=sdk::find_field(*type,"active");const std::string_view off="false";
            if(!scene_.edit_field(i,type->id,static_cast<uint8_t>(active-type->fields),&off,error)) return false;
          }
          sdk::Camera3D placed;
          if(view.navigation.flat) {
            // From where this view cuts nothing off.
            const auto shown=view.navigation.camera();
            placed.projection=shown.projection;placed.view_height=shown.view_height;
            placed.far_plane=std::max(placed.far_plane,std::ceil(shown.far_plane));
            added=place(placed,camera_transform(shown));
          } else added=place(placed,camera_transform(camera));
          break;
        }
        case Placement3D::DirectionalLight: added=place(sdk::Light3D{},camera_transform(camera));break;
        case Placement3D::PointLight: {
          sdk::Light3D light;light.kind=sdk::LightKind3D::Point;
          added=place(light,at(camera.target));break;
        }
        case Placement3D::SpotLight: {
          sdk::Light3D light;light.kind=sdk::LightKind3D::Spot;
          added=place(light,camera_transform(camera));break;
        }
        // A room or a door is placed where the view is aimed, at the defaults: the author sizes it in the inspector,
        // and the debug overlay shows the box that results.
        case Placement3D::Room: added=place(sdk::Zone3D{},at(camera.target));break;
        case Placement3D::Door: added=place(sdk::Portal3D{},at(camera.target));break;
        case Placement3D::Effect: {
          sdk::Vfx3D effect;std::copy(asset.begin(),asset.end(),effect.asset);
          added=place(effect,at(standing_point(camera,0)));break;
        }
      }
      if(added && collider) added=add(*collider_type,*collider);
      return added && accept_three_d_edit(index,type->name,was_ready,prepared,error);
      } catch(const std::exception &exception) {
        std::snprintf(error.message,sizeof(error.message),"%s",exception.what());
        return false;
      }
    });
    if(ok) {
      selected_=index;
      if(prepared) adopt_prepared_three_d();
      const auto bounds=context.object_bounds(view,index);
      if(bounds.valid && !seen_whole(view.navigation.camera(),view.view_aspect,bounds.center(),bounds.radius())) frame_requested_=true;
    }
    view.inspectors[index].revision=UINT64_MAX;
  }

  // Writes what a ParticleEmitter3D shows into an effect file and plays that file instead. One Undo step brings the
  // component back; the file stays.
  void ScenePreview::make_effect_file(const fs::path &root,Documents &documents,uint32_t index) {
    sdk::ParticleEmitter3D emitter;
    fs::path created;
    try {
      const auto *from=type_named(scene_,"ParticleEmitter3D"),*to=type_named(scene_,"Vfx3D");
      if(!from || !to) throw std::runtime_error("This game does not know effect files yet. Build it once with this SDK.");
      if(!effective(scene_,index,registry_,emitter)) return;
      const std::string key=scene_.objects()[index].key;
      ensure_asset_folder(root,"assets/vfx");
      const auto relative=suggested_project_file_path(root,"assets/vfx",key,".vfx3d.json");
      const auto path=relative.generic_u8string();
      if(path.size()>=sdk::path_field_size) throw std::runtime_error("The name of this entity is too long for a file name.");
      const auto text=sdk::detail::write_vfx3d_descriptor(make_emitter_effect3d(emitter,*scene_.objects()[index].name?scene_.objects()[index].name:key)).dump(2)+'\n';
      created=new_project_file(root,relative);
      write_new_file(created,text.data(),text.size());
      const bool was_ready=refresh_three_d();
      bool prepared=false;
      const bool ok=edit([&](sdk::SceneError &error) {
        return scene_.edit_component(index,from->id,false,error) && scene_.edit_component(index,to->id,true,error) &&
          write_three_d_fields(index,"Vfx3D",{{"asset",path},{"playing",emitter.enabled?"true":"false"}},error) &&
          accept_three_d_edit(index,"Vfx3D",was_ready,prepared,error);
      });
      if(!ok) {std::error_code ignored;fs::remove(created,ignored);return;}
      if(prepared) adopt_prepared_three_d();
      documents.refresh_files();
      documents.open(path);
    } catch(const std::exception &error) {notice_=error.what();}
  }

  size_t ScenePreview::pending_drafts() const {
    if(!three_d_context_) return pending_fields();
    const auto found=three_d_context_->impl_->scenes.find(this);
    if(found==three_d_context_->impl_->scenes.end()) return pending_fields();
    size_t count=pending_fields();
    for(const auto &[index,inspector]:found->second.inspectors)
      inspector.each([&](const auto &draft) { if(draft.pending()) ++count; });
    return count;
  }

  std::string ScenePreview::unapplied_edits() const {
    std::string text;
    const auto add=[&](uint32_t object,std::string_view component,std::string_view field,std::string_view value) {
      if(object>=scene_.objects().size()) return;
      if(!text.empty()) text+='\n';
      text.append(scene_.objects()[object].key).append(": ").append(component).append(" ").append(field).append(" = ").append(value);
    };
    for(const auto &[id,field]:inline_fields_) if(field.pending()) {
      const auto *type=scene_.type(std::get<1>(id));const auto member=std::get<2>(id);
      if(type && member<type->field_count) add(std::get<0>(id),type->name,type->fields[member].name,field.value);
    }
    if(!three_d_context_) return text;
    const auto found=three_d_context_->impl_->scenes.find(this);
    if(found==three_d_context_->impl_->scenes.end()) return text;
    for(const auto &[index,inspector]:found->second.inspectors) inspector.each([&,index=index](const auto &draft) {
      if(!draft.pending()) return;
      using T=std::decay_t<decltype(draft.value)>;
      const auto *name=sdk::component_info<T>()->name;
      try {for(const auto &[field,value]:draft.changes()) add(index,name,field,value);}
      catch(const std::exception &error) {add(index,name,"value",error.what());}
    });
    return text;
  }

  void ScenePreview::select_problem() {
    uint32_t found=sdk::scene_end;
    for(const auto &[id,field]:inline_fields_) if(field.pending()) {found=std::get<0>(id);break;}
    if(three_d_context_) {
      const auto &inspectors=three_d_context_->impl_->scenes[this].inspectors;
      for(auto at=inspectors.begin();at!=inspectors.end()&&found==sdk::scene_end;++at)
        at->second.each([&](const auto &draft) {if(draft.pending()) found=at->first;});
    }
    if(found==sdk::scene_end && !unfinished().empty())
      each_unfinished(scene_,[&](uint32_t i,const sdk::ComponentInfo &) {if(found==sdk::scene_end) found=i;});
    if(found<scene_.objects().size() && !scene_.objects()[found].prefab) selected_=found;
  }

  bool ScenePreview::component_pending(uint32_t index,std::string_view name) const {
    if(!three_d_context_) return false;
    const auto view=three_d_context_->impl_->scenes.find(this);
    if(view==three_d_context_->impl_->scenes.end()) return false;
    const auto inspector=view->second.inspectors.find(index);
    if(inspector==view->second.inspectors.end()) return false;
    bool pending=false;
    inspector->second.each([&](const auto &draft) {
      using T=std::decay_t<decltype(draft.value)>;
      if(name==sdk::component_info<T>()->name) pending=draft.pending();
    });
    return pending;
  }

  void ScenePreview::discard_drafts() {
    inline_fields_.clear();
    if(!three_d_context_) return;
    const auto found=three_d_context_->impl_->scenes.find(this);
    if(found!=three_d_context_->impl_->scenes.end()) found->second.inspectors.clear();
  }

  bool ScenePreview::apply_drafts() {
    if(!three_d_context_) return apply_fields();
    auto &context=*three_d_context_->impl_;auto &view=context.scenes[this];
    struct ComponentChanges {uint32_t object;std::string name;std::vector<std::pair<std::string,std::string>> fields;};
    std::vector<ComponentChanges> components;
    bool have_changes=false,have_native=false,prepared=false;
    const bool was_ready=refresh_three_d();
    try {
      for(auto &[index,inspector]:view.inspectors) {
        draw_three_d_inspector(maps_.root_,index);
        bool ok=true;
        inspector.each([&](auto &draft) {
          if(!ok || !draft.pending()) return;
          if(index>=scene_.objects().size() || inspector.key!=scene_.objects()[index].key) {
            notice_="Draft target changed. Discard its edits before continuing.";ok=false;return;
          }
          using T=std::decay_t<decltype(draft.value)>;
          auto fields=draft.changes();have_changes|=!fields.empty();have_native|=!fields.empty();
          components.push_back({index,sdk::component_info<T>()->name,std::move(fields)});
        });
        if(!ok) return false;
      }
      for(const auto &[id,field]:inline_fields_) if(field.pending()) {
        const auto [object,component,member]=id;
        if(object>=scene_.objects().size() || field.key!=scene_.objects()[object].key) {
          notice_="Field target changed. Discard its edits before continuing.";return false;
        }
        have_changes|=field.value!=field.original;
      }
    } catch(const std::exception &error) {notice_=error.what();return false;}
    // Validate the completed transaction, not intermediate incomplete components.
    if(have_changes && !edit([&](sdk::SceneError &error) {
      for(auto &[id,field]:inline_fields_) if(field.value!=field.original) {
        const auto [object,component,member]=id;const auto *type=scene_.type(component);
        const std::string_view name=type->name,text=field.value;
        const bool native=name.size()>=2 && name.substr(name.size()-2)=="3D";
        const bool ok=native?write_three_d_fields(object,name,{{type->fields[member].name,field.value}},error):scene_.edit_field(object,component,member,&text,error);
        if(!ok) {field.error=error.message;return false;}have_native|=native;
      }
      for(const auto &component:components) if(!write_three_d_fields(component.object,component.name,component.fields,error)) return false;
      for(const auto &component:components)
        if(!validate_three_d_edit(component.object,component.name,error) && !component_need(scene_,component.object,component.name)) return false;
      if(!have_native) return true;
      try {
        prepared=context.scene(view).prepare(scene_,context.assets,error);context.scene(view).finish(prepared);return prepared || !was_ready;
      } catch(const std::exception &failure) {std::snprintf(error.message,sizeof(error.message),"%s",failure.what());return false;}
    })) return false;
    for(auto &[id,field]:inline_fields_) {field.original=field.value;field.error.clear();}
    for(auto &[index,inspector]:view.inspectors) inspector.each([](auto &draft) {if(draft.pending()) draft.applied();});
    if(prepared) adopt_prepared_three_d();
    notice_.clear();return true;
  }

  bool ScenePreview::draw_three_d_inspector(const fs::path &root,uint32_t index,uint16_t component_id) {
    if(!three_d_context_ || index>=scene_.objects().size()) return false;
    auto &context=*three_d_context_->impl_;context.project(root);context.choices();
    auto &view=context.scenes[this];auto &inspector=view.inspectors[index];
    if(inspector.key!=scene_.objects()[index].key) {inspector=Inspector{};inspector.key=scene_.objects()[index].key;}
    if(inspector.revision!=revision_ || inspector.epoch!=three_d_epoch_) {
      const auto refresh=[&](auto &draft,bool &has) {
        using T=std::decay_t<decltype(draft.value)>;T value{};
        has=effective(scene_,index,registry_,value);
        if(has) draft.refresh(value); else draft={};
      };
      try {
        refresh(inspector.transform,inspector.has_transform);refresh(inspector.mesh,inspector.has_mesh);
        refresh(inspector.camera,inspector.has_camera);refresh(inspector.light,inspector.has_light);
        refresh(inspector.motion,inspector.has_motion);refresh(inspector.ragdoll,inspector.has_ragdoll);refresh(inspector.sky,inspector.has_sky);refresh(inspector.sprite,inspector.has_sprite);refresh(inspector.ui,inspector.has_ui);
        inspector.flat_scene=inspector.has_mesh && flat_scene(scene_,registry_);
        inspector.revision=revision_;inspector.epoch=three_d_epoch_;
      } catch(const std::exception &error) {notice_=error.what();return false;}
    }
    if(component_id==UINT16_MAX) return false;
    const auto *authored_type=scene_.type(component_id);
    if(!authored_type) return false;
    const auto &object=scene_.objects()[index];
    const bool editable=writable_ && object.source==0;
    bool attempted=false;
    const auto *local=component(scene_,object,component_id);
    const auto set_here=[&](const char *name) {
      const auto *field=sdk::find_field(*authored_type,name);
      return field && field_value(scene_,local,uint8_t(field-authored_type->fields));
    };
    inspector.each([&](auto &draft) {
      using T=std::decay_t<decltype(draft.value)>;
      const auto *type=sdk::component_info<T>();
      if(std::string_view(type->name)!=authored_type->name) return;
      auto &value=draft.value;
      if constexpr(std::is_same_v<T,sdk::Ragdoll3D>) {
        sdk::Animator3D animator;
        bool has_animator=false;
        try {has_animator=effective(scene_,index,registry_,animator);}
        catch(const std::exception &error) {notice_=error.what();}
        ragdoll_buttons(context.ragdolls,object,value,has_animator,
          view.scene?view.animation.hit(*view.scene,index,view3d::camera_basis(view.navigation.camera()).forward):std::nullopt,context.hit_strength);
      }
      ImGui::BeginDisabled(!editable);
      if constexpr(std::is_same_v<T,sdk::Transform3D>) {
        const auto *parent=type_named(scene_,"Parent3D");
        const auto *local_parent=parent?component(scene_,object,parent->id):nullptr;
        const auto *base=base_for(scene_,object);
        const auto *inherited_parent=parent&&base?component(scene_,*base,parent->id):nullptr;
        const auto *parent_field=parent?sdk::find_field(*parent,"parent"):nullptr;
        const auto field_id=parent_field?uint8_t(parent_field-parent->fields):0;
        const char *parent_key=field_value(scene_,local_parent,field_id);
        if(!parent_key) parent_key=field_value(scene_,inherited_parent,field_id);
        ImGui::TextWrapped("%s%s",parent_key&&*parent_key?"Local to parent ":"World (no parent)",parent_key?parent_key:"");
        float xyz[]{value.x,value.y,value.z};
        if(input_xyz("Position XYZ (metres)",xyz,set_here("x")||set_here("y")||set_here("z"))) {value.x=xyz[0];value.y=xyz[1];value.z=xyz[2];draft.error.clear();}
        float scale[]{value.scale_x,value.scale_y,value.scale_z};
        if(input_xyz("Scale XYZ",scale,set_here("scale_x")||set_here("scale_y")||set_here("scale_z"))) {value.scale_x=scale[0];value.scale_y=scale[1];value.scale_z=scale[2];draft.error.clear();}
        float degrees[3];quaternion_to_xyz_degrees(value,degrees);
        for(float &d:degrees) if(std::abs(d)<.0005f) d=0.f;
        if(input_xyz("Rotation XYZ (degrees)",degrees,set_here("rotation_x")||set_here("rotation_y")||set_here("rotation_z")||set_here("rotation_w"))) {xyz_degrees_to_quaternion(degrees,value);draft.error.clear();}
        if(inspector.has_camera) {
          if(ImGui::Button("Align this saved camera to view")) {value=camera_transform(view.navigation.eye());draft.error.clear();}
          item_tooltip("Saves this entity's transform from the view. Navigation alone never changes the saved camera.");
        }
      } else if constexpr(std::is_same_v<T,sdk::MeshRenderer3D>) {
        const auto help=[](const char *field) {return field_help("MeshRenderer3D",field);};
        if(asset_combo("Mesh",context.mesh_choices,value.mesh,sizeof(value.mesh),false,set_here("mesh"),"",help("mesh"))) draft.error.clear();
        if(asset_combo("Material override",context.material_choices,value.material,sizeof(value.material),true,set_here("material"),"Mesh materials",help("material"))) draft.error.clear();
        if(asset_combo("Texture override",context.texture_choices,value.texture,sizeof(value.texture),true,set_here("texture"),"Material texture",help("texture"))) draft.error.clear();
        if(tint_swatch(value,set_here)) draft.error.clear();
        if(reflection_controls(context.texture_choices,value,set_here)) draft.error.clear();
        ImGui::BeginDisabled(inspector.flat_scene && !value.held_in_front);
        if(ImGui::Checkbox("Held in front of camera",&value.held_in_front)) draft.error.clear();
        ImGui::EndDisabled();
        item_tooltip("%s",help("held_in_front"));
      } else if constexpr(std::is_same_v<T,sdk::Sprite3D>) {
        if(asset_combo("Sprite asset",context.sprite_choices,value.asset,sizeof(value.asset),false,set_here("asset"))) {inspector.sprite_asset.reset();inspector.sprite_attempted=false;draft.error.clear();}
        if(inspector.sprite_asset_path!=value.asset && !ImGui::IsAnyItemActive()) {inspector.sprite_asset_path=value.asset;inspector.sprite_asset.reset();inspector.sprite_attempted=false;}
        if(*value.asset && !inspector.sprite_attempted) {
          inspector.sprite_attempted=true;
          try {inspector.sprite_asset=context.assets->sprite3d(value.asset);inspector.sprite_error.clear();}
          catch(const std::exception &error) {inspector.sprite_error=error.what();}
        }
        if(!inspector.sprite_error.empty()) ImGui::TextWrapped("%s",inspector.sprite_error.c_str());
        property_label("Clip",0,nullptr,set_here("clip"));
        if(ImGui::BeginCombo("##clip",*value.clip?value.clip:"First clip")) {
          if(ImGui::Selectable("First clip",!*value.clip)) {value.clip[0]=0;draft.error.clear();}
          if(inspector.sprite_asset) for(const auto &[name,clip]:inspector.sprite_asset->sprite->clips.clips) {
            ImGui::BeginDisabled(name.size()>=sizeof(value.clip));
            if(ImGui::Selectable(name.c_str(),name==value.clip)) {std::snprintf(value.clip,sizeof(value.clip),"%s",name.c_str());draft.error.clear();}
            ImGui::EndDisabled();
          }
          ImGui::EndCombo();
        }
        if(billboard_controls(value,set_here)) draft.error.clear();
        if(tint_swatch(value,set_here)) draft.error.clear();
      } else if constexpr(std::is_same_v<T,sdk::Sky3D>) {
        if(sky_controls(context.texture_choices,value,inspector.sky_choices,set_here,[&](const char *path) {context.show_thumbnail(path);})) draft.error.clear();
      } else if constexpr(std::is_same_v<T,sdk::Ui3D>) {
        if(asset_combo("UI layout",context.ui_choices,value.asset,sizeof(value.asset),false,set_here("asset"))) draft.error.clear();
        if(billboard_controls(value,set_here)) draft.error.clear();
      }
      // The same reflected rows own every remaining native field, including
      // custom registry additions and Sprite3D.clip_bottom; no second inspector.
      const bool common=std::is_same_v<T,sdk::Transform3D> || std::is_same_v<T,sdk::MeshRenderer3D> || std::is_same_v<T,sdk::Sky3D> || std::is_same_v<T,sdk::Sprite3D> || std::is_same_v<T,sdk::Ui3D>;
      const bool expanded=!common || ImGui::TreeNode("Advanced / all fields");
      if(expanded) {
        const auto *base=base_for(scene_,object);
        const auto *inherited=base?component(scene_,*base,component_id):nullptr;
        for(uint8_t f=0;f<type->field_count;++f) {
          // A component with hints shows its fields in their order, under their headings.
          const FieldHint *hint=nullptr;
          if constexpr(std::is_same_v<T,sdk::Ragdoll3D>) hint=&ragdoll_hints[f];
          const auto &field=hint?*sdk::find_field(*type,hint->field):type->fields[f];
          const auto *authored=sdk::find_field(*authored_type,field.name);
          if(!authored) continue;
          if(hint && hint->section) ImGui::SeparatorText(hint->section);
          const auto member=uint8_t(authored-authored_type->fields);
          const auto *here=field_value(scene_,local,member);const auto *from_base=field_value(scene_,inherited,member);
          char *bytes=reinterpret_cast<char *>(&value)+field.offset;
          ImGui::PushID(field.name);
          if constexpr(std::is_same_v<T,sdk::Light3D>) if(std::string_view(field.name)=="r" && tint_swatch(value,set_here)) draft.error.clear();
          const auto &style=ImGui::GetStyle();
          const float reset_width=ImGui::GetFrameHeight();
          const float action_width=reset_width+style.ItemSpacing.x;
          const bool mask=is_collision_mask(*authored_type,*authored);
          // Checkboxes for a mask fill several rows, so they start under the label.
          if(mask) here?ImGui::TextUnformatted(field.name):ImGui::TextDisabled("%s",field.name);
          else if(hint && *hint->unit) property_label((std::string(field.name)+" ("+hint->unit+")").c_str(),action_width,nullptr,here!=nullptr);
          else property_label(field.name,action_width,nullptr,here!=nullptr);
          field_tooltip(*type,field,here?FieldOrigin::Local:from_base?FieldOrigin::Prefab:FieldOrigin::Default,object.base);
          bool changed=false;
          char formatted[sdk::max_value_text]{};
          if(sdk::format_value(field.type,bytes,formatted,sizeof(formatted))<0) std::snprintf(formatted,sizeof(formatted),"Invalid value");
          if(authored->choice_count) {
            if(const auto choice=pick_field_choice(*authored,formatted)) {const auto text=std::to_string(*choice);changed=sdk::parse_value(field.type,text.c_str(),bytes);}
          } else if(mask) {
            if(const auto chosen=pick_collision_mask(collision_categories_,formatted)) {std::memcpy(bytes,&*chosen,sizeof(*chosen));changed=true;}
          } else if(field.type==sdk::FieldType::Bool) changed=ImGui::Checkbox("##value",reinterpret_cast<bool *>(bytes));
          else if(field.type==sdk::FieldType::Float) changed=numeric_bytes<float>("##value",bytes,sdk::FieldType::Float,std::max(0.0f,ImGui::GetContentRegionAvail().x-action_width),hint);
          else if(field.type==sdk::FieldType::Int32) changed=numeric_bytes<int32_t>("##value",bytes,sdk::FieldType::Int32,std::max(0.0f,ImGui::GetContentRegionAvail().x-action_width),hint);
          else if(field.type==sdk::FieldType::UInt32) changed=numeric_bytes<uint32_t>("##value",bytes,sdk::FieldType::UInt32,std::max(0.0f,ImGui::GetContentRegionAvail().x-action_width),hint);
          else {
            const auto capacity=sdk::text_field_size(field.type);
            if(capacity) changed=ImGui::InputText("##value",bytes,static_cast<size_t>(capacity));
          }
          if(changed) draft.error.clear();
          if(here) {
            ImGui::SameLine();
            if(reset_icon_button("##reset_default")) {
              attempted=true;
              if(reset_three_d(index,component_id,member)) {
                draft.discard_field(field.name);T fresh{};effective(scene_,index,registry_,fresh);draft.refresh(fresh);
              } else draft.error=notice_;
              ImGui::PopID();break;
            }
            item_tooltip("Use %s",from_base?"prefab value":"component default");
          }
          ImGui::PopID();
        }
        if(common) ImGui::TreePop();
      }
      // Edits commit as soon as no control is mid-edit (numbers on Enter or focus loss, choices on click), like the
      // 2D inspector. A rejected edit keeps its error and is not retried until the user changes a value again.
      if(!attempted && editable && draft.error.empty() && draft.changed_count() && !ImGui::IsAnyItemActive()) {
        attempted=true;
        try {if(commit_three_d(index,type->name,draft.changes())) draft.applied();else draft.error=notice_;}
        catch(const std::exception &error) {draft.error=error.what();}
      }
      if(!draft.error.empty() && ImGui::Button("Discard edits")) draft.discard();
      ImGui::EndDisabled();
      if(!draft.error.empty()) ImGui::TextWrapped("%s",draft.error.c_str());
      if constexpr(std::is_same_v<T,sdk::Camera3D>) if(value.projection==sdk::Projection3D::Flat) {
        wrapped_hint("A Flat camera does not draw water yet.");
        // One step of the depth buffer is then a centimetre, about as far as a decal lies above its wall.
        if(value.far_plane-value.near_plane>300) wrapped_hint("Decals can flicker with a far_plane this large. Use 300 or less.");
      }
    });
    return attempted;
  }

  // The prefab gets a small scene of its own in the same renderer, so the edited scene is never touched.
  void ScenePreview::draw_prefab_3d(const Project &project,bool frame,ImGuiKey frame_key,ImGuiKey pan_key) {
    auto &context=*three_d_context_->impl_;context.use(project);
    auto &view=context.meshes[prefab_view_name(path_)];
    const std::string_view key=scene_.objects()[selected_prefab_].key;
    const auto revision=(revision_<<20)^(three_d_epoch_<<10)^context.generation;
    if(!prefab_scene_) prefab_scene_=std::make_unique<PrefabScene>();
    auto &prefab=*prefab_scene_;
    if(!collision_3d_) collision_3d_=std::make_unique<CollisionTools3D>();
    const bool other=framed_prefab_!=key;
    if(!view.attempted || other || view.revision!=revision_ || view.epoch!=three_d_epoch_ || view.generation!=context.generation) {
      view.attempted=true;view.revision=revision_;view.epoch=three_d_epoch_;view.generation=context.generation;
      framed_prefab_=key;frame|=other;
      // No rooms, game frame or full-screen UI around a single object.
      view.show_zones=view.show_screen_ui=view.game_frame=false;
      if(!build_prefab_scene(scene_,selected_prefab_,types_.data(),type_count_,prefab)) view.error=prefab.reason;
      else context.prepare(view,prefab.document,registry_,false);
    }
    const bool ready=view.scene && view.error.empty();
    const CollisionSubject3D shown{prefab.document,prefab.object,revision^(uint64_t(selected_prefab_)<<40)};
    if(frame && ready) {
      Bounds bounds=context.object_bounds(view,prefab.object);
      V low,high;
      if(collision_3d_->bounds(shown,*view.scene,*context.assets,low,high)) {bounds.include(low);bounds.include(high);}
      view.navigation.frame(bounds);view.image_dirty=true;
    }
    const ImVec2 top=ImGui::GetCursorScreenPos(),size=ImGui::GetContentRegionAvail();
    const bool taken=ready && edit_collision_3d({view.navigation.camera(),top,size},shown,selected_prefab_,*view.scene,*context.assets);
    context.canvas(view,ready?prefab.object:sdk::scene_end,frame_key,pan_key,false,nullptr,nullptr,taken);
    if(ready) collision_3d_->draw(ImGui::GetWindowDrawList(),{view.navigation.camera(),top,size},shown,false,*view.scene,*context.assets);
    else collision_3d_->clear_notes();
    const float legend=view.grid.enabled?ImGui::GetFontSize()+12.0f:0.0f;
    viewport_notices(top,{top.x+size.x,top.y+size.y-legend},{{view.error,true},{prefab.reason,false},{notice_,true}});
  }

  void ScenePreview::draw_three_d(const Project &project,ImGuiKey frame_key,ImGuiKey pan_key,Documents &documents) {
    auto &context=*three_d_context_->impl_;context.use(project);context.choices();auto &view=context.scenes[this];
    refresh_three_d();
    if(!collision_3d_) collision_3d_=std::make_unique<CollisionTools3D>();
    // The game-frame guide and screen UI show the size the viewport renders at.
    const auto size=context.active_size();
    view.game_width=size.width;view.game_height=size.height;
    if(view.screen_ui_revision!=revision_ || view.screen_ui_generation!=context.generation || view.screen_ui_selected!=selected_ ||
       view.screen_ui_width!=view.game_width || view.screen_ui_height!=view.game_height) {
      view.screen_ui_revision=revision_;view.screen_ui_generation=context.generation;view.screen_ui_selected=selected_;
      view.screen_ui_width=view.game_width;view.screen_ui_height=view.game_height;
      context.screen_ui(view,scene_,registry_,selected_);
    }
    toolbar_next("Frame Selection");if(compact_button("Frame Selection") || std::exchange(frame_requested_,false)) {
      Bounds b=context.object_bounds(view,selected_);bool found=b.valid;
      if(!found) b=view.bounds;
      if(!found && selected_<scene_.objects().size()) {
        sdk::Affine3D t;if(view.scene&&view.scene->world_transform(selected_,t)) {b={};b.include({t.m[3],t.m[7],t.m[11]});}
        // Something without a model, such as a wall made of a collider alone, is as large as its collision.
        V low,high;
        if(view.scene && collision_3d_->bounds({scene_,selected_,(revision_<<20)^(three_d_epoch_<<10)^context.generation},*view.scene,*context.assets,low,high)) {
          b={};b.include(low);b.include(high);
        }
      }
      view.navigation.frame(b);view.image_dirty=true;
    }
    toolbar_next("Frame Scene");if(compact_button("Frame Scene")) {view.navigation.frame(view.bounds);view.image_dirty=true;}
    toolbar_next("Flat view");if(mode_button("Flat view",view.navigation.flat)) {view.navigation.flat=!view.navigation.flat;view.image_dirty=true;}
    item_tooltip("Look at the scene without perspective. Click an arrow of the corner axes for an exact view from the side or from above.\n"
      "Only this view changes, not the saved camera. Water is not drawn in it.");
    toolbar_next("Scene tools...");if(compact_button("Scene tools...")) {documents.refresh_files();ImGui::OpenPopup("Scene tools");}
    toolbar_next("View options...");if(compact_button("View options...")) ImGui::OpenPopup("3D view options");
    const char *const gizmo_names[]{"Move","Rotate","Scale"};
    const char *const gizmo_keys[]{"W","E","R"};
    toolbar_right({gizmo_names[0],gizmo_names[1],gizmo_names[2]});
    for(int mode=0;mode<3;++mode) {
      if(mode) toolbar_next(gizmo_names[mode]);
      if(mode_button(gizmo_names[mode],collision_edit_.empty() && view.gizmo_mode==mode)) {view.gizmo_mode=mode;collision_edit_.clear();}
      item_tooltip("%s (%s)",gizmo_names[mode],gizmo_keys[mode]);
    }
    if(ImGui::BeginPopup("3D view options")) {
      ImGui::Checkbox("Grid",&view.grid.enabled);ImGui::Checkbox("Transform gizmo",&view.gizmo_enabled);
      ImGui::Checkbox("Game frame guide (view only)",&view.game_frame);
      ImGui::Checkbox("Screen UI",&view.show_screen_ui);
      ImGui::Checkbox("Rooms and doors (view only)",&view.show_zones);
      item_tooltip("Wireframe Zone3D rooms and Portal3D openings, coloured by what this view's camera submits.");
      ImGui::Checkbox("Collision shapes (view only)",&show_collision_);
      item_tooltip("Show the colliders, characters and triggers of every entity, as the game uses them. The selected entity always shows its own.");
      ImGui::Checkbox("Play particles (view only)",&view.play_particles);
      item_tooltip("Turn this off to hold the particle effects still, which also saves battery.");
      ImGui::TextUnformatted("Grid metres");ImGui::SameLine();
      float grid_metres=view.grid.spacing;
      if(numeric_edit<float>("##Grid metres",sdk::FieldType::Float,view.grid.spacing,grid_metres,ImGui::GetFontSize()*7,.1f,.01f,1000.0)) view.grid.spacing=grid_metres;
      if(compact_button("Reload 3D assets")) three_d_context_->invalidate();
      item_tooltip("Refresh assets. Inspector drafts are preserved; saved scene values are not changed.");
      ImGui::EndPopup();
    }
    ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize()*28,ImGui::GetFontSize()*27),ImGuiCond_Appearing);
    if(ImGui::BeginPopup("Scene tools")) {
      ImGui::BeginChild("Bounded scene tools",ImVec2(0,0));
      ImGui::TextWrapped("Right-drag / Alt-left: orbit; middle / Shift-drag: pan; wheel: dolly. Navigation is separate from the saved camera.");
      ImGui::BeginDisabled(!writable_);
      if(draw_add_asset(project,documents)) ImGui::CloseCurrentPopup();
      if(ImGui::Button("Add camera from view (make active)")) place_three_d(project,Placement3D::Camera);
      item_tooltip("Creates a saved camera and deactivates the previous editable active camera. One Undo step.");
      if(ImGui::Button("Add directional light from view")) place_three_d(project,Placement3D::DirectionalLight);
      if(ImGui::Button("Add point light at view target")) place_three_d(project,Placement3D::PointLight);
      if(ImGui::Button("Add spot light from view")) place_three_d(project,Placement3D::SpotLight);
      item_tooltip("A cone of light that shines where this view looks, such as a flashlight or a lamp. Make it a child "
                            "of the camera to carry it along.");
      if(ImGui::Button("Add room (Zone3D) at view target")) place_three_d(project,Placement3D::Room);
      item_tooltip("An axis-aligned room box. Its contents are submitted only when this view's camera can "
                            "reach it, so switch on Rooms and doors to see what that hides.");
      if(ImGui::Button("Add door (Portal3D) at view target")) place_three_d(project,Placement3D::Door);
      item_tooltip("An opening between two Zone3D entities; name them in the inspector. Until you do, the "
                            "door connects nothing and the pass treats the level as open ground.");
      ImGui::EndDisabled();
      ImGui::BeginDisabled(dirty(false));
      if(ImGui::Button("Bake light...")) {bake_requested_=true;ImGui::CloseCurrentPopup();}
      ImGui::EndDisabled();
      item_tooltip("%s",dirty(false)?"Save the scene first: baking reads the saved file.":"Paint the light on still meshes into their textures, in a copy of this scene.");
      if(ImGui::BeginCombo("Entity",selected_<scene_.objects().size()?scene_.objects()[selected_].key:"Select entity")) {
        for(uint32_t i=0;i<scene_.objects().size();++i) if(!scene_.objects()[i].prefab && ImGui::Selectable(scene_.objects()[i].key,selected_==i)) selected_=i;
        ImGui::EndCombo();
      }
      ImGui::EndChild();ImGui::EndPopup();
    }
    sdk::Transform3D selected_transform;
    sdk::Affine3D selected_parent;
    const sdk::Transform3D *editable_transform=nullptr;
    if(writable_&&selected_<scene_.objects().size()&&scene_.objects()[selected_].source==0) {
      try {if(effective(scene_,selected_,registry_,selected_transform)&&!sdk::validate_transform3d(selected_transform)&&view.scene&&view.scene->parent_transform(selected_,selected_parent)) editable_transform=&selected_transform;}
      catch(const std::exception &exception) {notice_=exception.what();}
    }
    if(std::exchange(context.shown_scene,this)!=this) view.animation.reset();
    const bool selected=selected_<scene_.objects().size();
    if(view.animation.update(view.error.empty()?view.scene.get():nullptr,selected?selected_:sdk::scene_end,selected?scene_.objects()[selected_].key:"",
                             context.generation+three_d_epoch_,context.ragdolls.game_running(),ImGui::GetIO().DeltaTime)) view.image_dirty=true;
    if(view.animation.playing()) request_frame(1000.0/30);
    const float controls=view.animation.controls_height();
    const ImVec2 canvas_min=ImGui::GetCursorScreenPos();
    ImVec2 canvas_available=ImGui::GetContentRegionAvail();
    canvas_available.y-=controls;
    const auto collision_revision=(revision_<<20)^(three_d_epoch_<<10)^context.generation;
    const bool collision_ready=view.scene && view.error.empty();
    const bool collision_taken=collision_ready && edit_collision_3d({view.navigation.camera(),canvas_min,canvas_available},
                                                                   {scene_,selected_,collision_revision},selected_,*view.scene,*context.assets);
    selected_=context.canvas(view,selected_,frame_key,pan_key,true,collision_edit_.empty()?editable_transform:nullptr,&selected_parent,collision_taken);
    // A finished drag changed the document; the next frame shows it with its own revision.
    if(collision_ready) collision_3d_->draw(ImGui::GetWindowDrawList(),{view.navigation.camera(),canvas_min,canvas_available},
                                            {scene_,selected_,(revision_<<20)^(three_d_epoch_<<10)^context.generation},show_collision_,*view.scene,*context.assets);
    else collision_3d_->clear_notes();
    // The grid legend sits on the canvas's bottom row; keep notices above it.
    const float legend=view.grid.enabled?ImGui::GetFontSize()+12.0f:0.0f;
    viewport_notices(canvas_min,{canvas_min.x+canvas_available.x,canvas_min.y+canvas_available.y-legend},
                     {{view.error,true},{notice_,true},{saved_notice(),false}});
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
      if(changed&&!commit_three_d(transformed_object,"Transform3D",changed_fields(before,after))) {
        sdk::Transform3DValue value;sdk::Error3D error;
        if(!sdk::to_transform3d_value(before,value)&&view.scene&&view.scene->preview_transform(transformed_object,value,error)) context.refresh_bounds(view);
      }
    }
    if(ImGui::BeginDragDropTarget()) {
      if(const auto *payload=ImGui::AcceptDragDropPayload("BLIT_MESH_PATH")) {
        if(writable_ && payload->DataSize>0) {
          const auto *data=static_cast<const char *>(payload->Data);size_t size=static_cast<size_t>(payload->DataSize);
          if(data[size-1]==0) --size;
          place_three_d(project,Placement3D::Mesh,std::string_view(data,size));
        }
      }
      ImGui::EndDragDropTarget();
    }
    view.animation.draw_controls(view.scene.get());
  }
}
#endif
