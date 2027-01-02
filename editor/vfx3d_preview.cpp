#include "vfx3d_preview.hpp"
#include "vfx_preview.hpp"
#include "../libs/game_scene/vfx3d_descriptor.hpp"
#include "../libs/world/sprite_clips.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace editor {
  namespace {
    namespace fs = std::filesystem;
    using namespace sdk::detail;
    constexpr double far_away = 1000;

    bool vector_field(const char *label, sdk::Vec3D &value, float speed, double minimum = -far_away, double maximum = far_away) {
      ImGui::TextUnformatted(label);
      float *const parts[]{&value.x, &value.y, &value.z};
      const float gap = ImGui::GetStyle().ItemInnerSpacing.x, width = (ImGui::GetContentRegionAvail().x - gap * 2) / 3;
      bool changed = false;
      ImGui::PushID(label);
      for(int i = 0; i < 3; ++i) {
        if(i) ImGui::SameLine(0, gap);
        ImGui::PushID(i);
        float next = *parts[i];
        if(numeric_edit<float>("##part", sdk::FieldType::Float, *parts[i], next, width, speed, minimum, maximum) && next != *parts[i]) {
          *parts[i] = next;
          changed = true;
        }
        ImGui::PopID();
      }
      ImGui::PopID();
      return changed;
    }
    // A direction never becomes zero, because nothing could fly along it.
    bool direction_field(const char *label, sdk::Vec3D &value) {
      const auto before = value;
      if(!vector_field(label, value, .02f)) return false;
      if(std::fabs(value.x) + std::fabs(value.y) + std::fabs(value.z) < 2e-3f) value = before;
      return true;
    }
    template<size_t Count> bool choice(const char *label, int &value, const char *const (&names)[Count]) {
      ImGui::SetNextItemWidth(labelled_item_width(label));
      return ImGui::Combo(label, &value, names, int(Count));
    }
    std::string file_name(const std::string &path) {
      const auto slash = path.find_last_of('/');
      auto name = slash == path.npos ? path : path.substr(slash + 1);
      return name.substr(0, name.find('.'));
    }
  }

  float effect_cost_ms(const EffectResult3D &result) noexcept {
    // From the measurements in docs/3DPerformance.md: 76,800 pixels take about 0.9 ms as soft dots and puffs and
    // 3.5 ms as images and meshes, and a triangle takes 5 us.
    return float(result.pixels - std::min(result.pixels, result.image_pixels)) / 87000 + float(result.image_pixels) / 22000 + float(result.triangles) * .005f;
  }

  namespace {
  class Vfx3DEditor final : public EffectEditor {
  public:
    Vfx3DEditor(const fs::path &root, std::string path, DrawEffect3D draw) : path_(std::move(path)), draw_(std::move(draw)) {
      read_text = [root](const std::string &name) { return read_effect_file(root, name); };
    }

  private:
    std::string path_;
    DrawEffect3D draw_;
    // The effect being edited, and the last valid one with its text, which plays.
    Vfx3DDescriptor effect, prepared;
    std::string shown_text;
    uint64_t revision = 0;
    std::map<std::string, std::vector<std::string>, std::less<>> clips;
    EffectResult3D result;
    float shown_ms = 0, peak_ms = 0, last_peak_ms = 0;
    uint32_t shown_round = 0;
    bool floor = true, bright = false, fit = false, reload_files = false;

    Common common() noexcept override { return {effect.name, effect.duration_ms, effect.audio, effect.cues}; }
    std::string write() const override { return write_vfx3d_descriptor(effect).dump(2) + '\n'; }
    void read(const std::string &text) override { effect = read_vfx3d_descriptor(nlohmann::json::parse(text)); }
    void check(const std::string &text) const override { read_vfx3d_descriptor(nlohmann::json::parse(text)); }
    std::string apply() override {
      prepared = effect;
      shown_text = write();
      ++revision;
      peak_ms = last_peak_ms = 0;
      return {};
    }
    void reload() override {
      clips.clear();
      images.clear();
      meshes.clear();
      reload_files = true;
    }
    size_t layer_count() const noexcept override { return effect.layers.size(); }
    size_t layer_limit() const noexcept override { return vfx3d_layer_limit; }
    bool repeats() const noexcept override { return prepared.loop; }
    bool finished() const noexcept override { return !result.particles; }
    static std::string layer_name(const Vfx3DLayer &layer) {
      constexpr const char *looks[] = {"Soft dots", "Puffs", "Sparks"};
      if(!layer.name.empty()) return layer.name;
      if(layer.kind == Vfx3DKind::Light) return "Light";
      if(layer.kind == Vfx3DKind::Beam) return "Light beam";
      return layer.picture == Vfx3DPicture::Look ? looks[size_t(layer.particles.shape)] : file_name(layer.asset);
    }
    Row row(size_t index) const override {
      const auto &layer = effect.layers[index];
      const unsigned rest = effect.duration_ms - std::min(layer.start_ms, effect.duration_ms);
      if(const auto *life = layer.life()) return {layer_name(layer), layer.start_ms, std::min(life->duration_ms, rest), life->every_ms};
      // From the first birth until the last particle is gone.
      const unsigned born = layer.particles.rate > 0 ? layer.emit_ms ? layer.emit_ms : rest : 0;
      const auto life = unsigned(layer.particles.life_ms.max);
      return {layer_name(layer), layer.start_ms, std::min(born + life, rest), 0, life};
    }
    unsigned &layer_start(size_t index) noexcept override { return effect.layers[index].start_ms; }
    void copy_layer(size_t index) override {
      auto copy = effect.layers[index];
      if(copy.kind == Vfx3DKind::Particles) ++copy.seed;
      effect.layers.push_back(std::move(copy));
    }
    void swap_layers(size_t a, size_t b) override { std::swap(effect.layers[a], effect.layers[b]); }
    void erase_layer(size_t index) override { effect.layers.erase(effect.layers.begin() + std::ptrdiff_t(index)); }
    const char *order_hint() const noexcept override { return "The order is only for this list: what is nearer to the camera is drawn in front."; }

    // A layer that lasted until the end still does after the duration or its start changed; no layer lasts longer.
    void settle() override {
      const bool same = effect.layers.size() == prepared.layers.size();
      for(size_t i = 0; i < effect.layers.size(); ++i) {
        auto &layer = effect.layers[i];
        const uint32_t rest = effect.duration_ms - layer.start_ms;
        layer.emit_ms = std::min(layer.emit_ms, rest);
        if(!effect.loop || layer.emit_ms) layer.burst_once = false;
        auto *life = layer.life();
        if(!life) continue;
        const auto *before = same ? prepared.layers[i].life() : nullptr;
        if(before && life->duration_ms == before->duration_ms && before->duration_ms == prepared.duration_ms - prepared.layers[i].start_ms) life->duration_ms = rest;
        life->duration_ms = std::clamp(life->duration_ms, 1u, rest);
        if(life->every_ms) life->every_ms = std::max(life->every_ms, life->duration_ms);
      }
    }

    // Distance from the middle to what the effect can show, for the first view.
    float reach() const {
      float result = .3f;
      for(const auto &layer : prepared.layers) {
        const auto length = [](sdk::Vec3D v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); };
        float far = length(layer.offset);
        if(layer.kind == Vfx3DKind::Particles) {
          const auto &p = layer.particles;
          const float speed = (p.speed.min + p.speed.max) * .5f, life = p.life_ms.max * .001f;
          // What falls is back at its height after this time, and below it there is little to see.
          const float aloft = p.lift < 0 ? std::min(life, 2 * p.speed.max / -p.lift + .2f) : life;
          const float flight = p.drag > 0 ? (1 - std::exp(-p.drag * aloft)) / p.drag : aloft;
          const float pull = std::min(std::max({std::fabs(p.push_x), std::fabs(p.push_z), p.lift, 0.0f}) * flight * flight * .25f, p.speed.max * flight + 1);
          far += speed * flight * (p.lift < 0 ? .45f : .7f) + pull + std::max({p.radius, p.box.x, p.box.y, p.box.z}) + p.size.max * std::max(p.end_size, 1.0f);
        } else if(layer.kind == Vfx3DKind::Show) {
          const auto &life = layer.show.life;
          far += length(layer.show.move) + life.size * std::max({1.0f, life.middle_size, life.end_size});
        } else if(layer.kind == Vfx3DKind::Beam) far += std::max(layer.beam.length, layer.beam.end_width) * layer.beam.life.size;
        result = std::max(result, far);
      }
      return result;
    }

    bool draw_effect_settings() override {
      bool changed = ImGui::Checkbox("Loop", &effect.loop);
      item_tooltip("Play again and again until it is stopped. Without this it plays once.");
      if(effect.loop) {
        changed |= ImGui::Checkbox("Already going when the scene starts", &effect.warm);
        item_tooltip("A fire or a fountain looks as if it had been on for a while.");
      } else effect.warm = false;
      wrapped_hint(effect.loop ? "At the end a new round starts. Flying particles finish their life in it." : "At the end no more particles are born. Flying ones finish their life.");
      return changed;
    }

    // ------------------------------------------------------------------------------------------ adding

    void add(Vfx3DLayer layer) {
      auto *life = layer.life();
      if(life) life->duration_ms = effect.duration_ms;
      effect.layers.push_back(std::move(layer));
    }
    static Vfx3DLayer particles(Vfx3DPicture picture, std::string asset) {
      Vfx3DLayer layer;
      layer.picture = picture;
      layer.asset = std::move(asset);
      auto &p = layer.particles;
      p.rate = 12;
      p.life_ms = {700, 1200};
      p.speed = {.6f, 1};
      p.size = {.08f, .12f};
      p.color = p.end_color = {255, 255, 255, 255};
      // A solid mesh is the usual case; everything else fades away.
      if(picture != Vfx3DPicture::Mesh) p.end_color.a = 0;
      else {
        p.rotation = {0, 360};
        p.spin = {-180, 180};
        p.end_size = 0;
      }
      return layer;
    }
    static Vfx3DLayer show(Vfx3DPicture picture, std::string asset) {
      Vfx3DLayer layer;
      layer.kind = Vfx3DKind::Show;
      layer.picture = picture;
      layer.asset = std::move(asset);
      layer.show.life.size = .5f;
      layer.show.life.color = layer.show.life.end_color = {255, 255, 255, 255};
      return layer;
    }
    template<class Add> static bool pick(const char *menu, const std::vector<std::string> &files, const char *none, Add &&add) {
      bool added = false;
      if(!ImGui::BeginMenu(menu)) return false;
      if(files.empty()) ImGui::TextDisabled("%s", none);
      for(const auto &file : files)
        if(vfx_relative_path(file) && ImGui::MenuItem(file.c_str())) {
          add(file);
          added = true;
        }
      ImGui::EndMenu();
      return added;
    }
    bool draw_add_layer(const EffectAssets &assets) override {
      if(ImGui::IsWindowAppearing() && assets.files) {
        images = assets.files(".png");
        meshes = assets.files(".mesh.json");
      }
      bool added = false;
      ImGui::SeparatorText("Particles");
      constexpr const char *looks[] = {"Soft dots", "Puffs", "Sparks"};
      for(int i = 0; i < 3; ++i) if(ImGui::MenuItem(looks[i])) {
        auto layer = particles(Vfx3DPicture::Look, {});
        layer.particles.shape = sdk::ParticleShape3D(i);
        if(i == 1) layer.particles.end_size = 2;
        else layer.particles.glow = layer.particles.end_glow = 1;
        if(i == 2) {
          layer.particles.size = {.012f, .02f};
          layer.particles.speed = {2, 4};
          layer.particles.spread = 40;
          layer.particles.lift = -6;
          layer.facing = sdk::ParticleFacing3D::Stretch;
        }
        add(std::move(layer));
        added = true;
      }
      const char *const no_images = "This project has no PNG images.", *const no_meshes = "Import a model with File > Import Model.";
      added |= pick("From an image", images, no_images, [&](const auto &file) { add(particles(Vfx3DPicture::Texture, file)); });
      added |= pick("From a mesh", meshes, no_meshes, [&](const auto &file) { add(particles(Vfx3DPicture::Mesh, file)); });
      added |= pick("From a sprite", assets.sprites, "This project has no sprites.", [&](const auto &stem) { append_sprite(stem, {}, 0); });
      ImGui::SeparatorText("One that grows, moves or turns");
      added |= pick("Image", images, no_images, [&](const auto &file) { add(show(Vfx3DPicture::Texture, file)); });
      added |= pick("Mesh", meshes, no_meshes, [&](const auto &file) { add(show(Vfx3DPicture::Mesh, file)); });
      added |= pick("Sprite", assets.sprites, "This project has no sprites.", [&](const auto &stem) { add(show(Vfx3DPicture::Sprite, stem)); });
      ImGui::SeparatorText("Light");
      const auto lights = std::count_if(effect.layers.begin(), effect.layers.end(), [](const auto &layer) { return layer.kind == Vfx3DKind::Light; });
      if(ImGui::MenuItem("Light", nullptr, false, size_t(lights) < vfx3d_light_limit)) {
        Vfx3DLayer layer;
        layer.kind = Vfx3DKind::Light;
        layer.offset = {0, .5f, 0};
        layer.light.life.color = layer.light.life.end_color = {255, 220, 170, 255};
        add(std::move(layer));
        added = true;
      }
      if(ImGui::MenuItem("Light beam")) {
        Vfx3DLayer layer;
        layer.kind = Vfx3DKind::Beam;
        layer.beam.life.color = layer.beam.life.end_color = {255, 240, 210, 120};
        add(std::move(layer));
        added = true;
      }
      ImGui::Separator();
      if(ImGui::MenuItem("New sprite from PNG...")) assets.new_sprite_layer();
      return added;
    }
    void append_sprite(std::string stem, std::string_view clip, unsigned cell) override {
      auto layer = particles(Vfx3DPicture::Sprite, std::move(stem));
      layer.clip = clip;
      layer.cell = cell;
      effect.layers.push_back(std::move(layer));
    }

    // ------------------------------------------------------------------------------------------ settings

    const std::vector<std::string> &sprite_clips(const std::string &stem) {
      const auto [it, inserted] = clips.try_emplace(stem);
      if(!inserted) return it->second;
      try {
        sdk::SpriteClips sprite;
        if(!sdk::read_sprite_clips(nlohmann::json::parse(read_text(stem + ".sprite.json")), sprite))
          for(const auto &[name, clip] : sprite.clips) it->second.push_back(name);
      } catch(const std::exception &) {
        // The view says what is wrong with the file.
      }
      return it->second;
    }
    bool pick_file(const char *label, std::string &value, const std::vector<std::string> &files) {
      bool changed = false;
      ImGui::SetNextItemWidth(labelled_item_width(label));
      if(!begin_value_combo(label, value.empty() ? "Choose a file" : value.c_str())) return false;
      for(const auto &file : files) if(vfx_relative_path(file) && ImGui::Selectable(file.c_str(), file == value) && file != value) {
        value = file;
        changed = true;
      }
      ImGui::EndCombo();
      return changed;
    }
    bool draw_picture(Vfx3DLayer &layer, const EffectAssets &assets) {
      bool changed = false;
      const bool flies = layer.kind == Vfx3DKind::Particles;
      // Looks exist only for particles; then come image, sprite and mesh.
      constexpr const char *names[] = {"Soft dot", "Puff", "Spark", "Image", "Sprite", "Mesh"};
      int kind = layer.picture == Vfx3DPicture::Look ? int(layer.particles.shape) : 2 + int(layer.picture);
      ImGui::SetNextItemWidth(labelled_item_width("Looks like"));
      if(ImGui::BeginCombo("Looks like", names[kind])) {
        if(images.empty() && meshes.empty() && assets.files) {
          images = assets.files(".png");
          meshes = assets.files(".mesh.json");
        }
        for(int i = flies ? 0 : 3; i < 6; ++i) {
          const auto *files = i == 3 ? &images : i == 4 ? &assets.sprites : i == 5 ? &meshes : nullptr;
          ImGui::BeginDisabled(files && files->empty());
          if(ImGui::Selectable(names[i], i == kind) && i != kind) {
            layer.picture = i < 3 ? Vfx3DPicture::Look : Vfx3DPicture(i - 2);
            if(i < 3) layer.particles.shape = sdk::ParticleShape3D(i);
            layer.asset = files ? files->front() : std::string();
            layer.clip.clear();
            layer.cell = layer.clip_offset_ms = 0;
            const bool stretches = layer.facing == sdk::ParticleFacing3D::Stretch;
            if(i == 5 || (i < 3 && !(i == 2 && stretches))) layer.facing = sdk::ParticleFacing3D::Camera;
            if(layer.picture != Vfx3DPicture::Texture) layer.show.scroll_u = layer.picture == Vfx3DPicture::Mesh ? layer.show.scroll_u : 0;
            if(layer.picture == Vfx3DPicture::Sprite) layer.show.scroll_v = 0;
            changed = true;
          }
          ImGui::EndDisabled();
        }
        ImGui::EndCombo();
      }
      if(layer.picture == Vfx3DPicture::Texture || layer.picture == Vfx3DPicture::Mesh) {
        const bool image = layer.picture == Vfx3DPicture::Texture;
        if(images.empty() && meshes.empty() && assets.files) {
          images = assets.files(".png");
          meshes = assets.files(".mesh.json");
        }
        changed |= pick_file(image ? "Image" : "Mesh", layer.asset, image ? images : meshes);
      } else if(layer.picture == Vfx3DPicture::Sprite) {
        if(pick_file("Sprite", layer.asset, assets.sprites)) {
          layer.clip.clear();
          layer.cell = layer.clip_offset_ms = 0;
          changed = true;
        }
        ImGui::SetNextItemWidth(labelled_item_width("Clip"));
        if(begin_value_combo("Clip", layer.clip.empty() ? "One picture" : layer.clip.c_str())) {
          if(ImGui::Selectable("One picture", layer.clip.empty()) && !layer.clip.empty()) {
            layer.clip.clear();
            layer.clip_offset_ms = 0;
            changed = true;
          }
          for(const auto &name : sprite_clips(layer.asset)) if(ImGui::Selectable(name.c_str(), name == layer.clip) && name != layer.clip) {
            layer.clip = name;
            layer.cell = 0;
            changed = true;
          }
          ImGui::EndCombo();
        }
        if(layer.clip.empty()) changed |= whole_field("Picture number (from 0)", layer.cell, 0, vfx_cell_limit);
      }
      if(layer.picture == Vfx3DPicture::Mesh) {
        wrapped_hint(layer.solid_mesh() ? "Solid: it is lit like the scene and keeps its start colour. Lower an opacity or add glow to make it see-through."
                                        : "See-through: lamps do not change it. For a solid mesh use full opacity and no glow.");
        return changed;
      }
      constexpr const char *facings[] = {"The camera", "The camera, upright", "A direction", "The way it flies"};
      int facing = int(layer.facing);
      if(layer.picture == Vfx3DPicture::Look) {
        if(layer.particles.shape != sdk::ParticleShape3D::Spark) return changed;
        bool streak = layer.facing == sdk::ParticleFacing3D::Stretch;
        if(ImGui::Checkbox("Draw as a streak", &streak)) {
          layer.facing = streak ? sdk::ParticleFacing3D::Stretch : sdk::ParticleFacing3D::Camera;
          changed = true;
        }
      } else {
        ImGui::SetNextItemWidth(labelled_item_width("Faces"));
        if(ImGui::Combo("Faces", &facing, facings, flies ? 4 : 3)) {
          layer.facing = sdk::ParticleFacing3D(facing);
          changed = true;
        }
        if(layer.facing == sdk::ParticleFacing3D::Flat) {
          changed |= direction_field("Faces direction XYZ", layer.axis);
          item_tooltip("0, 1, 0 lies flat on the ground. It turns with the entity.");
        } else if(layer.facing == sdk::ParticleFacing3D::Upright) changed |= direction_field("Stays upright along XYZ", layer.axis);
      }
      if(layer.facing == sdk::ParticleFacing3D::Stretch) {
        changed |= number_field("Streak length (ms of flight)", layer.stretch_ms, 1, 1, 1000);
        item_tooltip("The streak is as long as the way it flies in this time.");
      }
      return changed;
    }
    static bool middle_field(float &middle) {
      bool on = middle >= 0, changed = false;
      if(ImGui::Checkbox("Own size halfway", &on)) {
        middle = on ? 1.0f : -1.0f;
        changed = true;
      }
      if(on) changed |= number_field("Size halfway (times the start)", middle, .02f, 0, 100);
      return changed;
    }
    bool draw_particles(Vfx3DLayer &layer) {
      auto &p = layer.particles;
      bool changed = false;
      constexpr auto open = ImGuiTreeNodeFlags_DefaultOpen;
      if(ImGui::TreeNodeEx("Birth", open)) {
        constexpr const char *shapes[] = {"A point", "A disc", "A ring", "A box", "A ball"};
        int shape = p.spawn == sdk::ParticleSpawn3D::Disc ? (p.radius > 0 || disc_) : int(p.spawn) + 1;
        if(choice("Starts in", shape, shapes)) {
          p.spawn = shape ? sdk::ParticleSpawn3D(shape - 1) : sdk::ParticleSpawn3D::Disc;
          disc_ = shape == 1;
          if(shape == 0) p.radius = 0;
          else if(shape != 3 && p.radius == 0) p.radius = .3f;
          if(shape == 3 && p.box.x == 0 && p.box.y == 0 && p.box.z == 0) p.box = {.3f, .3f, .3f};
          changed = true;
        }
        if(shape == 3) changed |= vector_field("Half size XYZ (m)", p.box, .02f, 0);
        else if(shape) changed |= number_field("Radius (m)", p.radius, .02f, 0, far_away);
        changed |= number_field("Particles per second", p.rate, .5f, 0, 1000);
        changed |= whole_field("Particles at once", p.burst, 0, sdk::max_particles3d);
        item_tooltip("Born together when the layer starts.");
        if(effect.loop && !layer.emit_ms && p.burst) {
          bool again = !layer.burst_once;
          if(ImGui::Checkbox("Again in every round", &again)) {
            layer.burst_once = !again;
            changed = true;
          }
        }
        changed |= whole_field("Born for (ms, 0 = until the end)", layer.emit_ms, 0, effect.duration_ms - layer.start_ms);
        changed |= range_field("Lifetime from / to (ms)", p.life_ms, 10, 1, 60000);
        ImGui::TreePop();
      }
      if(ImGui::TreeNodeEx("Flight", open)) {
        constexpr const char *ways[] = {"Along a direction", "Away from the middle"};
        int way = p.outward;
        if(choice("Flies", way, ways)) {
          p.outward = way != 0;
          changed = true;
        }
        if(!p.outward) {
          changed |= direction_field("Direction XYZ", p.direction);
          item_tooltip("0, 1, 0 is up. It turns with the entity.");
        }
        changed |= number_field("Spread (degrees)", p.spread, 1, 0, 180);
        changed |= range_field("Speed from / to (m/s)", p.speed, .05f, 0, far_away);
        sdk::Vec3D pull{p.push_x, p.lift, p.push_z};
        if(vector_field("Pull XYZ (m/s\xC2\xB2)", pull, .1f)) {
          p.push_x = pull.x;
          p.lift = pull.y;
          p.push_z = pull.z;
          changed = true;
        }
        item_tooltip("0, -9.8, 0 falls like a stone. Use a small Y above 0 for hot air and X or Z for wind.");
        changed |= number_field("Slowed by air (per second)", p.drag, .05f, 0, 100);
        changed |= number_field("Sways by (m)", p.sway, .01f, 0, 100);
        if(p.sway > 0) changed |= number_field("One swing (ms)", p.sway_ms, 10, 1, 60000);
        ImGui::BeginDisabled(p.follow);
        changed |= ImGui::Checkbox("Comes to rest on the ground", &p.land);
        item_tooltip("The ground is the height of the entity.");
        ImGui::EndDisabled();
        ImGui::BeginDisabled(p.land);
        changed |= ImGui::Checkbox("Moves along with the entity", &p.follow);
        item_tooltip("Without this, flying particles stay behind when the entity moves.");
        ImGui::EndDisabled();
        ImGui::TreePop();
      }
      if(ImGui::TreeNodeEx("Size and turning", open)) {
        changed |= range_field(layer.picture == Vfx3DPicture::Mesh ? "Scale from / to" : "Radius from / to (m)", p.size, .005f, 0, far_away);
        changed |= middle_field(p.middle_size);
        changed |= number_field("Size at the end (times the start)", p.end_size, .02f, 0, 100);
        if(layer.picture != Vfx3DPicture::Look && layer.facing != sdk::ParticleFacing3D::Stretch) {
          changed |= range_field("Turned at birth from / to (degrees)", p.rotation, 1, -36000, 36000);
          changed |= range_field("Turns from / to (degrees/s)", p.spin, 1, -36000, 36000);
        }
        ImGui::TreePop();
      }
      if(ImGui::TreeNodeEx("Colour", open)) {
        changed |= color_ramp(p.color, p.end_color, p.stops, p.stop_count, 3);
        changed |= glow_fields(p.glow, p.end_glow);
        ImGui::TreePop();
      }
      changed |= whole_field("Random numbers", layer.seed, 0, UINT32_MAX);
      item_tooltip("The same number always gives the same particles.");
      return changed;
    }
    static bool glow_fields(float &glow, float &end_glow) {
      bool changed = number_field("Glow (0 to 1)", glow, .01f, 0, 1);
      item_tooltip("0 covers what is behind, like smoke. 1 only adds light, like fire.");
      changed |= number_field("Glow at the end", end_glow, .01f, 0, 1);
      return changed;
    }
    // When a part that is there once shows, and how large it is.
    bool draw_life(const Vfx3DLayer &layer, Vfx3DLife &life, const char *size, float speed) {
      const unsigned rest = effect.duration_ms - layer.start_ms;
      bool changed = whole_field("Shows for (ms)", life.duration_ms, 1, rest);
      if(whole_field("Again every (ms, 0 = once)", life.every_ms, 0, vfx_duration_limit)) {
        if(life.every_ms) life.every_ms = std::max(life.every_ms, life.duration_ms);
        changed = true;
      }
      if(size) changed |= number_field(size, life.size, speed, 0, far_away);
      changed |= middle_field(life.middle_size);
      changed |= number_field("Size at the end (times the start)", life.end_size, .02f, 0, 100);
      return changed;
    }
    bool draw_show(Vfx3DLayer &layer) {
      auto &s = layer.show;
      bool changed = draw_life(layer, s.life, layer.picture == Vfx3DPicture::Mesh ? "Scale" : "Radius (m)", .02f);
      changed |= vector_field("Moves by XYZ (m)", s.move, .05f);
      changed |= ImGui::Checkbox("Start and end slowly", &s.smooth);
      changed |= number_field("Turned (degrees)", s.rotation, 1, -36000, 36000);
      changed |= number_field("Turns (degrees/s)", s.spin, 1, -36000, 36000);
      if(layer.picture != Vfx3DPicture::Sprite) {
        ImGui::TextUnformatted("Picture slides U / V (pictures/s)");
        float scroll[]{s.scroll_u, s.scroll_v};
        if(numeric_pair<float>("##scroll u", "##scroll v", sdk::FieldType::Float, scroll, .01f, -100, 100)) {
          s.scroll_u = scroll[0];
          s.scroll_v = scroll[1];
          changed = true;
        }
        item_tooltip("The image needs sides of 2, 4, 8, 16 pixels and so on.");
      }
      if(ImGui::TreeNodeEx("Colour", ImGuiTreeNodeFlags_DefaultOpen)) {
        changed |= color_ramp(s.life.color, s.life.end_color, s.life.stops, s.life.stop_count, 3);
        changed |= glow_fields(s.glow, s.end_glow);
        ImGui::TreePop();
      }
      return changed;
    }
    bool draw_light(Vfx3DLayer &layer) {
      auto &l = layer.light;
      constexpr const char *kinds[] = {"All around", "A cone"};
      int kind = l.spot;
      bool changed = false;
      if(choice("Shines", kind, kinds)) {
        l.spot = kind != 0;
        changed = true;
      }
      changed |= number_field("Strength", l.strength, .05f, 0, far_away);
      changed |= number_field("Reaches (m)", l.range, .05f, 0, far_away);
      if(l.spot) {
        changed |= direction_field("Direction XYZ", l.direction);
        changed |= number_field("Width of the cone (degrees)", l.angle, 1, double(sdk::min_spot_angle3d), double(sdk::max_spot_angle3d));
        changed |= number_field("Soft edge (0 to 1)", l.softness, .01f, 0, 1);
      } else wrapped_hint("It colours the corners of meshes, so a floor of a few large triangles shows little of it. A cone lights every pixel.");
      changed |= draw_life(layer, l.life, nullptr, 0);
      changed |= color_ramp(l.life.color, l.life.end_color, l.life.stops, l.life.stop_count, 3);
      wrapped_hint("The lamps of a level go first: where four of them reach the view, this light does not show.");
      return changed;
    }
    bool draw_beam(Vfx3DLayer &layer) {
      auto &b = layer.beam;
      bool changed = direction_field("Direction XYZ", b.direction);
      changed |= number_field("Length (m)", b.length, .05f, .01, far_away);
      changed |= number_field("Width at the start (m)", b.width, .02f, 0, far_away);
      changed |= number_field("Width at the end (m)", b.end_width, .02f, .01, far_away);
      changed |= draw_life(layer, b.life, nullptr, 0);
      changed |= color_ramp(b.life.color, b.life.end_color, b.life.stops, b.life.stop_count, 3);
      return changed;
    }
    bool draw_layer(size_t index, const EffectAssets &assets) override {
      auto &layer = effect.layers[index];
      bool changed = false;
      if(named_layer_ != index || !ImGui::IsAnyItemActive()) {
        named_layer_ = index;
        layer_name_ = layer.name;
      }
      ImGui::SetNextItemWidth(labelled_item_width("Layer name"));
      const auto automatic = layer_name(layer);
      ImGui::InputTextWithHint("Layer name", automatic.c_str(), &layer_name_);
      if(ImGui::IsItemDeactivatedAfterEdit() && layer_name_ != layer.name && (layer_name_.empty() || vfx_label(layer_name_))) {
        layer.name = layer_name_;
        changed = true;
      }
      if(layer.has_picture()) changed |= draw_picture(layer, assets);
      changed |= whole_field("Start (ms)", layer.start_ms, 0, effect.duration_ms - 1);
      changed |= vector_field("Place XYZ (m)", layer.offset, .02f);
      switch(layer.kind) {
        case Vfx3DKind::Particles: changed |= draw_particles(layer); break;
        case Vfx3DKind::Show: changed |= draw_show(layer); break;
        case Vfx3DKind::Light: changed |= draw_light(layer); break;
        case Vfx3DKind::Beam: changed |= draw_beam(layer); break;
      }
      return changed;
    }

    // ------------------------------------------------------------------------------------------ view

    void draw_view(float time, bool restart, ImVec2 size) override {
      (void)restart;
      if(!draw_) {
        ImGui::BeginChild("no view", size, ImGuiChildFlags_Borders);
        wrapped_hint("The web editor has no 3D view. You can change this effect here and see it in the desktop editor or in your game.");
        ImGui::EndChild();
        return;
      }
      const float before = ImGui::GetCursorPosY();
      fit = ImGui::Button("Fit");
      item_tooltip("Show the whole effect (F). Right drag: orbit. Middle drag: pan. Wheel: closer and farther.");
      toolbar_next("Floor");
      ImGui::Checkbox("Floor", &floor);
      toolbar_next("Bright");
      ImGui::Checkbox("Bright", &bright);
      item_tooltip("Try the effect by day. Glow shows less on bright surroundings.");
      // The most expensive moment of this round and the one before.
      const float cost = std::max(peak_ms, last_peak_ms);
      const char *const weight = cost < 1 ? "light" : cost < 2 ? "medium" : "heavy";
      const auto text = std::to_string(result.particles) + " particles, fill: " + weight;
      toolbar_next(text.c_str());
      ImGui::AlignTextToFramePadding();
      if(cost < 2) ImGui::TextDisabled("%s", text.c_str());
      else ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(warning_text_color()), "%s", text.c_str());
      item_tooltip("Seen from here, its most expensive moment takes about %.1f ms per frame on the Miyoo Mini Plus. "
                   "Large see-through areas cost most, and more when the camera is closer.", double(cost));
      const auto round = prepared.duration_ms ? uint32_t(time) / prepared.duration_ms : 0;
      if(round != std::exchange(shown_round, round) || time < std::exchange(shown_ms, time)) last_peak_ms = std::exchange(peak_ms, 0.0f);

      EffectView3D view;
      view.path = path_;
      view.text = &shown_text;
      view.revision = revision;
      view.time_ms = uint32_t(std::max(time, 0.0f));
      view.reach = reach();
      view.fit = fit;
      view.reload = std::exchange(reload_files, false);
      view.floor = floor;
      view.bright = bright;
      sdk::Light3DValue spot;
      if(selected_layer < effect.layers.size() && effect.layers[selected_layer].kind == Vfx3DKind::Light && effect.layers[selected_layer].light.spot) {
        const auto &layer = effect.layers[selected_layer];
        const auto &l = layer.light;
        const float length = std::sqrt(l.direction.x * l.direction.x + l.direction.y * l.direction.y + l.direction.z * l.direction.z);
        spot.position = layer.offset;
        spot.direction = {l.direction.x / length, l.direction.y / length, l.direction.z / length};
        spot.range = l.range * l.life.size;
        spot.intensity = l.strength;
        spot.angle = l.angle;
        spot.softness = l.softness;
        view.spot = &spot;
      }
      ImGui::BeginChild("effect view", {size.x, std::max(ImGui::GetFontSize() * 6, size.y - (ImGui::GetCursorPosY() - before))}, ImGuiChildFlags_None,
                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
      const ImVec2 corner = ImGui::GetCursorScreenPos(), room = ImGui::GetContentRegionAvail();
      result = draw_(view);
      peak_ms = std::max(peak_ms, effect_cost_ms(result));
      viewport_notices(corner, {corner.x + room.x, corner.y + room.y}, {{result.error, true}});
      ImGui::EndChild();
    }

    std::vector<std::string> images, meshes;
    std::string layer_name_;
    size_t named_layer_ = SIZE_MAX;
    // A disc of radius 0 was chosen just now; the file stores it as a point.
    bool disc_ = false;
  };
  }

  std::unique_ptr<EffectEditor> make_vfx3d_editor(const fs::path &root, std::string path, DrawEffect3D draw) {
    return std::make_unique<Vfx3DEditor>(root, std::move(path), std::move(draw));
  }
}
