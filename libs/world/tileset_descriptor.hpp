#pragma once

#include "timed_frames.hpp"
#include "terrain_tiles.hpp"
#include <bitset>
#include <charconv>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>
#include "../../32blit/types/tile_geometry.hpp"

namespace sdk {
  struct TileFrame { uint8_t cell; uint16_t duration_ms; };
  struct TileAnimation {
    static constexpr unsigned max_frames = 1024, max_duration_ms = 60000;
    std::string name;
    uint8_t cell;
    std::vector<TileFrame> frames;
  };

  struct TilesetDescriptor {
    static constexpr unsigned tile_id_count = blit::atlas_tile_id_count;
    using Assignments = std::bitset<tile_id_count>;
    using Properties = std::map<std::string, Assignments, std::less<>>;

    std::string image, transparent;
    Properties properties; // One-based atlas IDs. Bit 0 is reserved for empty cells.
    std::vector<TileAnimation> animations;
    std::vector<TerrainSet> terrains;
    int tile_size = blit::default_tile_size;
  };

  /// Returns an error or nullptr. An invalid descriptor does not replace the output.
  inline const char *read_tileset_descriptor(const nlohmann::json &json, TilesetDescriptor &output) {
    if(!json.is_object()) return "Expected a tileset descriptor object.";
    const auto image = json.find("image");
    if(image == json.end() || !image->is_string() || image->get_ref<const std::string &>().empty())
      return "Tileset image must be a nonempty path.";

    TilesetDescriptor descriptor;
    descriptor.image = image->get_ref<const std::string &>();
    if(const auto size = json.find("tile_size"); size != json.end()) {
      if(!size->is_number_integer() || *size < 1 || *size > blit::max_tile_size)
        return "Tileset tile_size must be a positive integer no greater than 65535.";
      descriptor.tile_size = size->get<int>();
    }
    if(const auto transparent = json.find("transparent"); transparent != json.end()) {
      if(!transparent->is_string()) return "Tileset transparency must be a string.";
      descriptor.transparent = transparent->get_ref<const std::string &>();
    }

    const auto definitions = json.find("properties");
    const bool legacy = definitions == json.end();
    const auto valid_name = [](const std::string &name) {
      return !name.empty() && name.find('\0') == name.npos;
    };
    if(!legacy) {
      if(!definitions->is_array()) return "Tileset properties must be an array of names.";
      for(const auto &definition : *definitions) {
        if(!definition.is_string() || !valid_name(definition.get_ref<const std::string &>()))
          return "Tileset properties must have nonempty names.";
        if(!descriptor.properties.try_emplace(definition.get_ref<const std::string &>()).second)
          return "Tileset property names must be unique.";
      }
    }

    if(const auto tiles = json.find("tiles"); tiles != json.end()) {
      if(!tiles->is_object()) return "Tiles must be an object keyed by tile ID.";
      for(auto tile = tiles->begin(); tile != tiles->end(); ++tile) {
        const auto &key = tile.key();
        unsigned id = 0;
        const auto end = key.data() + key.size();
        const auto parsed = std::from_chars(key.data(), end, id);
        if(parsed.ec != std::errc{} || parsed.ptr != end || key.front() == '0' || id >= TilesetDescriptor::tile_id_count)
          return "Tileset tile IDs must be integers from 1 to 255.";
        if(!tile->is_object()) return "Each tile's properties must be an object.";
        for(auto flag = tile->begin(); flag != tile->end(); ++flag) {
          if(!valid_name(flag.key()) || !flag->is_boolean())
            return "Tile properties must have nonempty names and boolean values.";
          // Old assets have no definitions. Even a false key can supply an unchecked definition.
          const auto property = legacy ? descriptor.properties.try_emplace(flag.key()).first
                                       : descriptor.properties.find(flag.key());
          if(property == descriptor.properties.end()) return "A tile uses an undefined tileset property.";
          if(flag->get<bool>()) property->second.set(id);
          else if(!legacy) return "Unchecked tile properties must be omitted.";
        }
      }
    }

    if(const auto animations = json.find("animations"); animations != json.end()) {
      if(!animations->is_array() || animations->size() >= TilesetDescriptor::tile_id_count)
        return "Tileset animations must be an array of up to 255 clips.";
      const auto number = [](const nlohmann::json &object, const char *key, unsigned max) {
        const auto field = object.find(key);
        if(field == object.end() || !field->is_number_integer()) return 0u;
        const auto value = field->get<uint64_t>();
        return value <= max ? static_cast<unsigned>(value) : 0u;
      };
      std::set<std::string_view> names;
      TilesetDescriptor::Assignments cells;
      descriptor.animations.reserve(animations->size());
      for(const auto &item : *animations) {
        if(!item.is_object()) return "Each tile animation must be an object.";
        const auto name = item.find("name"), frames = item.find("frames");
        const unsigned cell = number(item, "cell", TilesetDescriptor::tile_id_count - 1);
        if(name == item.end() || !name->is_string() || !valid_name(name->get_ref<const std::string &>()))
          return "Each tile animation needs a nonempty name.";
        const auto &label = name->get_ref<const std::string &>();
        if(!cell || cells[cell] || !names.emplace(label).second)
          return "Tile animations need unique names and distinct base cell IDs from 1 to 255.";
        cells.set(cell);
        if(frames == item.end() || !frames->is_array() || frames->empty() || frames->size() > TileAnimation::max_frames)
          return "Each tile animation needs 1 to 1024 frames.";
        auto &clip = descriptor.animations.emplace_back(TileAnimation{label, static_cast<uint8_t>(cell), {}});
        clip.frames.reserve(frames->size());
        for(const auto &frame : *frames) {
          const unsigned id = number(frame, "cell", TilesetDescriptor::tile_id_count - 1);
          const unsigned duration = number(frame, "duration_ms", TileAnimation::max_duration_ms);
          if(!id || !duration) return "A tile frame needs a cell ID from 1 to 255 and duration_ms from 1 to 60000.";
          clip.frames.push_back({static_cast<uint8_t>(id), static_cast<uint16_t>(duration)});
        }
      }
    }

    if(const auto terrains = json.find("terrains"); terrains != json.end()) {
      if(!terrains->is_array()) return "Tileset terrains must be an array.";
      descriptor.terrains.reserve(terrains->size());
      for(const auto &item : *terrains) {
        if(!item.is_object()) return "Each terrain set must be an object.";
        const auto name = item.find("name"), kind = item.find("kind");
        const auto colors = item.find("colors"), tiles = item.find("tiles");
        if(name == item.end() || !name->is_string() || !valid_name(name->get_ref<const std::string &>()))
          return "Each terrain set needs a nonempty name.";
        const auto &label = name->get_ref<const std::string &>();
        for(const auto &existing : descriptor.terrains)
          if(existing.name == label) return "Terrain set names must be unique.";
        if(kind == item.end() || !kind->is_string()) return "Terrain kind must be corner, edge, or mixed.";
        const auto &kind_name = kind->get_ref<const std::string &>();
        TerrainKind terrain_kind;
        if(kind_name == "corner") terrain_kind = TerrainKind::Corner;
        else if(kind_name == "edge") terrain_kind = TerrainKind::Edge;
        else if(kind_name == "mixed") terrain_kind = TerrainKind::Mixed;
        else return "Terrain kind must be corner, edge, or mixed.";
        if(colors == item.end() || !colors->is_array() || colors->size() > 255)
          return "Terrain colors must be an array of up to 255 colors.";
        if(tiles == item.end() || !tiles->is_array() || tiles->size() > 255)
          return "Terrain tiles must be an array of up to 255 assignments.";

        TerrainSet set{label, terrain_kind, {}, {}};
        set.colors.reserve(colors->size());
        for(const auto &definition : *colors) {
          if(!definition.is_object()) return "Each terrain color must be an object.";
          const auto color_name = definition.find("name"), rgb = definition.find("color"), cell = definition.find("cell");
          if(color_name == definition.end() || !color_name->is_string() ||
             !valid_name(color_name->get_ref<const std::string &>()))
            return "Each terrain color needs a nonempty name.";
          const auto &color_label = color_name->get_ref<const std::string &>();
          for(const auto &existing : set.colors)
            if(existing.name == color_label) return "Terrain color names must be unique within their set.";
          if(rgb == definition.end() || !rgb->is_string()) return "Terrain colors must use #RRGGBB hex values.";
          const auto &text = rgb->get_ref<const std::string &>();
          if(text.size() != 7 || text.front() != '#') return "Terrain colors must use #RRGGBB hex values.";
          for(size_t index = 1; index < text.size(); ++index) {
            const char digit = text[index];
            if(!((digit >= '0' && digit <= '9') || (digit >= 'a' && digit <= 'f') || (digit >= 'A' && digit <= 'F')))
              return "Terrain colors must use #RRGGBB hex values.";
          }
          if(cell != definition.end() && (!cell->is_number_integer() || *cell < 0 || *cell > 255))
            return "Terrain color representative cells must be integers from 0 to 255.";
          set.colors.push_back({color_label, text, cell == definition.end() ? uint8_t{0} : cell->get<uint8_t>()});
        }

        TilesetDescriptor::Assignments assigned;
        set.tiles.reserve(tiles->size());
        for(const auto &definition : *tiles) {
          if(!definition.is_object()) return "Each terrain tile must be an object.";
          const auto cell = definition.find("cell"), signature = definition.find("colors");
          if(cell == definition.end() || !cell->is_number_integer() || *cell < 1 || *cell > 255)
            return "Terrain tile IDs must be integers from 1 to 255.";
          const uint8_t id = cell->get<uint8_t>();
          if(assigned[id]) return "A tile ID may only be assigned once within a terrain set.";
          assigned.set(id);
          if(signature == definition.end() || !signature->is_array() || signature->size() != 8)
            return "Each terrain tile needs exactly 8 Wang color slots.";
          TerrainTile tile{id, {}};
          for(unsigned slot = 0; slot < 8; ++slot) {
            const auto &value = (*signature)[slot];
            if(!value.is_number_integer() || value < 0 || value > set.colors.size())
              return "Terrain tile color IDs must reference a defined color, or 0 for no terrain.";
            tile.colors[slot] = value.get<uint8_t>();
            if(!terrain_slot_active(set.kind, slot) && tile.colors[slot])
              return "Corner terrain must have zero edge slots; edge terrain must have zero corner slots.";
          }
          set.tiles.push_back(tile);
        }
        descriptor.terrains.push_back(std::move(set));
      }
    }

    output = std::move(descriptor);
    return nullptr;
  }

  /// Write the current schema without discarding unrelated descriptor fields.
  inline void write_tileset_descriptor(nlohmann::json &json, const TilesetDescriptor &descriptor) {
    using Json = nlohmann::json;
    json["image"] = descriptor.image;
    if(descriptor.transparent.empty()) json.erase("transparent");
    else json["transparent"] = descriptor.transparent;
    if(descriptor.tile_size != blit::default_tile_size || json.contains("tile_size"))
      json["tile_size"] = descriptor.tile_size;

    auto definitions = Json::array();
    for(const auto &property : descriptor.properties) definitions.push_back(property.first);
    json["properties"] = std::move(definitions);

    auto tiles = Json::object();
    for(unsigned id = 1; id < TilesetDescriptor::tile_id_count; ++id) {
      Json flags;
      for(const auto &[name, assignments] : descriptor.properties)
        if(assignments.test(id)) flags[name] = true;
      if(!flags.is_null()) tiles[std::to_string(id)] = std::move(flags);
    }
    if(!tiles.empty() || json.contains("tiles")) json["tiles"] = std::move(tiles);

    if(descriptor.animations.empty()) json.erase("animations");
    else {
      auto animations = Json::array();
      for(const auto &clip : descriptor.animations) {
        auto frames = Json::array();
        for(const auto &frame : clip.frames) frames.push_back({{"cell", frame.cell}, {"duration_ms", frame.duration_ms}});
        animations.push_back({{"name", clip.name}, {"cell", clip.cell}, {"frames", std::move(frames)}});
      }
      json["animations"] = std::move(animations);
    }

    if(descriptor.terrains.empty()) json.erase("terrains");
    else {
      // Preserve extension fields (such as Tiled's representative set cell)
      // while replacing the known schema and dropping removed definitions.
      const auto previous = json.find("terrains");
      const auto retained = [](const Json &items, const char *key, const Json &value) {
        if(items.is_array()) {
          for(const auto &item : items) {
            if(!item.is_object()) continue;
            const auto field = item.find(key);
            if(field != item.end() && *field == value) return item;
          }
        }
        return Json::object();
      };
      auto terrains = Json::array();
      for(const auto &set : descriptor.terrains) {
        auto item = previous == json.end() ? Json::object() : retained(*previous, "name", set.name);
        const auto old_colors = item.find("colors"), old_tiles = item.find("tiles");
        auto colors = Json::array(), assignments = Json::array();
        for(const auto &color : set.colors) {
          auto definition = old_colors == item.end() ? Json::object() : retained(*old_colors, "name", color.name);
          definition["name"] = color.name;
          definition["color"] = color.color;
          definition["cell"] = color.cell;
          colors.push_back(std::move(definition));
        }
        for(const auto &tile : set.tiles) {
          auto definition = old_tiles == item.end() ? Json::object() : retained(*old_tiles, "cell", tile.cell);
          definition["cell"] = tile.cell;
          definition["colors"] = tile.colors;
          assignments.push_back(std::move(definition));
        }
        item["name"] = set.name;
        item["kind"] = terrain_kind_name(set.kind);
        item["colors"] = std::move(colors);
        item["tiles"] = std::move(assignments);
        terrains.push_back(std::move(item));
      }
      json["terrains"] = std::move(terrains);
    }
  }

  inline bool tile_animations_fit_atlas(const std::vector<TileAnimation> &animations, int tile_count) {
    for(const auto &clip : animations) {
      if(clip.cell > tile_count) return false;
      for(const auto &frame : clip.frames)
        if(frame.cell > tile_count) return false;
    }
    return true;
  }

  inline uint8_t tile_animation_cell(const TileAnimation &clip, uint64_t elapsed_ms) {
    const auto index = detail::timed_frame_index(clip.frames, elapsed_ms, true);
    return index == clip.frames.size() ? clip.cell : clip.frames[index].cell;
  }

  // A frame refers to art directly. It does not trigger another animation or inherit its properties.
  inline blit::TileFrameMap tile_animation_frames(const std::vector<TileAnimation> &animations, uint64_t elapsed_ms) {
    blit::TileFrameMap frames;
    for(unsigned id = 0; id < frames.size(); ++id) frames[id] = static_cast<uint8_t>(id);
    for(const auto &clip : animations) frames[clip.cell] = tile_animation_cell(clip, elapsed_ms);
    return frames;
  }
}
