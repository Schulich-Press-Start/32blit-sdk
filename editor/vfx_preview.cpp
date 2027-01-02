#include "vfx_preview.hpp"
#include "effect_editor.hpp"
#include "preview_image.hpp"
#include "project_file_publication.hpp"
#include "project_paths.hpp"
#include "../libs/game_scene/vfx_descriptor.hpp"
#include "vfx_playback.hpp"
#include "canvas_view.hpp"

#include <cmath>
#include <limits>
#include <map>

namespace editor {
  namespace {
    namespace fs = std::filesystem;
    using namespace sdk::detail;
    constexpr size_t vfx_image_limit = 16 * 1024 * 1024;
    constexpr double unlimited = std::numeric_limits<double>::infinity();
    constexpr const char *discs_label = "Discs (no sprite)";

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
  bool is_vfx3d_descriptor(std::string_view path) { return vfx_has_suffix(path, ".vfx3d.json"); }
  bool is_vfx_project_path(std::string_view path) { return vfx_relative_path(path) && is_vfx_descriptor(path); }
  std::string read_effect_file(const fs::path &root, std::string_view name) {
    return read_vfx_file<std::string>(asset_path(root, name), vfx_image_limit);
  }

  namespace {
  class Vfx2DEditor final : public EffectEditor {
  public:
    Vfx2DEditor(SDL_Renderer *renderer, const fs::path &root) : renderer(renderer), root(root) {
      read_text = [root](const std::string &name) { return read_effect_file(root, name); };
    }

  private:
    SDL_Renderer *renderer;
    fs::path root;
    // The effect being edited, and the last valid one, which plays.
    VfxDescriptor effect, prepared;
    std::map<fs::path, PreviewImage> images;
    std::map<std::string, SpritePreview, std::less<>> sprites;
    // Textures that this frame may still draw.
    std::vector<PreviewImage> retired;
    std::vector<LayerPreview> layers;
    VfxPlayback playback;
    std::vector<const VfxAnimation *> clips;
    bool emit_particles = true;
    int left = 0, top = 0, right = 1, bottom = 1;
    // View coordinates are effect pixels relative to the framed bounds' centre, at a zoom relative to the fit, so an
    // unnavigated view keeps framing the effect as its bounds change.
    CanvasView view;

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

    std::string apply() override {
      prepared = effect;
      std::string problem;
      layers.clear();
      clips.clear();
      if(!playback.bind(prepared)) return "A particle layer has values that cannot be played.";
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
          if(problem.empty()) problem = "Layer " + std::to_string(layers.size() + 1) + ", " + layer.sprite + ": " + error.what();
          layers.push_back({});
        }
        clips.push_back(layers.back().clip);
      }
      return problem;
    }

    Common common() noexcept override { return {effect.name, effect.duration_ms, effect.audio, effect.cues}; }
    std::string write() const override { return write_vfx_descriptor(effect).dump(2) + '\n'; }
    void read(const std::string &text) override { effect = read_vfx_descriptor(nlohmann::json::parse(text)); }
    void check(const std::string &text) const override { read_vfx_descriptor(nlohmann::json::parse(text)); }
    size_t layer_count() const noexcept override { return effect.layers.size(); }
    size_t layer_limit() const noexcept override { return vfx_layer_limit; }
    static std::string layer_name(const VfxLayer &layer) {
      if(layer.disc_count) return discs_label;
      const auto slash = layer.sprite.find_last_of('/');
      auto name = slash == layer.sprite.npos ? layer.sprite : layer.sprite.substr(slash + 1);
      return layer.clip.empty() ? name : name + " (" + layer.clip + ")";
    }
    Row row(size_t index) const override {
      const auto &layer = effect.layers[index];
      const unsigned rest = effect.duration_ms - std::min(layer.start_ms, effect.duration_ms);
      return {layer_name(layer), layer.start_ms, layer.particles && layer.particles->duration_ms ? std::min(layer.particles->duration_ms, rest) : rest, 0,
              layer.particles ? unsigned(layer.particles->lifetime_ms.max) : 0};
    }
    unsigned &layer_start(size_t index) noexcept override { return effect.layers[index].start_ms; }
    void copy_layer(size_t index) override { effect.layers.push_back(VfxLayer(effect.layers[index])); }
    void swap_layers(size_t a, size_t b) override { std::swap(effect.layers[a], effect.layers[b]); }
    void erase_layer(size_t index) override { effect.layers.erase(effect.layers.begin() + std::ptrdiff_t(index)); }
    const char *order_hint() const noexcept override { return "Lower layers in this list are drawn in front."; }
    void reload() override {
      layers.clear();
      sprites.clear();
      for(auto &[path, image] : images) retired.push_back(std::move(image));
      images.clear();
    }
    void append_sprite(std::string stem, std::string_view clip, unsigned cell) override {
      VfxLayer layer{std::move(stem), std::string(clip), cell};
      layers.clear();
      sprites.erase(layer.sprite);
      auto &art = sprite(layer.sprite);
      if(!art.error.empty()) throw std::runtime_error(art.error);
      vfx_clip(layer, art.sprite, art.grid, art.animations);
      effect.layers.push_back(std::move(layer));
    }
    bool draw_effect_settings() override {
      wrapped_hint("At the end everything vanishes, also particles that still fly.");
      return false;
    }

    static void make_discs(VfxLayer &layer) {
      layer.sprite.clear();
      layer.clip.clear();
      layer.cell = layer.clip_offset_ms = 0;
      layer.disc_count = 1;
      layer.discs[0] = {};
      if(!layer.particles) layer.particles = blit::ParticleConfig{};
    }
    bool draw_add_layer(const EffectAssets &assets) override {
      bool added = false;
      if(ImGui::Selectable(discs_label)) {
        make_discs(effect.layers.emplace_back());
        added = true;
      }
      item_tooltip("Particles drawn as flat filled circles or single pixels, the cheapest particle draw on handhelds.");
      if(ImGui::Selectable("New sprite from PNG...")) assets.new_sprite_layer();
      ImGui::SeparatorText("Sprites");
      if(assets.sprites.empty()) ImGui::TextDisabled("This project has no sprites.");
      for(const auto &stem : assets.sprites) {
        if(!vfx_relative_path(stem) || vfx_has_suffix(stem, ".sprite.json") || !ImGui::Selectable(stem.c_str())) continue;
        effect.layers.push_back(VfxLayer{stem});
        added = true;
      }
      return added;
    }

    void draw_view(float time, bool restart, ImVec2 size) override {
      retired.clear();
      const float before = ImGui::GetCursorPosY();
      if(ImGui::Button("Fit")) view.reset();
      item_tooltip("Show the whole effect. Wheel: zoom at the cursor. Left or middle drag: pan.");
      toolbar_next("Emit particles");
      if(ImGui::Checkbox("Emit particles", &emit_particles)) restart = restart || emit_particles;
      item_tooltip("Turn this off to watch the living particles run out. It only changes this view.");
      const auto count = std::to_string(playback.live_particles()) + " particles";
      toolbar_next(count.c_str());
      ImGui::AlignTextToFramePadding();
      ImGui::TextDisabled("%s", count.c_str());
      if(restart) playback.rewind();
      playback.seek(prepared, unsigned(std::max(time, 0.0f)), blit::Vec2(), 1, emit_particles);
      draw_canvas(time, {std::max(1.0f, size.x), std::max(ImGui::GetFontSize() * 6, size.y - (ImGui::GetCursorPosY() - before))});
    }
    void draw_canvas(float time, ImVec2 size) {
      const auto top_left = ImGui::GetCursorScreenPos();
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
      if(time<float(prepared.duration_ms)) for(const auto &layer:prepared.layers) {
        if(!layer.particles || !layer.particles->ground.enabled || time<float(layer.start_ms)) continue;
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

    bool draw_layer(size_t index, const EffectAssets &assets) override {
      auto &layer = effect.layers[index];
      bool changed = false;
      ImGui::SetNextItemWidth(labelled_item_width("Sprite"));
      if(ImGui::BeginCombo("Sprite", layer.disc_count ? discs_label : layer.sprite.c_str())) {
        if(ImGui::Selectable(discs_label, layer.disc_count != 0) && !layer.disc_count) {
          make_discs(layer);
          changed = true;
        }
        for(const auto &stem : assets.sprites) {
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
          changed |= number_field("Radius scale", disc.scale, .05f, 0, 1024);
          changed |= whole_field("Alpha (0-255)", disc.alpha, 0, 255);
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
        if(layer.clip.empty()) changed |= whole_field("Cell (zero-based)", layer.cell, 0, art.grid.count() ? art.grid.count() - 1 : vfx_cell_limit);
        else changed |= whole_field("Clip offset (ms)", layer.clip_offset_ms, 0, vfx_duration_limit);
      }
      changed |= whole_field("Start (ms)", layer.start_ms, 0, effect.duration_ms - 1);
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
        changed|=whole_field("Repeatable seed",layer.seed,0,UINT32_MAX);
        ImGui::TextWrapped("Ordered recipe: Spawn -> Velocity / forces -> Color, size and rotation over lifetime. Pixels, seconds and radians; fixed bounded pool.");
        const auto range=[&](const char *name,blit::ParticleRange &range,float speed) {
          ImGui::TextUnformatted(name);
          float pair[]{range.min,range.max};
          ImGui::PushID(name);
          if(numeric_pair<float>("##min","##max",sdk::FieldType::Float,pair,speed)) {range={pair[0],pair[1]};changed=true;}
          ImGui::PopID();
        };
        if(ImGui::TreeNodeEx("1. Spawn",ImGuiTreeNodeFlags_DefaultOpen)) {
          changed|=whole_field("Capacity",p.capacity,0,UINT32_MAX);
          changed|=whole_field("Burst count",p.burst,0,UINT32_MAX);
          changed|=number_field("Rate (particles / second)",p.rate,.5f,0,unlimited);
          changed|=whole_field("Emission duration (ms)",p.duration_ms,0,UINT32_MAX);
          item_tooltip("0 emits continuously until the effect ends or emission is stopped. Capacity is explicit; a full pool drops births.");
          int shape=int(p.shape);
          if(ImGui::Combo("Shape",&shape,"Point\0Circle\0Rectangle\0")) {p.shape=blit::ParticleShape(shape);changed=true;}
          if(p.shape==blit::ParticleShape::Circle) changed|=number_field("Radius (px)",p.radius,.5f,0,unlimited);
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
          changed|=number_field("Drag per second",p.drag,.01f,-unlimited,unlimited);
          ImGui::TextUnformatted("Angular velocity min / max (rad/s)");
          float spin[]{p.angular_velocity.min,p.angular_velocity.max};
          if(numeric_pair<float>("##Angular min","##Angular max",sdk::FieldType::Float,spin,.01f)) {p.angular_velocity={spin[0],spin[1]};changed=true;}
          ImGui::TextUnformatted("Wind amplitude XY (px/s²)");
          float wind[]{p.wind.amplitude.x,p.wind.amplitude.y};
          if(numeric_pair<float>("##Wind X","##Wind Y",sdk::FieldType::Float,wind,.1f)) {p.wind.amplitude=blit::Vec2(wind[0],wind[1]);changed=true;}
          changed|=whole_field("Wind period (ms, 0 = off)",p.wind.period_ms,0,60000);
          item_tooltip("Wind pushes with amplitude x sin(2 pi (time + phase) / period), on the emitter's own clock.");
          changed|=whole_field("Wind phase (ms)",p.wind.phase_ms,0,p.wind.period_ms);
          if(ImGui::Checkbox("Ground (bounce)",&p.ground.enabled)) changed=true;
          item_tooltip("A floor below each particle's birth point. Contacts reverse vertical speed by restitution and set horizontal speed to slide x speed + splash.");
          if(p.ground.enabled) {
            auto &ground=p.ground;
            changed|=number_field("Ground Y below origin (px)",ground.y,.5f,-unlimited,unlimited);
            range("Restitution min / max (0-1)",ground.restitution,.01f);
            changed|=number_field("Slide (horizontal speed kept, 0-1)",ground.slide,.01f,0,1);
            range("Splash min / max (px/s)",ground.splash,.5f);
            for(uint32_t block=0;block<ground.block_count;++block) {
              auto &raised=ground.blocks[block];
              ImGui::PushID(static_cast<int>(block));
              ImGui::Text("Raised block %u: left / right (px)",block+1);
              float x[]{raised.left,raised.right};
              if(numeric_pair<float>("##Block left","##Block right",sdk::FieldType::Float,x,.5f)) {raised.left=x[0];raised.right=x[1];changed=true;}
              changed|=number_field("Block top below origin (px)",raised.top,.5f,-unlimited,unlimited);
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
          changed|=number_field("End scale multiplier",p.end_size,.01f,-unlimited,unlimited);
          changed|=color_ramp(p.color,p.end_color,p.color_stops,p.color_stop_count,4);
          ImGui::TreePop();
        }
        if(ImGui::TreeNodeEx("4. Streak",ImGuiTreeNodeFlags_DefaultOpen)) {
          auto &streak=layer.streak;
          if(whole_field("Streak time (ms, 0 = off)",streak.ms,0,1000)) {
            if(streak.ms && !streak.max_length) streak.max_length=3;
            changed=true;
          }
          item_tooltip("Draws fading copies behind each particle along its velocity: one per pixel of speed x time, up to the maximum length.");
          if(streak.ms) {
            changed|=whole_field("Streak max length (px)",streak.max_length,1,64);
            changed|=whole_field("Streak tail alpha (0-255)",streak.tail_alpha,0,255);
          }
          ImGui::TreePop();
        }
        if(!blit::valid_particle_config(p)) ImGui::TextWrapped("Invalid emitter: capacity 1-65536; burst 0-65536; rate 0-10000/s; finite nonnegative extents / drag / scale, ordered ranges and positive lifetime; color stops strictly increasing between 0 and 1; wind period up to 60000 ms; restitution and slide 0-1; block left <= right. Correct these values or discard the change.");
      }
      return changed;
    }
  };
  }

  std::unique_ptr<EffectEditor> make_vfx_editor(SDL_Renderer *renderer, const fs::path &root) { return std::make_unique<Vfx2DEditor>(renderer, root); }
}
