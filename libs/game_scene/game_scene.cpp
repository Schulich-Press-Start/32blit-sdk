#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>
#include <nlohmann/json.hpp>


#include "game_scene.hpp"
#include "grid_navigation.hpp"
#include "motion_interpolation.hpp"
#include "project_assets.hpp"
#include "project_path.hpp"
#include "map_compositor.hpp"
#include "native_map_association.hpp"
#include "vfx.hpp"
#include "scene_text.hpp"
#include "sprite_preloads.hpp"
#include "sprite_render.hpp"
#include "tileset_descriptor.hpp"
#include "render_settings.hpp"
#include "engine/render_timing.hpp"
#ifdef BLIT_DEV_BRIDGE
#include "bridge.hpp"
#endif

namespace sdk {
  namespace {
    namespace fs = std::filesystem;
    using Json = nlohmann::json;
    constexpr char manifest[] = "blit-project.json";
    // Same file and PNG limits as the desktop editor.
    constexpr size_t asset_limit = 16 * 1024 * 1024;

    struct FileError : std::runtime_error {
      FileError(std::string_view path, const std::string &reason, uint32_t line = 0)
        : std::runtime_error(reason), path(path), line(line) {}
      std::string path;
      uint32_t line;
    };

    fs::path executable_directory() {
#ifdef _WIN32
      std::wstring buffer(260, L'\0');
      for(;;) {
        const auto length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if(!length) return {};
        if(length < buffer.size()) {
          buffer.resize(length);
          return fs::canonical(buffer).parent_path();
        }
        buffer.resize(buffer.size() * 2);
      }
#elif defined(__APPLE__)
      uint32_t size = 0;
      _NSGetExecutablePath(nullptr, &size);
      std::vector<char> path(size);
      if(size && _NSGetExecutablePath(path.data(), &size) == 0) return fs::canonical(path.data()).parent_path();
      return {};
#elif defined(__linux__)
      std::error_code error;
      const auto path = fs::canonical("/proc/self/exe", error);
      return error ? fs::path{} : path.parent_path();
#else
      return {};
#endif
    }

    fs::path project_root() {
      const auto cwd = fs::canonical(fs::current_path());
      const auto exe = executable_directory();
      const bool working_project = fs::exists(cwd / manifest);
      // Editor Play/Dev runs a project-local executable with the authored files as cwd.
      if(working_project && !exe.empty() && path_inside(cwd, exe)) return cwd;
      if(!exe.empty() && fs::exists(exe / "data" / manifest)) return fs::canonical(exe / "data");
      if(working_project) return cwd;
      throw FileError(manifest, "Open a project folder or keep data/ beside the game executable.");
    }


    const std::string &path_field(const Json &json, const char *field, std::string_view file) {
      const auto value = json.find(field);
      if(value == json.end() || !value->is_string() || value->get_ref<const std::string &>().empty())
        throw FileError(file, std::string("Expected a nonempty path in '") + field + "'.");
      return value->get_ref<const std::string &>();
    }


    struct Art {
      Art(std::shared_ptr<ProjectAssets> assets, SceneLimits limits) : assets(std::move(assets)), source_limits(limits) {}
      std::shared_ptr<ProjectAssets> assets;
      SceneLimits source_limits;
      std::vector<std::shared_ptr<const std::string>> map_sources;
      std::map<std::string, std::shared_ptr<const SpriteAsset>, std::less<>> sprites;
      struct EffectAsset {
        std::shared_ptr<const VfxAsset> asset;
      };
      std::map<std::string, EffectAsset, std::less<>> effects;
      std::shared_ptr<const NativeMapAsset> native_map;
      const blit::Map *map = nullptr;
      std::vector<const blit::MapLayer *> layers;
      MapCompositor compositor;
      bool has_solidity = false;
      ScreenUiStack screen_ui;
      struct Neighbor {
        std::string scene;
        blit::Point origin;
        std::unique_ptr<Art> art;
      };
      std::array<Neighbor, 4> neighbors;

      bool tile_has_property(blit::Point cell, uint32_t bit) const {
        return native_map && native_map->tile_has_property(cell, bit);
      }

      bool tile_is_solid(blit::Point cell) const { return tile_has_property(cell, NativeMapData::solid_property_bit); }

      std::string_view scene_text(std::string_view path) {
        auto source = assets->text(path, 1024 * 1024);
        for(const auto &loaded : map_sources) if(loaded == source) return *loaded;
        map_sources.push_back(std::move(source));
        return *map_sources.back();
      }

      void load_map(const char *scene, Art *image_cache = nullptr, const SceneDocument *document = nullptr) {
        std::unique_ptr<SceneDocument> parsed;
        if(!document) {
          parsed = std::make_unique<SceneDocument>(source_limits);
          SceneReader reader{this, [](void *context, std::string_view path, std::string_view &text) {
            text = static_cast<Art *>(context)->scene_text(path); return true;
          }, nullptr, nullptr};
          SceneError error;
          if(!read_scene_file(*parsed, scene, reader, error)) throw FileError(error.file, error.message, error.line);
          document = parsed.get();
        }
        const auto name = native_scene_map(*document, [&](std::string_view path) -> std::string_view {
          return scene_text(path);
        }, [&](std::string_view name) { return fs::exists(assets->path(name)); });
        if(name.empty()) return;
        native_map = assets->tilemap(name);
        map = native_map->map.get();
        compositor.prepare(native_map);
        layers.reserve(map->layer_order.size());
        for(const auto &key : map->layer_order) layers.push_back(&map->layers.at(key));
        const auto solid = native_map->properties.find("solid");
        has_solidity = (solid != native_map->properties.end() && solid->second.any()) ||
          std::any_of(native_map->solid_overrides.begin(), native_map->solid_overrides.end(), [](const auto &entry) { return entry.second; });
        const auto sidecar = name + ".json";
        if(!image_cache && fs::exists(assets->path(sidecar))) load_neighbors(scene, *assets->json(sidecar), sidecar);
      }

      void load_neighbors(std::string_view scene, const nlohmann::json &association, std::string_view sidecar) {
        const auto connections = association.find("connections");
        if(connections == association.end()) return;
        if(!connections->is_object()) throw FileError(sidecar, "Expected connections keyed by north, south, west or east.");
        if(map->infinite || map->projection.kind != blit::MapProjectionKind::Orthogonal || map->bounds.x || map->bounds.y || map->projection.origin.x || map->projection.origin.y)
          throw FileError(sidecar, "Edge connections require finite, zero-origin orthogonal maps; use marker travel for projected or sparse maps.");
        const auto size = map->pixel_size();
        constexpr std::array<std::string_view, 4> sides{"west", "east", "north", "south"};
        for(auto link = connections->begin(); link != connections->end(); ++link) {
          const auto direction = std::find(sides.begin(), sides.end(), link.key());
          if(direction == sides.end() || !link->is_object()) throw FileError(sidecar, "Invalid map connection direction or value.");
          const auto index = size_t(direction - sides.begin());
          auto &neighbor = neighbors[index];
          neighbor.scene = path_field(*link, "scene", sidecar);
          constexpr std::string_view suffix = ".scene";
          if(neighbor.scene == scene || !valid_project_relative_path(neighbor.scene) ||
             neighbor.scene.size() <= suffix.size() ||
             std::string_view(neighbor.scene).substr(neighbor.scene.size() - suffix.size()) != suffix ||
             !fs::is_regular_file(assets->path(neighbor.scene)))
            throw FileError(sidecar, "A connection must name a different existing .scene file.");

          int offset = 0;
          if(const auto field = link->find("offset_px"); field != link->end()) {
            if(!field->is_number_integer() || *field < -65535 || *field > 65535)
              throw FileError(sidecar, "Connection offset_px must be an integer from -65535 to 65535.");
            offset = field->get<int>();
          }
          neighbor.art = std::make_unique<Art>(assets, source_limits);
          neighbor.art->load_map(neighbor.scene.c_str(), this);
          if(!neighbor.art->map) throw FileError(sidecar, "Connected scene needs a tilemap.");
          if(neighbor.art->map->infinite || neighbor.art->map->projection.kind != blit::MapProjectionKind::Orthogonal ||
             neighbor.art->map->bounds.x || neighbor.art->map->bounds.y || neighbor.art->map->projection.origin.x || neighbor.art->map->projection.origin.y)
            throw FileError(sidecar, "Connected maps must use finite, zero-origin orthogonal geometry.");
          const auto other = neighbor.art->map->pixel_size();
          const bool horizontal = index < 2;
          const int along = horizontal ? size.h : size.w, other_along = horizontal ? other.h : other.w;
          if(offset >= along || int64_t(offset) + other_along <= 0 ||
             int64_t(offset) + other_along > INT32_MAX ||
             int64_t(size.w) + other.w > INT32_MAX || int64_t(size.h) + other.h > INT32_MAX)
            throw FileError(sidecar, "Connected map edges must overlap and fit in signed pixel coordinates.");
          neighbor.origin = horizontal ? blit::Point(index == 0 ? -other.w : size.w, offset)
                                       : blit::Point(offset, index == 2 ? -other.h : size.h);
        }
      }

      const SpriteAsset &sprite(std::string_view stem) {
        if(const auto it = sprites.find(stem); it != sprites.end()) return *it->second;
        auto resource = assets->sprite(stem);
        return *sprites.emplace(std::string(stem), std::move(resource)).first->second;
      }

      void load_sprite_preloads(const std::vector<std::string> &preloads) {
        for(const auto &stem : preloads) sprite(stem);
      }

      void load_sprites(const SceneDocument &doc) {
        // Stage effective selections, not isolated lines: an instance can inherit the
        // asset but override its clip. Unplaced prefabs must also be ready to spawn.
        const auto &type = *component_info<Sprite>();
        for(const auto &object : doc.objects()) {
          std::string_view asset, clip;
          doc.for_each_field(object, type.id, [&](const SceneObject &, const SceneField &field) {
            switch(type.fields[field.field].offset) {
              case offsetof(Sprite, asset): asset = field.value; break;
              case offsetof(Sprite, clip): clip = field.value; break;
            }
          });
          if(asset.empty()) continue;
          const auto &clips = sprite(asset).clips.clips;
          if(!clip.empty() && clips.find(clip) == clips.end())
            throw FileError(doc.sources()[object.source].path, "Unknown clip '" + std::string(clip) +
                            "' for sprite '" + std::string(asset) + "'.", object.line);
        }
      }

      void load_effects(const SceneDocument &doc) {
        for(const auto *type : {component_info<ParticleEmitter2D>(), component_info<Vfx2D>()}) {
          for(const auto &object : doc.objects()) {
            std::string_view selected;
            doc.for_each_field(object, type->id, [&](const SceneObject &, const SceneField &field) {
              if(std::strcmp(type->fields[field.field].name, "asset") == 0) selected = field.value;
            });
            if(selected.empty() || effects.find(selected) != effects.end()) continue;
            std::string error;
            auto asset = Vfx::prepare(selected, assets, error);
            if(!asset) throw FileError(selected, error);
            effects.emplace(std::string(selected), EffectAsset{std::move(asset)});
          }
        }
      }

      size_t memory_size() const {
        std::unordered_set<const ImageAsset *> charged_images;
        return memory_size(charged_images);
      }

      size_t memory_size(std::unordered_set<const ImageAsset *> &charged_images) const {
        size_t bytes = sizeof(*this) + layers.capacity() * sizeof(layers.front()) + compositor.memory_size() + screen_ui.memory_size();
        bytes += map_sources.capacity() * sizeof(map_sources.front());
        for(const auto &source : map_sources) bytes += ProjectAssets::byte_cost(source);
        auto charge_image = [&](const ImageAsset *image) {
          if(image && charged_images.insert(image).second) bytes += image->byte_cost;
        };
        for(const auto &[name, sprite] : sprites) {
          // +64 approximates the std::map node and allocator overhead per entry; this is a cache budget, not an exact count.
          bytes += name.capacity() + sizeof(decltype(sprites)::value_type) + 64 + sprite->byte_cost;
          charge_image(sprite->image.get());
        }
        if(native_map) {
          bytes += native_map->byte_cost;
          for(const auto &image : native_map->images) charge_image(image.get());
        }
        for(const auto &[name, effect] : effects)
          bytes += name.capacity() + sizeof(decltype(effects)::value_type) + 64 + Vfx::asset_byte_cost(effect.asset);
        for(const auto &neighbor : neighbors)
          if(neighbor.art) bytes += neighbor.scene.capacity() + neighbor.art->memory_size(charged_images);
        return bytes;
      }
    };

    // Visit tile indices in sweep order so both slab times are monotone.
    // Use the same float boundaries as the tile Box passed to sweep_box.
    struct TileSweepAxis {
      double lo, hi, velocity;
      int size, count, origin = 0;

      int cell(int index) const { return velocity < 0 ? count - 1 - index : index; }
      float edge(int index) const { return float((double(index) + origin) * size); }

      double entry(int index) const {
        if(velocity > 0) return (edge(index) - hi) / velocity;
        if(velocity < 0) return (edge(cell(index) + 1) - lo) / velocity;
        return edge(index) < hi ? -infinity : infinity;
      }

      double exit(int index) const {
        if(velocity > 0) return (edge(index + 1) - lo) / velocity;
        if(velocity < 0) return (edge(cell(index)) - hi) / velocity;
        return lo < edge(index + 1) ? infinity : -infinity;
      }

      int first_at(double fraction) const {
        int first = 0, last = count;
        while(first < last) {
          const int middle = first + (last - first) / 2;
          if(exit(middle) < fraction) first = middle + 1;
          else last = middle;
        }
        return first;
      }

      static constexpr double infinity = std::numeric_limits<double>::infinity();
    };

    // Scene budgets scale with the entity capacity so every entity can author every built-in
    // component once: 8 component records and 29 field records per entity for the 2D built-ins,
    // 20 and 136 with the 3D set. Raise these when built-ins gain components or fields.
    SceneLimits limits_for(uint16_t capacity, bool three_d) {
      SceneLimits limits;
      limits.objects = std::max<uint32_t>(limits.objects, capacity);
      limits.components = std::max(limits.components, capacity * (three_d ? 20u : 8u));
      limits.fields = std::max(limits.fields, capacity * (three_d ? 136u : 29u));
      return limits;
    }

    bool log_scene_error(const SceneError &error) {
      if(!*error.file) blit::log(blit::LogLevel::Error, "%s", error.message);
      else if(!error.line) blit::log(blit::LogLevel::Error, "%s: %s", error.file, error.message);
      else blit::log(blit::LogLevel::Error, "%s:%u: %s", error.file, unsigned(error.line), error.message);
      return false;
    }

    void show_error(blit::Surface &screen, std::string_view text, int &y) {
      // Slice the stored diagnostic rather than allocating wrapped text every frame.
      const auto &font = blit::minimal_font;
      const auto columns = static_cast<size_t>(std::max(1, (screen.bounds.w - 16) / (font.char_w + 1)));
      while(!text.empty() && y < screen.bounds.h) {
        const auto part = text.substr(0, columns);
        screen.text(part, font, blit::Point(8, y));
        y += font.char_h + font.spacing_y + 1;
        text.remove_prefix(part.size());
      }
    }
  }

  struct GameScene::Player {
    struct Travel {
      // An empty actor changes the scene and places nobody.
      char actor[string_field_size] = {}, arrival[string_field_size] = {};
      std::optional<blit::Point> position;

      static bool name(char (&out)[string_field_size], std::string_view value) {
        return !value.empty() && value.size() < sizeof(out) && value.find('\0') == value.npos &&
               set_text(out, sizeof(out), value);
      }

      static bool require_transform(const SceneDocument &doc, const SceneObject *object, const char *name,
                                    const char *role, SceneError &error) {
        char message[sizeof(error.message)];
        if(!object) {
          std::snprintf(message, sizeof(message), "No %s entity named '%s' (match the destination Name).", role, name);
          return detail::scene_error(error, doc.sources().front().path, 0, message);
        }
        if(doc.has_component(*object, component_info<Transform2D>()->id)) return true;
        std::snprintf(message, sizeof(message), "The %s entity '%s' needs Transform2D.", role, name);
        return detail::scene_error(error, doc.sources()[object->source].path, object->line, message);
      }

      bool prepare(const SceneDocument &doc, SceneError &error) const {
        if(!*actor) return true;
        const SceneObject *mover = nullptr, *marker = nullptr;
        for(const auto &object : doc.objects()) {
          if(object.prefab) continue;
          if(!mover && std::strcmp(object.name, actor) == 0) mover = &object;
          if(!position && !marker && std::strcmp(object.name, arrival) == 0) marker = &object;
          if(mover && (position || marker)) break;
        }
        return require_transform(doc, mover, actor, "actor", error) &&
               (position || require_transform(doc, marker, arrival, "arrival", error));
      }

      void apply(World &world) const {
        if(!*actor) return;
        // prepare() checked both placements before SceneRuntime committed the load.
        auto &mover = *world.get<Transform2D>(world.find(actor));
        if(position) {
          mover.x = float(position->x);
          mover.y = float(position->y);
        } else {
          const auto &marker = *world.get<Transform2D>(world.find(arrival));
          mover.x = marker.x;
          mover.y = marker.y;
        }
      }
    };

    enum class DrawKind : uint8_t { Map, Sprite, Particles, Vfx };
    struct DrawItem {
      int32_t layer;
      uint32_t sequence;
      // Invalid for tiles; their sequence is the map layer index.
      Entity sprite;
      DrawKind kind = DrawKind::Sprite;

      bool operator<(const DrawItem &other) const {
        return layer != other.layer ? layer > other.layer : sequence < other.sequence;
      }
    };

    // Constructed in open(), after all C++ component registrars have run.
    ComponentPool<Name> names;
    ComponentPool<Transform2D> transforms;
    ComponentPool<Sprite> sprites;
    ComponentPool<BoxCollider2D> colliders;
    ComponentPool<Camera2D> cameras;
    ComponentPool<ScreenUi> screen_uis;
    ComponentPool<ParticleEmitter2D> emitters;
    ComponentPool<Vfx2D> effects;
    ComponentPool<Door> doors;
    SceneRuntime scenes;
    // distinguish placed entities from runtime additions
    std::vector<uint32_t> placed_generation;
    GameScene &owner;
    std::vector<DrawItem> draw_items;
    struct EffectSlot {
      Vfx playback;
      Entity entity{};
      DrawKind kind = DrawKind::Vfx;
    };
    struct EffectBinding {
      const Art::EffectAsset *asset = nullptr;
      uint32_t generation = 0, seed = 1;
      // The EffectPlayback pass that last visited this binding's component.
      uint32_t seen = 0;
      uint16_t slot = UINT16_MAX;
      bool requested = false, start = false;
    };
    struct EffectPlayback {
      std::unique_ptr<EffectSlot[]> slots;
      std::vector<EffectBinding> emitter_bindings, effect_bindings;
      size_t bytes = 0;
      uint16_t capacity = 0;
      uint32_t clock = 0, wall = 0;
      // Counts update_effects passes, so bindings of removed components are recognised without a full scan.
      uint32_t pass = 0;
      bool clock_ready = false;
    };
    std::unique_ptr<EffectPlayback> effect_playback, staged_effect_playback;
    bool effects_error = false;
    fs::path root;
    std::shared_ptr<ProjectAssets> assets;
    std::shared_ptr<const Json> manifest_data;
    std::map<fs::path, std::vector<std::string>> preloads;
    std::vector<std::shared_ptr<const std::string>> sources;
    std::shared_ptr<Art> active, staged, cached_art;
    // The load hooks' retained resources for a cache hit.
    std::shared_ptr<const void> cached_resources;
    struct CachedScene {
      std::unique_ptr<SceneDocument> catalogue;
      std::shared_ptr<Art> art;
      std::shared_ptr<const void> extra_resources;
      size_t bytes;
    };
    std::list<CachedScene> cache, pending_cache;
    size_t cache_budget = 0, cache_bytes = 0;
    bool preloading = false, opening = false;
    RenderSettings opening_settings{};
    void (*on_loaded)() = nullptr;
    // Scoped to a travel load; cleared by finish().
    const Travel *pending_travel = nullptr;
    SceneError diagnostic{};

    struct PreviousGeneration {
      std::shared_ptr<ProjectAssets> assets;
      std::shared_ptr<const Json> manifest_data;
      std::map<fs::path, std::vector<std::string>> preloads;
      std::list<CachedScene> cache;
      size_t cache_bytes;
    };
    std::optional<PreviousGeneration> previous_generation;
    bool hook_prepared = false;
    explicit Player(GameScene &game) : names(game.world, game.world.capacity()), transforms(game.world, game.world.capacity()),
      sprites(game.world, game.world.capacity()), colliders(game.world, game.world.capacity()),
      cameras(game.world, game.world.capacity()), screen_uis(game.world, game.world.capacity()),
      emitters(game.world, game.world.capacity()), effects(game.world, game.world.capacity()),
      doors(game.world, game.world.capacity()),
      scenes(game.world, limits_for(game.world.capacity(), game.load_hooks_.three_d), {this, read, finish, prepare, prepare_restore}),
      placed_generation(game.world.capacity()), owner(game) {}

    void reset_resources() {
      assets = std::make_shared<ProjectAssets>(root);
      manifest_data = assets->json(manifest);
      preloads.clear();
      detail::visit_sprite_preloads(*manifest_data, root, [&](const fs::path &scene, const std::string &stem) {
        preloads[scene].push_back(stem);
      });
      cache.clear();
      cache_bytes = 0;
    }
    void begin_generation() {
      previous_generation.emplace(PreviousGeneration{assets, manifest_data, std::move(preloads),
                                                      std::move(cache), cache_bytes});
      reset_resources();
    }

    void finish_generation(bool success) noexcept {
      if(!previous_generation) return;
      if(!success) {
        assets = std::move(previous_generation->assets);
        manifest_data = std::move(previous_generation->manifest_data);
        preloads = std::move(previous_generation->preloads);
        cache = std::move(previous_generation->cache);
        cache_bytes = previous_generation->cache_bytes;
      }
      previous_generation.reset();
    }

    void validate_effect_demand(const SceneDocument &doc) const {
      size_t count = 0;
      for(const auto &object : doc.objects()) {
        if(object.prefab) continue;
        for(const auto *type : {component_info<ParticleEmitter2D>(), component_info<Vfx2D>()}) {
          std::string_view path;
          bool enabled = true;
          doc.for_each_field(object, type->id, [&](const SceneObject &, const SceneField &field) {
            const std::string_view name = type->fields[field.field].name;
            if(name == "asset") path = field.value;
            else if(name == "emitting" || name == "playing") parse_value(FieldType::Bool, field.value, &enabled);
          });
          Transform2D position;
          bool has_transform = false;
          // The reader already validated every field, so decoding cannot fail here.
          SceneError ignored;
          doc.decode(object, position, has_transform, ignored);
          if(!path.empty()) {
            if(!has_transform) throw FileError(doc.sources()[object.source].path, "Authored effects require Transform2D on the same entity.", object.line);
            blit::MapProjectionPoint origin(position.x, position.y);
            if(staged->map) origin = staged->map->logical_to_world_precise(origin);
            if(!std::isfinite(origin.x) || !std::isfinite(origin.y) || origin.x < double(INT32_MIN) || origin.x >= double(INT32_MAX) + 1 || origin.y < double(INT32_MIN) || origin.y >= double(INT32_MAX) + 1)
              throw FileError(doc.sources()[object.source].path, "Effect Transform2D exceeds projected pixel coordinates.", object.line);
          }
          if(!path.empty() && enabled) ++count;
        }
      }
      if(count > owner.effect_limits_.playback_slots)
        throw FileError(doc.sources().front().path, "Authored effects exceed EffectLimits.playback_slots; increase the limit before loading.");
    }

    std::unique_ptr<EffectPlayback> prepare_effect_playback(const Art &art) {
      if(art.effects.empty()) return {};
      auto playback = std::make_unique<EffectPlayback>();
      playback->capacity = owner.effect_limits_.playback_slots;
      playback->emitter_bindings.resize(owner.world.capacity());
      playback->effect_bindings.resize(owner.world.capacity());
      const size_t fixed_bytes = sizeof(EffectPlayback) +
        (playback->emitter_bindings.capacity() + playback->effect_bindings.capacity()) * sizeof(EffectBinding);
      std::vector<std::shared_ptr<const VfxAsset>> catalogue;
      catalogue.reserve(art.effects.size());
      for(const auto &[path, effect] : art.effects) catalogue.push_back(effect.asset);
      const size_t slot_bytes = sizeof(EffectSlot) + Vfx::reserve_byte_cost(catalogue);
      if(fixed_bytes > owner.effect_limits_.bytes || (playback->capacity && slot_bytes > (owner.effect_limits_.bytes - fixed_bytes) / playback->capacity))
        throw FileError({}, "Effect pool exceeds EffectLimits.bytes; reduce playback slots/capacities or increase the byte limit.");
      playback->bytes = fixed_bytes;
      playback->slots = std::make_unique<EffectSlot[]>(playback->capacity);
      for(uint16_t i = 0; i < playback->capacity; ++i) {
        if(!playback->slots[i].playback.reserve(catalogue)) throw FileError({}, playback->slots[i].playback.last_error());
        playback->bytes += sizeof(EffectSlot) + playback->slots[i].playback.playback_byte_cost();
        if(playback->bytes > owner.effect_limits_.bytes) throw FileError({}, "Effect pool exceeds EffectLimits.bytes.");
      }
      return playback;
    }

    const EffectSlot *effect_slot(Entity entity, DrawKind kind) const {
      if(!effect_playback) return nullptr;
      const auto &bindings = kind == DrawKind::Particles ? effect_playback->emitter_bindings : effect_playback->effect_bindings;
      const auto index = bindings[entity.index()].slot;
      if(index == UINT16_MAX) return nullptr;
      const auto &slot = effect_playback->slots[index];
      return slot.entity.generation() == entity.generation() ? &slot : nullptr;
    }

    Entity first_effect(DrawKind kind) const {
      return kind == DrawKind::Particles ? owner.world.first_with<ParticleEmitter2D>() : owner.world.first_with<Vfx2D>();
    }

    Entity next_effect(DrawKind kind, Entity previous) const {
      return kind == DrawKind::Particles ? owner.world.next_with<ParticleEmitter2D>(previous) : owner.world.next_with<Vfx2D>(previous);
    }

    bool update_effects(uint32_t time) {
      if(!active) return true;
      const auto fail = [&](std::string_view path, std::string_view reason) {
        effects_error = true;
        return detail::scene_error(diagnostic, path, 0, reason);
      };
      struct Input { const char *path = nullptr; const Transform2D *position = nullptr; bool requested = false; uint32_t seed = 1; };
      const auto input = [&](Entity entity, DrawKind kind) {
        Input value;
        value.position = transforms.get(entity);
        if(kind == DrawKind::Particles) {
          if(const auto *component = emitters.get(entity)) { value.path = component->asset; value.requested = component->emitting; value.seed = component->seed; }
        } else if(const auto *component = effects.get(entity)) { value.path = component->asset; value.requested = component->playing; }
        return value;
      };
      constexpr DrawKind kinds[]{DrawKind::Particles, DrawKind::Vfx};
      const uint32_t candidate_clock = effect_playback ? effect_playback->clock +
        (effect_playback->clock_ready ? time - effect_playback->wall : 0) : 0;
      size_t demand = 0;
      for(const auto kind : kinds) for(Entity entity = first_effect(kind); entity; entity = next_effect(kind, entity)) {
        const auto value = input(entity, kind);
        if(!value.path || !*value.path) continue;
        if(!value.position) return fail(value.path, "Authored effects require Transform2D on the same entity.");
        const auto found = active->effects.find(value.path);
        if(found == active->effects.end() || !effect_playback) return fail(value.path, "Effect asset was not prepared by this scene/prefab catalogue; reload to prepare the edit.");
        auto &clock = *effect_playback;
        const auto &binding = (kind == DrawKind::Particles ? clock.emitter_bindings : clock.effect_bindings)[entity.index()];
        // A binding missed by the last completed pass belongs to a removed component and counts as empty.
        const bool current = binding.seen == clock.pass;
        const bool same = current && binding.generation == entity.generation() && binding.asset == &found->second && binding.seed == value.seed;
        const bool start = value.requested && (!same || !binding.requested);
        const bool continuing = same && binding.slot != UINT16_MAX && clock.slots[binding.slot].playback.playing_at(candidate_clock) &&
          (kind == DrawKind::Particles || value.requested);
        if((start || continuing) && ++demand > clock.capacity) return fail({}, "Effect playback slots exhausted; undo the edit or reload with a larger EffectLimits budget.");
        if(clock.capacity && !clock.slots[0].playback.can_load(found->second.asset)) return fail(value.path, "Effect asset exceeds the prepared playback slot; reload with sufficient capacity.");
        blit::MapProjectionPoint origin(value.position->x, value.position->y);
        if(active->map) origin = active->map->logical_to_world_precise(origin);
        if(!std::isfinite(origin.x) || !std::isfinite(origin.y) || origin.x < double(INT32_MIN) || origin.x >= double(INT32_MAX) + 1 || origin.y < double(INT32_MIN) || origin.y >= double(INT32_MAX) + 1)
          return fail(value.path, "Effect Transform2D cannot be represented in projected pixel coordinates.");
      }
      if(effects_error) { diagnostic = {}; effects_error = false; }
      if(!effect_playback) return true;
      auto &clock = *effect_playback;
      clock.clock = candidate_clock;
      clock.wall = time; clock.clock_ready = true;
      ++clock.pass;
      const auto origin = [&](const Transform2D &position) {
        blit::MapProjectionPoint point(position.x, position.y);
        if(active->map) point = active->map->logical_to_world_precise(point);
        return blit::Point(int(std::floor(point.x)), int(std::floor(point.y)));
      };
      const auto release = [&](EffectBinding &binding) {
        if(binding.slot == UINT16_MAX) return;
        auto &slot = clock.slots[binding.slot];
        slot.playback.stop(); slot.entity = {}; binding.slot = UINT16_MAX;
      };
      // Retire stopped/expired players before assigning new starts. Idle components
      // keep only a small trigger latch, never a particle pool or active slot.
      for(const auto kind : kinds) for(Entity entity = first_effect(kind); entity; entity = next_effect(kind, entity)) {
        auto &binding = (kind == DrawKind::Particles ? clock.emitter_bindings : clock.effect_bindings)[entity.index()];
        // Missed by the last pass, so its component was removed; that pass's slot sweep freed its player.
        if(binding.seen + 1 != clock.pass) binding = {};
        binding.seen = clock.pass;
        const auto value = input(entity, kind);
        const auto *asset = value.path && *value.path && value.position ? &active->effects.find(value.path)->second : nullptr;
        const bool same = binding.generation == entity.generation() && binding.asset == asset && binding.seed == value.seed;
        binding.start = asset && value.requested && (!same || !binding.requested);
        if(!same || !asset || binding.start || (kind == DrawKind::Vfx && !value.requested)) release(binding);
        if(binding.slot != UINT16_MAX) {
          auto &player = clock.slots[binding.slot].playback;
          if(kind == DrawKind::Particles && !value.requested && binding.requested) player.stop_emitting();
          player.set_origin(origin(*value.position)); player.update(clock.clock);
          if(!player.playing()) release(binding);
        }
        binding.asset = asset; binding.generation = entity.generation();
        binding.seed = value.seed; binding.requested = asset && value.requested;
      }
      // Slots whose component was removed, or whose entity was destroyed, were not visited above.
      for(uint16_t index = 0; index < clock.capacity; ++index) {
        auto &slot = clock.slots[index];
        if(!slot.entity) continue;
        auto &binding = (slot.kind == DrawKind::Particles ? clock.emitter_bindings : clock.effect_bindings)[slot.entity.index()];
        if(binding.seen == clock.pass && binding.slot == index) continue;
        slot.playback.stop();
        slot.entity = {};
        if(binding.slot == index) binding.slot = UINT16_MAX;
      }
      for(const auto kind : kinds) for(Entity entity = first_effect(kind); entity; entity = next_effect(kind, entity)) {
        auto &binding = (kind == DrawKind::Particles ? clock.emitter_bindings : clock.effect_bindings)[entity.index()];
        if(!binding.start) continue;
        uint16_t index = 0;
        // preflight bounded all simultaneous starts
        while(clock.slots[index].entity) ++index;
        auto &slot = clock.slots[index];
        slot.entity = entity; slot.kind = kind; binding.slot = index;
        if(!slot.playback.load(binding.asset->asset)) std::terminate();
        const auto position = origin(*transforms.get(slot.entity));
        slot.playback.start(clock.clock, position, binding.seed);
        binding.start = false;
      }
      return true;
    }

    std::shared_ptr<Art> prepare_art(const SceneDocument &doc, const SceneDocument *catalogue = nullptr) {
      auto art = std::make_shared<Art>(assets, limits_for(owner.world.capacity(), owner.load_hooks_.three_d));
      const std::string_view scene = doc.snapshot() ? doc.snapshot_source() : doc.sources().front().path;
      if(!scene.empty()) art->load_map(std::string(scene).c_str(), nullptr, catalogue ? catalogue : &doc);
      if(catalogue && !catalogue->sources().empty()) art->load_sprites(*catalogue);
      art->load_sprites(doc);
      if(catalogue && !catalogue->sources().empty()) art->load_effects(*catalogue);
      art->load_effects(doc);
      if(!scene.empty()) {
        if(const auto found = preloads.find(assets->path(scene)); found != preloads.end())
          art->load_sprite_preloads(found->second);
      }
      SceneError ui_error;
      if(!art->screen_ui.load(doc, catalogue, *assets, ui_error))
        throw FileError(ui_error.file, ui_error.message, ui_error.line);
      art->screen_ui.reserve(owner.world.capacity());
      return art;
    }

    void retain_pending() noexcept {
      if(pending_cache.empty()) return;
      const auto bytes = pending_cache.front().bytes;
      if(bytes > cache_budget) { pending_cache.clear(); return; }
      while(cache_bytes > cache_budget - bytes && !cache.empty()) {
        cache_bytes -= cache.back().bytes;
        cache.pop_back();
      }
      cache_bytes += bytes;
      cache.splice(cache.begin(), pending_cache);
    }

    bool load_cached(std::string_view scene, SceneError &error) {
      for(auto it = cache.begin(); it != cache.end(); ++it) {
        if(scene != it->catalogue->sources().front().path) continue;
        cache.splice(cache.begin(), cache, it);
        cached_art = cache.front().art;
        cached_resources = cache.front().extra_resources;
        return scenes.load(*cache.front().catalogue, error);
      }
      return scenes.load(scene, error);
    }

    bool start_travel(std::string_view scene, const Travel &request) {
      SceneError error;
      const auto fail = [&](std::string_view message) {
        detail::scene_error(error, scene, 0, message);
        return log_scene_error(error);
      };
      if(pending_travel) return fail("Cannot change the scene during another scene load.");
      // The view can point into a Door or Name in the world being replaced.
      constexpr std::string_view suffix = ".scene";
      char path[scene_path_size];
      if(scene.size() <= suffix.size() || scene.substr(scene.size() - suffix.size()) != suffix ||
         !set_text(path, sizeof(path), scene))
        return fail("Expected a project-relative .scene path.");
      diagnostic = {};
      pending_travel = &request;
      if(load_cached({path, scene.size()}, error)) return true;
      return log_scene_error(*diagnostic.message ? diagnostic : error);
    }

    static bool read(void *context, std::string_view path, std::string_view &text) {
      auto &p = *static_cast<Player *>(context);
      try {
        if(p.sources.empty() && p.active && !p.pending_travel && !p.preloading && !p.opening)
          // Publish the fresh explicit-reload generation only on success.
          p.begin_generation();
        p.sources.push_back(p.assets->text(path, 1024 * 1024));
        text = *p.sources.back();
        return true;
      } catch(const std::exception &e) {
        detail::scene_error(p.diagnostic, path, 0, e.what());
        if(!p.pending_travel && !p.preloading && !p.opening) log_scene_error(p.diagnostic);
        return false;
      }
    }

    static bool prepare_values(void *context, const SceneDocument &doc, const SceneDocument *catalogue,
                               SceneError &error) {
      auto &p = *static_cast<Player *>(context);
      if(p.pending_travel && !p.pending_travel->prepare(doc, error)) return false;
      if(!p.owner.load_hooks_.prepare) {
        for(const auto &object : doc.objects()) {
          for(auto c = object.first_component; c != scene_end; c = doc.component(c).next) {
            const auto *type = doc.type(doc.component(c).type);
            if(type && (std::strcmp(type->name, "Transform3D") == 0 || std::strcmp(type->name, "MeshRenderer3D") == 0 ||
                        std::strcmp(type->name, "Camera3D") == 0 || std::strcmp(type->name, "Light3D") == 0 ||
                        std::strcmp(type->name, "Motion3D") == 0)) {
              detail::scene_error(error, doc.sources()[object.source].path, object.line,
                                  "3D scene requires GameScene3D attachment before open/preload");
              p.diagnostic = error;
              return false;
            }
          }
        }
      }
      try {
        p.staged = p.cached_art ? p.cached_art : p.prepare_art(doc, catalogue);
        p.validate_effect_demand(doc);
        std::shared_ptr<const void> retained;
        size_t resource_bytes = 0;
        const auto &hooks = p.owner.load_hooks_;
        if(p.preloading) {
          if(hooks.preload && !hooks.preload(hooks.context, doc, p.assets, error, retained, resource_bytes)) {
            p.diagnostic = error;
            return false;
          }
        } else {
          // Reserve all fallible draw storage before the World transaction.
          p.draw_items.reserve(size_t(p.owner.world.capacity()) * 3 + p.staged->layers.size());
          p.staged_effect_playback = p.prepare_effect_playback(*p.staged);
          p.hook_prepared = true;
          const bool prepared = catalogue && hooks.prepare_restore ?
            hooks.prepare_restore(hooks.context, doc, *catalogue, p.assets, error) :
            !hooks.prepare || hooks.prepare(hooks.context, doc, p.assets, error, p.cached_resources);
          if(!prepared) {
            p.diagnostic = error;
            return false;
          }
          if(hooks.retain) hooks.retain(hooks.context, retained, resource_bytes);
        }
        if(!p.cached_art && p.cache_budget && !doc.snapshot()) {
          auto cached_catalogue = doc.compact_copy();
          const auto bytes = cached_catalogue->memory_size() + p.staged->memory_size() +
                             resource_bytes + sizeof(CachedScene) + 64;
          p.pending_cache.push_back({std::move(cached_catalogue), p.staged, std::move(retained), bytes});
        }
        return true;
      } catch(const ProjectAssetError &e) {
        detail::scene_error(error, e.path, 0, e.what());
      } catch(const FileError &e) {
        detail::scene_error(error, e.path, e.line, e.what());
      } catch(const std::exception &e) {
        detail::scene_error(error, doc.sources().front().path, 0, e.what());
      }
      p.diagnostic = error;
      return false;
    }

    static bool prepare(void *context, const SceneDocument &doc, SceneError &error) {
      return prepare_values(context, doc, nullptr, error);
    }

    static bool prepare_restore(void *context, const SceneDocument &snapshot, const SceneDocument &catalogue,
                                SceneError &error) {
      return prepare_values(context, snapshot, &catalogue, error);
    }

    static void finish(void *context, bool success) noexcept {
      auto &p = *static_cast<Player *>(context);
      const auto *travel = p.pending_travel;
      p.pending_travel = nullptr;
      p.sources.clear();
      if(success) {
        p.active.swap(p.staged);
        p.effect_playback.swap(p.staged_effect_playback);
        p.retain_pending();
      } else p.pending_cache.clear();
      p.staged.reset();
      p.staged_effect_playback.reset();
      p.cached_art.reset();
      p.cached_resources.reset();
      p.finish_generation(success);
      if(p.hook_prepared && p.owner.load_hooks_.finish)
        p.owner.load_hooks_.finish(p.owner.load_hooks_.context, success, success ? &p.scenes : nullptr);
      p.hook_prepared = false;
      if(success && travel) travel->apply(p.scenes.world());
      if(success && p.opening) {
        blit::set_render_rate(p.opening_settings.render_fps);
        p.owner.set_motion_interpolation(p.opening_settings.motion_interpolation);
        if(p.owner.load_hooks_.opened) p.owner.load_hooks_.opened(p.owner.load_hooks_.context, p.opening_settings);
      }
      if(success && p.on_loaded) p.on_loaded();
      if(success) p.owner.reset_render_interpolation();
      if(success) p.owner.update_effects(blit::now());
    }
  };

  GameScene::GameScene(uint16_t capacity) : world(capacity) {}
  GameScene::~GameScene() {
    if(update_observer_) blit::remove_update_observer(update_observer_);
  }

  bool GameScene::set_motion_interpolation(bool enabled) noexcept {
    if(enabled == motion_interpolation()) return true;
    if(!enabled) {
      blit::remove_update_observer(update_observer_);
      update_observer_ = {};
      return true;
    }
    if(!interpolation_) {
      try { interpolation_ = std::make_unique<detail::MotionInterpolation>(world); }
      catch(const std::bad_alloc &) { return false; }
    } else interpolation_->reset();
    update_observer_ = blit::add_update_observer({this, nullptr, after_update});
    return bool(update_observer_);
  }

  void GameScene::after_update(void *context, uint32_t, uint32_t) noexcept {
    static_cast<GameScene *>(context)->interpolation_->commit();
  }

  void GameScene::reset_render_interpolation() noexcept {
    if(interpolation_) interpolation_->reset();
  }

  bool GameScene::sample_render_transform(Entity entity, uint32_t time, Transform2D &output) const noexcept {
    if(update_observer_) return interpolation_->sample(entity, blit::fixed_update_alpha(time), output);
    if(const auto *value = world.get<Transform2D>(entity)) { output = *value; return true; }
    return false;
  }

  bool GameScene::sample_render_transform(Entity entity, uint32_t time, Transform3D &output) const noexcept {
    if(update_observer_) return interpolation_->sample(entity, blit::fixed_update_alpha(time), output);
    if(const auto *value = world.get<Transform3D>(entity)) { output = *value; return true; }
    return false;
  }

  bool GameScene::open(void (*on_loaded)(), std::string_view startup_scene) {
    if(!player_) {
      player_ = std::make_unique<Player>(*this);
#ifdef BLIT_DEV_BRIDGE
      bridge_attach(world, &player_->scenes);
#endif
    }
    auto &p = *player_;
    const bool old_interpolation = motion_interpolation();
    auto old_root = std::move(p.root);
    auto old_assets = p.assets;
    auto old_manifest = p.manifest_data;
    auto old_preloads = std::move(p.preloads);
    auto old_cache = std::move(p.cache);
    const auto old_bytes = p.cache_bytes;
    p.cache_budget = scene_cache_budget_;
    p.opening = true;
    const auto old_callback = p.on_loaded;
    p.on_loaded = on_loaded;
    p.diagnostic = {};
    try {
      // Both would otherwise fail silently later: scenes binding a name to the wrong component,
      // or a pool with capacity 0 where every add fails. Messages fit SceneError::message.
      if(const char *duplicate = duplicate_component_name())
        throw FileError(manifest, std::string("Two components are named ") + duplicate + "; delete the game's own copy.");
      if(!world.valid())
        throw FileError(manifest, "A component pool failed to attach: attach each once in init(), within world.capacity().");
      p.root = project_root();
      p.reset_resources();
      p.opening_settings = read_render_settings(*p.manifest_data);
      if(load_hooks_.opening) load_hooks_.opening(load_hooks_.context, p.opening_settings);
      // Reserve fallible history/observer state before committing the new World.
      if(p.opening_settings.motion_interpolation && !set_motion_interpolation(true))
        throw FileError(manifest, "Could not prepare motion interpolation history or update observer.");
      const std::string_view scene = startup_scene.empty() ? path_field(*p.manifest_data, "scene", manifest) : startup_scene;
      SceneError error;
      const bool success = p.scenes.load(scene, error);
      p.opening = false;
      if(success) return true;
      if(!*p.diagnostic.message) p.diagnostic = error;
    } catch(const FileError &e) {
      detail::scene_error(p.diagnostic, e.path, e.line, e.what());
    } catch(const std::exception &e) {
      detail::scene_error(p.diagnostic, manifest, 0, e.what());
    }
    p.opening = false;
    if(!old_interpolation && motion_interpolation()) set_motion_interpolation(false);
    if(p.active) {
      p.root = std::move(old_root);
      p.on_loaded = old_callback;
      p.assets = std::move(old_assets);
      p.manifest_data = std::move(old_manifest);
      p.preloads = std::move(old_preloads);
      p.cache = std::move(old_cache);
      p.cache_bytes = old_bytes;
    }
    log_scene_error(p.diagnostic);
    return false;
  }

  std::string GameScene::project_asset_path(std::string_view project_relative) const {
    if(!player_ || !player_->active) return {};
    try {
      return player_->active->assets->path(project_relative).u8string();
    } catch(const std::exception &e) {
      blit::log(blit::LogLevel::Error, "%.*s: %s", int(project_relative.size()), project_relative.data(), e.what());
      return {};
    }
  }

  std::shared_ptr<ProjectAssets> GameScene::project_assets() const {
    return player_ && player_->active ? player_->active->assets : nullptr;
  }
  SceneRuntime *GameScene::scene_runtime() const noexcept { return player_ ? &player_->scenes : nullptr; }
  const SceneError *GameScene::last_error() const noexcept { return player_ ? &player_->diagnostic : nullptr; }


  void GameScene::set_scene_cache_budget(size_t bytes) {
    scene_cache_budget_ = bytes;
    if(!player_) return;
    player_->cache.clear();
    player_->cache_bytes = 0;
    player_->cache_budget = bytes;
  }

  size_t GameScene::cached_scene_bytes() const { return player_ ? player_->cache_bytes : 0; }

  bool GameScene::preload_scene(std::string_view scene) {
    if(!player_ || !player_->active || player_->pending_travel || player_->preloading || !scene_cache_budget_) return false;
    auto &p = *player_;
    for(auto it = p.cache.begin(); it != p.cache.end(); ++it) {
      if(scene != it->catalogue->sources().front().path) continue;
      p.cache.splice(p.cache.begin(), p.cache, it);
      return true;
    }
    // Report this preload's own failure, then keep the active scene's diagnostic for last_error().
    const SceneError previous = p.diagnostic;
    p.diagnostic = {};
    p.preloading = true;
    bool success = false;
    SceneError error;
    try {
      SceneDocument catalogue(limits_for(world.capacity(), load_hooks_.three_d));
      if(read_scene_file(catalogue, scene, {&p, Player::read, nullptr, nullptr}, error) &&
         !catalogue.snapshot() && Player::prepare(&p, catalogue, error)) {
        success = !p.pending_cache.empty() && p.pending_cache.front().bytes <= p.cache_budget;
        if(success) p.retain_pending();
        else detail::scene_error(error, scene, 0, "scene resources exceed the configured cache budget");
      }
    } catch(const std::exception &e) {
      detail::scene_error(error, scene, 0, e.what());
    }
    p.sources.clear();
    p.staged.reset();
    p.pending_cache.clear();
    p.preloading = false;
    if(!success && !*error.message) detail::scene_error(error, scene, 0, "expected an authored scene for preloading");
    if(!success) log_scene_error(*p.diagnostic.message ? p.diagnostic : error);
    p.diagnostic = previous;
    return success;
  }

  bool GameScene::travel(std::string_view scene, std::string_view actor, std::string_view arrival) {
    SceneError error;
    const auto fail = [&](std::string_view message) {
      detail::scene_error(error, scene, 0, message);
      return log_scene_error(error);
    };
    if(!player_ || !player_->active) return fail("Call GameScene::open() successfully before travelling.");
    Player::Travel request;
    if(!Player::Travel::name(request.actor, actor)) return fail("Expected a nonempty actor Name that fits a string field.");
    if(!Player::Travel::name(request.arrival, arrival)) return fail("Expected a nonempty arrival Name that fits a string field.");
    return player_->start_travel(scene, request);
  }

  bool GameScene::change_scene(std::string_view scene) {
    if(player_ && player_->active) return player_->start_travel(scene, {});
    SceneError error;
    detail::scene_error(error, scene, 0, "Call GameScene::open() successfully before changing the scene.");
    return log_scene_error(error);
  }

  namespace {
  const Art::Neighbor *crossing_at(const Art &art, blit::Point world_point, const BoxCollider2D *shape,
                                  blit::Point &point) {
    if(!art.map) return nullptr;
    const auto size = art.map->pixel_size();
    const int edge = world_point.y >= 0 && world_point.y < size.h
        ? world_point.x < 0 ? 0 : world_point.x >= size.w ? 1 : -1
        : world_point.x >= 0 && world_point.x < size.w ? world_point.y < 0 ? 2 : 3 : -1;
    if(edge < 0) return nullptr;
    const auto &neighbor = art.neighbors[edge];
    if(!neighbor.art) return nullptr;
    const auto &dest = *neighbor.art->map;
    const auto bounds = dest.pixel_size();
    const auto x = int64_t(world_point.x) - neighbor.origin.x;
    const auto y = int64_t(world_point.y) - neighbor.origin.y;
    if(x < 0 || x >= bounds.w || y < 0 || y >= bounds.h) return nullptr;
    point = blit::Point(int(x), int(y));
    if(shape && shape->width > 0 && shape->height > 0) {
      const double left = x + shape->offset_x, top = y + shape->offset_y;
      const double right = left + shape->width, bottom = top + shape->height;
      if(!std::isfinite(left) || !std::isfinite(top) || !std::isfinite(right) || !std::isfinite(bottom) ||
         left < 0 || top < 0 || right > bounds.w || bottom > bounds.h) return nullptr;
      const auto tile = dest.cell_size();
      for(int row = int(std::floor(top / tile.h)); row < int(std::ceil(bottom / tile.h)); ++row)
        for(int col = int(std::floor(left / tile.w)); col < int(std::ceil(right / tile.w)); ++col)
          if(neighbor.art->tile_is_solid({col, row})) return nullptr;
    } else {
      const auto tile = dest.cell_size();
      const blit::Point cell(int(std::floor(double(point.x) / tile.w)), int(std::floor(double(point.y) / tile.h)));
      if(neighbor.art->tile_is_solid(cell)) return nullptr;
    }
    return &neighbor;
  }

  // Whether a walk cell of `tiles` x `tiles` map tiles is free of a blocking tile property.
  struct WalkCells {
    const GameScene &game;
    uint32_t bit;
    int tiles;
    bool operator()(blit::Point cell) const {
      for(int y = 0; y < tiles; ++y)
        for(int x = 0; x < tiles; ++x)
          if(game.tile_has_property(blit::Point(cell.x * tiles + x, cell.y * tiles + y), bit)) return false;
      return true;
    }
  };
  }

  bool GameScene::can_cross_map(std::string_view actor, blit::Point world_point) {
    blit::Point destination;
    return player_ && player_->active && !player_->pending_travel && position(actor) &&
           crossing_at(*player_->active, world_point, collider(actor), destination);
  }

  bool GameScene::cross_map(std::string_view actor, blit::Point world_point) {
    if(!player_ || !player_->active || player_->pending_travel) return false;
    auto &p = *player_;
    Player::Travel request;
    if(!Player::Travel::name(request.actor, actor) || !position(request.actor)) return false;
    blit::Point point;
    const auto *neighbor = crossing_at(*p.active, world_point, collider(request.actor), point);
    if(!neighbor) return false;
    request.position = point;
    char scene[scene_path_size];
    if(!set_text(scene, sizeof(scene), neighbor->scene)) return false;
    SceneError error;
    p.diagnostic = {};
    p.pending_travel = &request;
    if(p.load_cached(scene, error)) {
      if(seam_hooks_.crossed) seam_hooks_.crossed(seam_hooks_.context);
      return true;
    }
    return log_scene_error(*p.diagnostic.message ? p.diagnostic : error);
  }

  blit::Size GameScene::map_size() const {
    if(!player_ || !player_->active || !player_->active->map) return {};
    return player_->active->map->pixel_size();
  }

  int GameScene::tile_size() const {
    if(!player_ || !player_->active || !player_->active->map) return 0;
    return player_->active->map->tile_size();
  }

  const blit::Map *GameScene::tilemap() const noexcept {
    return player_ && player_->active ? player_->active->map : nullptr;
  }

  blit::Size GameScene::map_cell_size() const { return tilemap() ? tilemap()->cell_size() : blit::Size{}; }

  blit::Size GameScene::map_cells() const {
    const auto *map = tilemap();
    return map ? blit::Size(map->bounds.w, map->bounds.h) : blit::Size{};
  }

  blit::Point GameScene::cell_at(const Transform2D &position) const {
    const auto cell = map_cell_size();
    if(cell.w <= 0 || cell.h <= 0) return {};
    return blit::Point(int(std::floor(position.x / cell.w)), int(std::floor(position.y / cell.h)));
  }

  blit::Point GameScene::cell_center(blit::Point cell) const {
    return grid_cell_center(cell, map_cell_size());
  }

  blit::Size GameScene::walk_cell_size(int cell_size) const {
    const auto cell = map_cell_size();
    if(cell.w <= 0 || cell.h <= 0) return {};
    if(!cell_size) return cell;
    if(cell_size < cell.w || cell_size % cell.w) return {};
    const int cells = cell_size / cell.w;
    return blit::Size(cells * cell.w, cells * cell.h);
  }

  blit::Rect GameScene::walk_cells(int cell_size) const {
    const auto size = walk_cell_size(cell_size);
    if(size.w <= 0) return {};
    const int cells = size.w / map_cell_size().w;
    const auto count = map_cells();
    return blit::Rect(0, 0, count.w / cells, count.h / cells);
  }

  const std::vector<blit::Point> &GameScene::find_route(GridNavigation &navigation, blit::Point from, blit::Point goal,
                                                        std::string_view blocked_property) const {
    return navigation.find(from, goal, WalkCells{*this, tile_property_bit(blocked_property), 1});
  }

  GridStepResult GameScene::grid_step(GridStepState &state, std::string_view actor, blit::Direction requested,
                                      int step_ms, int cell_size, std::string_view blocked_property) {
    const auto entity = world.find(actor);
    auto *position = world.get<Transform2D>(entity);
    const auto *shape = world.get<BoxCollider2D>(entity);
    const auto size = walk_cell_size(cell_size);
    if(!position || !shape || size.w <= 0) return {};
    const WalkCells walkable{*this, tile_property_bit(blocked_property), size.w / map_cell_size().w};
    return sdk::grid_step(state, *position, *shape, requested, size, step_ms, walk_cells(cell_size), walkable,
                          int(blit::update_interval_ms));
  }

  bool GameScene::update_effects(uint32_t time) { return !player_ || player_->update_effects(time); }

  GameSceneUpdate GameScene::update(uint32_t time) {
    GameSceneUpdate result;
    const auto ui = update_ui();
    result.activated = ui.activated;
    result.consumed = ui.consumed;
    result.paused = ui.blocks_world;
    if(result.paused) {
      reset_effects_clock(time);
      if(load_hooks_.pause) load_hooks_.pause(load_hooks_.context, blit::now());
      return result;
    }
    const bool already_failed = player_ && player_->effects_error;
    if(!update_effects(time)) {
      if(!already_failed) log_scene_error(player_->diagnostic);
      // Hold the effect clock so effects resume from where they were once the edit is fixed.
      reset_effects_clock(time);
      result.effects_error = true;
      return result;
    }
    if(load_hooks_.update) load_hooks_.update(load_hooks_.context, time);
    return result;
  }

  void GameScene::reset_effects_clock(uint32_t time) {
    if(player_ && player_->effect_playback) {
      player_->effect_playback->wall = time;
      player_->effect_playback->clock_ready = true;
    }
  }

  size_t GameScene::effect_playback_bytes() const noexcept {
    return player_ && player_->effect_playback ? player_->effect_playback->bytes : 0;
  }

  uint16_t GameScene::active_effect_playbacks() const noexcept {
    if(!player_ || !player_->effect_playback) return 0;
    uint16_t count = 0;
    const auto &playback = *player_->effect_playback;
    for(uint16_t i = 0; i < playback.capacity; ++i) if(playback.slots[i].entity) ++count;
    return count;
  }

  uint32_t GameScene::tile_property_bit(std::string_view name) const {
    if(!player_ || !player_->active || !player_->active->native_map) return 0;
    return player_->active->native_map->tile_property_bit(name);
  }

  bool GameScene::tile_has_property(blit::Point cell, uint32_t bit) const {
    if(!player_ || !player_->active || !player_->active->map) return false;
    return player_->active->tile_has_property(cell, bit);
  }

  bool GameScene::tile_has_property(blit::Point cell, std::string_view name) const {
    return tile_has_property(cell, tile_property_bit(name));
  }

  TileMoveResult GameScene::move_against_tiles(Transform2D &position, const BoxCollider2D &shape,
                                                blit::Vec2 delta, std::string_view property, bool block_edges) const {
    if(!player_ || !player_->active || !player_->active->map) return {};
    const auto &art = *player_->active;
    const auto &map = *art.map;
    const auto size = map.cell_size();
    Transform2D local = position;
    const auto bounds = art.native_map->collision_bounds;
    const float origin_x = float(double(bounds.x) * size.w), origin_y = float(double(bounds.y) * size.h);
    local.x -= origin_x;
    local.y -= origin_y;
    const uint32_t bit = art.native_map->tile_property_bit(property);
    const auto result = sdk::move_against_tiles(local, shape, delta, bounds.w, bounds.h, size,
      [&](blit::Point cell) { return art.tile_has_property({cell.x + bounds.x, cell.y + bounds.y}, bit); }, block_edges && !map.infinite);
    position.x = local.x + origin_x;
    position.y = local.y + origin_y;
    return result;
  }

  SceneSweepHit GameScene::sweep(Entity mover, blit::Vec2 delta, bool solid_tiles) {
    const auto *position = world.alive(mover) ? world.get<Transform2D>(mover) : nullptr;
    const auto *shape = position ? world.get<BoxCollider2D>(mover) : nullptr;
    if(!shape) return {};
    return sweep(bounds(*position, *shape), delta, shape->mask, mover, solid_tiles);
  }

  SceneSweepHit GameScene::sweep(Box moving, blit::Vec2 delta, CollisionMask mask, Entity ignore, bool solid_tiles) {
    SceneSweepHit best;
    if(!(moving.left < moving.right && moving.top < moving.bottom) ||
       !std::isfinite(delta.x) || !std::isfinite(delta.y)) return best;

    if(const auto actor = sweep_entities(world, moving, delta, mask, ignore); actor.entity)
      best = {SceneHitKind::Entity, actor.entity, {}, actor.contact};
    if(!solid_tiles || !player_ || !player_->active || !player_->active->map) return best;

    const auto &art = *player_->active;
    if(!art.has_solidity) return best;

    const auto &map = *art.map;
    const auto size = map.cell_size();
    const auto bounds = art.native_map->collision_bounds;
    const TileSweepAxis xs{moving.left, moving.right, delta.x, size.w, bounds.w, bounds.x};
    const TileSweepAxis ys{moving.top, moving.bottom, delta.y, size.h, bounds.h, bounds.y};
    // Only visit columns reachable while the moving box is in this row and
    // no later than the best contact. Include exact endpoint and tie times.
    for(int row = ys.first_at(0); row < ys.count; ++row) {
      const double from = std::max(0.0, ys.entry(row));
      if(from > best.contact.fraction) break;
      const double until = ys.exit(row);
      const int y = ys.cell(row);
      for(int column = xs.first_at(from); column < xs.count; ++column) {
        if(xs.entry(column) > std::min(until, best.contact.fraction)) break;
        const int x = xs.cell(column);
        if(!art.tile_is_solid({x + bounds.x, y + bounds.y})) continue;

        BoxSweepHit contact;
        const Box tile{xs.edge(x), ys.edge(y), xs.edge(x + 1), ys.edge(y + 1)};
        if(sweep_box(moving, delta, tile, contact) && contact.fraction <= best.contact.fraction &&
           (best.kind != SceneHitKind::Tile || contact.fraction < best.contact.fraction)) {
          best = {SceneHitKind::Tile, {}, {x + bounds.x, y + bounds.y}, contact};
          if(contact.fraction == 0) return best;
        }
      }
    }
    return best;
  }

  bool GameScene::camera_origin(std::string_view name, blit::Point &origin) const {
    return camera_origin(name, {blit::screen.bounds.w, blit::screen.bounds.h}, origin);
  }

  bool GameScene::camera_origin(std::string_view name, blit::Size view, blit::Point &origin) const {
    return camera_origin_at(name, view, blit::now(), origin);
  }

  bool GameScene::camera_origin_at(std::string_view name, blit::Size view, uint32_t time, blit::Point &origin) const {
    if(view.w <= 0 || view.h <= 0) return false;
    if(!player_ || !player_->active) return false;
    const auto entity = world.find(name);
    const auto *camera = world.get<Camera2D>(entity);
    if(!camera) return false;
    Transform2D center;
    if(!sample_render_transform(camera->follow, time, center) && !sample_render_transform(entity, time, center)) return false;
    if(!std::isfinite(center.x) || !std::isfinite(center.y)) return false;
    blit::MapProjectionPoint projected(center.x, center.y);
    if(player_->active->map) projected = player_->active->map->logical_to_world_precise(projected);

    const auto map = camera->clamp_to_map && player_->active->map ? player_->active->map->pixel_bounds() : blit::Rect{};
    int64_t low_x = map.x, low_y = map.y, high_x = int64_t(map.x) + map.w, high_y = int64_t(map.y) + map.h;
    if(map.w > 0 && map.h > 0) {
      for(const auto &neighbor : player_->active->neighbors) {
        if(!neighbor.art) continue;
        const auto size = neighbor.art->map->pixel_size();
        low_x = std::min(low_x, int64_t(neighbor.origin.x));
        low_y = std::min(low_y, int64_t(neighbor.origin.y));
        high_x = std::max(high_x, int64_t(neighbor.origin.x) + size.w);
        high_y = std::max(high_y, int64_t(neighbor.origin.y) + size.h);
      }
    }
    const auto axis = [](double center, int view, int64_t low, int64_t high) {
      const double offset = std::floor(center - view * .5);
      if(high <= low) return offset;
      // A map narrower than the view cannot fill it; centre the map instead of pinning it to one edge.
      if(high - low < view) return std::floor(double(low) - (double(view) - double(high - low)) * .5);
      return std::clamp(offset, double(low), double(high - view));
    };
    const double x = axis(projected.x, view.w, low_x, high_x);
    const double y = axis(projected.y, view.h, low_y, high_y);
    if(x < std::numeric_limits<int>::min() || x > std::numeric_limits<int>::max() - view.w ||
       y < std::numeric_limits<int>::min() || y > std::numeric_limits<int>::max() - view.h) return false;
    origin = {int(x), int(y)};
    return true;
  }

  bool GameScene::draw_from_camera(uint32_t time, std::string_view name) {
    blit::Point origin;
    return camera_origin_at(name, {blit::screen.bounds.w, blit::screen.bounds.h}, time, origin) && draw(time, origin);
  }

  bool GameScene::draw_from_camera_scaled(uint32_t time, std::string_view name, blit::Surface &work) {
    blit::Point origin;
    if(!camera_origin_at(name, {work.bounds.w, work.bounds.h}, time, origin) || !draw_to(work, time, origin)) return false;
    blit::screen.stretch_blit(&work, blit::Rect(0, 0, work.bounds.w, work.bounds.h),
                              blit::Rect(0, 0, blit::screen.bounds.w, blit::screen.bounds.h));
    return true;
  }

  bool GameScene::draw(uint32_t time, blit::Point world_origin) {
    return draw_to(blit::screen, time, world_origin);
  }

  ScreenUiResult GameScene::update_ui(const ScreenUiInput &input) {
    if(!player_ || !player_->active) return {};
    return player_->active->screen_ui.update(world, blit::screen.bounds, input);
  }

  ScreenUiResult GameScene::update_ui() {
    ScreenUiInput input;
    const auto dpad = blit::pressed_dpad();
    input.dx = dpad.x;
    input.dy = dpad.y;
    input.accept = blit::button_just_pressed(blit::Button::A);
    input.menu = blit::button_just_pressed(blit::Button::MENU);
    const auto &pointer = blit::pointer;
    input.pointer_active = pointer.active;
    input.pointer_down = pointer.down;
    input.pointer_pressed = pointer.pressed;
    input.pointer_x = int(std::floor(pointer.position.x));
    input.pointer_y = int(std::floor(pointer.position.y));
    return update_ui(input);
  }

  void GameScene::draw_ui(blit::Surface &target) {
    if(player_ && player_->active) player_->active->screen_ui.draw(world, target);
  }

  bool GameScene::draw_to(blit::Surface &screen, uint32_t time, blit::Point world_origin) {
    if(!player_ || !player_->active) {
      screen.pen = blit::Pen(27, 28, 35);
      screen.clear();
      screen.pen = blit::Pen(255, 229, 170);
      int y = 8;
      show_error(screen, "Cannot play this scene", y);
      if(player_) {
        const auto &error = player_->diagnostic;
        if(error.line) {
          char location[scene_path_size + 12];
          std::snprintf(location, sizeof(location), "%s:%u", error.file, error.line);
          show_error(screen, location, y);
        } else show_error(screen, error.file, y);
        show_error(screen, error.message, y);
      } else show_error(screen, "Call GameScene::open() in init().", y);
      return false;
    }
    auto &p = *player_;
    const auto &art = *p.active;
    auto &items = p.draw_items;
    const auto enqueue = [&](int32_t layer, Entity sprite, Player::DrawKind kind = Player::DrawKind::Sprite) {
      items.push_back({layer, static_cast<uint32_t>(items.size()), sprite, kind});
    };
    // This insertion order breaks ties: tile document order, authored entities,
    // then the existing World query order for sprites added at runtime.
    for(const auto *layer : art.layers) enqueue(layer->layer, {}, Player::DrawKind::Map);
    const auto enqueue_entity = [&](Entity e) {
      if(!p.transforms.get(e)) return;
      if(const auto *sprite = p.sprites.get(e); sprite && sprite->visible) enqueue(sprite->layer, e);
      if(const auto *emitter = p.emitters.get(e))
        if(p.effect_slot(e, Player::DrawKind::Particles)) enqueue(emitter->layer, e, Player::DrawKind::Particles);
      if(const auto *effect = p.effects.get(e))
        if(p.effect_slot(e, Player::DrawKind::Vfx)) enqueue(effect->layer, e, Player::DrawKind::Vfx);
    };
    uint16_t placed = 0;
    p.scenes.each_placement([&](Entity e) {
      ++placed;
      p.placed_generation[e.index()] = e.generation();
      enqueue_entity(e);
    });
    if(placed < world.size())
      for(Entity entity = world.first_with<Transform2D>(); entity; entity = world.next_with<Transform2D>(entity))
        if(p.placed_generation[entity.index()] != entity.generation()) enqueue_entity(entity);
    if(!std::is_sorted(items.begin(), items.end())) std::sort(items.begin(), items.end());

    const auto clip = screen.clip;
    const blit::MapProjectionRect viewport(world_origin.x, world_origin.y, screen.bounds.w, screen.bounds.h);
    for(const auto &neighbor : art.neighbors) {
      if(!neighbor.art) continue;
      const auto size = neighbor.art->map->pixel_size();
      if(viewport.x >= double(neighbor.origin.x) + size.w || viewport.y >= double(neighbor.origin.y) + size.h ||
         viewport.x + viewport.w <= neighbor.origin.x || viewport.y + viewport.h <= neighbor.origin.y) continue;
      const blit::MapProjectionRect local(viewport.x - neighbor.origin.x, viewport.y - neighbor.origin.y, viewport.w, viewport.h);
      neighbor.art->compositor.draw(screen, local, {}, time);
    }
    for(const auto &item : items) {
      if(item.kind == Player::DrawKind::Map) {
        art.compositor.draw_layer(item.sequence, screen, viewport, {}, time);
      } else if(item.kind != Player::DrawKind::Sprite) {
        if(const auto *slot = p.effect_slot(item.sprite, item.kind)) slot->playback.draw(screen, world_origin);
      } else {
        const auto &sprite = *p.sprites.get(item.sprite);
        const auto found = art.sprites.find(sprite.asset);
        if(found != art.sprites.end()) {
          Transform2D position;
          if(sample_render_transform(item.sprite, time, position)) {
            auto sprite_origin = world_origin;
            if(art.map) {
              const auto &clips = found->second->clips;
              const auto projected = map_sprite_origin(*art.map, {position.x, position.y}, {int(clips.frame_width), int(clips.frame_height)});
              const double local_x = projected.x - world_origin.x, local_y = projected.y - world_origin.y;
              if(!(local_x + sprite.offset_x > double(clip.x) - clips.frame_width && local_x + sprite.offset_x < double(clip.x) + clip.w &&
                   local_y + sprite.offset_y > double(clip.y) - clips.frame_height && local_y + sprite.offset_y < double(clip.y) + clip.h)) continue;
              position.x = float(local_x); position.y = float(local_y); sprite_origin = {};
            }
            draw_sprite(screen, found->second->image->surface, found->second->clips, position, sprite, sprite_origin, time, sprite.flip_x);
          }
        }
      }
    }
    items.clear();
    return true;
  }
}
