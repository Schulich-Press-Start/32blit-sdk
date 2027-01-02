#pragma once
// Private to BlitScene3D: the Vfx3D components of one prepared scene. An effect file is loaded once and shared;
// every copy of it that can play has its own clock and particles, reserved when the scene loads.

#include "project_assets.hpp"
#include "three_d_components.hpp"
#include "vfx3d_descriptor.hpp"
#include "../world/audio_descriptor.hpp"
#include "../three_d/detail/light_beam.hpp"
#include "../three_d/vec3d_math.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace sdk::detail {
BLIT3D_VARIANT_BEGIN
  // What a layer draws, ready for the renderer.
  struct EffectLayerAsset3D {
    std::shared_ptr<const DecalAsset3D> image;
    std::shared_ptr<const SpriteAsset3D> sprite;
    std::shared_ptr<const MeshAsset3D> mesh;
    // The pixels of `image`, `sprite` or `beam`. Cells are `width` by `height`, `columns` in a row.
    Texture3DView picture{};
    uint16_t width = 0, height = 0, columns = 1;
    const SpriteClip *clip = nullptr;
    const PreparedFrameTimes *timing = nullptr;
    // Half of a picture of size 1: its longer side measures 2.
    float half_width = 1, half_height = 1;
    TexturePixels3D beam;
    bool solid = false;
  };
  struct EffectAsset3D {
    Vfx3DDescriptor file;
    std::vector<EffectLayerAsset3D> layers;
    // Indices of the sound cues by their time.
    std::vector<uint32_t> cues;
    // Without the shared images, sprites and meshes.
    size_t byte_cost = 0;
  };

  // Throws ProjectAssetError.
  inline std::shared_ptr<const EffectAsset3D> load_effect3d(ProjectAssets &assets, std::string_view path) {
    auto effect = std::make_shared<EffectAsset3D>();
    if(!is_vfx3d_path(path)) throw ProjectAssetError(path, "Expected a project-relative .vfx3d.json path.");
    try {
      effect->file = read_vfx3d_descriptor(*assets.json(path, vfx_text_limit));
    } catch(const ProjectAssetError &) {
      throw;
    } catch(const std::exception &error) { throw ProjectAssetError(path, error.what()); }
    effect->byte_cost = sizeof(*effect) + effect->file.layers.capacity() * sizeof(Vfx3DLayer);
    effect->layers.resize(effect->file.layers.size());
    for(size_t i = 0; i < effect->layers.size(); ++i) {
      const auto &layer = effect->file.layers[i];
      auto &asset = effect->layers[i];
      effect->byte_cost += sizeof(asset);
      const auto fail = [&](const std::string &reason) {
        throw ProjectAssetError(path, "Layer " + std::to_string(i + 1) + (layer.name.empty() ? "" : " (" + layer.name + ")") + ": " + reason);
      };
      const auto show = [&](const TexturePixels3D &pixels, uint32_t width, uint32_t height) {
        asset.picture = {pixels.pixels.data(), pixels.width, pixels.height, pixels.alpha.data()};
        asset.width = uint16_t(width);
        asset.height = uint16_t(height);
        const float longer = float(std::max(width, height));
        asset.half_width = float(width) / longer;
        asset.half_height = float(height) / longer;
      };
      if(layer.kind == Vfx3DKind::Beam) {
        auto &beam = asset.beam;
        beam.width = beam.source_width = effects::beam_image_width;
        beam.height = beam.source_height = effects::beam_image_height;
        beam.pixels.assign(size_t(beam.width) * beam.height, UINT16_MAX);
        beam.alpha.resize(beam.pixels.size());
        effects::build_beam_image(layer.beam.width, layer.beam.end_width, beam.alpha.data());
        effect->byte_cost += beam.pixels.size() * 3;
        show(beam, beam.width, beam.height);
      }
      if(!layer.has_picture()) continue;
      if(layer.picture == Vfx3DPicture::Texture) {
        asset.image = assets.decal3d(layer.asset);
        const auto &pixels = asset.image->texture;
        show(pixels, pixels.source_width, pixels.source_height);
        if(layer.kind == Vfx3DKind::Show && (layer.show.scroll_u != 0 || layer.show.scroll_v != 0) &&
           (pixels.source_width != pixels.width || pixels.source_height != pixels.height))
          fail("only an image with sides of 2, 4, 8, 16 pixels and so on can scroll.");
      } else if(layer.picture == Vfx3DPicture::Sprite) {
        asset.sprite = assets.sprite3d(layer.asset);
        const auto &sheet = asset.sprite->sprite->clips;
        const auto &pixels = asset.sprite->texture;
        show(pixels, sheet.frame_width, sheet.frame_height);
        asset.columns = uint16_t(pixels.source_width / sheet.frame_width);
        if(layer.clip.empty()) {
          if(layer.cell >= uint32_t(asset.columns) * (pixels.source_height / sheet.frame_height)) fail("the cell is outside the sprite's image.");
        } else {
          const auto clip = sheet.clips.find(layer.clip);
          if(clip == sheet.clips.end()) fail("the sprite has no clip named '" + layer.clip + "'.");
          asset.clip = &clip->second;
          asset.timing = &asset.sprite->timings.find(clip->first)->second;
        }
      } else if(layer.picture == Vfx3DPicture::Mesh) {
        asset.mesh = assets.mesh3d(layer.asset);
        asset.solid = layer.solid_mesh();
      }
    }
    const auto &cues = effect->file.cues;
    if(cues.empty()) return effect;
    const auto text = assets.text(effect->file.audio, vfx_text_limit);
    try {
      const auto sounds = parse_audio_descriptor(*text);
      for(const auto &cue : cues) if(!sounds.contains(cue.cue)) throw std::runtime_error("Unknown audio cue ID: " + cue.cue);
    } catch(const std::exception &error) { throw ProjectAssetError(effect->file.audio, error.what()); }
    for(size_t i = 0; i < cues.size(); ++i) effect->cues.push_back(uint32_t(i));
    std::stable_sort(effect->cues.begin(), effect->cues.end(), [&](uint32_t a, uint32_t b) { return cues[a].at_ms < cues[b].at_ms; });
    return effect;
  }

  // What one frame draws besides the scene's own meshes and billboards.
  struct EffectRoom3D {
    size_t particles = 0, images = 0, meshes = 0, mesh_triangles = 0, lights = 0;
  };

  class SceneEffects3D {
  public:
    // One Vfx3D component.
    struct Source {
      // Index into the prepared objects.
      uint32_t object = 0;
      // The live component as last read and validated.
      Vfx3D value{};
      std::shared_ptr<const EffectAsset3D> asset;
      uint32_t first_play = 0;
      // The play that `playing` started, by its id.
      uint32_t own = 0;
    };
    // A solid mesh piece in the renderer; `layer` and `primitive` say what it is.
    struct Piece {
      Instance3D instance{};
      Texture3D texture{};
      // Its material's own colour.
      Color3D color{};
      uint32_t source = 0;
      uint16_t layer = 0, primitive = 0;
    };
    std::vector<Source> sources;
    std::vector<Piece> pieces;
    // Sounds reached since the caller last set `sound_count` to 0. They share one channel, so a few are enough.
    struct Sound {
      const std::string *audio, *cue;
    };
    Sound sounds[4]{};
    size_t sound_count = 0;
    // A tint changed since paint() last ran.
    bool repaint = false;

    bool empty() const noexcept { return sources.empty(); }
    const EffectRoom3D &room() const noexcept { return room_; }

    // Reserves every copy. Solid pieces get their instances from the caller, in the order of each_piece().
    void add(uint32_t object, const Vfx3D &value, std::shared_ptr<const EffectAsset3D> asset) {
      Source source;
      source.object = object;
      source.value = value;
      source.first_play = uint32_t(plays_.size());
      for(uint32_t copy = 0; copy < (asset ? value.copies : 0); ++copy) {
        plays_.emplace_back();
        auto &play = plays_.back();
        play.source = uint32_t(sources.size());
        play.object = object;
        play.layers.resize(asset->layers.size());
        for(size_t i = 0; i < play.layers.size(); ++i) {
          const auto &layer = asset->file.layers[i];
          auto &state = play.layers[i];
          uint32_t count = 1;
          if(layer.kind == Vfx3DKind::Particles) {
            count = layer_capacity(asset->file, layer, std::max(value.amount, 1.0f));
            if(!state.particles.prepare(vfx3d_recipe(asset->file, layer), count) ||
               !state.particles.set_recipe(recipe(asset->file, layer, value.amount))) throw std::runtime_error("The effect has particles that cannot be played.");
            room_.particles += count;
          }
          state.capacity = count;
          if(layer.kind == Vfx3DKind::Light) ++room_.lights;
          else if(layer.kind == Vfx3DKind::Beam || layer.picture == Vfx3DPicture::Texture || layer.picture == Vfx3DPicture::Sprite) room_.images += count;
          else if(const auto &mesh = asset->layers[i].mesh; mesh && !asset->layers[i].solid) {
            room_.meshes += count * mesh->primitives.size();
            size_t indices = 0;
            for(const auto &primitive : mesh->primitives) indices += primitive.indices.size();
            room_.mesh_triangles += count * (indices / 3);
          }
        }
      }
      source.asset = std::move(asset);
      sources.push_back(std::move(source));
    }
    // Calls make(piece, mesh) for every solid piece the last added component can show.
    template<class Make> bool each_piece(Make &&make) {
      const auto &source = sources.back();
      for(uint32_t copy = 0; copy < copies(source); ++copy) {
        auto &play = plays_[source.first_play + copy];
        for(size_t i = 0; i < play.layers.size(); ++i) {
          const auto &asset = source.asset->layers[i];
          if(!asset.solid) continue;
          play.layers[i].first_piece = uint32_t(pieces.size());
          for(uint32_t n = 0; n < play.layers[i].capacity; ++n)
            for(size_t primitive = 0; primitive < asset.mesh->primitives.size(); ++primitive) {
              Piece piece;
              piece.source = uint32_t(sources.size() - 1);
              piece.layer = uint16_t(i);
              piece.primitive = uint16_t(primitive);
              if(!make(piece, asset.mesh)) return false;
              pieces.push_back(piece);
            }
        }
      }
      return true;
    }
    // The colour of a solid piece: its material, its layer's first colour and the component's tint.
    Color3D piece_color(const Piece &piece) const noexcept {
      const auto &source = sources[piece.source];
      const auto &layer = source.asset->file.layers[piece.layer];
      const auto color = tinted(layer.kind == Vfx3DKind::Show ? layer.show.life.color : layer.particles.color, source.value);
      return multiplied(color, piece.color);
    }

    // Starts with the scene, or at the first look at it in an editor.
    template<class PoseOf> void start(PoseOf &&pose_of) noexcept {
      for(auto &source : sources) {
        if(!source.value.playing) continue;
        auto *play = begin(source, pose_of(source.object));
        if(!play) continue;
        source.own = play->id;
        const auto &file = source.asset->file;
        if(!file.warm || !file.loop) continue;
        float longest = 0;
        for(const auto &layer : file.layers)
          if(layer.kind == Vfx3DKind::Particles) longest = std::max(longest, float(layer.start_ms) + layer.particles.life_ms.max);
        advance(*play, uint32_t(std::min(longest, 20000.0f)), false);
      }
    }
    // Follows a changed component. false when it needs a reload.
    bool change(Source &source, const Vfx3D &live, const Affine3D &pose) noexcept {
      if(live.copies != source.value.copies || std::strncmp(live.asset, source.value.asset, path_field_size)) return false;
      const Vfx3D before = source.value;
      source.value = live;
      if(!source.asset) return true;
      repaint |= live.r != before.r || live.g != before.g || live.b != before.b;
      if(live.amount != before.amount || live.size != before.size) for(uint32_t copy = 0; copy < copies(source); ++copy) {
        auto &play = plays_[source.first_play + copy];
        for(size_t i = 0; i < play.layers.size(); ++i) {
          const auto &layer = source.asset->file.layers[i];
          if(layer.kind != Vfx3DKind::Particles) continue;
          play.layers[i].particles.set_scale(live.size);
          if(live.amount != before.amount) play.layers[i].particles.set_recipe(recipe(source.asset->file, layer, live.amount));
        }
      }
      if(live.playing == before.playing && live.seed == before.seed) return true;
      if(auto *own = find(source.own)) stop(*own, live.playing);
      source.own = 0;
      if(live.playing) if(auto *play = begin(source, &pose)) source.own = play->id;
      return true;
    }
    // Plays one more copy. `object` is what it follows; `place`, when given, holds it still there instead.
    uint32_t play(Source &source, uint32_t object, const Affine3D &pose, bool held) noexcept {
      auto *play = begin(source, &pose);
      if(!play) return 0;
      play->object = object;
      play->held = held;
      return play->id;
    }
    bool stop(uint32_t id, bool at_once) noexcept {
      auto *play = find(id);
      if(play) stop(*play, at_once);
      return play;
    }
    bool playing(uint32_t id) const noexcept {
      for(const auto &play : plays_) if(play.id == id) return id != 0;
      return false;
    }

    // In an editor: shows an effect `ms` after its start. Only going back plays it from the beginning.
    void seek(Source &source, uint32_t ms, const Affine3D &pose) noexcept {
      auto *play = find(source.own);
      if(!play || play->elapsed > ms || play->stopping) play = begin(source, &pose);
      if(!play) return;
      source.own = play->id;
      advance(*play, ms - play->elapsed, false);
    }
    // One fixed step. `pose_of(object)` returns the world pose, or null for an entity that is gone.
    template<class PoseOf> void step(uint32_t ms, PoseOf &&pose_of) noexcept {
      for(auto &play : plays_) {
        if(!play.id) continue;
        if(!play.held) {
          const Affine3D *pose = pose_of(play.object);
          if(!pose) {
            stop(play, true);
            continue;
          }
          play.pose = *pose;
        }
        play.waiting += float(ms) * sources[play.source].value.speed;
        const auto whole = uint32_t(play.waiting);
        play.waiting -= float(whole);
        advance(play, whole);
        if(play.stopping) play.stopped_ms += ms;
        if(finished(play)) play.id = 0;
      }
    }
    // In an editor: an effect that ended plays again after a pause.
    template<class PoseOf> void replay(uint32_t ms, PoseOf &&pose_of) noexcept {
      constexpr uint32_t pause_ms = 600;
      for(auto &source : sources) {
        if(!source.value.playing || find(source.own)) {
          rested_ms_ = find(source.own) ? 0 : rested_ms_;
          continue;
        }
        rested_ms_ += ms;
        if(rested_ms_ < pause_ms) continue;
        if(auto *play = begin(source, pose_of(source.object))) source.own = play->id;
      }
    }

    // Where collect() writes, and where the camera is.
    struct Frame {
      std::vector<Particle3DValue> &particles;
      std::vector<ParticleImage3DValue> &images;
      std::vector<ParticleMesh3DValue> &meshes;
      Vec3D eye;
    };
    // Appends what is see-through and calls solid(piece, pose, in_front) for the rest. `pose_of(object)` gives the
    // pose to draw an entity at; shown(object, pose, held) says whether its room is drawn, and carried(object)
    // whether the player holds it, so that the world never hides the effect. Never grows a reserved list.
    template<class PoseOf, class Shown, class Carried, class Solid>
    void collect(Frame frame, PoseOf &&pose_of, Shown &&shown, Carried &&carried, Solid &&solid) const {
      for(const auto &play : plays_) {
        if(!play.id) continue;
        const Affine3D *drawn = play.held ? &play.pose : pose_of(play.object);
        if(!drawn || !shown(play.object, *drawn, play.held)) continue;
        const auto &source = sources[play.source];
        const Axes axes(*drawn);
        const bool in_front = !play.held && carried(play.object);
        for(size_t i = 0; i < play.layers.size(); ++i) {
          const auto &layer = source.asset->file.layers[i];
          const auto &asset = source.asset->layers[i];
          const auto &state = play.layers[i];
          // A beam reaches far into the world, where walls should hide it.
          const Look look{source, layer, asset, axes, frame, fade(play), in_front && layer.kind != Vfx3DKind::Beam};
          if(layer.kind == Vfx3DKind::Particles) collect_particles(look, layer_pose(*drawn, axes, layer, source.value.size), state, solid);
          else if(layer.kind == Vfx3DKind::Show) collect_show(look, *drawn, play, state, solid);
          else if(layer.kind == Vfx3DKind::Beam) collect_beam(look, *drawn, play);
        }
      }
    }
    // Calls each(object, held, light) for every light that shines now.
    template<class PoseOf, class Each> void lights(PoseOf &&pose_of, Each &&each) const {
      if(!room_.lights) return;
      for(const auto &play : plays_) {
        if(!play.id) continue;
        const Affine3D *drawn = play.held ? &play.pose : pose_of(play.object);
        if(!drawn) continue;
        const auto &source = sources[play.source];
        const Axes axes(*drawn);
        for(const auto &layer : source.asset->file.layers) {
          float t = 0;
          if(layer.kind != Vfx3DKind::Light || !moment(play, source.asset->file, layer, t)) continue;
          const auto &l = layer.light;
          const auto color = l.life.color_at(t);
          Light3DValue light;
          light.kind = l.spot ? LightKind3D::Spot : LightKind3D::Point;
          light.position = place(*drawn, axes, layer.offset, source.value.size);
          light.direction = axes.turn(l.direction);
          if(!vec3d_normalize(light.direction)) continue;
          light.color = tinted(color, source.value);
          light.intensity = l.strength * (float(color.a) / 255) * source.value.opacity * fade(play);
          light.range = l.range * l.life.size_at(t) * source.value.size;
          light.angle = l.angle;
          light.softness = l.softness;
          if(light.intensity > 0 && light.range > 0) each(play.object, *drawn, play.held, light);
        }
      }
    }
    void count(uint32_t &alive, uint32_t &dropped) const noexcept {
      for(const auto &play : plays_) for(const auto &layer : play.layers) {
        alive += uint32_t(layer.particles.active_count());
        dropped += layer.particles.dropped();
      }
    }

  private:
    struct LayerPlay {
      ParticleEffect3D particles;
      uint32_t capacity = 0, first_piece = 0;
      // Rounds in which a limited stream of births has started.
      uint32_t rounds = 0;
    };
    struct Play {
      std::vector<LayerPlay> layers;
      Affine3D pose{};
      uint32_t source = 0, object = 0;
      // 0 while this copy is free; later plays have larger ids.
      uint32_t id = 0;
      // How many sound cues it has passed in all its rounds.
      uint32_t cues = 0;
      // Milliseconds played, and the part of one that is left over.
      uint32_t elapsed = 0;
      float waiting = 0;
      uint32_t stopped_ms = 0;
      bool held = false, stopping = false;
    };
    // The axes of a pose without its scale.
    struct Axes {
      Vec3D x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
      explicit Axes(const Affine3D &pose) noexcept {
        const auto &m = pose.m;
        Vec3D *axes[] = {&x, &y, &z};
        for(size_t i = 0; i < 3; ++i) {
          Vec3D axis{m[i], m[i + 4], m[i + 8]};
          if(vec3d_normalize(axis)) *axes[i] = axis;
        }
      }
      Vec3D turn(Vec3D v) const noexcept {
        return {x.x * v.x + y.x * v.y + z.x * v.z, x.y * v.x + y.y * v.y + z.y * v.z, x.z * v.x + y.z * v.y + z.z * v.z};
      }
    };
    struct Look {
      const Source &source;
      const Vfx3DLayer &layer;
      const EffectLayerAsset3D &asset;
      const Axes &axes;
      const Frame &frame;
      float fade;
      bool in_front;
    };
    // A play that was stopped takes its pictures and lights away over this time.
    static constexpr uint32_t fade_ms = 200;

    static uint32_t copies(const Source &source) noexcept { return source.asset ? source.value.copies : 0; }
    static float fade(const Play &play) noexcept {
      return play.stopping ? 1 - float(std::min(play.stopped_ms, fade_ms)) / float(fade_ms) : 1;
    }
    template<class Color> static Color3D tinted(Color color, const Vfx3D &tint) noexcept {
      const auto channel = [](uint8_t value, uint32_t by) { return uint8_t((value * by + 127) / 255); };
      return {channel(color.r, tint.r), channel(color.g, tint.g), channel(color.b, tint.b)};
    }
    static Color3D multiplied(Color3D a, Color3D b) noexcept {
      const auto channel = [](uint8_t x, uint8_t y) { return uint8_t((x * y + 127) / 255); };
      return {channel(a.r, b.r), channel(a.g, b.g), channel(a.b, b.b)};
    }
    static Vec3D place(const Affine3D &pose, const Axes &axes, Vec3D offset, float size) noexcept {
      const Vec3D turned = axes.turn(offset);
      return {pose.m[3] + turned.x * size, pose.m[7] + turned.y * size, pose.m[11] + turned.z * size};
    }
    static Affine3D layer_pose(const Affine3D &pose, const Axes &axes, const Vfx3DLayer &layer, float size) noexcept {
      Affine3D result = pose;
      const Vec3D at = place(pose, axes, layer.offset, size);
      result.m[3] = at.x;
      result.m[7] = at.y;
      result.m[11] = at.z;
      return result;
    }
    static uint32_t layer_capacity(const Vfx3DDescriptor &file, const Vfx3DLayer &layer, float amount) noexcept {
      auto more = layer;
      more.particles = scaled(layer.particles, amount);
      return std::min(vfx3d_capacity(file, more), max_particles3d);
    }
    static ParticleLayer3D scaled(ParticleLayer3D particles, float amount) noexcept {
      particles.burst = std::min(uint32_t(float(particles.burst) * amount + .5f), max_particles3d);
      particles.rate = std::min(particles.rate * amount, 1000.0f);
      return particles;
    }
    static ParticleRecipe3D recipe(const Vfx3DDescriptor &file, const Vfx3DLayer &layer, float amount) noexcept {
      auto result = vfx3d_recipe(file, layer);
      const auto particles = scaled(result.layers[0], amount);
      result.layers[0] = particles;
      return result;
    }
    Play *find(uint32_t id) noexcept {
      if(id) for(auto &play : plays_) if(play.id == id) return &play;
      return nullptr;
    }
    Play *begin(Source &source, const Affine3D *pose) noexcept {
      if(!pose || !copies(source)) return nullptr;
      // A free copy, or else the one that has played longest.
      Play *chosen = &plays_[source.first_play];
      for(uint32_t copy = 1; copy < copies(source); ++copy)
        if(auto &play = plays_[source.first_play + copy]; play.id < chosen->id) chosen = &play;
      auto &play = *chosen;
      for(auto &layer : play.layers) {
        layer.particles.stop(true);
        layer.rounds = 0;
      }
      play.pose = *pose;
      play.object = source.object;
      play.held = play.stopping = false;
      play.elapsed = play.stopped_ms = play.cues = 0;
      play.waiting = 0;
      if(!++last_id_) ++last_id_;
      play.id = last_id_;
      advance(play, 0);
      return &play;
    }
    static void stop(Play &play, bool at_once) noexcept {
      for(auto &layer : play.layers) layer.particles.stop(at_once);
      if(at_once) play.id = 0;
      else play.stopping = true;
    }
    bool finished(const Play &play) const noexcept {
      const auto &file = sources[play.source].asset->file;
      if(play.stopping ? play.stopped_ms < fade_ms : file.loop || play.elapsed < file.duration_ms) return false;
      for(const auto &layer : play.layers) if(layer.particles.active_count()) return false;
      return true;
    }
    void pass_cues(Play &play, const EffectAsset3D &asset, bool heard) noexcept {
      const size_t count = asset.cues.size();
      if(!count || play.stopping) return;
      for(;; ++play.cues) {
        const uint32_t round = play.cues / uint32_t(count);
        const auto &cue = asset.file.cues[asset.cues[play.cues % count]];
        if((round && !asset.file.loop) || uint64_t(round) * asset.file.duration_ms + cue.at_ms > play.elapsed) return;
        if(heard && sound_count < std::size(sounds)) sounds[sound_count++] = {&asset.file.audio, &cue.cue};
      }
    }
    void advance(Play &play, uint32_t ms, bool heard = true) noexcept {
      const auto &source = sources[play.source];
      const auto &file = source.asset->file;
      play.elapsed += ms;
      pass_cues(play, *source.asset, heard);
      const Axes axes(play.pose);
      for(size_t i = 0; i < play.layers.size(); ++i) {
        const auto &layer = file.layers[i];
        if(layer.kind != Vfx3DKind::Particles || play.elapsed < layer.start_ms) continue;
        auto &state = play.layers[i];
        const Affine3D pose = layer_pose(play.pose, axes, layer, source.value.size);
        if(!state.rounds && !play.stopping) {
          state.particles.set_scale(source.value.size);
          // The same mix as in 2D, so that copies with other seeds differ.
          state.particles.start(layer.start_ms, pose, layer.seed ^ ((source.value.seed - 1u) * 0x9e3779b9u));
          state.rounds = 1;
        }
        state.particles.set_pose(pose);
        // Births that do not last until the end start again in every round.
        if(file.loop && layer.emit_ms && !play.stopping)
          for(uint64_t next = layer.start_ms + uint64_t(state.rounds) * file.duration_ms; next <= play.elapsed; next += file.duration_ms, ++state.rounds) {
            state.particles.update(uint32_t(next));
            state.particles.burst();
          }
        state.particles.update(play.elapsed);
      }
    }
    // Where a part that plays once per round is in its life; false while it does not show.
    static bool moment(const Play &play, const Vfx3DDescriptor &file, const Vfx3DLayer &layer, float &t) noexcept {
      const auto &life = *layer.life();
      if(!file.loop && play.elapsed >= file.duration_ms) return false;
      const uint32_t at = play.elapsed % file.duration_ms;
      if(at < layer.start_ms) return false;
      const uint32_t since = life.every_ms ? (at - layer.start_ms) % life.every_ms : at - layer.start_ms;
      if(since >= life.duration_ms) return false;
      t = float(since) / float(life.duration_ms);
      return true;
    }
    static uint32_t cell_of(const Look &look, uint32_t age_ms) noexcept {
      return look.asset.clip ? sprite_clip_cell_at(*look.asset.clip, uint64_t(age_ms) + look.layer.clip_offset_ms, look.asset.timing) : look.layer.cell;
    }
    // Everything about a picture but its place. Returns null when nothing of it would show.
    static ParticleImage3DValue *add_image(const Look &look, float size, Color3D color, float opacity, float glow, uint32_t age_ms) {
      const float seen = opacity * look.source.value.opacity * look.fade;
      if(!(seen >= 1) || !(size > 0)) return nullptr;
      look.frame.images.emplace_back();
      auto &image = look.frame.images.back();
      const auto &asset = look.asset;
      image.picture = asset.picture;
      if(asset.width != asset.picture.width || asset.height != asset.picture.height) {
        const uint32_t cell = asset.sprite ? cell_of(look, age_ms) : 0;
        image.source_x = uint16_t(cell % asset.columns * asset.width);
        image.source_y = uint16_t(cell / asset.columns * asset.height);
        image.source_width = asset.width;
        image.source_height = asset.height;
      }
      image.half_width = asset.half_width * size;
      image.half_height = asset.half_height * size;
      image.facing = look.layer.facing;
      image.axis = look.axes.turn(look.layer.axis);
      image.right = look.axes.x;
      image.color = tinted(color, look.source.value);
      image.opacity = uint8_t(seen + .5f);
      image.glow = uint8_t(glow * 255 + .5f);
      image.held_in_front = look.in_front;
      return &image;
    }
    // A turn of `degrees` about `axis`, made `size` times larger and placed at `at`, for a mesh on `base` axes.
    static Affine3D mesh_pose(Vec3D at, Vec3D axis, float degrees, float size, const Axes &base) noexcept {
      const float angle = std::remainder(degrees, 360.0f) * (3.14159265f / 180), c = std::cos(angle), s = std::sin(angle), k = 1 - c;
      const Vec3D a = axis;
      const Vec3D columns[3] = {{c + a.x * a.x * k, a.y * a.x * k + a.z * s, a.z * a.x * k - a.y * s},
                                {a.x * a.y * k - a.z * s, c + a.y * a.y * k, a.z * a.y * k + a.x * s},
                                {a.x * a.z * k + a.y * s, a.y * a.z * k - a.x * s, c + a.z * a.z * k}};
      Affine3D pose;
      for(size_t i = 0; i < 3; ++i) {
        const Vec3D column = base.turn(columns[i]);
        pose.m[i] = column.x * size;
        pose.m[i + 4] = column.y * size;
        pose.m[i + 8] = column.z * size;
      }
      pose.m[3] = at.x;
      pose.m[7] = at.y;
      pose.m[11] = at.z;
      return pose;
    }
    template<class Solid>
    void add_mesh(const Look &look, const Affine3D &pose, float size, Color3D color, float opacity, float glow, float scroll_u, float scroll_v,
                  size_t first_piece, Solid &&solid) const {
      // The renderer cannot turn a mesh without any size back into its own space.
      if(!(size > 1e-4f)) return;
      const auto &primitives = look.asset.mesh->primitives;
      if(look.asset.solid) {
        for(size_t i = 0; i < primitives.size(); ++i) solid(pieces[first_piece + i], pose, look.in_front);
        return;
      }
      const float seen = opacity * look.source.value.opacity * look.fade;
      if(!(seen >= 1)) return;
      for(const auto &primitive : primitives) {
        look.frame.meshes.emplace_back();
        auto &mesh = look.frame.meshes.back();
        mesh.vertices = look.asset.mesh->vertices.data();
        mesh.vertex_count = look.asset.mesh->vertices.size();
        mesh.indices = primitive.indices.data();
        mesh.index_count = primitive.indices.size();
        mesh.pose = pose;
        mesh.color = tinted(color, look.source.value);
        if(const auto *material = primitive.material.get()) {
          mesh.color = multiplied(mesh.color, material->color);
          if(const auto *texture = material->texture.get())
            mesh.picture = {texture->pixels.data(), texture->width, texture->height, texture->alpha.empty() ? nullptr : texture->alpha.data()};
        }
        mesh.opacity = uint8_t(seen + .5f);
        mesh.glow = uint8_t(glow * 255 + .5f);
        mesh.scroll_u = scroll_u;
        mesh.scroll_v = scroll_v;
        mesh.held_in_front = look.in_front;
      }
    }
    template<class Solid> void collect_particles(const Look &look, const Affine3D &pose, const LayerPlay &state, Solid &&solid) const {
      const auto &layer = look.layer;
      for(size_t i = 0; i < state.particles.active_count(); ++i) {
        const auto particle = state.particles.particle(i, pose);
        const auto &value = particle.value;
        if(layer.picture == Vfx3DPicture::Look) {
          const float seen = float(value.opacity) * look.source.value.opacity;
          if(!(seen >= .5f)) continue;
          look.frame.particles.push_back(value);
          look.frame.particles.back().opacity = uint8_t(seen + .5f);
          look.frame.particles.back().color = tinted(value.color, look.source.value);
          look.frame.particles.back().held_in_front = look.in_front;
          continue;
        }
        const float glow = float(value.glow) * (1.0f / 255);
        // Flying particles finish at full strength when the effect is stopped.
        Look full = look;
        full.fade = 1;
        if(layer.picture == Vfx3DPicture::Mesh) {
          const Affine3D place = mesh_pose(value.position, particle.tumble, particle.turn, value.radius, look.axes);
          add_mesh(full, place, value.radius, value.color, float(value.opacity), glow, 0, 0, state.first_piece + i * look.asset.mesh->primitives.size(), solid);
          continue;
        }
        auto *image = add_image(full, value.radius, value.color, float(value.opacity), glow, particle.age_ms);
        if(!image) continue;
        image->position = value.position;
        image->turn = particle.turn;
        if(layer.facing == ParticleFacing3D::Stretch) image->axis = {-value.streak.x, -value.streak.y, -value.streak.z};
      }
    }
    template<class Solid> void collect_show(const Look &look, const Affine3D &pose, const Play &play, const LayerPlay &state, Solid &&solid) const {
      const auto &show = look.layer.show;
      float t = 0;
      if(!moment(play, look.source.asset->file, look.layer, t)) return;
      const float eased = show.smooth ? t * t * (3 - 2 * t) : t, size = show.life.size_at(eased) * look.source.value.size;
      const auto color = show.life.color_at(t);
      const float glow = show.glow + (show.end_glow - show.glow) * t;
      const auto &from = look.layer.offset;
      const Vec3D at = place(pose, look.axes, {from.x + show.move.x * eased, from.y + show.move.y * eased, from.z + show.move.z * eased}, look.source.value.size);
      // Turning and scrolling go on from round to round.
      const float seconds = float(play.elapsed) * .001f, turn = show.rotation + show.spin * seconds;
      const float scroll_u = show.scroll_u * seconds, scroll_v = show.scroll_v * seconds;
      const Color3D plain{color.r, color.g, color.b};
      if(look.layer.picture == Vfx3DPicture::Mesh) {
        add_mesh(look, mesh_pose(at, {0, 1, 0}, turn, size, look.axes), size, plain, float(color.a), glow, scroll_u - std::floor(scroll_u),
                 scroll_v - std::floor(scroll_v), state.first_piece, solid);
        return;
      }
      auto *image = add_image(look, size, plain, float(color.a), glow, uint32_t(t * float(show.life.duration_ms)));
      if(!image) return;
      image->position = at;
      image->turn = std::remainder(turn, 360.0f);
      image->scroll_u = scroll_u - std::floor(scroll_u);
      image->scroll_v = scroll_v - std::floor(scroll_v);
    }
    void collect_beam(const Look &look, const Affine3D &pose, const Play &play) const {
      const auto &beam = look.layer.beam;
      float t = 0;
      if(!moment(play, look.source.asset->file, look.layer, t)) return;
      const auto color = beam.life.color_at(t);
      const float size = beam.life.size_at(t) * look.source.value.size, widest = std::max(beam.width, beam.end_width) * size, length = beam.length * size;
      // beam_pose() shines along -y.
      Vec3D up = look.axes.turn(beam.direction);
      if(!vec3d_normalize(up) || !(size > 0)) return;
      up = {-up.x, -up.y, -up.z};
      Vec3D right = vec3d_cross(up, std::fabs(up.y) < .9f ? Vec3D{0, 1, 0} : Vec3D{1, 0, 0});
      vec3d_normalize(right);
      const Vec3D front = vec3d_cross(right, up), at = place(pose, look.axes, look.layer.offset, look.source.value.size);
      Affine3D world;
      world.m = {right.x, up.x, front.x, at.x, right.y, up.y, front.y, at.y, right.z, up.z, front.z, at.z};
      const auto turned = effects::beam_pose(world, look.frame.eye, length, widest);
      auto *image = add_image(look, 1, {color.r, color.g, color.b}, float(color.a) * turned.opacity, 1, 0);
      if(!image) return;
      const auto &m = turned.pose.m;
      image->facing = ParticleFacing3D::Flat;
      image->right = {m[0], m[4], m[8]};
      image->axis = {m[2], m[6], m[10]};
      image->half_width = widest * .5f;
      image->half_height = length * .5f;
      image->position = {at.x - up.x * length * .5f, at.y - up.y * length * .5f, at.z - up.z * length * .5f};
    }

    std::vector<Play> plays_;
    EffectRoom3D room_;
    uint32_t last_id_ = 0, rested_ms_ = 0;
  };
BLIT3D_VARIANT_END
}
