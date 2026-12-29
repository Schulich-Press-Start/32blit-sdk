#pragma once

#include "timed_frames.hpp"
#include "terrain_tiles.hpp"
#include "tile_assignments.hpp"
#include "../../32blit/types/rect.hpp"
#include <cmath>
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
  /// @brief One animation frame: the cell to show and how long to show it.
  struct TileFrame { blit::TileRef cell; uint32_t duration_ms; };
  /** @var TileFrame::cell
      @brief Nonzero local tile reference drawn during this frame. */
  /** @var TileFrame::duration_ms
      @brief Nonzero frame duration in milliseconds. */

  /// @brief Named looping animation that replaces a base tile reference with timed frames.
  struct TileAnimation {
    static constexpr unsigned max_frames = 1024, max_duration_ms = UINT32_MAX;
    /// @brief Unique, nonempty animation name.
    std::string name;
    /// @brief Nonzero base reference the animation replaces; unique among the tileset's animations.
    blit::TileRef cell;
    /// @brief Frames played in order and looped; 1 to max_frames entries.
    std::vector<TileFrame> frames;
  };
  /** @var TileAnimation::max_frames
      @brief Most frames one animation may have. */
  /** @var TileAnimation::max_duration_ms
      @brief Longest accepted frame duration in milliseconds. */

  /// @brief One image page of a multi-image tileset.
  struct TilesetPage {
    std::string image, transparent;
    int width = 0, height = 0;
  };
  /** @var TilesetPage::image
      @brief Nonempty project-relative image path. */
  /** @var TilesetPage::transparent
      @brief Optional transparent color key text; empty for none. */
  /** @var TilesetPage::width
      @brief Known page width in pixels (0 to 65535); 0 skips the tile art bounds check. */
  /** @var TilesetPage::height
      @brief Known page height in pixels (0 to 65535); 0 skips the tile art bounds check. */

  /// @brief Art for one tile reference cut from a page rectangle.
  struct TileArt {
    /// @brief Index into TilesetDescriptor::pages; must name an existing page.
    uint32_t page = 0;
    /// @brief Source rectangle in page pixels; x and y from 0, width and height from 1, all up to 65535.
    blit::Rect source;
    /// @brief Signed drawing offset in pixels.
    blit::Point offset{};
    /// @brief Finite, nonnegative weight used when picking among alternative tiles.
    float probability = 1;
    /// @brief Free-form JSON object kept with the tile.
    nlohmann::json metadata = nlohmann::json::object();
  };

  /// @brief In-memory form of a .tileset.json descriptor: art, cell geometry, properties, animations and terrains.
  /// Read with read_tileset_descriptor() and saved with write_tileset_descriptor().
  struct TilesetDescriptor {
    /// @brief Number of distinct 32-bit tile references.
    static constexpr uint64_t tile_id_count = uint64_t(UINT32_MAX) + 1;
    /// @brief Limit on pages, tile art, tile metadata, animations and total animation frames.
    static constexpr size_t max_entries = 4u * 1024 * 1024;
    /// @brief Set of tile references carrying one property.
    using Assignments = TileAssignments;
    /// @brief Property name to the tile references that have it set.
    using Properties = std::map<std::string, Assignments, std::less<>>;

    std::string image, transparent;
    /// @brief Declared boolean tile properties and the tiles that set each one.
    Properties properties;
    /// @brief Tile animations; base references are unique.
    std::vector<TileAnimation> animations;
    /// @brief Wang terrain sets used for automatic tile selection.
    std::vector<TerrainSet> terrains;
    /// @brief Legacy square cell size in pixels; 1 to 65535, or 0 when the tileset has no image art.
    int tile_size = blit::default_tile_size;
    int tile_width = blit::default_tile_size, tile_height = blit::default_tile_size;
    int spacing = 0, margin = 0;
    /// @brief Signed drawing offset applied to every tile, in pixels.
    blit::Point tile_offset{};
    /// @brief Image pages referenced by tile_art.
    std::vector<TilesetPage> pages;
    /// @brief Per-reference art cut from pages; keys are nonzero.
    std::map<blit::TileRef, TileArt> tile_art;
    /// @brief Per-reference JSON objects; keys are nonzero.
    std::map<blit::TileRef, nlohmann::json> tile_metadata;
    std::string object_alignment = "unspecified", render_size = "tile", fill_mode = "stretch";
    /// @brief Free-form JSON object for the whole tileset.
    nlohmann::json metadata = nlohmann::json::object();
  };
  /** @var TilesetDescriptor::image
      @brief Project-relative atlas image path; empty when the tileset uses pages or has no art. */
  /** @var TilesetDescriptor::transparent
      @brief Optional transparent color key text for the atlas image; empty for none. */
  /** @var TilesetDescriptor::tile_width
      @brief Cell width in pixels; defaults to tile_size, 1 to 65535 (0 allowed without image art). */
  /** @var TilesetDescriptor::tile_height
      @brief Cell height in pixels; defaults to tile_size, 1 to 65535 (0 allowed without image art). */
  /** @var TilesetDescriptor::spacing
      @brief Pixels between atlas cells, 0 to 65535. */
  /** @var TilesetDescriptor::margin
      @brief Pixels around the atlas edge, 0 to 65535. */
  /** @var TilesetDescriptor::object_alignment
      @brief Tile object anchor: "unspecified", "topleft", "top", "topright", "left", "center", "right",
      "bottomleft", "bottom" or "bottomright". */
  /** @var TilesetDescriptor::render_size
      @brief "tile" draws art at its own size; "grid" draws it at the map cell size. */
  /** @var TilesetDescriptor::fill_mode
      @brief How "grid" sized art fills its cell: "stretch" or "preserve-aspect-fit". */

  /// Returns an error or nullptr. An invalid descriptor does not replace the output.
  inline const char *read_tileset_descriptor(const nlohmann::json &json, TilesetDescriptor &output) {
    if(!json.is_object()) return "Expected a tileset descriptor object.";
    const auto image = json.find("image"), pages = json.find("pages");
    if(image != json.end() && (!image->is_string() || image->get_ref<const std::string &>().empty()))
      return "Tileset image must be a nonempty path.";
    const int minimum_size = image != json.end() || (pages != json.end() && pages->is_array() && !pages->empty()) ? 1 : 0;

    TilesetDescriptor descriptor;
    if(image != json.end()) descriptor.image = image->get_ref<const std::string &>();
    const auto integer = [](const nlohmann::json &value, int64_t minimum, uint64_t maximum) {
      return value.is_number_integer() && value >= minimum && value <= maximum;
    };
    if(const auto size = json.find("tile_size"); size != json.end()) {
      if(!integer(*size, minimum_size, blit::max_tile_size)) return "Tileset tile_size must be from 1 to 65535, or zero when it has no image art.";
      descriptor.tile_size = size->get<int>();
    }
    descriptor.tile_width = descriptor.tile_height = descriptor.tile_size;
    for(auto field : {std::pair{"tile_width", &descriptor.tile_width}, {"tile_height", &descriptor.tile_height}}) {
      if(const auto value = json.find(field.first); value != json.end()) {
        if(!integer(*value, minimum_size, blit::max_tile_size)) return "Tileset cell dimensions must be from 1 to 65535, or zero when it has no image art.";
        *field.second = value->get<int>();
      }
    }
    for(auto field : {std::pair{"spacing", &descriptor.spacing}, {"margin", &descriptor.margin}}) {
      if(const auto value = json.find(field.first); value != json.end()) {
        if(!integer(*value, 0, 65535)) return "Tileset spacing and margin must be from 0 to 65535.";
        *field.second = value->get<int>();
      }
    }
    const auto point = [&](const nlohmann::json &value, blit::Point &out) {
      if(!value.is_array() || value.size() != 2 || !integer(value[0], INT32_MIN, INT32_MAX) ||
         !integer(value[1], INT32_MIN, INT32_MAX)) return false;
      out = {value[0].get<int32_t>(), value[1].get<int32_t>()}; return true;
    };
    if(const auto offset = json.find("tile_offset"); offset != json.end() && !point(*offset, descriptor.tile_offset))
      return "Tileset tile_offset must be two signed pixel coordinates.";
    if(pages != json.end()) {
      if(!pages->is_array() || pages->size() > TilesetDescriptor::max_entries) return "Tileset pages must be a bounded array.";
      descriptor.pages.reserve(pages->size());
      for(const auto &item : *pages) {
        if(!item.is_object() || !item.contains("image") || !item["image"].is_string() ||
           item["image"].get_ref<const std::string &>().empty()) return "Each tileset page needs an image path.";
        TilesetPage page; page.image = item["image"].get<std::string>();
        if(const auto trans = item.find("transparent"); trans != item.end()) {
          if(!trans->is_string()) return "Page transparent must be a string.";
          page.transparent = trans->get<std::string>();
        }
        for(auto field : {std::pair{"width", &page.width}, {"height", &page.height}}) {
          if(const auto value = item.find(field.first); value != item.end()) {
            if(!integer(*value, 0, 65535)) return "Page dimensions must be from 0 to 65535.";
            *field.second = value->get<int>();
          }
        }
        descriptor.pages.push_back(std::move(page));
      }
    }
    for(auto field : {std::pair{"object_alignment", &descriptor.object_alignment},
                     {"render_size", &descriptor.render_size}, {"fill_mode", &descriptor.fill_mode}}) {
      if(const auto value = json.find(field.first); value != json.end()) {
        if(!value->is_string()) return "Tileset render options must be strings.";
        *field.second = value->get<std::string>();
      }
    }
    if(descriptor.render_size != "tile" && descriptor.render_size != "grid") return "Unknown tileset render_size.";
    if(descriptor.fill_mode != "stretch" && descriptor.fill_mode != "preserve-aspect-fit") return "Unknown tileset fill_mode.";
    const std::set<std::string_view> alignments{"unspecified", "topleft", "top", "topright", "left", "center", "right", "bottomleft", "bottom", "bottomright"};
    if(!alignments.count(descriptor.object_alignment)) return "Unknown tileset object_alignment.";
    if(const auto metadata = json.find("metadata"); metadata != json.end()) {
      if(!metadata->is_object()) return "Tileset metadata must be an object.";
      descriptor.metadata = *metadata;
    }
    if(const auto metadata = json.find("tile_metadata"); metadata != json.end()) {
      if(!metadata->is_object() || metadata->size() > TilesetDescriptor::max_entries)
        return "tile_metadata must be a bounded object keyed by local reference.";
      for(auto item = metadata->begin(); item != metadata->end(); ++item) {
        blit::TileRef ref = 0;
        const auto &key = item.key(); const auto parsed = std::from_chars(key.data(), key.data() + key.size(), ref);
        if(!ref || key.front() == '0' || parsed.ec != std::errc{} || parsed.ptr != key.data() + key.size() || !item->is_object())
          return "tile_metadata keys must be nonzero 32-bit local references with object values.";
        descriptor.tile_metadata.emplace(ref, *item);
      }
    }
    if(const auto art = json.find("tile_art"); art != json.end()) {
      if(!art->is_object() || art->size() > TilesetDescriptor::max_entries) return "tile_art must be a bounded object keyed by local reference.";
      for(auto item = art->begin(); item != art->end(); ++item) {
        blit::TileRef ref = 0;
        const auto &key = item.key(); const auto parsed = std::from_chars(key.data(), key.data() + key.size(), ref);
        if(!ref || key.front() == '0' || parsed.ec != std::errc{} || parsed.ptr != key.data() + key.size() || !item->is_object())
          return "tile_art keys must be nonzero 32-bit local references.";
        const auto page = item->find("page"), source = item->find("source");
        if(page == item->end() || !integer(*page, 0, UINT32_MAX) || page->get<uint32_t>() >= descriptor.pages.size() ||
           source == item->end() || !source->is_array() || source->size() != 4)
          return "Each tile art needs an existing page and source rectangle.";
        for(unsigned i = 0; i < 4; ++i) if(!integer((*source)[i], i < 2 ? 0 : 1, 65535)) return "Invalid tile art source rectangle.";
        TileArt tile; tile.page = page->get<uint32_t>();
        tile.source = {(*source)[0].get<int>(), (*source)[1].get<int>(), (*source)[2].get<int>(), (*source)[3].get<int>()};
        const auto &sheet = descriptor.pages[tile.page];
        if((sheet.width && tile.source.x + tile.source.w > sheet.width) ||
           (sheet.height && tile.source.y + tile.source.h > sheet.height)) return "Tile art rectangle exceeds its page.";
        if(const auto offset = item->find("offset"); offset != item->end() && !point(*offset, tile.offset)) return "Invalid tile art offset.";
        if(const auto probability = item->find("probability"); probability != item->end()) {
          if(!probability->is_number() || !std::isfinite(probability->get<double>()) || *probability < 0 || *probability > (std::numeric_limits<float>::max)())
            return "Tile art probability must be finite and nonnegative.";
          tile.probability = probability->get<float>();
        }
        if(const auto metadata = item->find("metadata"); metadata != item->end()) {
          if(!metadata->is_object()) return "Tile art metadata must be an object.";
          tile.metadata = *metadata;
        }
        descriptor.tile_art.emplace(ref, std::move(tile));
      }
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
        if(parsed.ec != std::errc{} || parsed.ptr != end || key.empty() || key.front() == '0' || !id)
          return "Tileset tile IDs must be nonzero 32-bit references.";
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
      if(!animations->is_array() || animations->size() > TilesetDescriptor::max_entries)
        return "Tileset animations must be a bounded array.";
      const auto number = [](const nlohmann::json &object, const char *key, unsigned max) {
        const auto field = object.find(key);
        if(field == object.end() || !field->is_number_integer()) return 0u;
        const auto value = field->get<uint64_t>();
        return value <= max ? static_cast<unsigned>(value) : 0u;
      };
      std::set<std::string_view> names;
      TilesetDescriptor::Assignments cells;
      descriptor.animations.reserve(animations->size());
      size_t frame_count = 0;
      for(const auto &item : *animations) {
        if(!item.is_object()) return "Each tile animation must be an object.";
        const auto name = item.find("name"), frames = item.find("frames");
        const unsigned cell = number(item, "cell", UINT32_MAX);
        if(name == item.end() || !name->is_string() || !valid_name(name->get_ref<const std::string &>()))
          return "Each tile animation needs a nonempty name.";
        const auto &label = name->get_ref<const std::string &>();
        if(!cell || cells[cell] || !names.emplace(label).second)
          return "Tile animations need unique names and distinct nonzero 32-bit base references.";
        cells.set(cell);
        if(frames == item.end() || !frames->is_array() || frames->empty() || frames->size() > TileAnimation::max_frames)
          return "Each tile animation needs 1 to 1024 frames.";
        frame_count += frames->size();
        if(frame_count > TilesetDescriptor::max_entries) return "Tileset animation frame budget exceeded.";
        auto &clip = descriptor.animations.emplace_back(TileAnimation{label, cell, {}});
        clip.frames.reserve(frames->size());
        for(const auto &frame : *frames) {
          const unsigned id = number(frame, "cell", UINT32_MAX);
          const unsigned duration = number(frame, "duration_ms", TileAnimation::max_duration_ms);
          if(!id || !duration) return "A tile frame needs nonzero 32-bit cell and duration_ms values.";
          clip.frames.push_back({id, duration});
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
        if(tiles == item.end() || !tiles->is_array() || tiles->size() > TilesetDescriptor::max_entries)
          return "Terrain tiles must be a bounded array of assignments.";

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
          if(cell != definition.end() && !integer(*cell, 0, UINT32_MAX))
            return "Terrain representative cells must be 32-bit references.";
          set.colors.push_back({color_label, text, cell == definition.end() ? blit::TileRef{0} : cell->get<blit::TileRef>()});
        }

        TilesetDescriptor::Assignments assigned;
        set.tiles.reserve(tiles->size());
        for(const auto &definition : *tiles) {
          if(!definition.is_object()) return "Each terrain tile must be an object.";
          const auto cell = definition.find("cell"), signature = definition.find("colors");
          if(cell == definition.end() || !integer(*cell, 1, UINT32_MAX))
            return "Terrain tile IDs must be nonzero 32-bit references.";
          const blit::TileRef id = cell->get<blit::TileRef>();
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
    if(descriptor.image.empty()) json.erase("image"); else json["image"] = descriptor.image;
    json["tile_width"] = descriptor.tile_width; json["tile_height"] = descriptor.tile_height;
    json["spacing"] = descriptor.spacing; json["margin"] = descriptor.margin;
    json["tile_offset"] = {descriptor.tile_offset.x, descriptor.tile_offset.y};
    json["object_alignment"] = descriptor.object_alignment;
    json["render_size"] = descriptor.render_size; json["fill_mode"] = descriptor.fill_mode;
    json["metadata"] = descriptor.metadata;
    if(descriptor.tile_metadata.empty()) json.erase("tile_metadata");
    else {
      auto metadata = Json::object();
      for(const auto &[ref, value] : descriptor.tile_metadata) metadata[std::to_string(ref)] = value;
      json["tile_metadata"] = std::move(metadata);
    }
    if(descriptor.pages.empty()) json.erase("pages");
    else {
      auto pages = Json::array();
      for(const auto &page : descriptor.pages) pages.push_back({{"image", page.image}, {"transparent", page.transparent}, {"width", page.width}, {"height", page.height}});
      json["pages"] = std::move(pages);
    }
    if(descriptor.tile_art.empty()) json.erase("tile_art");
    else {
      auto art = Json::object();
      for(const auto &[ref, tile] : descriptor.tile_art) art[std::to_string(ref)] = {
        {"page", tile.page}, {"source", {tile.source.x, tile.source.y, tile.source.w, tile.source.h}},
        {"offset", {tile.offset.x, tile.offset.y}}, {"probability", tile.probability}, {"metadata", tile.metadata}};
      json["tile_art"] = std::move(art);
    }
    if(descriptor.transparent.empty()) json.erase("transparent");
    else json["transparent"] = descriptor.transparent;
    if(descriptor.tile_size != blit::default_tile_size || json.contains("tile_size"))
      json["tile_size"] = descriptor.tile_size;

    auto definitions = Json::array();
    for(const auto &property : descriptor.properties) definitions.push_back(property.first);
    json["properties"] = std::move(definitions);

    auto tiles = Json::object();
    for(const auto &[name, assignments] : descriptor.properties)
      for(const auto ref : assignments) tiles[std::to_string(ref)][name] = true;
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

  /// @brief Check that every animation base and frame reference fits an atlas of @p tile_count cells.
  /// @return False when any reference is greater than @p tile_count.
  inline bool tile_animations_fit_atlas(const std::vector<TileAnimation> &animations, int tile_count) {
    for(const auto &clip : animations) {
      if(clip.cell > tile_count) return false;
      for(const auto &frame : clip.frames)
        if(frame.cell > tile_count) return false;
    }
    return true;
  }

  /// @brief Reference @p clip shows after @p elapsed_ms, looping its frames.
  /// @return The current frame's cell, or the base cell when the clip has no frames.
  inline blit::TileRef tile_animation_cell(const TileAnimation &clip, uint64_t elapsed_ms) {
    const auto index = detail::timed_frame_index(clip.frames, elapsed_ms, true);
    return index == clip.frames.size() ? clip.cell : clip.frames[index].cell;
  }

  /// @brief Build a frame map that swaps each animated base reference for its current frame at @p elapsed_ms.
  /// A frame refers to art directly. It does not trigger another animation or inherit its properties.
  /// @note The map points at @p animations; keep the vector alive and unchanged while the map is used.
  inline blit::TileFrameMap tile_animation_frames(const std::vector<TileAnimation> &animations, uint64_t elapsed_ms) {
    return {&animations, elapsed_ms, [](const void *context, blit::TileRef ref, uint64_t time) {
      const auto &clips = *static_cast<const std::vector<TileAnimation> *>(context);
      for(const auto &clip : clips) if(clip.cell == ref) return tile_animation_cell(clip, time);
      return ref;
    }};
  }
}
