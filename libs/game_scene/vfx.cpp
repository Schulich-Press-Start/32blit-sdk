#include "vfx.hpp"
#include "audio_cues.hpp"
#include "game_scene.hpp"
#include "project_assets.hpp"
#include "particle_draw.hpp"
#include "../world/audio_descriptor.hpp"
#include <limits>
#include <map>

namespace sdk {
  namespace {
    using namespace detail;

    template<class Load>
    auto with_path(std::string_view name, Load load) {
      try { return load(); }
      catch(const std::exception &error) { throw std::runtime_error(std::string(name) + ": " + error.what()); }
    }

    struct SpriteArt {
      std::shared_ptr<const SpriteAsset> sprite;
      VfxGrid grid;
      VfxAnimations animations;
    };
    struct LayerArt {
      const SpriteArt *art;
      const VfxAnimation *clip;
    };
  }

  /// Shared prepared resources contain no emitter pool or playback clock.
  class VfxAsset {
  public:
    VfxDescriptor effect;
    std::shared_ptr<ProjectAssets> assets;
    std::map<std::string, SpriteArt, std::less<>> sprites;
    std::vector<LayerArt> layers;
    std::shared_ptr<AudioCues> audio;

    SpriteArt &sprite(const std::string &stem) {
      const auto it = sprites.find(stem);
      if(it != sprites.end()) return it->second;
      const auto path = stem + ".sprite.json";
      return *with_path(path, [&] {
        auto descriptor = assets->sprite(stem);
        const auto &sheet = descriptor->image->surface;
        const auto grid = make_vfx_grid(descriptor->clips, sheet.bounds.w, sheet.bounds.h);
        return &sprites.emplace(stem, SpriteArt{std::move(descriptor), grid, {}}).first->second;
      });
    }

    void load(std::string_view path, const std::shared_ptr<ProjectAssets> &project) {
      assets = project;
      if(!assets) throw std::runtime_error("No project is open.");
      effect = read_vfx_descriptor(*assets->json(path, vfx_text_limit));
      layers.reserve(effect.layers.size());
      for(const auto &layer : effect.layers) {
        if(layer.disc_count) {
          layers.push_back({nullptr, nullptr});
          continue;
        }
        try {
          auto &art = sprite(layer.sprite);
          layers.push_back({&art, vfx_clip(layer, art.sprite->clips, art.grid, art.animations)});
        } catch(const std::exception &error) {
          throw std::runtime_error("Layer " + std::to_string(layers.size() + 1) + ": " + error.what());
        }
      }
      if(!effect.cues.empty()) {
        const auto text = assets->text(effect.audio, vfx_text_limit);
        with_path(effect.audio, [&] {
          const auto json = parse_audio_descriptor(*text);
          for(const auto &cue : effect.cues)
            if(!json.contains(cue.cue)) throw std::runtime_error("Unknown audio cue ID: " + cue.cue);
          return true;
        });
        audio = std::make_shared<AudioCues>();
        if(!audio->load(effect.audio, assets)) throw std::runtime_error(audio->last_error());
      }
    }
  };

  struct Vfx::Player {
    std::shared_ptr<const VfxAsset> asset;
    VfxTimeline timeline;
    std::vector<blit::ParticleEmitter> emitters;
    std::vector<uint8_t> started;
    blit::Point position;
    size_t cue_capacity = 0;
    uint32_t start_time = 0, seed = 1;
    bool emission_enabled = true, fixed_storage = false;

    void reserve(const std::vector<std::shared_ptr<const VfxAsset>> &catalogue) {
      size_t layers = 0;
      for(const auto &item : catalogue) {
        if(!item) throw std::runtime_error("Null asset in VFX catalogue.");
        layers = std::max(layers, item->effect.layers.size());
        cue_capacity = std::max(cue_capacity, item->effect.cues.size());
      }
      emitters.resize(layers);
      started.resize(layers);
      timeline.reserve(cue_capacity);
      for(size_t i = 0; i < layers; ++i) {
        uint32_t capacity = 0;
        for(const auto &item : catalogue)
          if(i < item->effect.layers.size())
            if(const auto &config = item->effect.layers[i].particles) capacity = std::max(capacity, config->capacity);
        if(capacity) emitters[i].reserve(capacity);
      }
    }

    bool fits(const VfxAsset &item) const {
      if(item.effect.layers.size() > emitters.size() || item.effect.cues.size() > cue_capacity) return false;
      for(size_t i = 0; i < item.effect.layers.size(); ++i)
        if(const auto &config = item.effect.layers[i].particles; config && config->capacity > emitters[i].reserved_capacity()) return false;
      return true;
    }

    void bind(std::shared_ptr<const VfxAsset> prepared) {
      timeline.prepare(prepared->effect);
      for(auto &emitter : emitters) emitter.stop(true);
      for(size_t i = 0; i < prepared->effect.layers.size(); ++i)
        if(const auto &config = prepared->effect.layers[i].particles) emitters[i].prepare(*config);
      asset = std::move(prepared);
    }

    blit::Vec2 origin(size_t i) const {
      const auto &layer = asset->effect.layers[i];
      // Widened so a far-off position plus a layer offset cannot overflow.
      return blit::Vec2(float(int64_t(position.x) + layer.x), float(int64_t(position.y) + layer.y));
    }
  };

  Vfx::Vfx() = default;
  Vfx::~Vfx() = default;

  bool Vfx::reserve(const std::vector<std::shared_ptr<const VfxAsset>> &catalogue) {
    try {
      auto next = std::make_unique<Player>();
      next->reserve(catalogue);
      next->fixed_storage = true;
      if(player_ && player_->asset && next->fits(*player_->asset)) next->bind(player_->asset);
      player_ = std::move(next);
      last_error_.clear();
      return true;
    } catch(const std::exception &error) {
      last_error_ = error.what();
      return false;
    }
  }

  size_t Vfx::reserve_byte_cost(const std::vector<std::shared_ptr<const VfxAsset>> &catalogue) {
    uint32_t capacities[vfx_layer_limit]{};
    size_t layers = 0, cues = 0;
    for(const auto &item : catalogue) {
      if(!item) throw std::runtime_error("Null asset in VFX catalogue.");
      layers = std::max(layers, item->effect.layers.size());
      cues = std::max(cues, item->effect.cues.size());
      for(size_t i = 0; i < item->effect.layers.size(); ++i)
        if(const auto &config = item->effect.layers[i].particles) capacities[i] = std::max(capacities[i], config->capacity);
    }
    size_t bytes = sizeof(Player) + layers * (sizeof(blit::ParticleEmitter) + sizeof(uint8_t)) + cues * sizeof(size_t);
    for(size_t i = 0; i < layers; ++i) bytes += size_t(capacities[i]) * sizeof(blit::Particle);
    return bytes;
  }

  bool Vfx::can_load(const std::shared_ptr<const VfxAsset> &asset) const {
    return player_ && asset && player_->fits(*asset);
  }

  size_t Vfx::asset_byte_cost(const std::shared_ptr<const VfxAsset> &asset) {
    if(!asset) return 0;
    size_t bytes = sizeof(VfxAsset) + asset->effect.name.capacity() + asset->effect.audio.capacity() +
      asset->effect.layers.capacity() * sizeof(VfxLayer) + asset->effect.cues.capacity() * sizeof(VfxCue) +
      asset->layers.capacity() * sizeof(LayerArt);
    for(const auto &layer : asset->effect.layers) bytes += layer.sprite.capacity() + layer.clip.capacity();
    for(const auto &cue : asset->effect.cues) bytes += cue.cue.capacity();
    for(auto it = asset->sprites.begin(); it != asset->sprites.end(); ++it) {
      bytes += sizeof(*it) + it->first.capacity() + it->second.sprite->byte_cost;
      for(const auto &[name, clip] : it->second.animations) {
        (void)clip;
        const auto &frames = it->second.sprite->clips.clips.find(name)->second.frames;
        bytes += sizeof(VfxAnimations::value_type) + frames.size() * sizeof(unsigned);
      }
      bool first = true;
      for(auto previous = asset->sprites.begin(); previous != it; ++previous)
        if(previous->second.sprite->image == it->second.sprite->image) { first = false; break; }
      if(first) bytes += it->second.sprite->image->byte_cost;
    }
    if(asset->audio) bytes += asset->audio->byte_cost();
    return bytes;
  }

  size_t Vfx::playback_byte_cost() const {
    if(!player_) return 0;
    size_t bytes = sizeof(Player) + player_->emitters.capacity() * sizeof(blit::ParticleEmitter) +
      player_->started.capacity() + player_->timeline.storage_byte_cost();
    for(const auto &emitter : player_->emitters) bytes += emitter.reserved_capacity() * sizeof(blit::Particle);
    return bytes;
  }

  std::shared_ptr<const VfxAsset> Vfx::prepare(std::string_view path,
      const std::shared_ptr<ProjectAssets> &assets, std::string &error) {
    try {
      if(!vfx_relative_path(path) || !vfx_has_suffix(path, ".vfx.json"))
        throw std::runtime_error("Expected a project-relative .vfx.json path.");
      auto next = std::make_shared<VfxAsset>();
      next->load(path, assets);
      error.clear();
      return next;
    } catch(const std::exception &failure) {
      error = std::string(path) + ": " + failure.what();
      return {};
    }
  }

  bool Vfx::load(std::string_view project_relative, const GameScene &game) {
    // prepare() already names the file in its error; load(asset) does not.
    auto asset = prepare(project_relative, game.project_assets(), last_error_);
    if(asset && !load(std::move(asset))) last_error_ = std::string(project_relative) + ": " + last_error_;
    if(last_error_.empty()) return true;
    blit::log(blit::LogLevel::Error, "%s", last_error_.c_str());
    return false;
  }

  bool Vfx::load(std::shared_ptr<const VfxAsset> asset) {
    try {
      if(!asset) throw std::runtime_error("No prepared VFX asset.");
      if(player_ && player_->fits(*asset)) {
        player_->bind(std::move(asset));
        last_error_.clear();
        return true;
      }
      if(player_ && player_->fixed_storage)
        throw std::runtime_error("Prepared VFX asset exceeds reserved playback capacity; reserve it during scene preparation.");
      auto next = std::make_unique<Player>();
      next->reserve({asset});
      next->bind(std::move(asset));
      player_ = std::move(next);
      last_error_.clear();
      return true;
    } catch(const std::exception &error) {
      last_error_ = error.what();
      return false;
    }
  }

  bool Vfx::start(uint32_t now, blit::Point position, uint32_t seed) {
    if(!player_ || !player_->asset) {
      last_error_ = "No VFX descriptor is loaded.";
      return false;
    }
    last_error_.clear();
    player_->position = position;
    player_->start_time = now;
    player_->seed = seed;
    player_->emission_enabled = true;
    std::fill(player_->started.begin(), player_->started.end(), uint8_t(0));
    for(auto &emitter : player_->emitters) emitter.stop(true);
    player_->timeline.start(now);
    update(now);
    return true;
  }

  void Vfx::update(uint32_t now) {
    if(!player_ || !player_->timeline.playing()) return;
    const auto &asset = *player_->asset;
    player_->timeline.update(now, asset.effect, [&](const std::string &cue) {
      if(!asset.audio->play(cue)) last_error_ = "Cue '" + cue + "': " + asset.audio->last_error();
    });
    const auto elapsed = player_->timeline.elapsed();
    for(size_t i = 0; i < asset.effect.layers.size(); ++i) {
      const auto &layer = asset.effect.layers[i];
      if(!layer.particles || elapsed < layer.start_ms) continue;
      auto &emitter = player_->emitters[i];
      if(!player_->started[i]) {
        player_->started[i] = 1;
        if(player_->emission_enabled)
          emitter.start(player_->start_time + layer.start_ms, player_->origin(i), layer.seed ^ ((player_->seed - 1u) * 0x9e3779b9u));
      }
      emitter.update(player_->start_time + elapsed);
    }
  }

  void Vfx::set_origin(blit::Point position) {
    if(!player_ || !player_->asset) return;
    player_->position = position;
    for(size_t i = 0; i < player_->asset->effect.layers.size(); ++i) player_->emitters[i].set_origin(player_->origin(i));
  }

  void Vfx::stop_emitting() {
    if(!player_) return;
    player_->emission_enabled = false;
    for(auto &emitter : player_->emitters) emitter.stop();
  }

  void Vfx::draw(blit::Surface &target, blit::Point view_origin) const {
    if(!playing() || target.clip.w <= 0 || target.clip.h <= 0) return;
    const auto &asset = *player_->asset;
    const int64_t origin_x = int64_t(player_->position.x) - view_origin.x;
    const int64_t origin_y = int64_t(player_->position.y) - view_origin.y;
    const int64_t right = int64_t(target.clip.x) + target.clip.w, bottom = int64_t(target.clip.y) + target.clip.h;
    const auto elapsed = player_->timeline.elapsed();
    for(size_t i = 0; i < asset.layers.size(); ++i) {
      const auto &layer = asset.effect.layers[i];
      if(elapsed < layer.start_ms) continue;
      const auto &resolved = asset.layers[i];
      if(layer.disc_count) {
        for_each_vfx_particle(layer, player_->emitters[i], nullptr, [&](const blit::Particle &particle, unsigned) {
          draw_particle_discs(target, layer, particle, blit::Vec2(float(view_origin.x), float(view_origin.y)));
        });
        continue;
      }
      const auto &grid = resolved.art->grid;
      auto &surface = resolved.art->sprite->image->surface;
      if(layer.particles) {
        for_each_vfx_particle(layer, player_->emitters[i], resolved.clip, [&](const blit::Particle &particle, unsigned cell) {
          draw_particle_sprite(target, surface, {int(cell % grid.columns * grid.width), int(cell / grid.columns * grid.height),
            int(grid.width), int(grid.height)}, particle, blit::Vec2(float(view_origin.x), float(view_origin.y)));
        });
        continue;
      }
      const int64_t x = origin_x + layer.x, y = origin_y + layer.y;
      if(x + grid.width <= target.clip.x || y + grid.height <= target.clip.y || x >= right || y >= bottom ||
         x > std::numeric_limits<int32_t>::max() || y > std::numeric_limits<int32_t>::max() ||
         x < std::numeric_limits<int32_t>::min() || y < std::numeric_limits<int32_t>::min()) continue;
      const auto cell = vfx_layer_cell(layer, resolved.clip, elapsed);
      target.blit(&surface, {int(cell % grid.columns * grid.width), int(cell / grid.columns * grid.height),
                                      int(grid.width), int(grid.height)}, {int(x), int(y)});
    }
  }

  void Vfx::stop() {
    if(!player_) return;
    player_->timeline.stop();
    for(auto &emitter : player_->emitters) emitter.stop(true);
  }
  bool Vfx::playing() const { return player_ && player_->timeline.playing(); }
  bool Vfx::playing_at(uint32_t now) const { return player_ && player_->timeline.playing_at(now); }
  std::string_view Vfx::name() const { return player_ && player_->asset ? std::string_view(player_->asset->effect.name) : std::string_view{}; }
}
