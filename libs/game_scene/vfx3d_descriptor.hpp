#pragma once
// 3D effect files (.vfx3d.json): what Vfx3D plays. Distances are in metres, angles in degrees and times in
// milliseconds. See effect_fields.hpp for what they share with 2D effects.

#include "effect_fields.hpp"
#include "../three_d/particles_3d.hpp"
#include <cstdlib>

namespace sdk::detail {
  inline constexpr unsigned vfx3d_layer_limit = 8, vfx3d_light_limit = 2;
  inline constexpr const char *vfx3d_suffix = ".vfx3d.json";

  enum class Vfx3DPicture : uint8_t { Look, Texture, Sprite, Mesh };
  enum class Vfx3DKind : uint8_t { Particles, Show, Light, Beam };

  /// How something that is there once changes over its life.
  struct Vfx3DLife {
    uint32_t duration_ms = 1000;
    /// Starts again this often until the effect ends; 0 plays once in each round.
    uint32_t every_ms = 0;
    /// Radius of a picture, scale of a mesh, factor for a light's range and a beam.
    float size = 1;
    /// Factors for `size` halfway and at the end; the middle is unused below 0.
    float middle_size = -1, end_size = 1;
    blit::ParticleColor color, end_color;
    uint32_t stop_count = 0;
    blit::ParticleColorStop stops[3];

    /// Size at a fraction of its life.
    float size_at(float t) const noexcept {
      if(middle_size < 0) return size * (1 + (end_size - 1) * t);
      return size * (t < .5f ? 1 + (middle_size - 1) * (2 * t) : middle_size + (end_size - middle_size) * (2 * t - 1));
    }
    blit::ParticleColor color_at(float t) const noexcept { return blit::particle_core::color_at(color, end_color, stops, stop_count, t); }
    /// Nothing behind it can be seen at any time.
    bool solid() const noexcept {
      for(uint32_t i = 0; i < stop_count; ++i) if(stops[i].color.a != 255) return false;
      return color.a == 255 && end_color.a == 255;
    }
  };
  struct Vfx3DShow {
    Vfx3DLife life;
    /// How far it goes in its life, on the effect's axes.
    Vec3D move{};
    /// Size and movement start and end slowly.
    bool smooth = false;
    float rotation = 0, spin = 0;
    /// Picture widths and heights per second.
    float scroll_u = 0, scroll_v = 0;
    float glow = 0, end_glow = 0;
  };
  struct Vfx3DLight {
    Vfx3DLife life;
    bool spot = false;
    float strength = 1, range = 3, angle = 60, softness = .5f;
    Vec3D direction{0, 1, 0};
  };
  struct Vfx3DBeam {
    Vfx3DLife life;
    Vec3D direction{0, 1, 0};
    float length = 2, width = .5f, end_width = 1;
  };

  struct Vfx3DLayer {
    std::string name;
    Vfx3DKind kind = Vfx3DKind::Particles;
    Vfx3DPicture picture = Vfx3DPicture::Look;
    /// Image file, sprite stem or mesh file.
    std::string asset, clip;
    uint32_t cell = 0, clip_offset_ms = 0;
    ParticleFacing3D facing = ParticleFacing3D::Camera;
    Vec3D axis{0, 1, 0};
    /// How long a stretched particle is, as the time it flies.
    float stretch_ms = 30;
    Vec3D offset{};
    uint32_t start_ms = 0, seed = 1;
    /// Particles only: `shape` is the look. Births last emit_ms, or until the effect ends with 0.
    ParticleLayer3D particles;
    uint32_t emit_ms = 0;
    bool burst_once = false;
    Vfx3DShow show;
    Vfx3DLight light;
    Vfx3DBeam beam;

    bool has_picture() const noexcept { return kind == Vfx3DKind::Particles || kind == Vfx3DKind::Show; }
    /// The part that plays once per round; null for particles.
    const Vfx3DLife *life() const noexcept {
      return kind == Vfx3DKind::Show ? &show.life : kind == Vfx3DKind::Light ? &light.life : kind == Vfx3DKind::Beam ? &beam.life : nullptr;
    }
    Vfx3DLife *life() noexcept { return const_cast<Vfx3DLife *>(static_cast<const Vfx3DLayer *>(this)->life()); }
    /// A mesh without glow whose colours hide everything is an ordinary lit mesh.
    bool solid_mesh() const noexcept {
      if(picture != Vfx3DPicture::Mesh || !has_picture()) return false;
      if(kind == Vfx3DKind::Show) return show.life.solid() && show.glow == 0 && show.end_glow == 0;
      for(uint32_t i = 0; i < particles.stop_count; ++i) if(particles.stops[i].color.a != 255) return false;
      return particles.color.a == 255 && particles.end_color.a == 255 && particles.glow == 0 && particles.end_glow == 0;
    }
  };

  struct Vfx3DDescriptor {
    std::string name, audio;
    uint32_t duration_ms = 1000;
    /// Starts again at the end. Without it, births stop at the end and flying particles finish.
    bool loop = false;
    /// A scene shows it as if it had been playing for a while.
    bool warm = false;
    std::vector<Vfx3DLayer> layers;
    std::vector<VfxCue> cues;
  };

  inline bool is_vfx3d_path(std::string_view path) { return vfx_relative_path(path) && vfx_has_suffix(path, vfx3d_suffix); }

  /// The recipe a particle layer plays in an effect.
  inline ParticleRecipe3D vfx3d_recipe(const Vfx3DDescriptor &effect, const Vfx3DLayer &layer) noexcept {
    ParticleRecipe3D recipe;
    recipe.layers[0] = layer.particles;
    recipe.layers[0].streak_ms = layer.facing == ParticleFacing3D::Stretch ? layer.stretch_ms : 0;
    // Births that last as long as the effect go on without a gap from one round to the next.
    recipe.loop = effect.loop && !layer.emit_ms;
    recipe.layers[0].burst_every_ms = recipe.loop && !layer.burst_once ? effect.duration_ms : 0;
    recipe.duration_ms = layer.emit_ms ? layer.emit_ms : effect.duration_ms - layer.start_ms;
    return recipe;
  }
  /// Most particles of a layer alive at once.
  inline uint32_t vfx3d_capacity(const Vfx3DDescriptor &effect, const Vfx3DLayer &layer) noexcept {
    const auto &p = layer.particles;
    const float born = float(layer.emit_ms ? layer.emit_ms : effect.duration_ms - layer.start_ms), life = p.life_ms.max;
    float bursts = 1, streams = 1;
    if(effect.loop) {
      const float rounds = std::floor(life / float(effect.duration_ms)) + 1;
      if(!layer.burst_once) bursts = rounds;
      if(layer.emit_ms) streams = rounds;
    }
    const bool endless = effect.loop && !layer.emit_ms;
    const float stream = std::ceil(p.rate * .001f * (endless ? life : std::min(life, born)));
    return uint32_t(std::clamp(float(p.burst) * bursts + stream * streams, 1.0f, float(max_particles3d) + 1));
  }

  // ------------------------------------------------------------------------------------------- reading

  inline Vec3D read_effect_vector(const EffectFields &fields, const char *key, Vec3D value, float limit) {
    fields.numbers(key, {&value.x, &value.y, &value.z});
    for(const float part : {value.x, value.y, value.z})
      if(!(std::fabs(part) <= limit)) throw std::runtime_error("Expected numbers up to " + std::to_string(int(limit)) + " for " + key + ".");
    return value;
  }
  inline Vec3D read_effect_direction(const EffectFields &fields, const char *key, Vec3D value) {
    value = read_effect_vector(fields, key, value, 1000);
    if(!(std::sqrt(value.x * value.x + value.y * value.y + value.z * value.z) > 1e-3f))
      throw std::runtime_error(std::string("The direction '") + key + "' must not be zero.");
    return value;
  }
  template<size_t Limit>
  void read_effect_colors(const EffectFields &fields, blit::ParticleColor &color, blit::ParticleColor &end_color,
                          blit::ParticleColorStop (&stops)[Limit], uint32_t &count) {
    fields.color("color", color);
    // One colour alone stays as it is.
    end_color = color;
    fields.color("end_color", end_color);
    fields.color_stops(stops, count);
    float at = 0;
    for(uint32_t i = 0; i < count; ++i) {
      if(!(stops[i].at > at && stops[i].at < 1)) throw std::runtime_error("Colour stops need places between 0 and 1, in order.");
      at = stops[i].at;
    }
  }
  inline void read_vfx3d_life(const EffectFields &fields, const Vfx3DDescriptor &effect, uint32_t start_ms, Vfx3DLife &life) {
    const uint32_t rest = effect.duration_ms - start_ms;
    life.duration_ms = rest;
    fields.integer("duration_ms", life.duration_ms, 1, rest);
    fields.integer("every_ms", life.every_ms, 0, vfx_duration_limit);
    if(life.every_ms && life.every_ms < life.duration_ms) throw std::runtime_error("It must end before it starts again: 'every_ms' is shorter than 'duration_ms'.");
    fields.number("size", life.size, 0, 1000);
    fields.number("middle_size", life.middle_size, 0, 100);
    fields.number("end_size", life.end_size, 0, 100);
    read_effect_colors(fields, life.color, life.end_color, life.stops, life.stop_count);
  }
  inline void read_vfx3d_particles(const EffectFields &fields, const Vfx3DDescriptor &effect, Vfx3DLayer &layer) {
    fields.only({"shape", "radius", "half_extents", "burst", "burst_once", "rate", "duration_ms", "direction", "spread", "lifetime_ms", "speed",
                 "gravity", "drag", "size", "middle_size", "end_size", "rotation", "angular_velocity", "sway", "sway_ms", "floor", "follow",
                 "glow", "end_glow", "color", "end_color", "color_stops"});
    auto &p = layer.particles;
    const uint32_t shape = fields.word("shape", {"point", "disc", "ring", "box", "sphere"}, 0);
    p.spawn = shape ? ParticleSpawn3D(shape - 1) : ParticleSpawn3D::Disc;
    if(shape) fields.number("radius", p.radius, 0, 1000);
    p.box = read_effect_vector(fields, "half_extents", p.box, 1000);
    if(p.box.x < 0 || p.box.y < 0 || p.box.z < 0) throw std::runtime_error("The box needs half extents of 0 or more.");
    fields.integer("burst", p.burst, 0, max_particles3d);
    fields.flag("burst_once", layer.burst_once);
    fields.number("rate", p.rate, 0, 1000);
    fields.integer("duration_ms", layer.emit_ms, 0, effect.duration_ms - layer.start_ms);
    if(layer.burst_once && layer.emit_ms) throw std::runtime_error("'burst_once' needs particles that are born until the effect ends: leave out 'duration_ms'.");
    fields.number("spread", p.spread, 0, 180);
    if(fields.is("direction", "outward")) p.outward = true;
    else p.direction = read_effect_direction(fields, "direction", p.direction);
    fields.range("lifetime_ms", p.life_ms, 1, 60000);
    fields.range("speed", p.speed, 0, 1000);
    const Vec3D gravity = read_effect_vector(fields, "gravity", {}, 1000);
    p.push_x = gravity.x;
    p.lift = gravity.y;
    p.push_z = gravity.z;
    fields.number("drag", p.drag, 0, 100);
    fields.range("size", p.size, 0, 1000);
    fields.number("middle_size", p.middle_size, 0, 100);
    fields.number("end_size", p.end_size, 0, 100);
    fields.range("rotation", p.rotation, -36000, 36000);
    fields.range("angular_velocity", p.spin, -36000, 36000);
    fields.number("sway", p.sway, 0, 100);
    fields.number("sway_ms", p.sway_ms, 1, 60000);
    p.land = fields.word("floor", {"none", "rest"}, 0) == 1;
    fields.flag("follow", p.follow);
    if(p.land && p.follow) throw std::runtime_error("Particles that move with the effect cannot come to rest on the floor.");
    fields.number("glow", p.glow, 0, 1);
    p.end_glow = p.glow;
    fields.number("end_glow", p.end_glow, 0, 1);
    read_effect_colors(fields, p.color, p.end_color, p.stops, p.stop_count);
    if(vfx3d_capacity(effect, layer) > max_particles3d)
      throw std::runtime_error("Too many particles at once. Lower the burst, the rate or the lifetime.");
  }

  inline Vfx3DLayer read_vfx3d_layer(const nlohmann::json &json, const Vfx3DDescriptor &effect) {
    const EffectFields fields(json, "layer");
    fields.only({"name", "look", "texture", "sprite", "clip", "cell", "clip_offset_ms", "mesh", "facing", "axis", "stretch_ms", "offset", "start_ms",
                 "seed", "particles", "show", "light", "beam"});
    Vfx3DLayer layer;
    if(fields.has("name")) {
      layer.name = vfx_text(json, "name");
      if(!vfx_label(layer.name)) throw std::runtime_error("Enter a layer name without control characters.");
    }
    layer.start_ms = uint32_t(vfx_integer(json, "start_ms", 0, int(effect.duration_ms) - 1, true));
    layer.offset = read_effect_vector(fields, "offset", layer.offset, 1000);

    const int kinds = fields.has("particles") + fields.has("show") + fields.has("light") + fields.has("beam");
    if(kinds != 1) throw std::runtime_error("A layer needs exactly one of 'particles', 'show', 'light' and 'beam'.");
    layer.kind = fields.has("particles") ? Vfx3DKind::Particles : fields.has("show") ? Vfx3DKind::Show : fields.has("light") ? Vfx3DKind::Light : Vfx3DKind::Beam;
    const int pictures = fields.has("look") + fields.has("texture") + fields.has("sprite") + fields.has("mesh");
    if(layer.has_picture() ? pictures != 1 : pictures != 0)
      throw std::runtime_error(layer.has_picture() ? "Choose exactly one of 'look', 'texture', 'sprite' and 'mesh'." : "A light or beam has no picture.");

    const auto path = [&](const char *key, const char *suffix, const char *problem) {
      layer.asset = vfx_text(json, key);
      if(!vfx_relative_path(layer.asset) || (suffix && !vfx_has_suffix(layer.asset, suffix))) throw std::runtime_error(problem);
    };
    if(fields.has("texture")) {
      layer.picture = Vfx3DPicture::Texture;
      path("texture", nullptr, "Choose an image file inside the project.");
    } else if(fields.has("mesh")) {
      layer.picture = Vfx3DPicture::Mesh;
      path("mesh", ".mesh.json", "Choose a .mesh.json file inside the project.");
    } else if(fields.has("sprite")) {
      layer.picture = Vfx3DPicture::Sprite;
      path("sprite", nullptr, "Choose a sprite inside the project.");
      if(vfx_has_suffix(layer.asset, ".sprite.json")) throw std::runtime_error("Name the sprite without .sprite.json.");
      if(fields.has("clip") == fields.has("cell")) throw std::runtime_error("Choose either 'clip' or 'cell'.");
      if(fields.has("clip")) {
        layer.clip = vfx_text(json, "clip");
        if(layer.clip.empty() || layer.clip.find('\0') != layer.clip.npos) throw std::runtime_error("Choose a named sprite clip.");
        fields.integer("clip_offset_ms", layer.clip_offset_ms, 0, vfx_duration_limit);
      } else fields.integer("cell", layer.cell, 0, vfx_cell_limit);
    } else if(layer.has_picture()) {
      layer.particles.shape = ParticleShape3D(fields.word("look", {"soft", "puff", "spark"}, 0));
      if(layer.kind == Vfx3DKind::Show) throw std::runtime_error("'show' needs a texture, sprite or mesh.");
    }
    if(layer.picture != Vfx3DPicture::Sprite && (fields.has("clip") || fields.has("cell") || fields.has("clip_offset_ms")))
      throw std::runtime_error("Only a sprite has a clip or cell.");

    if(fields.has("facing") && (!layer.has_picture() || layer.picture == Vfx3DPicture::Mesh)) throw std::runtime_error("Only flat pictures have a 'facing'.");
    layer.facing = ParticleFacing3D(fields.word("facing", {"camera", "upright", "flat", "stretch"}, 0));
    const bool stretches = layer.facing == ParticleFacing3D::Stretch;
    if(stretches && layer.kind != Vfx3DKind::Particles) throw std::runtime_error("Only particles stretch.");
    if(layer.picture == Vfx3DPicture::Look && layer.facing != ParticleFacing3D::Camera && !(stretches && layer.particles.shape == ParticleShape3D::Spark))
      throw std::runtime_error("Soft, puff and spark face the camera, and only spark can stretch. Use a texture for anything else.");
    layer.axis = read_effect_direction(fields, "axis", layer.axis);
    fields.number("stretch_ms", layer.stretch_ms, 1, 1000);

    if(const auto seed = json.find("seed"); seed != json.end()) {
      if(layer.kind != Vfx3DKind::Particles) throw std::runtime_error("Only a particle layer can have a seed.");
      layer.seed = vfx_seed(*seed);
    }
    if(layer.kind == Vfx3DKind::Particles) {
      read_vfx3d_particles(fields.object("particles"), effect, layer);
      return layer;
    }
    if(layer.kind == Vfx3DKind::Show) {
      const auto show = fields.object("show");
      show.only({"duration_ms", "every_ms", "size", "middle_size", "end_size", "color", "end_color", "color_stops", "move", "ease", "rotation",
                 "angular_velocity", "scroll", "glow", "end_glow"});
      auto &s = layer.show;
      read_vfx3d_life(show, effect, layer.start_ms, s.life);
      s.move = read_effect_vector(show, "move", s.move, 1000);
      s.smooth = show.word("ease", {"linear", "smooth"}, 0) == 1;
      show.number("rotation", s.rotation, -36000, 36000);
      show.number("angular_velocity", s.spin, -36000, 36000);
      show.numbers("scroll", {&s.scroll_u, &s.scroll_v});
      if(!(std::fabs(s.scroll_u) <= 100 && std::fabs(s.scroll_v) <= 100)) throw std::runtime_error("Expected show.scroll from -100 to 100.");
      if(layer.picture == Vfx3DPicture::Sprite && (s.scroll_u != 0 || s.scroll_v != 0)) throw std::runtime_error("A sprite cannot scroll. Use a texture.");
      show.number("glow", s.glow, 0, 1);
      s.end_glow = s.glow;
      show.number("end_glow", s.end_glow, 0, 1);
    } else if(layer.kind == Vfx3DKind::Light) {
      const auto light = fields.object("light");
      light.only({"kind", "duration_ms", "every_ms", "size", "middle_size", "end_size", "color", "end_color", "color_stops", "strength", "range",
                  "angle", "softness", "direction"});
      auto &l = layer.light;
      read_vfx3d_life(light, effect, layer.start_ms, l.life);
      l.spot = light.word("kind", {"point", "spot"}, 0) == 1;
      light.number("strength", l.strength, 0, 1000);
      light.number("range", l.range, 0, 1000);
      light.number("angle", l.angle, min_spot_angle3d, max_spot_angle3d);
      light.number("softness", l.softness, 0, 1);
      l.direction = read_effect_direction(light, "direction", l.direction);
    } else {
      const auto beam = fields.object("beam");
      beam.only({"duration_ms", "every_ms", "size", "middle_size", "end_size", "color", "end_color", "color_stops", "direction", "length", "width",
                 "end_width"});
      auto &b = layer.beam;
      read_vfx3d_life(beam, effect, layer.start_ms, b.life);
      b.direction = read_effect_direction(beam, "direction", b.direction);
      beam.number("length", b.length, 0, 1000);
      beam.number("width", b.width, 0, 1000);
      beam.number("end_width", b.end_width, 0, 1000);
      if(!(b.length > 0 && std::max(b.width, b.end_width) > 0)) throw std::runtime_error("A beam needs a length and a width.");
    }
    return layer;
  }

  inline Vfx3DDescriptor read_vfx3d_descriptor(const nlohmann::json &json) {
    const EffectFields fields(json, "effect");
    fields.only({"name", "duration_ms", "loop", "warm", "layers", "audio", "cues"});
    Vfx3DDescriptor effect;
    effect.name = vfx_text(json, "name");
    if(!vfx_label(effect.name)) throw std::runtime_error("Enter an effect name (1 to 256 bytes, no control characters).");
    effect.duration_ms = uint32_t(vfx_integer(json, "duration_ms", 1, vfx_duration_limit));
    fields.flag("loop", effect.loop);
    fields.flag("warm", effect.warm);
    if(const auto layers = json.find("layers"); layers != json.end()) {
      if(!layers->is_array() || layers->size() > vfx3d_layer_limit) throw std::runtime_error("Expected up to 8 layers.");
      effect.layers.reserve(layers->size());
      unsigned lights = 0;
      for(const auto &entry : *layers) {
        try {
          effect.layers.push_back(read_vfx3d_layer(entry, effect));
          if(effect.layers.back().kind == Vfx3DKind::Light && ++lights > vfx3d_light_limit) throw std::runtime_error("An effect can have two lights.");
        } catch(const std::exception &error) {
          const size_t index = size_t(&entry - &layers->front());
          const auto name = entry.is_object() ? entry.find("name") : entry.end();
          throw std::runtime_error("Layer " + std::to_string(index + 1) + (name != entry.end() && name->is_string() ? " (" + name->get<std::string>() + ")" : "") +
                                   ": " + error.what());
        }
      }
    }
    read_vfx_cues(json, effect);
    return effect;
  }

  // ------------------------------------------------------------------------------------------- writing

  /// The shortest decimal number that reads back as the same float.
  inline double effect_number(float value) {
    char text[32];
    for(int digits = 6; digits <= 9; ++digits) {
      std::snprintf(text, sizeof(text), "%.*g", digits, double(value));
      if(std::strtof(text, nullptr) == value) break;
    }
    return std::strtod(text, nullptr);
  }
  inline nlohmann::json effect_vector_json(Vec3D v) { return {effect_number(v.x), effect_number(v.y), effect_number(v.z)}; }

  /// Writes fields that differ from what a missing one means, so files stay short.
  class EffectWriter {
  public:
    using Json = nlohmann::json;
    explicit EffectWriter(Json &json) : json_(json) {}
    void number(const char *key, float value, float missing) { if(value != missing) json_[key] = effect_number(value); }
    void integer(const char *key, uint32_t value, uint32_t missing) { if(value != missing) json_[key] = value; }
    void flag(const char *key, bool value) { if(value) json_[key] = true; }
    void range(const char *key, blit::ParticleRange value) { json_[key] = {effect_number(value.min), effect_number(value.max)}; }
    void range(const char *key, blit::ParticleRange value, float missing) { if(value.min != missing || value.max != missing) range(key, value); }
    void vector(const char *key, Vec3D value, Vec3D missing) {
      if(value.x != missing.x || value.y != missing.y || value.z != missing.z) json_[key] = effect_vector_json(value);
    }
    void colors(blit::ParticleColor color, blit::ParticleColor end_color, const blit::ParticleColorStop *stops, uint32_t count) {
      json_["color"] = effect_color_json(color);
      json_["end_color"] = effect_color_json(end_color);
      if(!count) return;
      auto &list = json_["color_stops"] = Json::array();
      for(uint32_t i = 0; i < count; ++i) list.push_back({{"at", effect_number(stops[i].at)}, {"color", effect_color_json(stops[i].color)}});
    }
    void life(const Vfx3DLife &life) {
      json_["duration_ms"] = life.duration_ms;
      integer("every_ms", life.every_ms, 0);
      number("size", life.size, 1);
      if(life.middle_size >= 0) number("middle_size", life.middle_size, -1);
      number("end_size", life.end_size, 1);
      colors(life.color, life.end_color, life.stops, life.stop_count);
    }

  private:
    Json &json_;
  };

  inline nlohmann::json write_vfx3d_layer(const Vfx3DLayer &layer) {
    using Json = nlohmann::json;
    Json json = Json::object();
    EffectWriter out(json);
    if(!layer.name.empty()) json["name"] = layer.name;
    json["start_ms"] = layer.start_ms;
    out.vector("offset", layer.offset, {});
    if(layer.has_picture()) {
      constexpr const char *looks[] = {"soft", "puff", "spark"}, *facings[] = {"camera", "upright", "flat", "stretch"};
      switch(layer.picture) {
        case Vfx3DPicture::Look: json["look"] = looks[size_t(layer.particles.shape)]; break;
        case Vfx3DPicture::Texture: json["texture"] = layer.asset; break;
        case Vfx3DPicture::Mesh: json["mesh"] = layer.asset; break;
        case Vfx3DPicture::Sprite:
          json["sprite"] = layer.asset;
          if(layer.clip.empty()) json["cell"] = layer.cell;
          else {
            json["clip"] = layer.clip;
            out.integer("clip_offset_ms", layer.clip_offset_ms, 0);
          }
      }
      if(layer.picture != Vfx3DPicture::Mesh) {
        if(layer.facing != ParticleFacing3D::Camera) json["facing"] = facings[size_t(layer.facing)];
        if(layer.facing == ParticleFacing3D::Upright || layer.facing == ParticleFacing3D::Flat) json["axis"] = effect_vector_json(layer.axis);
        if(layer.facing == ParticleFacing3D::Stretch) json["stretch_ms"] = effect_number(layer.stretch_ms);
      }
    }
    if(layer.kind == Vfx3DKind::Particles) {
      json["seed"] = layer.seed;
      const auto &p = layer.particles;
      auto &particles = json["particles"] = Json::object();
      EffectWriter to(particles);
      constexpr const char *shapes[] = {"disc", "ring", "box", "sphere"};
      const bool point = p.spawn == ParticleSpawn3D::Disc && p.radius == 0;
      particles["shape"] = point ? "point" : shapes[size_t(p.spawn)];
      if(p.spawn == ParticleSpawn3D::Box) particles["half_extents"] = effect_vector_json(p.box);
      else if(!point) particles["radius"] = effect_number(p.radius);
      particles["burst"] = p.burst;
      to.flag("burst_once", layer.burst_once);
      particles["rate"] = effect_number(p.rate);
      to.integer("duration_ms", layer.emit_ms, 0);
      if(p.outward) particles["direction"] = "outward";
      else particles["direction"] = effect_vector_json(p.direction);
      particles["spread"] = effect_number(p.spread);
      to.range("lifetime_ms", p.life_ms);
      to.range("speed", p.speed);
      to.vector("gravity", {p.push_x, p.lift, p.push_z}, {});
      to.number("drag", p.drag, 0);
      to.range("size", p.size);
      if(p.middle_size >= 0) to.number("middle_size", p.middle_size, -1);
      to.number("end_size", p.end_size, 1);
      to.range("rotation", p.rotation, 0);
      to.range("angular_velocity", p.spin, 0);
      if(p.sway > 0) {
        to.number("sway", p.sway, 0);
        particles["sway_ms"] = effect_number(p.sway_ms);
      }
      if(p.land) particles["floor"] = "rest";
      to.flag("follow", p.follow);
      to.number("glow", p.glow, 0);
      to.number("end_glow", p.end_glow, p.glow);
      to.colors(p.color, p.end_color, p.stops, p.stop_count);
      return json;
    }
    auto &part = json[layer.kind == Vfx3DKind::Show ? "show" : layer.kind == Vfx3DKind::Light ? "light" : "beam"] = Json::object();
    EffectWriter to(part);
    to.life(*layer.life());
    if(layer.kind == Vfx3DKind::Show) {
      const auto &s = layer.show;
      to.vector("move", s.move, {});
      if(s.smooth) part["ease"] = "smooth";
      to.number("rotation", s.rotation, 0);
      to.number("angular_velocity", s.spin, 0);
      if(s.scroll_u != 0 || s.scroll_v != 0) part["scroll"] = {effect_number(s.scroll_u), effect_number(s.scroll_v)};
      to.number("glow", s.glow, 0);
      to.number("end_glow", s.end_glow, s.glow);
    } else if(layer.kind == Vfx3DKind::Light) {
      const auto &l = layer.light;
      part["kind"] = l.spot ? "spot" : "point";
      part["strength"] = effect_number(l.strength);
      part["range"] = effect_number(l.range);
      if(l.spot) {
        part["angle"] = effect_number(l.angle);
        part["softness"] = effect_number(l.softness);
        part["direction"] = effect_vector_json(l.direction);
      }
    } else {
      const auto &b = layer.beam;
      part["direction"] = effect_vector_json(b.direction);
      part["length"] = effect_number(b.length);
      part["width"] = effect_number(b.width);
      part["end_width"] = effect_number(b.end_width);
    }
    return json;
  }

  inline nlohmann::json write_vfx3d_descriptor(const Vfx3DDescriptor &effect) {
    using Json = nlohmann::json;
    Json layers = Json::array();
    for(const auto &layer : effect.layers) layers.push_back(write_vfx3d_layer(layer));
    Json json = {{"name", effect.name}, {"duration_ms", effect.duration_ms}, {"loop", effect.loop}, {"layers", std::move(layers)}};
    if(effect.warm) json["warm"] = true;
    write_vfx_cues(json, effect);
    return json;
  }
}
