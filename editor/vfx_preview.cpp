#include "vfx_preview.hpp"
#include "edit_history.hpp"
#include "frame_pacing.hpp"
#include "preview_image.hpp"
#include "project_file_publication.hpp"
#include "project_paths.hpp"
#include "../libs/game_scene/vfx_descriptor.hpp"
#include "vfx_playback.hpp"
#include "toolbar.hpp"
#include "numeric_field.hpp"
#include "canvas_view.hpp"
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
      Buffer bytes;
      if(!read_file_limited(path, limit, bytes))
        throw std::runtime_error("Cannot read VFX dependency within its size limit: " + path.u8string());
      return bytes;
    }

    fs::path asset_path(const fs::path &root, std::string_view name) {
      const auto path = resolve_project_file(root, checked_relative_path(name), true);
      if(path.empty()) throw std::runtime_error("Expected a regular file inside the project: " + std::string(name));
      return path;
    }

    uint32_t now_ms() { return static_cast<uint32_t>(static_cast<uint64_t>(ImGui::GetTime() * 1000.0)); }

    // The visible label sits on its own row; the box gets a hidden ID so typed entry never draws the label beside it.
    bool bounded_input(const char *label, unsigned &value, unsigned minimum, unsigned maximum) {
      ImGui::TextUnformatted(label);
      unsigned next = value;
      ImGui::PushID(label);
      const bool committed = numeric_edit<unsigned>("##value", sdk::FieldType::UInt32, value, next, -1.0f, 1.0f, minimum, maximum);
      ImGui::PopID();
      if(!committed) return false;
      const bool changed = next != value;
      value = next;
      return changed;
    }

    bool float_input(const char *label, float &value, float speed,
                     double minimum = -std::numeric_limits<double>::infinity(),
                     double maximum = std::numeric_limits<double>::infinity()) {
      ImGui::TextUnformatted(label);
      float next = value;
      ImGui::PushID(label);
      const bool committed = numeric_edit<float>("##value", sdk::FieldType::Float, value, next, -1.0f, speed, minimum, maximum);
      ImGui::PopID();
      if(!committed) return false;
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
    VfxPlayback playback;
    std::vector<const VfxAnimation *> clips;
    bool emit_particles=true;
    // Automatic playback is silent; Play effect replays with the audio cues.
    bool audible=true;
    std::string authoring_error;
    std::vector<std::string> undo,redo;
    bool visual_pending=false;
    ImGuiID pending_active=0;
    std::string audio_path, audio_error, parse_error, dependency_error, playback_error, name_input;
    size_t selected_layer = 0;
    unsigned scrub = 0;
    int draw_frame = -1;
    int left = 0, top = 0, right = 1, bottom = 1;
    // View coordinates are effect pixels relative to the framed bounds' centre, at a zoom relative to the fit, so an
    // unnavigated view keeps framing the effect as its bounds change.
    CanvasView view;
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
      clips.clear();
      if(!playback.bind(prepared)) throw std::runtime_error("Invalid particle emitter configuration.");
      layers.reserve(effect.layers.size());
      left = top = 0;
      right = bottom = 1;
      for(size_t layer_index=0;layer_index<effect.layers.size();++layer_index) {
        const auto &layer=effect.layers[layer_index];
        try {
          int width=1,height=1;
          if(layer.disc_count) layers.push_back({});
          else {
            auto &preview = sprite(layer.sprite);
            if(!preview.error.empty()) throw std::runtime_error(preview.error);
            layers.push_back({&preview, vfx_clip(layer, preview.sprite, preview.grid, preview.animations)});
            width=static_cast<int>(preview.grid.width);
            height=static_cast<int>(preview.grid.height);
          }
          left = std::min(left, layer.x);
          top = std::min(top, layer.y);
          right = std::max(right, layer.x + width);
          bottom = std::max(bottom, layer.y + height);
          if(layer.particles) {
            // Frame where particles can travel in their life (ignoring drag), so fountains and rising smoke stay in view.
            const auto &p = *layer.particles;
            const float life = p.lifetime_ms.max / 1000.0f, limit = 4096;
            const auto reach = [&](float speed, float pull) {
              // Furthest distance along one direction for a launch speed and a constant pull towards it.
              const float distance = pull < 0 ? speed * speed / (-2 * pull) : speed * life + pull * life * life * .5f;
              return static_cast<int>(std::ceil(std::min(std::min(distance, speed * life + std::abs(pull) * life * life * .5f), limit)));
            };
            // The largest sideways, upward and downward share of the launch speed over the direction range (y grows down).
            float across = 0, rise = 0, fall = 0;
            const float span = std::min(p.direction.max - p.direction.min, 6.2831853f);
            for(int step = 0; step <= 64; ++step) {
              const float angle = p.direction.min + span * float(step) / 64;
              across = std::max(across, std::abs(std::cos(angle)));
              rise = std::max(rise, -std::sin(angle));
              fall = std::max(fall, std::sin(angle));
            }
            const float side = std::max(std::abs(p.velocity_x.min), std::abs(p.velocity_x.max)) + p.speed.max * across;
            const float spawn_x = p.shape == blit::ParticleShape::Circle ? p.radius : p.shape == blit::ParticleShape::Rectangle ? p.half_extents.x : 0;
            const float spawn_y = p.shape == blit::ParticleShape::Circle ? p.radius : p.shape == blit::ParticleShape::Rectangle ? p.half_extents.y : 0;
            float scale = layer.disc_count ? 0 : .5f * std::max(width, height);
            for(unsigned d = 0; d < layer.disc_count; ++d) scale = std::max(scale, layer.discs[d].scale);
            const float radius = std::min(p.size.max * std::max(1.0f, p.end_size) * scale, limit);
            const int pad_x = static_cast<int>(std::ceil(std::min(spawn_x, limit) + radius)), pad_y = static_cast<int>(std::ceil(std::min(spawn_y, limit) + radius));
            left = std::min(left, layer.x - pad_x - reach(side, std::abs(p.gravity.x)));
            right = std::max(right, layer.x + pad_x + 1 + reach(side, std::abs(p.gravity.x)));
            top = std::min(top, layer.y - pad_y - reach(p.speed.max * rise + std::max(0.0f, -p.velocity_y.min), -p.gravity.y));
            // A ground bounds the fall; it is framed below.
            if(!p.ground.enabled) bottom = std::max(bottom, layer.y + pad_y + 1 + reach(p.speed.max * fall + std::max(0.0f, p.velocity_y.max), p.gravity.y));
          }
          // Frame the ground a particle layer bounces on, so falling particles stay in view.
          if(layer.particles && layer.particles->ground.enabled) {
            const auto &ground = layer.particles->ground;
            float surface_top = ground.y;
            for(uint32_t block = 0; block < ground.block_count; ++block) surface_top = std::min(surface_top, ground.blocks[block].top);
            top = std::min(top, layer.y + static_cast<int>(std::floor(surface_top)));
            bottom = std::max(bottom, layer.y + static_cast<int>(std::ceil(ground.y)) + 1);
          }
        } catch(const std::exception &error) {
          if(dependency_error.empty()) dependency_error = "Layer " + std::to_string(layers.size() + 1) + ", " + layer.sprite + ": " + error.what();
          layers.push_back({});
        }
        clips.push_back(layers.back().clip);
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
        autoplay();
      } catch(const std::exception &error) { parse_error = error.what(); }
    }
    void seek_particles(unsigned time,bool restart=false) {
      if(restart) playback.rewind();
      playback.seek(prepared,time,blit::Vec2(),1,emit_particles);
    }
    // Opening or changing an effect plays it straight away, so effects that only emit over time (rain) show
    // without pressing Play.
    void autoplay() {
      if(!dependency_error.empty() || !authoring_error.empty()) return;
      audible=false;
      playback_error.clear();
      timeline.start(now_ms());
      seek_particles(0,true);
    }


    void draw_canvas() {
      if(ImGui::Button("Fit View")) view.reset();
      item_tooltip("Reset pan and frame the effect. Wheel: zoom at the cursor. Middle or left drag: pan.");
      const auto top_left = ImGui::GetCursorScreenPos();
      const ImVec2 size{std::max(1.0f, ImGui::GetContentRegionAvail().x), 9 * ImGui::GetFontSize()};
      ImGui::InvisibleButton("##vfx_canvas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
      CanvasView::claim_wheel();
      const ImVec2 bottom_right{top_left.x + size.x, top_left.y + size.y};
      const float fit = std::min({3.0f, size.x / (right - left + 16), size.y / (bottom - top + 16)});
      view.place({top_left.x + size.x * .5f, top_left.y + size.y * .5f}, fit);
      if(!view.fitted()) view.fit(0, 0, fit);
      view.start_pan_on_click(ImGui::IsItemActivated(), true);
      if(view.follow_pan(ImGui::IsItemActive())) view.pan_by(ImGui::GetIO().MouseDelta);
      view.wheel(ImGui::IsItemHovered(), {1.2, .1, 32});
      if(view.panning()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
      auto &canvas = *ImGui::GetWindowDrawList();
      canvas.AddRectFilled(top_left, bottom_right, IM_COL32(27, 29, 33, 255));
      canvas.PushClipRect(top_left, bottom_right, true);
      const auto scale = float(view.scale());
      const ImVec2 origin = view.to_screen(-(left + right) * .5, -(top + bottom) * .5);
      const auto cross = IM_COL32(110, 113, 120, 255);
      canvas.AddLine({origin.x, top_left.y}, {origin.x, bottom_right.y}, cross);
      canvas.AddLine({top_left.x, origin.y}, {bottom_right.x, origin.y}, cross);
      // Grounds sit under every layer of the effect.
      if(scrub<prepared.duration_ms) for(const auto &layer:prepared.layers) {
        if(!layer.particles || !layer.particles->ground.enabled || scrub<layer.start_ms) continue;
        const auto &ground = layer.particles->ground;
        const auto surface = IM_COL32(120, 150, 110, 255);
        const float y = origin.y + (layer.y + ground.y) * scale;
        canvas.AddLine({top_left.x, y}, {bottom_right.x, y}, surface);
        for(uint32_t block = 0; block < ground.block_count; ++block) {
          const auto &raised = ground.blocks[block];
          canvas.AddRect({origin.x + (layer.x + raised.left) * scale, origin.y + (layer.y + raised.top) * scale},
                         {origin.x + (layer.x + raised.right) * scale, y}, surface);
        }
      }
      const auto sprite=[&](size_t i,unsigned cell) {
        if(!layers[i].art) return;
        const auto &layer=prepared.layers[i];
        const auto &grid=layers[i].art->grid;
        const ImVec2 uv{float(cell % grid.columns) / grid.columns, float(cell / grid.columns) / grid.rows};
        const ImVec2 min{origin.x + layer.x * scale, origin.y + layer.y * scale};
        canvas.AddImage(reinterpret_cast<ImTextureID>(layers[i].art->image->texture.get()), min,
                        {min.x + grid.width * scale, min.y + grid.height * scale}, uv,
                        {uv.x + 1.0f / grid.columns, uv.y + 1.0f / grid.rows});
      };
      const auto particle=[&](size_t i,const blit::Particle &particle,unsigned cell) {
        const auto &layer=prepared.layers[i];
        if(layer.disc_count) {
          // The SDK's disc rule: radius int(size * scale) whole pixels, 0 being the particle's own pixel, kept at
          // least one screen pixel wide when the canvas is zoomed out.
          const ImVec2 pixel{origin.x+std::floor(particle.pos.x)*scale,origin.y+std::floor(particle.pos.y)*scale};
          for(unsigned d=0;d<layer.disc_count;++d) {
            const auto alpha=(unsigned(particle.color.a)*layer.discs[d].alpha+127)/255;
            if(!alpha) continue;
            const auto color=IM_COL32(particle.color.r,particle.color.g,particle.color.b,alpha);
            const float radius=std::floor(particle.size*layer.discs[d].scale)*scale,side=std::max(1.0f,scale);
            if(pixel.x+radius+side<top_left.x || pixel.x-radius>bottom_right.x || pixel.y+radius+side<top_left.y || pixel.y-radius>bottom_right.y) continue;
            if(radius==0) canvas.AddRectFilled(pixel,{pixel.x+side,pixel.y+side},color);
            else canvas.AddCircleFilled({pixel.x+scale*.5f,pixel.y+scale*.5f},std::max(.5f,radius),color);
          }
          return;
        }
        if(!layers[i].art) return;
        const auto &grid=layers[i].art->grid;
        // A zoomed-out preview would shrink 1 px drops below a screen pixel, where they rasterize to nothing.
        const float hw=std::max(.5f,grid.width*particle.size*scale*.5f),hh=std::max(.5f,grid.height*particle.size*scale*.5f);
        const float cosine=std::cos(particle.rotation),sine=std::sin(particle.rotation);
        const ImVec2 center{origin.x+particle.pos.x*scale,origin.y+particle.pos.y*scale};
        const float radius=std::abs(cosine)*hw+std::abs(sine)*hh,vertical=std::abs(sine)*hw+std::abs(cosine)*hh;
        if(center.x+radius<top_left.x || center.x-radius>bottom_right.x || center.y+vertical<top_left.y || center.y-vertical>bottom_right.y) return;
        const auto corner=[&](float x,float y) {return ImVec2(center.x+cosine*x-sine*y,center.y+sine*x+cosine*y);};
        const float u=float(cell%grid.columns)/grid.columns,v=float(cell/grid.columns)/grid.rows;
        canvas.AddImageQuad(reinterpret_cast<ImTextureID>(layers[i].art->image->texture.get()),corner(-hw,-hh),corner(hw,-hh),corner(hw,hh),corner(-hw,hh),
          {u,v},{u+1.f/grid.columns,v},{u+1.f/grid.columns,v+1.f/grid.rows},{u,v+1.f/grid.rows},
          IM_COL32(particle.color.r,particle.color.g,particle.color.b,particle.color.a));
      };
      playback.visit(prepared,clips,sprite,particle);
      canvas.PopClipRect();
    }

    bool draw_layers(const std::vector<std::string> &available, const std::function<void()> &new_sprite_layer) {
      auto &list = effect.layers;
      bool changed = false;
      if(!disclosure_separator_row("##effect_layers","Effect layers / emitters (back to front)",
         ImGuiTreeNodeFlags_DefaultOpen|ImGuiTreeNodeFlags_SpanAvailWidth|ImGuiTreeNodeFlags_FramePadding|ImGuiTreeNodeFlags_NoTreePushOnOpen)) return false;
      ImGui::SetNextItemWidth(labelled_item_width("Add layer"));
      constexpr const char *discs_label = "Discs (no sprite)";
      const auto make_discs = [](VfxLayer &layer) {
        layer.sprite.clear();
        layer.clip.clear();
        layer.cell = layer.clip_offset_ms = 0;
        layer.disc_count = 1;
        layer.discs[0] = {};
        if(!layer.particles) layer.particles = blit::ParticleConfig{};
      };
      const auto layer_name = [&](const VfxLayer &layer) { return layer.disc_count ? discs_label : layer.sprite.c_str(); };
      if(ImGui::BeginCombo("Add layer", "Choose a sprite or discs")) {
        if(list.size() == vfx_layer_limit) ImGui::TextDisabled("Maximum of 64 layers reached.");
        else if(ImGui::Selectable(discs_label)) {
          make_discs(list.emplace_back());
          selected_layer = list.size() - 1;
          changed = true;
        }
        item_tooltip("Particles drawn as flat filled circles or single pixels, the cheapest particle draw on handhelds.");
        if(available.empty()) ImGui::TextDisabled("Save a sprite or use New layer from PNG.");
        if(list.size() < vfx_layer_limit) for(const auto &stem : available) {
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
      ImGui::SetNextItemWidth(labelled_item_width("Layer"));
      if(ImGui::BeginCombo("Layer", layer_name(list[selected_layer]))) {
        for(size_t i = 0; i < list.size(); ++i) {
          const auto label = std::to_string(i + 1) + ". " + layer_name(list[i]);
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
      toolbar_next("Move front");
      ImGui::BeginDisabled(selected_layer + 1 == list.size());
      if(compact_button("Move front")) {
        std::swap(list[selected_layer], list[selected_layer + 1]);
        ++selected_layer;
        changed = true;
      }
      ImGui::EndDisabled();
      toolbar_next("Remove layer");
      if(compact_button("Remove layer")) {
        list.erase(list.begin() + selected_layer);
        selected_layer = list.empty() ? 0 : std::min(selected_layer, list.size() - 1);
        return true;
      }

      auto &layer = list[selected_layer];
      ImGui::SetNextItemWidth(labelled_item_width("Sprite"));
      if(ImGui::BeginCombo("Sprite", layer_name(layer))) {
        if(ImGui::Selectable(discs_label, layer.disc_count != 0) && !layer.disc_count) {
          make_discs(layer);
          changed = true;
        }
        for(const auto &stem : available) {
          if(!vfx_relative_path(stem) || vfx_has_suffix(stem, ".sprite.json")) continue;
          if(ImGui::Selectable(stem.c_str(), !layer.disc_count && stem == layer.sprite) && (layer.disc_count || stem != layer.sprite)) {
            layer.sprite = stem;
            layer.clip.clear();
            layer.cell = layer.clip_offset_ms = 0;
            layer.disc_count = 0;
            changed = true;
          }
        }
        ImGui::EndCombo();
      }
      if(layer.disc_count) {
        ImGui::TextWrapped("Each particle draws these filled circles in order: radius = scale x particle size in whole pixels "
                           "(0 draws the particle's single pixel); alpha multiplies the particle's alpha.");
        for(unsigned d = 0; d < layer.disc_count; ++d) {
          auto &disc = layer.discs[d];
          ImGui::PushID(static_cast<int>(d));
          ImGui::Text("Disc %u", d + 1);
          changed |= float_input("Radius scale", disc.scale, .05f, 0, 1024);
          changed |= bounded_input("Alpha (0-255)", disc.alpha, 0, 255);
          ImGui::BeginDisabled(layer.disc_count == 1);
          const bool remove = compact_button("Remove disc");
          ImGui::EndDisabled();
          ImGui::PopID();
          if(remove) {
            std::copy(layer.discs + d + 1, layer.discs + layer.disc_count, layer.discs + d);
            --layer.disc_count;
            changed = true;
            break;
          }
        }
        ImGui::BeginDisabled(layer.disc_count == vfx_disc_limit);
        if(compact_button("Add disc")) {
          layer.discs[layer.disc_count++] = {};
          changed = true;
        }
        ImGui::EndDisabled();
      } else {
        const auto &art = sprite(layer.sprite);
        ImGui::SetNextItemWidth(labelled_item_width("Frame source"));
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
      }
      changed |= bounded_input("Start (ms)", layer.start_ms, 0, effect.duration_ms - 1);
      ImGui::TextUnformatted("Offset (px)");
      int offset[] = {layer.x, layer.y};
      if(numeric_pair<int>("##Offset X (px)", "##Offset Y (px)", sdk::FieldType::Int32, offset, 1.0f, -vfx_position_limit, vfx_position_limit)) {
        changed |= offset[0] != layer.x || offset[1] != layer.y;
        layer.x = offset[0];
        layer.y = offset[1];
      }
      bool particles=layer.particles.has_value();
      ImGui::BeginDisabled(layer.disc_count != 0);
      if(ImGui::Checkbox("Particle emitter",&particles)) {if(particles) layer.particles=blit::ParticleConfig{};else layer.particles.reset();changed=true;}
      ImGui::EndDisabled();
      item_tooltip(layer.disc_count ? "A disc layer is always a particle emitter; choose a sprite to make an ordinary sprite layer."
                                             : "One reusable sprite/clip asset emits many independently simulated particles. Audio remains on the shared effect timeline.");
      if(layer.particles) {
        auto &p=*layer.particles;
        changed|=bounded_input("Repeatable seed",layer.seed,0,UINT32_MAX);
        ImGui::TextWrapped("Ordered recipe: Spawn -> Velocity / forces -> Color, size and rotation over lifetime. Pixels, seconds and radians; fixed bounded pool.");
        const auto range=[&](const char *name,blit::ParticleRange &range,float speed) {
          ImGui::TextUnformatted(name);
          float pair[]{range.min,range.max};
          ImGui::PushID(name);
          if(numeric_pair<float>("##min","##max",sdk::FieldType::Float,pair,speed)) {range={pair[0],pair[1]};changed=true;}
          ImGui::PopID();
        };
        if(ImGui::TreeNodeEx("1. Spawn",ImGuiTreeNodeFlags_DefaultOpen)) {
          changed|=bounded_input("Capacity",p.capacity,0,UINT32_MAX);
          changed|=bounded_input("Burst count",p.burst,0,UINT32_MAX);
          changed|=float_input("Rate (particles / second)",p.rate,.5f,0);
          changed|=bounded_input("Emission duration (ms)",p.duration_ms,0,UINT32_MAX);
          item_tooltip("0 emits continuously until the effect ends or emission is stopped. Capacity is explicit; a full pool drops births.");
          int shape=int(p.shape);
          if(ImGui::Combo("Shape",&shape,"Point\0Circle\0Rectangle\0")) {p.shape=blit::ParticleShape(shape);changed=true;}
          if(p.shape==blit::ParticleShape::Circle) changed|=float_input("Radius (px)",p.radius,.5f,0);
          if(p.shape==blit::ParticleShape::Rectangle) {
            float xy[]{p.half_extents.x,p.half_extents.y};
            ImGui::TextUnformatted("Half extents (px)");
            if(numeric_pair<float>("##Half extents X","##Half extents Y",sdk::FieldType::Float,xy,.5f,0)) {p.half_extents=blit::Vec2(xy[0],xy[1]);changed=true;}
          }
          range("Lifetime min / max (ms)",p.lifetime_ms,10);
          range("Speed min / max (px/s)",p.speed,.5f);
          range("Direction min / max (radians)",p.direction,.01f);
          range("Extra velocity X min / max (px/s)",p.velocity_x,.5f);
          range("Extra velocity Y min / max (px/s)",p.velocity_y,.5f);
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
          ImGui::TextUnformatted("Wind amplitude XY (px/s²)");
          float wind[]{p.wind.amplitude.x,p.wind.amplitude.y};
          if(numeric_pair<float>("##Wind X","##Wind Y",sdk::FieldType::Float,wind,.1f)) {p.wind.amplitude=blit::Vec2(wind[0],wind[1]);changed=true;}
          changed|=bounded_input("Wind period (ms, 0 = off)",p.wind.period_ms,0,60000);
          item_tooltip("Wind pushes with amplitude x sin(2 pi (time + phase) / period), on the emitter's own clock.");
          changed|=bounded_input("Wind phase (ms)",p.wind.phase_ms,0,p.wind.period_ms);
          if(ImGui::Checkbox("Ground (bounce)",&p.ground.enabled)) changed=true;
          item_tooltip("A floor below each particle's birth point. Contacts reverse vertical speed by restitution and set horizontal speed to slide x speed + splash.");
          if(p.ground.enabled) {
            auto &ground=p.ground;
            changed|=float_input("Ground Y below origin (px)",ground.y,.5f);
            range("Restitution min / max (0-1)",ground.restitution,.01f);
            changed|=float_input("Slide (horizontal speed kept, 0-1)",ground.slide,.01f,0,1);
            range("Splash min / max (px/s)",ground.splash,.5f);
            for(uint32_t block=0;block<ground.block_count;++block) {
              auto &raised=ground.blocks[block];
              ImGui::PushID(static_cast<int>(block));
              ImGui::Text("Raised block %u: left / right (px)",block+1);
              float x[]{raised.left,raised.right};
              if(numeric_pair<float>("##Block left","##Block right",sdk::FieldType::Float,x,.5f)) {raised.left=x[0];raised.right=x[1];changed=true;}
              changed|=float_input("Block top below origin (px)",raised.top,.5f);
              if(compact_button("Remove block")) {
                std::copy(ground.blocks+block+1,ground.blocks+ground.block_count,ground.blocks+block);
                --ground.block_count;
                changed=true;
              }
              ImGui::PopID();
            }
            ImGui::BeginDisabled(ground.block_count==4);
            if(compact_button("Add raised block")) {ground.blocks[ground.block_count++]={-8,8,ground.y-8};changed=true;}
            ImGui::EndDisabled();
          }
          ImGui::TreePop();
        }
        if(ImGui::TreeNodeEx("3. Over lifetime",ImGuiTreeNodeFlags_DefaultOpen)) {
          changed|=float_input("End scale multiplier",p.end_size,.01f);
          const auto color=[&](const char *name,blit::ParticleColor &color) {
            float rgba[]{color.r/255.f,color.g/255.f,color.b/255.f,color.a/255.f};
            if(color_edit_button(name,rgba)) {color={uint8_t(std::lround(rgba[0]*255)),uint8_t(std::lround(rgba[1]*255)),uint8_t(std::lround(rgba[2]*255)),uint8_t(std::lround(rgba[3]*255))};changed=true;}
          };
          color("Birth color / alpha",p.color);
          for(uint32_t stop=0;stop<p.color_stop_count;++stop) {
            ImGui::PushID(static_cast<int>(stop));
            changed|=float_input("Stop at (life fraction)",p.color_stops[stop].at,.01f,0,1);
            color("Stop color / alpha",p.color_stops[stop].color);
            if(compact_button("Remove stop")) {
              std::copy(p.color_stops+stop+1,p.color_stops+p.color_stop_count,p.color_stops+stop);
              --p.color_stop_count;
              changed=true;
            }
            ImGui::PopID();
          }
          ImGui::BeginDisabled(p.color_stop_count==4);
          if(compact_button("Add color stop")) {
            const float previous=p.color_stop_count?p.color_stops[p.color_stop_count-1].at:0;
            const auto previous_color=p.color_stop_count?p.color_stops[p.color_stop_count-1].color:p.color;
            p.color_stops[p.color_stop_count++]={(previous+1)/2,previous_color};
            changed=true;
          }
          ImGui::EndDisabled();
          color("End color / alpha",p.end_color);
          ImGui::TreePop();
        }
        if(ImGui::TreeNodeEx("4. Streak",ImGuiTreeNodeFlags_DefaultOpen)) {
          auto &streak=layer.streak;
          if(bounded_input("Streak time (ms, 0 = off)",streak.ms,0,1000)) {
            if(streak.ms && !streak.max_length) streak.max_length=3;
            changed=true;
          }
          item_tooltip("Draws fading copies behind each particle along its velocity: one per pixel of speed x time, up to the maximum length.");
          if(streak.ms) {
            changed|=bounded_input("Streak max length (px)",streak.max_length,1,64);
            changed|=bounded_input("Streak tail alpha (0-255)",streak.tail_alpha,0,255);
          }
          ImGui::TreePop();
        }
        if(!blit::valid_particle_config(p)) ImGui::TextWrapped("Invalid emitter: capacity 1-65536; burst 0-65536; rate 0-10000/s; finite nonnegative extents / drag / scale, ordered ranges and positive lifetime; color stops strictly increasing between 0 and 1; wind period up to 60000 ms; restitution and slide 0-1; block left <= right. Correct these values or discard the visual draft.");
      }
      return changed;
    }

    bool draw_cues(const std::vector<std::string> &available) {
      bool changed = false;
      if(!disclosure_separator_row("##audio_timeline","Audio timeline",
         ImGuiTreeNodeFlags_DefaultOpen|ImGuiTreeNodeFlags_SpanAvailWidth|ImGuiTreeNodeFlags_FramePadding|ImGuiTreeNodeFlags_NoTreePushOnOpen)) return false;
      ImGui::SetNextItemWidth(labelled_item_width("Audio descriptor"));
      if(begin_value_combo("Audio descriptor", effect.audio.empty() ? "None" : effect.audio.c_str())) {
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
        ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x * .6f, labelled_item_width("Cue ID")));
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
  bool VfxPreview::pending() const {return !state_->needs_parse && (state_->visual_pending || !state_->authoring_error.empty() || state_->name_input!=state_->effect.name);}
  bool VfxPreview::can_history(bool redo) const {return !pending() && !(redo?state_->redo:state_->undo).empty();}
  bool VfxPreview::history(std::string &source,bool redo) {
    if(!can_history(redo)) return false;
    auto &from=redo?state_->redo:state_->undo;auto &to=redo?state_->undo:state_->redo;
    to.push_back(source);source=std::move(from.back());from.pop_back();state_->parse(source);return true;
  }

  std::string VfxPreview::draft(std::string &note) const {
    auto effect=state_->effect;
    if(vfx_label(state_->name_input)) effect.name=state_->name_input;
    else note="Effect name: "+state_->name_input;
    const auto json=write_vfx_descriptor(effect);
    try {read_vfx_descriptor(json);}
    catch(const std::exception &error) {note=std::string(error.what())+" Correct it with Show Text.";}
    return json.dump(2)+'\n';
  }
  void VfxPreview::replace(std::string &source,std::string text) {
    push_history(state_->undo,std::exchange(source,std::move(text)));
    state_->redo.clear();
    invalidate();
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
      s.audible=true;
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
      if(s.emit_particles) s.seek_particles(s.scrub,true);else s.seek_particles(s.scrub);
    }
    ImGui::EndDisabled();
    const size_t alive=s.playback.live_particles();
    toolbar_next("0 live particles · seeded replay · authoring preview");
    wrapped_hint("%zu live particles · seeded replay · authoring preview",alive);
    if(s.timeline.playing()) {
      s.timeline.update(now_ms(),s.prepared,[&](const std::string &id) {
        if(!play_audio || !s.audible) return;
        const auto error = play_audio(s.cues.find(id)->second);
        if(!error.empty()) s.playback_error = "Cue '" + id + "': " + error;
      });
      s.scrub = s.timeline.elapsed();
      request_frame();
    }
    int scrub = static_cast<int>(s.scrub);
    ImGui::SetNextItemWidth(labelled_item_width("Timeline (ms)"));
    if(slider_field("Timeline (ms)", scrub, 0, int(s.prepared.duration_ms), "%d ms")) {
      s.timeline.stop();
      s.scrub = static_cast<unsigned>(scrub);
    }
    s.seek_particles(s.scrub);s.draw_canvas();
    if(!s.authoring_error.empty()) ImGui::TextWrapped("%s Input is retained; no invalid recipe was saved or previewed.",s.authoring_error.c_str());
    if(!s.dependency_error.empty()) ImGui::TextWrapped("%s", s.dependency_error.c_str());
    if(!s.playback_error.empty()) ImGui::TextWrapped("%s", s.playback_error.c_str());
    if(!play_audio && !s.effect.cues.empty()) ImGui::TextDisabled("Audio preview is available in the desktop editor.");

    const auto &style = ImGui::GetStyle();
    ImGui::SetNextItemWidth(labelled_item_width("Effect name", style.ItemSpacing.x + ImGui::CalcTextSize("Apply name").x + style.FramePadding.x * 2));
    ImGui::InputText("Effect name", &s.name_input);
    toolbar_next("Apply name");
    ImGui::BeginDisabled(s.name_input == s.effect.name || !vfx_label(s.name_input));
    bool changed = compact_button("Apply name");
    ImGui::EndDisabled();
    if(changed) s.effect.name = s.name_input;
    unsigned min_duration = 1;
    for(const auto &layer : s.effect.layers) min_duration = std::max(min_duration, layer.start_ms + 1);
    for(const auto &event : s.effect.cues) min_duration = std::max(min_duration, event.at_ms);
    changed |= bounded_input("Duration (ms)", s.effect.duration_ms, min_duration, vfx_duration_limit);
    item_tooltip("Must contain every layer start and cue offset (minimum %u ms).", min_duration);
    changed |= s.draw_layers(sprites, new_sprite_layer);
    changed |= s.draw_cues(audio);
    // Visual edits are committed as one Undo step per gesture, not per frame. `pending_active` remembers which widget
    // made the edit; a commit happens when Apply is pressed, when that widget is released (the active ID moved on),
    // or on a frame with a change that is not part of an ongoing drag or typing session (no active widget, or Enter).
    const auto active=ImGui::GetActiveID();
    const bool released=s.pending_active && active!=s.pending_active;
    if(changed) {s.visual_pending=true;s.pending_active=active;s.timeline.stop();}
    if(!s.visual_pending || (!apply && !released && (!changed || (active && !ImGui::IsKeyPressed(ImGuiKey_Enter))))) return false;
    s.pending_active=0;
    try {
      const auto json=write_vfx_descriptor(s.effect);
      read_vfx_descriptor(json);
      const auto output=json.dump(2)+'\n';
      if(output!=source) {push_history(s.undo,source);s.redo.clear();}
      s.resolve();s.authoring_error.clear();s.visual_pending=false;s.autoplay();
      const bool edited=source!=output;source=output;return edited;
    } catch(const std::exception &error) {s.authoring_error=error.what();s.timeline.stop();return false;}
  }
}
