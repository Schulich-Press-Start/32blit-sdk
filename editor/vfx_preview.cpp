#include "vfx_preview.hpp"
#include "preview_image.hpp"
#include "../libs/game_scene/vfx_descriptor.hpp"
#include "../libs/game_scene/particle_draw.hpp"
#include "toolbar.hpp"
#include "numeric_field.hpp"
#include <imgui_internal.h>
#include <cmath>
#include "../libs/world/audio_descriptor.hpp"
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <cstdio>
#include <map>
#include <fstream>

namespace editor {
  namespace {
    namespace fs = std::filesystem;
    using namespace sdk::detail;
    constexpr size_t vfx_image_limit = 16 * 1024 * 1024;
    template<class Buffer> Buffer read_vfx_file(const fs::path &path, size_t limit) {
      std::ifstream input(path, std::ios::binary | std::ios::ate);
      if(!input) throw std::runtime_error("Cannot read " + path.u8string());
      const auto size = input.tellg();
      if(size < 0 || static_cast<uint64_t>(size) > limit)
        throw std::runtime_error("VFX dependency exceeds its size limit: " + path.u8string());
      Buffer bytes(static_cast<size_t>(size), 0);
      if(!input.seekg(0).read(reinterpret_cast<char *>(bytes.data()), size))
        throw std::runtime_error("Cannot read complete VFX dependency: " + path.u8string());
      return bytes;
    }

    fs::path asset_path(const fs::path &root, std::string_view name) {
      if(name.empty() || name.find_first_of(":\\") != name.npos ||
         std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32 || c == 127; }))
        throw std::runtime_error("Expected a project-relative path using /.");
      const auto requested = fs::u8path(name);
      if(requested.has_root_path() || std::find(requested.begin(), requested.end(), "..") != requested.end())
        throw std::runtime_error("Expected a project-relative asset path.");
      const auto path = fs::canonical(root / requested);
      const auto relative = path.lexically_relative(root);
      if(relative.empty() || *relative.begin() == ".." || !fs::is_regular_file(path))
        throw std::runtime_error("Expected a regular file inside the project.");
      return path;
    }

    uint32_t now_ms() { return static_cast<uint32_t>(static_cast<uint64_t>(ImGui::GetTime() * 1000.0)); }

    bool bounded_input(const char *label, unsigned &value, unsigned minimum, unsigned maximum) {
      ImGui::TextUnformatted(label);
      unsigned next = value;
      if(!numeric_edit<unsigned>(label, sdk::FieldType::UInt32, value, next, -1.0f, 1.0f, minimum, maximum)) return false;
      const bool changed = next != value;
      value = next;
      return changed;
    }

    bool float_input(const char *label, float &value, float speed,
                     double minimum = -std::numeric_limits<double>::infinity(),
                     double maximum = std::numeric_limits<double>::infinity()) {
      ImGui::TextUnformatted(label);
      float next = value;
      if(!numeric_edit<float>(label, sdk::FieldType::Float, value, next, -1.0f, speed, minimum, maximum)) return false;
      const bool changed = next != value;
      value = next;
      return changed;
    }

    struct SpritePreview {
      sdk::SpriteClips sprite;
      const PreviewImage *image = nullptr;
      VfxGrid grid{};
      VfxAnimations animations;
      std::string error;
    };
    struct LayerPreview {
      const SpritePreview *art = nullptr;
      const VfxAnimation *clip = nullptr;
    };
  }

  bool is_vfx_descriptor(std::string_view path) { return vfx_has_suffix(path, ".vfx.json"); }
  bool is_vfx_project_path(std::string_view path) { return vfx_relative_path(path) && is_vfx_descriptor(path); }
  void create_vfx_file(const fs::path &path) {
    VfxDescriptor effect;
    effect.name = "Effect";
    const auto source = write_vfx_descriptor(effect).dump(2) + '\n';
#ifdef _WIN32
    auto *out = _wfopen(path.c_str(), L"wbx");
#else
    auto *out = std::fopen(path.c_str(), "wbx");
#endif
    if(!out) throw std::runtime_error("Cannot create the effect file (it may already exist).");
    const bool written = std::fwrite(source.data(), 1, source.size(), out) == source.size();
    if(std::fclose(out) != 0 || !written) {
      std::error_code ignored;
      fs::remove(path, ignored);
      throw std::runtime_error("Could not write the effect descriptor.");
    }
  }

  struct VfxPreview::State {
    State(SDL_Renderer *renderer, const fs::path &root) : renderer(renderer), root(root) {}

    SDL_Renderer *renderer;
    fs::path root;
    VfxDescriptor effect,prepared;
    VfxTimeline timeline;
    std::map<fs::path, PreviewImage> images;
    std::map<std::string, SpritePreview, std::less<>> sprites;
    std::vector<LayerPreview> layers;
    std::map<std::string, std::string, std::less<>> cues;
    std::vector<blit::ParticleEmitter> emitters;
    std::vector<uint8_t> emitter_started;
    unsigned particle_time=0;
    bool emit_particles=true;
    std::string authoring_error;
    std::vector<std::string> undo,redo;
    bool visual_pending=false;
    ImGuiID pending_active=0;
    std::string audio_path, audio_error, parse_error, dependency_error, playback_error, name_input;
    size_t selected_layer = 0;
    unsigned scrub = 0;
    int draw_frame = -1;
    int left = 0, top = 0, right = 1, bottom = 1;
    bool needs_parse = true;

    const PreviewImage &image(std::string_view name) {
      const auto path = asset_path(root, name);
      if(const auto it = images.find(path); it != images.end()) return it->second;
      auto bytes = read_vfx_file<std::vector<uint8_t>>(path, vfx_image_limit);
      PreviewImage image;
      const auto error = image.load_png(renderer, bytes);
      if(!error.empty()) throw std::runtime_error(error);
      return images.try_emplace(path, std::move(image)).first->second;
    }

    SpritePreview &sprite(const std::string &stem) {
      const auto [it, inserted] = sprites.try_emplace(stem);
      auto &preview = it->second;
      if(!inserted) return preview;
      try {
        const auto bytes = read_vfx_file<std::string>(asset_path(root, stem + ".sprite.json"), vfx_image_limit);
        if(const auto error = sdk::read_sprite_clips(nlohmann::json::parse(bytes), preview.sprite))
          throw std::runtime_error(error);
        preview.image = &image(preview.sprite.image);
        preview.grid = make_vfx_grid(preview.sprite, preview.image->width, preview.image->height);
      } catch(const std::exception &error) { preview.error = error.what(); }
      return preview;
    }

    void load_cues() {
      if(effect.audio == audio_path) return;
      audio_path = effect.audio;
      audio_error.clear();
      cues.clear();
      if(audio_path.empty()) return;
      try {
        auto bytes = read_vfx_file<std::string>(asset_path(root, audio_path), vfx_text_limit);
        const auto json = sdk::parse_audio_descriptor(bytes);
        for(auto it = json.begin(); it != json.end(); ++it) cues.emplace(it.key(), sdk::audio_cue_path(it.key(), *it));
      } catch(const std::exception &error) {
        audio_error = audio_path + ": " + error.what();
        cues.clear();
      }
    }

    void resolve() {
      prepared=effect;
      load_cues();
      dependency_error = audio_error;
      layers.clear();
      emitters.clear();emitters.resize(effect.layers.size());
      emitter_started.assign(effect.layers.size(),0);particle_time=0;
      layers.reserve(effect.layers.size());
      left = top = 0;
      right = bottom = 1;
      for(size_t layer_index=0;layer_index<effect.layers.size();++layer_index) {
        const auto &layer=effect.layers[layer_index];
        if(layer.particles && !emitters[layer_index].prepare(*layer.particles)) throw std::runtime_error("Invalid particle emitter configuration.");
        auto &preview = sprite(layer.sprite);
        try {
          if(!preview.error.empty()) throw std::runtime_error(preview.error);
          layers.push_back({&preview, vfx_clip(layer, preview.sprite, preview.grid, preview.animations)});
          left = std::min(left, layer.x);
          top = std::min(top, layer.y);
          right = std::max(right, layer.x + static_cast<int>(preview.grid.width));
          bottom = std::max(bottom, layer.y + static_cast<int>(preview.grid.height));
        } catch(const std::exception &error) {
          if(dependency_error.empty()) dependency_error = "Layer " + std::to_string(layers.size() + 1) + ", " + layer.sprite + ": " + error.what();
          layers.push_back({});
        }
      }
      if(dependency_error.empty()) {
        for(const auto &cue : effect.cues) {
          if(cues.find(cue.cue) != cues.end()) continue;
          dependency_error = "Unknown audio cue ID: " + cue.cue;
          break;
        }
      }
      timeline.prepare(effect);
      playback_error.clear();
      scrub = std::min(scrub, effect.duration_ms);
    }

    void parse(const std::string &source) {
      needs_parse = false;
      parse_error.clear();
      authoring_error.clear();
      visual_pending=false;pending_active=0;
      try {
        effect = read_vfx_descriptor(nlohmann::json::parse(source));
        name_input = effect.name;
        selected_layer = 0;
        scrub = 0;
        resolve();
      } catch(const std::exception &error) { parse_error = error.what(); }
    }
    void seek_particles(unsigned time,bool restart=false) {
      if(restart || time<particle_time) {
        for(auto &emitter:emitters) emitter.stop(true);
        std::fill(emitter_started.begin(),emitter_started.end(),0);
      }
      for(size_t i=0;i<emitters.size();++i) {
        const auto &layer=prepared.layers[i];
        if(!layer.particles || time<layer.start_ms) continue;
        if(!emitter_started[i]) {emitters[i].start(layer.start_ms,blit::Vec2(float(layer.x),float(layer.y)),layer.seed);emitter_started[i]=1;}
        if(!emit_particles) emitters[i].stop(false);
        emitters[i].update(time);
        if(time>=prepared.duration_ms) emitters[i].stop(true);
      }
      particle_time=time;
    }


    void draw_canvas() const {
      const auto top_left = ImGui::GetCursorScreenPos();
      const ImVec2 size{std::max(1.0f, ImGui::GetContentRegionAvail().x), 9 * ImGui::GetFontSize()};
      ImGui::Dummy(size);
      const ImVec2 bottom_right{top_left.x + size.x, top_left.y + size.y};
      auto &canvas = *ImGui::GetWindowDrawList();
      canvas.AddRectFilled(top_left, bottom_right, IM_COL32(27, 29, 33, 255));
      canvas.PushClipRect(top_left, bottom_right, true);
      const auto scale = std::min({3.0f, size.x / (right - left + 16), size.y / (bottom - top + 16)});
      const ImVec2 origin{top_left.x + (size.x - (left + right) * scale) * .5f,
                          top_left.y + (size.y - (top + bottom) * scale) * .5f};
      const auto cross = IM_COL32(110, 113, 120, 255);
      canvas.AddLine({origin.x, top_left.y}, {origin.x, bottom_right.y}, cross);
      canvas.AddLine({top_left.x, origin.y}, {bottom_right.x, origin.y}, cross);
      if(scrub<prepared.duration_ms) for(size_t i=0;i<layers.size();++i) {
        const auto &layer=prepared.layers[i];
        const auto &resolved = layers[i];
        if(!resolved.art || scrub < layer.start_ms) continue;
        const auto &grid = resolved.art->grid;
        const auto &image = *resolved.art->image;
        if(layer.particles) {
          for_each_vfx_particle(layer,emitters[i],resolved.clip,[&](const blit::Particle &particle,unsigned cell) {
            const float hw=grid.width*particle.size*scale*.5f,hh=grid.height*particle.size*scale*.5f;
            const float cosine=std::cos(particle.rotation),sine=std::sin(particle.rotation);
            const ImVec2 center{origin.x+particle.pos.x*scale,origin.y+particle.pos.y*scale};
            const float radius=std::abs(cosine)*hw+std::abs(sine)*hh,vertical=std::abs(sine)*hw+std::abs(cosine)*hh;
            if(center.x+radius<top_left.x || center.x-radius>bottom_right.x || center.y+vertical<top_left.y || center.y-vertical>bottom_right.y) return;
            const auto corner=[&](float x,float y) {return ImVec2(center.x+cosine*x-sine*y,center.y+sine*x+cosine*y);};
            const float u=float(cell%grid.columns)/grid.columns,v=float(cell/grid.columns)/grid.rows;
            canvas.AddImageQuad(reinterpret_cast<ImTextureID>(image.texture.get()),corner(-hw,-hh),corner(hw,-hh),corner(hw,hh),corner(-hw,hh),
              {u,v},{u+1.f/grid.columns,v},{u+1.f/grid.columns,v+1.f/grid.rows},{u,v+1.f/grid.rows},
              IM_COL32(particle.color.r,particle.color.g,particle.color.b,particle.color.a));
          });
          continue;
        }
        const auto cell = vfx_layer_cell(layer, resolved.clip, scrub);
        const ImVec2 uv{float(cell % grid.columns) / grid.columns, float(cell / grid.columns) / grid.rows};
        const ImVec2 min{origin.x + layer.x * scale, origin.y + layer.y * scale};
        canvas.AddImage(reinterpret_cast<ImTextureID>(image.texture.get()), min,
                        {min.x + grid.width * scale, min.y + grid.height * scale}, uv,
                        {uv.x + 1.0f / grid.columns, uv.y + 1.0f / grid.rows});
      }
      canvas.PopClipRect();
    }

    bool draw_layers(const std::vector<std::string> &available, const std::function<void()> &new_sprite_layer) {
      auto &list = effect.layers;
      bool changed = false;
      if(!disclosure_separator_row("##effect_layers","Effect layers / emitters (back to front)",
         ImGuiTreeNodeFlags_DefaultOpen|ImGuiTreeNodeFlags_SpanAvailWidth|ImGuiTreeNodeFlags_FramePadding|ImGuiTreeNodeFlags_NoTreePushOnOpen)) return false;
      if(ImGui::BeginCombo("Add layer", "Choose a sprite")) {
        if(available.empty()) ImGui::TextDisabled("Save a sprite or use New layer from PNG.");
        if(list.size() == vfx_layer_limit) ImGui::TextDisabled("Maximum of 64 layers reached.");
        else for(const auto &stem : available) {
          if(!vfx_relative_path(stem) || vfx_has_suffix(stem, ".sprite.json")) continue;
          if(ImGui::Selectable(stem.c_str())) {
            list.push_back(VfxLayer{stem});
            selected_layer = list.size() - 1;
            changed = true;
          }
        }
        ImGui::EndCombo();
      }
      ImGui::BeginDisabled(list.size() == vfx_layer_limit);
      if(compact_button("New layer from PNG...")) new_sprite_layer();
      ImGui::EndDisabled();
      if(list.empty()) return changed;
      if(ImGui::BeginCombo("Layer", list[selected_layer].sprite.c_str())) {
        for(size_t i = 0; i < list.size(); ++i) {
          const auto label = std::to_string(i + 1) + ". " + list[i].sprite;
          ImGui::PushID(static_cast<int>(i));
          if(ImGui::Selectable(label.c_str(), i == selected_layer)) selected_layer = i;
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      ImGui::BeginDisabled(selected_layer == 0);
      if(compact_button("Move back")) {
        std::swap(list[selected_layer], list[selected_layer - 1]);
        --selected_layer;
        changed = true;
      }
      ImGui::EndDisabled();
      ImGui::SameLine();
      ImGui::BeginDisabled(selected_layer + 1 == list.size());
      if(compact_button("Move front")) {
        std::swap(list[selected_layer], list[selected_layer + 1]);
        ++selected_layer;
        changed = true;
      }
      ImGui::EndDisabled();
      ImGui::SameLine();
      if(compact_button("Remove layer")) {
        list.erase(list.begin() + selected_layer);
        selected_layer = list.empty() ? 0 : std::min(selected_layer, list.size() - 1);
        return true;
      }

      auto &layer = list[selected_layer];
      if(ImGui::BeginCombo("Sprite", layer.sprite.c_str())) {
        for(const auto &stem : available) {
          if(!vfx_relative_path(stem) || vfx_has_suffix(stem, ".sprite.json")) continue;
          if(ImGui::Selectable(stem.c_str(), stem == layer.sprite) && stem != layer.sprite) {
            layer.sprite = stem;
            layer.clip.clear();
            layer.cell = layer.clip_offset_ms = 0;
            changed = true;
          }
        }
        ImGui::EndCombo();
      }
      const auto &art = sprite(layer.sprite);
      if(ImGui::BeginCombo("Frame source", layer.clip.empty() ? "Static cell" : layer.clip.c_str())) {
        if(ImGui::Selectable("Static cell", layer.clip.empty()) && !layer.clip.empty()) {
          layer.clip.clear();
          layer.clip_offset_ms = 0;
          changed = true;
        }
        for(const auto &[name, clip] : art.sprite.clips) {
          ImGui::PushID(&clip);
          if(ImGui::Selectable(name.c_str(), name == layer.clip) && name != layer.clip) {
            layer.clip = name;
            changed = true;
          }
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      if(layer.clip.empty()) changed |= bounded_input("Cell (zero-based)", layer.cell, 0, art.grid.count() ? art.grid.count() - 1 : vfx_cell_limit);
      else changed |= bounded_input("Clip offset (ms)", layer.clip_offset_ms, 0, vfx_duration_limit);
      changed |= bounded_input("Start (ms)", layer.start_ms, 0, effect.duration_ms - 1);
      ImGui::TextUnformatted("Offset (px)");
      int offset[] = {layer.x, layer.y};
      if(numeric_pair<int>("##Offset X (px)", "##Offset Y (px)", sdk::FieldType::Int32, offset, 1.0f, -vfx_position_limit, vfx_position_limit)) {
        changed |= offset[0] != layer.x || offset[1] != layer.y;
        layer.x = offset[0];
        layer.y = offset[1];
      }
      bool particles=layer.particles.has_value();
      if(ImGui::Checkbox("Particle emitter",&particles)) {if(particles) layer.particles=blit::ParticleConfig{};else layer.particles.reset();changed=true;}
      ImGui::SetItemTooltip("One reusable sprite/clip asset emits many independently simulated particles. Audio remains on the shared effect timeline.");
      if(layer.particles) {
        auto &p=*layer.particles;
        changed|=bounded_input("Repeatable seed",layer.seed,0,UINT32_MAX);
        ImGui::TextWrapped("Ordered recipe: Spawn -> Velocity / forces -> Color, size and rotation over lifetime. Pixels, seconds and radians; fixed bounded pool.");
        if(ImGui::TreeNodeEx("1. Spawn",ImGuiTreeNodeFlags_DefaultOpen)) {
          changed|=bounded_input("Capacity",p.capacity,0,UINT32_MAX);
          changed|=bounded_input("Burst count",p.burst,0,UINT32_MAX);
          changed|=float_input("Rate (particles / second)",p.rate,.5f,0);
          changed|=bounded_input("Emission duration (ms)",p.duration_ms,0,UINT32_MAX);
          ImGui::SetItemTooltip("0 emits continuously until the effect ends or emission is stopped. Capacity is explicit; a full pool drops births.");
          int shape=int(p.shape);
          if(ImGui::Combo("Shape",&shape,"Point\0Circle\0Rectangle\0")) {p.shape=blit::ParticleShape(shape);changed=true;}
          if(p.shape==blit::ParticleShape::Circle) changed|=float_input("Radius (px)",p.radius,.5f,0);
          if(p.shape==blit::ParticleShape::Rectangle) {
            float xy[]{p.half_extents.x,p.half_extents.y};
            ImGui::TextUnformatted("Half extents (px)");
            if(numeric_pair<float>("##Half extents X","##Half extents Y",sdk::FieldType::Float,xy,.5f,0)) {p.half_extents=blit::Vec2(xy[0],xy[1]);changed=true;}
          }
          const auto range=[&](const char *name,blit::ParticleRange &range,float speed) {
            ImGui::TextUnformatted(name);
            float pair[]{range.min,range.max};
            if(numeric_pair<float>((std::string(name)+" min").c_str(),(std::string(name)+" max").c_str(),sdk::FieldType::Float,pair,speed)) {range={pair[0],pair[1]};changed=true;}
          };
          range("Lifetime min / max (ms)",p.lifetime_ms,10);
          range("Speed min / max (px/s)",p.speed,.5f);
          range("Direction min / max (radians)",p.direction,.01f);
          range("Initial scale min / max",p.size,.01f);
          range("Initial rotation min / max (radians)",p.rotation,.01f);
          ImGui::TreePop();
        }
        if(ImGui::TreeNodeEx("2. Motion / forces",ImGuiTreeNodeFlags_DefaultOpen)) {
          ImGui::TextUnformatted("Gravity XY (px/s²)");
          float gravity[]{p.gravity.x,p.gravity.y};
          if(numeric_pair<float>("##Gravity X","##Gravity Y",sdk::FieldType::Float,gravity,.5f)) {p.gravity=blit::Vec2(gravity[0],gravity[1]);changed=true;}
          changed|=float_input("Drag per second",p.drag,.01f);
          ImGui::TextUnformatted("Angular velocity min / max (rad/s)");
          float spin[]{p.angular_velocity.min,p.angular_velocity.max};
          if(numeric_pair<float>("##Angular min","##Angular max",sdk::FieldType::Float,spin,.01f)) {p.angular_velocity={spin[0],spin[1]};changed=true;}
          ImGui::TreePop();
        }
        if(ImGui::TreeNodeEx("3. Over lifetime",ImGuiTreeNodeFlags_DefaultOpen)) {
          changed|=float_input("End scale multiplier",p.end_size,.01f);
          const auto color=[&](const char *name,blit::ParticleColor &color) {
            float rgba[]{color.r/255.f,color.g/255.f,color.b/255.f,color.a/255.f};
            if(color_edit_button(name,rgba)) {color={uint8_t(std::lround(rgba[0]*255)),uint8_t(std::lround(rgba[1]*255)),uint8_t(std::lround(rgba[2]*255)),uint8_t(std::lround(rgba[3]*255))};changed=true;}
          };
          color("Birth color / alpha",p.color);color("End color / alpha",p.end_color);
          ImGui::TreePop();
        }
        if(!blit::valid_particle_config(p)) ImGui::TextWrapped("Invalid emitter: capacity 1-65536; burst 0-65536; rate 0-10000/s; finite nonnegative extents / drag / scale, ordered ranges and positive lifetime. Correct these values or discard the visual draft.");
      }
      return changed;
    }

    bool draw_cues(const std::vector<std::string> &available) {
      bool changed = false;
      if(!disclosure_separator_row("##audio_timeline","Audio timeline",
         ImGuiTreeNodeFlags_DefaultOpen|ImGuiTreeNodeFlags_SpanAvailWidth|ImGuiTreeNodeFlags_FramePadding|ImGuiTreeNodeFlags_NoTreePushOnOpen)) return false;
      if(ImGui::BeginCombo("Audio descriptor", effect.audio.empty() ? "None" : effect.audio.c_str())) {
        ImGui::BeginDisabled(!effect.cues.empty());
        if(ImGui::Selectable("None", effect.audio.empty()) && !effect.audio.empty()) {
          effect.audio.clear();
          changed = true;
        }
        ImGui::EndDisabled();
        for(const auto &path : available) {
          if(!vfx_relative_path(path)) continue;
          if(ImGui::Selectable(path.c_str(), path == effect.audio) && path != effect.audio) {
            effect.audio = path;
            changed = true;
          }
        }
        ImGui::EndCombo();
      }
      load_cues();
      ImGui::BeginDisabled(cues.empty() || effect.cues.size() == vfx_cue_limit);
      if(compact_button("Add cue")) {
        effect.cues.push_back({0, cues.begin()->first});
        changed = true;
      }
      ImGui::EndDisabled();
      for(size_t i = 0; i < effect.cues.size(); ++i) {
        auto &event = effect.cues[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * .6f);
        if(ImGui::BeginCombo("Cue ID", event.cue.c_str())) {
          for(const auto &[id, wav] : cues) {
            if(ImGui::Selectable(id.c_str(), id == event.cue) && id != event.cue) {
              event.cue = id;
              changed = true;
            }
          }
          ImGui::EndCombo();
        }
        changed |= bounded_input("At (ms)", event.at_ms, 0, effect.duration_ms);
        if(compact_button("Remove cue")) {
          effect.cues.erase(effect.cues.begin() + i);
          ImGui::PopID();
          return true;
        }
        ImGui::Separator();
        ImGui::PopID();
      }
      return changed;
    }
  };

  VfxPreview::VfxPreview(SDL_Renderer *renderer, const fs::path &root) : state_(std::make_unique<State>(renderer, root)) {}
  VfxPreview::~VfxPreview() = default;
  VfxPreview::VfxPreview(VfxPreview &&) noexcept = default;
  VfxPreview &VfxPreview::operator=(VfxPreview &&) noexcept = default;

  void VfxPreview::invalidate() {
    state_->needs_parse = true;
    state_->timeline.stop();
  }

  void VfxPreview::finish_frame() {
    if(state_->draw_frame != ImGui::GetFrameCount()) state_->timeline.stop();
  }
  bool VfxPreview::playing() const { return state_->timeline.playing(); }
  bool VfxPreview::pending() const {return !state_->needs_parse && (state_->visual_pending || !state_->authoring_error.empty() || state_->name_input!=state_->effect.name);}
  bool VfxPreview::can_history(bool redo) const {return !pending() && !(redo?state_->redo:state_->undo).empty();}
  bool VfxPreview::history(std::string &source,bool redo) {
    if(!can_history(redo)) return false;
    auto &from=redo?state_->redo:state_->undo;auto &to=redo?state_->undo:state_->redo;
    to.push_back(source);source=std::move(from.back());from.pop_back();state_->parse(source);return true;
  }

  std::string VfxPreview::add_sprite_layer(std::string &source, std::string_view sprite_path,
                                           std::string_view clip, unsigned cell) {
    constexpr std::string_view suffix = ".sprite.json";
    if(!vfx_has_suffix(sprite_path, suffix)) return "Choose a saved sprite descriptor.";
    const auto stem = sprite_path.substr(0, sprite_path.size() - suffix.size());
    if(!vfx_relative_path(stem) || vfx_has_suffix(stem, suffix))
      return "The saved sprite path is not a valid VFX sprite stem.";

    auto &s = *state_;
    if(s.needs_parse) s.parse(source);
    if(pending()) return "Apply or discard the effect's visual edits before binding a new layer.";
    if(!s.parse_error.empty()) return "Repair the effect descriptor before binding a sprite layer.";
    if(s.effect.layers.size() == vfx_layer_limit) return "The effect already has 64 sprite layers.";

    VfxLayer layer{std::string(stem), std::string(clip), cell};
    // Replace stale descriptor entries without destroying PNG textures queued by ImGui.
    s.layers.clear();
    s.sprites.erase(layer.sprite);
    auto &art = s.sprite(layer.sprite);
    std::string error;
    try {
      if(!art.error.empty()) throw std::runtime_error(art.error);
      vfx_clip(layer, art.sprite, art.grid, art.animations);
      s.effect.layers.push_back(std::move(layer));
      s.selected_layer = s.effect.layers.size() - 1;
    } catch(const std::exception &failure) { error = failure.what(); }
    s.resolve();
    if(error.empty()) source = write_vfx_descriptor(s.effect).dump(2) + '\n';
    return error;
  }

  bool VfxPreview::draw(std::string &source, const std::vector<std::string> &sprites, const std::vector<std::string> &audio,
                        const std::function<std::string(const std::string &)> &play_audio,
                        const std::function<void()> &new_sprite_layer) {
    auto &s = *state_;
    s.draw_frame = ImGui::GetFrameCount();
    if(s.needs_parse) s.parse(source);
    if(!s.parse_error.empty()) {
      ImGui::TextWrapped("%s Select Show Text to repair the effect descriptor.", s.parse_error.c_str());
      return false;
    }
    bool apply=false;
    if(pending()) {
      ImGui::TextWrapped("Unapplied visual edits · preview uses the last applied recipe. Release a drag / press Enter, or apply explicitly. Save and Undo are protected.");
      apply=compact_button("Apply visual edits");
      if(compact_button("Discard visual edits")) {s.parse(source);return false;}
      if(apply && s.name_input!=s.effect.name) {
        if(vfx_label(s.name_input)) {s.effect.name=s.name_input;s.visual_pending=true;}
        else s.authoring_error="Effect name must be a nonempty label.";
      }
    }
    ImGui::BeginDisabled(pending());
    if(compact_button("Reload referenced assets")) {
      s.layers.clear();
      s.sprites.clear();
      s.images.clear();
      s.audio_path.clear();
      s.resolve();
    }
    toolbar_next("Play effect");
    ImGui::BeginDisabled(!s.dependency_error.empty() || !s.authoring_error.empty());
    if(ImGui::Button("Play effect")) {
      s.playback_error.clear();
      s.timeline.start(now_ms());
      s.seek_particles(0,true);
    }
    ImGui::EndDisabled();
    toolbar_next("Stop effect");
    ImGui::BeginDisabled(!s.timeline.playing());
    if(ImGui::Button("Stop effect")) {
      s.timeline.stop();
      s.scrub = 0;
    }
    ImGui::EndDisabled();
    toolbar_next("Preview emission (view only)");
    if(ImGui::Checkbox("Preview emission (view only)",&s.emit_particles)) {
      if(s.emit_particles) s.seek_particles(s.scrub,true);else for(auto &emitter:s.emitters) emitter.stop(false);
    }
    ImGui::EndDisabled();
    size_t alive=0;for(const auto &emitter:s.emitters) alive+=emitter.active_count();
    toolbar_next("0 live particles · seeded replay · authoring preview");
    ImGui::TextDisabled("%zu live particles · seeded replay · authoring preview",alive);
    if(s.timeline.playing()) {
      s.timeline.update(now_ms(),s.prepared,[&](const std::string &id) {
        if(!play_audio) return;
        const auto error = play_audio(s.cues.find(id)->second);
        if(!error.empty()) s.playback_error = "Cue '" + id + "': " + error;
      });
      s.scrub = s.timeline.elapsed();
    }
    int scrub = static_cast<int>(s.scrub);
    int scrub_next = scrub;
    ImGui::TextUnformatted("Timeline (ms)");ImGui::SameLine();
    if(numeric_edit<int>("##Timeline",sdk::FieldType::Int32,scrub,scrub_next,-1.0f,std::max(1.0f,float(s.prepared.duration_ms)/300.0f),0,double(s.prepared.duration_ms),true,true)) {
      s.timeline.stop();
      s.scrub = static_cast<unsigned>(scrub_next);
    }
    s.seek_particles(s.scrub);s.draw_canvas();
    if(!s.authoring_error.empty()) ImGui::TextWrapped("%s Input is retained; no invalid recipe was saved or previewed.",s.authoring_error.c_str());
    if(!s.dependency_error.empty()) ImGui::TextWrapped("%s", s.dependency_error.c_str());
    if(!s.playback_error.empty()) ImGui::TextWrapped("%s", s.playback_error.c_str());
    if(!play_audio && !s.effect.cues.empty()) ImGui::TextDisabled("Audio preview is available in the desktop editor.");

    ImGui::InputText("Effect name", &s.name_input);
    ImGui::SameLine();
    ImGui::BeginDisabled(s.name_input == s.effect.name || !vfx_label(s.name_input));
    bool changed = compact_button("Apply name");
    ImGui::EndDisabled();
    if(changed) s.effect.name = s.name_input;
    unsigned min_duration = 1;
    for(const auto &layer : s.effect.layers) min_duration = std::max(min_duration, layer.start_ms + 1);
    for(const auto &event : s.effect.cues) min_duration = std::max(min_duration, event.at_ms);
    changed |= bounded_input("Duration (ms)", s.effect.duration_ms, min_duration, vfx_duration_limit);
    ImGui::SetItemTooltip("Must contain every layer start and cue offset (minimum %u ms).", min_duration);
    changed |= s.draw_layers(sprites, new_sprite_layer);
    changed |= s.draw_cues(audio);
    const auto active=ImGui::GetActiveID();
    const bool released=s.pending_active && active!=s.pending_active;
    if(changed) {s.visual_pending=true;s.pending_active=active;s.timeline.stop();}
    if(!s.visual_pending || (!apply && !released && (!changed || (active && !ImGui::IsKeyPressed(ImGuiKey_Enter))))) return false;
    s.pending_active=0;
    try {
      const auto json=write_vfx_descriptor(s.effect);
      read_vfx_descriptor(json);
      const auto output=json.dump(2)+'\n';
      if(output!=source) {if(s.undo.size()==20) s.undo.erase(s.undo.begin());s.undo.push_back(source);s.redo.clear();}
      s.resolve();s.authoring_error.clear();s.visual_pending=false;
      const bool edited=source!=output;source=output;return edited;
    } catch(const std::exception &error) {s.authoring_error=error.what();s.timeline.stop();return false;}
  }
}
