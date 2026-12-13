#pragma once

#include "tileset_descriptor.hpp"
#include "map_solidity.hpp"
#include "registry.hpp"
#include "tile_props.hpp"
#include "types/map.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <functional>
#include <memory>
#include <stdexcept>

namespace sdk {
  /// @brief Error thrown by prepare_native_map(); what() gives the reason.
  struct NativeMapError : std::runtime_error {
    /// @brief Make an error about @p path with message @p reason.
    NativeMapError(std::string_view path, const std::string &reason) : std::runtime_error(reason), path(path) {}
    /// @brief Project-relative file that failed: the map, its .json sidecar, a tileset descriptor or an image.
    std::string path;
  };

  /// @brief A native .map file prepared for drawing and queries: the decoded map, image pages, tile art,
  /// properties, animations, objects and collision overrides, in global tile references.
  /// Image decoding/storage belongs to the host. This data has no renderer or
  /// filesystem dependency; native and browser authoring consume the same parser.
  struct NativeMapData {
    /// @brief One distinct image and color key used by the map.
    struct Page {
      /// @brief Project-relative image path.
      std::string image;
      /// @brief Transparent RGB as 0xRRGGBB, or -1 for none.
      int color_key = -1;
      /// @brief Decoded size in pixels, reported by NativeMapReader::image_size.
      blit::Size size{};
    };
    /// @brief Prepared art for one global tile reference.
    struct TileArt {
      /// @brief Index into pages.
      uint32_t page = UINT32_MAX;
      /// @brief Source rectangle inside the page, in pixels.
      blit::Rect source;
      /// @brief Tileset offset plus the tile's own offset, in source pixels.
      blit::Point native_offset{};
      blit::MapProjectionPoint offset{}, draw_size{}, box_size{};
      /// @brief True when the tileset fill mode is "preserve-aspect-fit".
      bool preserve_aspect = false;
      /// @brief Nonnegative weight used when picking among alternative tiles.
      float probability = 1;
      /// @brief The tile art's JSON metadata object; null when it had none.
      nlohmann::json metadata;
    };
    /// @brief Image shown by an image layer.
    struct ImageLayer {
      /// @brief Index into pages, or UINT32_MAX when the layer has no image.
      uint32_t page = UINT32_MAX;
      /// @brief Finite top-left position in map pixels.
      blit::MapProjectionPoint position{};
      bool repeat_x = false, repeat_y = false;
    };
    /// @brief A tile or image object from an object layer.
    struct TileObject {
      /// @brief Nonzero global tile reference for tile objects; 0 for image objects.
      blit::TileRef tile = 0;
      /// @brief Index into pages for image objects; UINT32_MAX for tile objects.
      uint32_t page = UINT32_MAX;
      blit::MapProjectionPoint position{}, pivot{}, size{};
      float rotation = 0, opacity = 1;
      /// @brief Flip/rotate flags from 0 to 15.
      uint8_t transform = 0;
      /// @brief Hidden objects are kept but not drawn.
      bool visible = true;
    };
    /// @brief The decoded map; always set after a successful prepare_native_map().
    std::unique_ptr<blit::Map> map;
    /// @brief Distinct image pages, each charged once to image_bytes.
    std::vector<Page> pages;
    /// @brief Art for each global reference that has an image.
    std::map<blit::TileRef, TileArt> tiles;
    /// @brief Every declared global reference, with or without art.
    TileAssignments known_tiles;
    /// @brief Tileset metadata objects by global reference.
    std::map<blit::TileRef, nlohmann::json> tile_metadata;
    /// @brief Non-fatal notes, such as declared tiles that have no image.
    std::vector<std::string> diagnostics;
    /// @brief Property name to the global references that set it, merged across tilesets.
    TilesetDescriptor::Properties properties;
    /// @brief Tile animations in global references, sorted by base reference.
    std::vector<TileAnimation> animations;
    /// @brief One entry per layer in map draw order; only image layers set a page.
    std::vector<ImageLayer> image_layers;
    /// @brief One entry per layer in map draw order; object layers list their tile and image objects,
    /// sorted by y for "topdown" draw order.
    std::vector<std::vector<TileObject>> object_layers;
    /// @brief Sidecar solid overrides keyed by (x, y) cell; true forces solid, false forces walkable.
    std::map<std::pair<int, int>, bool> solid_overrides;
    /// @brief Parallax origin in pixels, from the map's metadata.
    blit::MapProjectionPoint parallax_origin{};
    /// @brief Map bounds in cells, grown on infinite maps to include every solid override.
    blit::Rect collision_bounds;
    /// @brief Bytes of prepared data this map owns exclusively; image storage is host-owned.
    size_t byte_cost = 0;
    /// @brief Decoded RGBA page payload, charged once per distinct page/key.
    size_t image_bytes = 0;

    /// Property names in bit order: tile_property_bit(property_bits[i]) == 1u << i.
    /// "solid" is always bit 0, because solid overrides answer it without a tileset property.
    std::vector<std::string> property_bits;
    /// Each declared tile's property mask, built from `properties` by prepare_native_map.
    TileProps property_masks;
    /// Finite maps with overrides: one SolidOverride per cell, row-major from bounds.x/y.
    std::vector<SolidOverride> solid_cells;
    /// @brief Mask for "solid" in tile_has_property().
    static constexpr uint32_t solid_property_bit = 1;

    /// Zero is a valid empty placement; nonzero refs must have a native declaration.
    bool has_tile(blit::TileRef ref) const { return !ref || known_tiles[ref]; }
    /// @brief Find the bit a property name uses in tile masks.
    /// @param name Tileset property name, such as "solid".
    /// @return A single-bit mask, or 0 when no tileset in this map declares the name.
    uint32_t tile_property_bit(std::string_view name) const {
      for(size_t i = 0; i < property_bits.size(); ++i)
        if(name == property_bits[i]) return uint32_t(1) << i;
      return 0;
    }
    /// @brief Test a property on any tile layer at a cell; solid overrides decide "solid".
    /// @param cell Map cell; cells outside a finite map have no properties.
    /// @param bit A mask from tile_property_bit.
    /// @return true when an override or a tile at the cell has the property.
    bool tile_has_property(blit::Point cell, uint32_t bit) const {
      if(!map->infinite && (cell.x < map->bounds.x || cell.y < map->bounds.y || int64_t(cell.x) >= int64_t(map->bounds.x) + map->bounds.w || int64_t(cell.y) >= int64_t(map->bounds.y) + map->bounds.h)) return false;
      if(bit == solid_property_bit) {
        auto override = SolidOverride::Inherit;
        if(!solid_cells.empty())
          override = solid_cells[size_t(cell.y - map->bounds.y) * size_t(map->bounds.w) + size_t(cell.x - map->bounds.x)];
        else if(map->infinite && !solid_overrides.empty()) {
          const auto found = solid_overrides.find({cell.x, cell.y});
          if(found != solid_overrides.end()) override = found->second ? SolidOverride::Solid : SolidOverride::Walkable;
        }
        if(override != SolidOverride::Inherit) return override == SolidOverride::Solid;
      }
      if(!bit) return false;
      for(const auto &[key, layer] : map->layers) if(property_masks.mask(layer.tile_at(cell)) & bit) return true;
      return false;
    }
    /// @brief Test a property by name; prefer tile_property_bit once outside hot loops.
    bool tile_has_property(blit::Point cell, std::string_view name) const {
      return tile_has_property(cell, tile_property_bit(name));
    }
  };
  /** @var NativeMapData::TileArt::offset
      @brief native_offset scaled to drawn pixels. */
  /** @var NativeMapData::TileArt::draw_size
      @brief Drawn size in pixels; box_size, or fitted inside it keeping the source aspect. */
  /** @var NativeMapData::TileArt::box_size
      @brief Layout box in pixels: the map cell size for "grid" render size, else the source size. */
  /** @var NativeMapData::ImageLayer::repeat_x
      @brief Tile the image horizontally. */
  /** @var NativeMapData::ImageLayer::repeat_y
      @brief Tile the image vertically. */
  /** @var NativeMapData::TileObject::position
      @brief Finite anchor position in map pixels. */
  /** @var NativeMapData::TileObject::pivot
      @brief Anchor inside the object, 0 to 1 on each axis, from the object or tileset alignment
      (default bottom-left, bottom on isometric maps, top-left for image objects). */
  /** @var NativeMapData::TileObject::size
      @brief Nonnegative drawn size in pixels; defaults to the art's source size. */
  /** @var NativeMapData::TileObject::rotation
      @brief Finite rotation about the pivot, as authored. */
  /** @var NativeMapData::TileObject::opacity
      @brief Opacity from 0 to 1. */

  /// @brief Host callbacks prepare_native_map() uses to read files and size images.
  struct NativeMapReader {
    /// @brief Read a project-relative file of at most @p limit bytes; throw when it is missing or too large.
    /// Paths are project-relative, including tileset/page references.
    std::function<std::string(std::string_view, size_t limit)> read_text;
    /// @brief Report whether a project-relative file exists; used for the optional .json sidecar.
    std::function<bool(std::string_view)> exists;
    /// @brief Resolve, decode and cache an image with a color key (-1 for none) and return its size.
    /// Called only during preparation, never at frame time.
    std::function<blit::Size(std::string_view, int color_key)> image_size;
    /// @brief Most decoded RGBA bytes (4 per pixel) all pages may use together.
    size_t image_budget = 256u * 1024 * 1024;
  };

  namespace native_map_detail {
    using Json = nlohmann::json;
    inline int color_key(const std::string &text, std::string_view path) {
      if(text.empty()) return -1;
      int key = 0;
      const auto parsed = std::from_chars(text.data(), text.data() + text.size(), key, 16);
      if(text.size() != 6 || parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) throw NativeMapError(path, "Expected six hexadecimal digits for transparent RGB.");
      return key;
    }
    inline blit::Vec2 alignment(std::string_view name, bool isometric) {
      if(name == "unspecified" || name.empty()) name = isometric ? "bottom" : "bottomleft";
      if(name == "topleft") return blit::Vec2(0, 0);
      if(name == "top") return blit::Vec2(.5f, 0);
      if(name == "topright") return blit::Vec2(1, 0);
      if(name == "left") return blit::Vec2(0, .5f);
      if(name == "center") return blit::Vec2(.5f, .5f);
      if(name == "right") return blit::Vec2(1, .5f);
      if(name == "bottomleft") return blit::Vec2(0, 1);
      if(name == "bottom") return blit::Vec2(.5f, 1);
      if(name == "bottomright") return blit::Vec2(1, 1);
      throw std::invalid_argument("Invalid native tile object alignment.");
    }
    inline Json parse_json(std::string_view text, std::string_view path) {
      return Json::parse(text, [path](int depth, Json::parse_event_t, Json &) {
        if(depth > 64) throw NativeMapError(path, "Native metadata/descriptor JSON exceeds the nesting limit of 64.");
        return true;
      });
    }
    inline Json metadata(const std::string &text, std::string_view path) {
      auto value = text.empty() ? Json::object() : parse_json(text, path);
      if(!value.is_object()) throw NativeMapError(path, "Native map metadata must be an object.");
      return value;
    }
    inline size_t json_storage(const Json &value) {
      size_t bytes = sizeof(Json);
      if(value.is_object()) for(const auto &[key, child] : value.get_ref<const Json::object_t &>())
        // 5 pointers approximate a std::map red-black-tree node (three links, colour and allocator header).
        bytes += sizeof(Json::object_t::value_type) + 5 * sizeof(void *) + key.capacity() + 1 + json_storage(child);
      else if(value.is_array()) for(const auto &child : value.get_ref<const Json::array_t &>()) bytes += json_storage(child);
      else if(value.is_string()) bytes += value.get_ref<const std::string &>().capacity() + 1;
      return bytes;
    }
  }

  /// @brief Load the native map @p name with its optional `name.json` sidecar, tileset descriptors and images.
  /// @param name Project-relative .map path.
  /// @param reader Host file and image callbacks.
  /// @return The prepared map, with tile references remapped to global references.
  /// @throws NativeMapError naming the failing file when the map is not valid BTMP v1 to v3, a path is not
  /// project-relative, a descriptor or JSON is invalid (JSON nesting is limited to 64), a tile reference is
  /// undeclared, more than 32 property names are used, an image is empty, pages exceed
  /// NativeMapReader::image_budget, or prepared tiles exceed the map codec cell limit.
  inline NativeMapData prepare_native_map(std::string_view name, const NativeMapReader &reader) {
    using namespace native_map_detail;
    constexpr size_t descriptor_limit = 16u * 1024 * 1024;
    NativeMapData asset;
    std::string current(name);
    try {
      const auto bytes = reader.read_text(name, blit::MapCodecLimits::max_bytes);
      asset.map = blit::load_tiled_map(reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size());
      if(!asset.map) throw NativeMapError(name, "Invalid native tilemap; expected a valid BTMP v1, v2 or v3 file.");
      auto &map = *asset.map;
      const auto map_metadata = metadata(map.metadata, name);
      asset.parallax_origin = blit::MapProjectionPoint(map_metadata.value("parallax_origin_x", 0.0), map_metadata.value("parallax_origin_y", 0.0));
      if(!std::isfinite(asset.parallax_origin.x) || !std::isfinite(asset.parallax_origin.y)) throw NativeMapError(name, "Invalid native parallax origin.");
      const auto read_json = [&](std::string_view path) { current = path; return parse_json(reader.read_text(path, descriptor_limit), path); };
      const auto page_index = [&](const std::string &path, int key) {
        if(!valid_project_relative_path(path)) throw NativeMapError(current, "Native image paths must be project-relative.");
        for(size_t i = 0; i < asset.pages.size(); ++i) if(asset.pages[i].image == path && asset.pages[i].color_key == key) return uint32_t(i);
        const auto size = reader.image_size(path, key);
        if(size.w <= 0 || size.h <= 0) throw NativeMapError(path, "Native image page is empty.");
        if(asset.image_bytes > reader.image_budget || uint64_t(size.w) > (reader.image_budget - asset.image_bytes) / 4 / uint64_t(size.h))
          throw NativeMapError(path, "Native map decoded RGBA pages exceed NativeMapReader.image_budget (default 256 MiB).");
        asset.image_bytes += size_t(size.w) * size_t(size.h) * 4;
        asset.pages.push_back({path, key, size});
        return uint32_t(asset.pages.size() - 1);
      };
      Json sidecar = Json::object();
      const auto sidecar_name = std::string(name) + ".json";
      if(reader.exists(sidecar_name)) sidecar = read_json(sidecar_name);
      if(!sidecar.is_object()) throw NativeMapError(sidecar_name, "Expected a native map sidecar object.");
      auto tilesets = map.tilesets;
      const bool legacy = tilesets.empty();
      if(legacy) {
        const auto field = sidecar.find("tileset");
        if(field != sidecar.end() && field->is_string()) tilesets.push_back({1, 0, field->get<std::string>(), {}});
        else {
          bool has_tiles = false;
          for(const auto &[key, layer] : map.layers) {
            has_tiles |= std::any_of(layer.tiles.begin(), layer.tiles.end(), [](auto ref) { return ref != 0; });
            for(const auto &chunk : layer.chunks) has_tiles |= std::any_of(chunk.tiles.begin(), chunk.tiles.end(), [](auto ref) { return ref != 0; });
          }
          if(has_tiles) throw NativeMapError(sidecar_name, "Legacy maps with tiles need a native tileset descriptor path.");
        }
      }
      std::map<blit::TileRef, std::string> object_alignments;
      for(auto binding : tilesets) {
        if(!valid_project_relative_path(binding.source)) throw NativeMapError(name, "Tileset descriptors must use project-relative paths.");
        metadata(binding.metadata, name);
        TilesetDescriptor descriptor;
        if(const char *error = read_tileset_descriptor(read_json(binding.source), descriptor)) throw NativeMapError(binding.source, error);
        if(binding.first_ref == 0 && binding.tile_count == 0) {
          if(!descriptor.tile_art.empty() || !descriptor.tile_metadata.empty() || !descriptor.animations.empty() || std::any_of(descriptor.properties.begin(), descriptor.properties.end(), [](const auto &property) { return property.second.any(); }))
            throw NativeMapError(binding.source, "An empty native tileset binding cannot contain tile art, animations or assignments.");
          continue;
        }
        auto pages = std::move(descriptor.pages);
        if(pages.empty() && !descriptor.image.empty()) pages.push_back({descriptor.image, descriptor.transparent, 0, 0});
        std::vector<uint32_t> page_ids;
        for(const auto &page : pages) {
          const auto id = page_index(page.image, color_key(page.transparent, binding.source));
          const auto size = asset.pages[id].size;
          if((page.width && page.width != size.w) || (page.height && page.height != size.h)) throw NativeMapError(binding.source, "Native tileset page dimensions differ from its image.");
          page_ids.push_back(id);
        }
        const int width = descriptor.tile_width, height = descriptor.tile_height;
        if(legacy && width > 0 && height > 0 && !map.set_cell_size({width, height})) throw NativeMapError(binding.source, "Invalid native map cell dimensions.");
        auto art = std::move(descriptor.tile_art);
        if(art.empty() && !page_ids.empty() && !descriptor.image.empty()) {
          const auto dimensions = asset.pages[page_ids.front()].size;
          const int columns = (dimensions.w - 2 * descriptor.margin + descriptor.spacing) / (width + descriptor.spacing);
          const int rows = (dimensions.h - 2 * descriptor.margin + descriptor.spacing) / (height + descriptor.spacing);
          if(columns <= 0 || rows <= 0) throw NativeMapError(binding.source, "Tile dimensions, spacing and margins do not fit the page.");
          const uint64_t count = legacy ? uint64_t(columns) * rows : std::min(uint64_t(columns) * rows, uint64_t(binding.tile_count));
          if(count > blit::MapCodecLimits::max_cells) throw NativeMapError(binding.source, "Native tileset exceeds the prepared tile budget.");
          for(uint32_t i = 0; i < count; ++i) {
            sdk::TileArt tile;
            tile.source = {descriptor.margin + int(i % columns) * (width + descriptor.spacing), descriptor.margin + int(i / columns) * (height + descriptor.spacing), width, height};
            art.emplace(i + 1, std::move(tile));
          }
        }
        if(legacy) {
          binding.tile_count = art.empty() ? 0 : art.rbegin()->first;
          if(!descriptor.tile_metadata.empty()) binding.tile_count = std::max(binding.tile_count, descriptor.tile_metadata.rbegin()->first);
          for(const auto &[property, refs] : descriptor.properties) for(auto ref : refs) binding.tile_count = std::max(binding.tile_count, ref);
          for(const auto &animation : descriptor.animations) binding.tile_count = std::max(binding.tile_count, animation.cell);
          if(!binding.tile_count) continue;
        }
        const uint64_t end = uint64_t(binding.first_ref) + binding.tile_count;
        if(!binding.first_ref || !binding.tile_count || end > uint64_t(UINT32_MAX) + 1 || asset.tiles.size() + art.size() > blit::MapCodecLimits::max_cells)
          throw NativeMapError(binding.source, "Native tile art exceeds the prepared tile budget or reference range.");
        const auto declare = [&](blit::TileRef local) {
          if(!local || local > binding.tile_count) throw NativeMapError(binding.source, "A native tile declaration is outside its tileset range.");
          const auto ref = binding.first_ref + local - 1;
          asset.known_tiles.set(ref);
          object_alignments[ref] = descriptor.object_alignment;
          return ref;
        };
        for(auto &[local, data] : descriptor.tile_metadata) asset.tile_metadata.emplace(declare(local), std::move(data));
        for(auto &[local_ref, tile] : art) {
          const auto ref = declare(local_ref);
          if(tile.page >= page_ids.size()) throw NativeMapError(binding.source, "Tile art is outside its native page table.");
          const auto size = asset.pages[page_ids[tile.page]].size;
          const auto rect = tile.source;
          if(rect.x < 0 || rect.y < 0 || rect.w <= 0 || rect.h <= 0 || int64_t(rect.x) + rect.w > size.w || int64_t(rect.y) + rect.h > size.h) throw NativeMapError(binding.source, "A tile art source rectangle is outside its image page.");
          auto &output = asset.tiles[ref];
          const int64_t offset_x = int64_t(descriptor.tile_offset.x) + tile.offset.x;
          const int64_t offset_y = int64_t(descriptor.tile_offset.y) + tile.offset.y;
          if(offset_x < INT32_MIN || offset_x > INT32_MAX || offset_y < INT32_MIN || offset_y > INT32_MAX)
            throw NativeMapError(binding.source, "Combined tileset/tile art offset exceeds signed pixel coordinates.");
          output.page = page_ids[tile.page]; output.source = rect;
          output.native_offset = {int(offset_x), int(offset_y)};
          output.box_size = descriptor.render_size == "grid" ? blit::MapProjectionPoint(map.cell_size()) : blit::MapProjectionPoint(rect.w, rect.h);
          output.draw_size = output.box_size;
          output.preserve_aspect = descriptor.fill_mode == "preserve-aspect-fit";
          if(output.preserve_aspect) {
            const double scale = std::min(output.box_size.x / rect.w, output.box_size.y / rect.h);
            output.draw_size = {rect.w * scale, rect.h * scale};
          }
          output.offset = {offset_x * output.draw_size.x / rect.w, offset_y * output.draw_size.y / rect.h};
          output.probability = tile.probability;
          if(!tile.metadata.empty()) output.metadata = std::move(tile.metadata);
        }
        for(const auto &[property, refs] : descriptor.properties) {
          auto &output = asset.properties[property];
          for(const auto ref : refs) {
            output.set(declare(ref));
          }
        }
        for(auto &animation : descriptor.animations) {
          animation.cell = declare(animation.cell);
          for(auto &frame : animation.frames) {
            if(!frame.cell || frame.cell > binding.tile_count) throw NativeMapError(binding.source, "A tile animation frame is outside its native tileset range.");
            frame.cell += binding.first_ref - 1;
          }
          asset.animations.push_back(std::move(animation));
        }
        if(asset.known_tiles.count() > blit::MapCodecLimits::max_cells) throw NativeMapError(binding.source, "Native tile declarations exceed the preparation budget.");
      }
      // One bit per property name, so a query is one table lookup per layer and a bit test.
      asset.property_bits.push_back("solid");
      for(const auto &[property, refs] : asset.properties) if(property != "solid") asset.property_bits.push_back(property);
      if(asset.property_bits.size() > 32) throw NativeMapError(name, "A native map supports at most 32 tile property names.");
      {
        std::map<blit::TileRef, uint32_t> masks;
        for(size_t bit = 0; bit < asset.property_bits.size(); ++bit) {
          const auto found = asset.properties.find(asset.property_bits[bit]);
          if(found != asset.properties.end()) for(const auto ref : found->second) masks[ref] |= uint32_t(1) << bit;
        }
        asset.property_masks.assign({masks.begin(), masks.end()});
      }
      std::sort(asset.animations.begin(), asset.animations.end(), [](const auto &a, const auto &b) { return a.cell < b.cell; });
      const auto animation_at = [&](blit::TileRef ref) -> const TileAnimation * {
        const auto found = std::lower_bound(asset.animations.begin(), asset.animations.end(), ref, [](const auto &animation, blit::TileRef value) { return animation.cell < value; });
        return found == asset.animations.end() || found->cell != ref ? nullptr : &*found;
      };
      const auto validate_ref = [&](blit::TileRef ref) {
        if(!asset.has_tile(ref)) throw NativeMapError(name, "A native tile reference has no declared tile definition.");
      };
      for(const auto &animation : asset.animations) for(const auto &frame : animation.frames) {
        if(!frame.cell) throw NativeMapError(name, "A native animation frame cannot reference empty cell zero.");
        validate_ref(frame.cell);
      }
      const auto no_art = asset.known_tiles.count() - asset.tiles.size();
      if(no_art) asset.diagnostics.push_back(std::to_string(no_art) + " defined native tiles have no declared image; those cells/animation frames are intentionally nonvisual (metadata/properties/timing retained).");
      for(const auto &[key, layer] : map.layers) {
        for(const auto ref : layer.tiles) validate_ref(ref);
        for(const auto &chunk : layer.chunks) for(const auto ref : chunk.tiles) validate_ref(ref);
      }
      if(const auto overrides = sidecar.find("solid_overrides"); overrides != sidecar.end()) {
        if(!overrides->is_array()) throw NativeMapError(sidecar_name, "solid_overrides must be an array.");
        for(const auto &entry : *overrides) {
          if(!entry.is_object() || !entry.contains("x") || !entry["x"].is_number_integer() || !entry.contains("y") || !entry["y"].is_number_integer() || !entry.contains("solid") || !entry["solid"].is_boolean()) throw NativeMapError(sidecar_name, "Solid overrides need integer cell x/y and boolean solid.");
          const auto x = entry["x"].get<int64_t>(), y = entry["y"].get<int64_t>();
          if(x < INT32_MIN || x > INT32_MAX || y < INT32_MIN || y > INT32_MAX ||
             (!map.infinite && (x < map.bounds.x || y < map.bounds.y || x >= int64_t(map.bounds.x) + map.bounds.w || y >= int64_t(map.bounds.y) + map.bounds.h)) ||
             !asset.solid_overrides.emplace(std::make_pair(int(x), int(y)), entry["solid"].get<bool>()).second)
            throw NativeMapError(sidecar_name, "Solid overrides must be unique signed cells (inside bounds on finite maps).");
        }
      }
      // Finite maps index overrides directly, so a solid query never walks the override tree.
      if(!map.infinite && !asset.solid_overrides.empty()) {
        asset.solid_cells.assign(size_t(map.bounds.w) * size_t(map.bounds.h), SolidOverride::Inherit);
        for(const auto &[cell, solid] : asset.solid_overrides)
          asset.solid_cells[size_t(cell.second - map.bounds.y) * size_t(map.bounds.w) + size_t(cell.first - map.bounds.x)] =
            solid ? SolidOverride::Solid : SolidOverride::Walkable;
      }
      int64_t left = map.bounds.x, top = map.bounds.y, right = left + map.bounds.w, bottom = top + map.bounds.h;
      if(map.infinite) for(const auto &[cell, solid] : asset.solid_overrides) {
        left = std::min(left, int64_t(cell.first)); top = std::min(top, int64_t(cell.second));
        right = std::max(right, int64_t(cell.first) + 1); bottom = std::max(bottom, int64_t(cell.second) + 1);
      }
      if(right - left > INT32_MAX || bottom - top > INT32_MAX) throw NativeMapError(sidecar_name, "Sparse collision extents exceed signed cell span limits.");
      asset.collision_bounds = {int(left), int(top), int(right - left), int(bottom - top)};
      asset.image_layers.resize(map.layer_order.size());
      asset.object_layers.resize(map.layer_order.size());
      current = name;
      for(size_t i = 0; i < map.layer_order.size(); ++i) {
        const auto &layer = map.layers.at(map.layer_order[i]);
        const auto data = metadata(layer.metadata, name);
        if(layer.kind == blit::MapLayerKind::Image && data.contains("image")) {
          auto &output = asset.image_layers[i];
          output.page = page_index(data.at("image").get<std::string>(), color_key(data.value("transparent", std::string{}), name));
          output.position = {data.value("x", 0.0), data.value("y", 0.0)};
          if(!std::isfinite(output.position.x) || !std::isfinite(output.position.y)) throw NativeMapError(name, "Invalid native image-layer position.");
          output.repeat_x = data.value("repeat_x", false); output.repeat_y = data.value("repeat_y", false);
        }
        if(layer.kind == blit::MapLayerKind::Object && data.contains("objects")) {
          auto &objects = asset.object_layers[i];
          for(const auto &object : data.at("objects")) {
            const auto shape = object.value("shape", std::string{});
            if(shape != "tile" && shape != "image") continue;
            NativeMapData::TileObject output;
            NativeMapData::TileArt image_art;
            const NativeMapData::TileArt *art = nullptr;
            if(shape == "tile") {
              output.tile = object.at("tile_ref").get<blit::TileRef>(); validate_ref(output.tile);
              if(!output.tile) throw NativeMapError(name, "A native tile object needs a nonempty tile reference.");
              auto found = asset.tiles.find(output.tile);
              if(found != asset.tiles.end()) art = &found->second;
              else if(const auto *animation = animation_at(output.tile)) for(const auto &frame : animation->frames) {
                found = asset.tiles.find(frame.cell);
                if(found != asset.tiles.end()) { art = &found->second; break; }
              }
            } else {
              output.page = page_index(object.at("image").get<std::string>(), -1);
              const auto size = asset.pages[output.page].size;
              image_art.page = output.page; image_art.source = {0, 0, size.w, size.h};
              art = &image_art;
            }
            output.position = blit::MapProjectionPoint(object.value("x", 0.0), object.value("y", 0.0));
            output.rotation = object.value("rotation", 0.0f); output.opacity = object.value("opacity", 1.0f);
            output.visible = object.value("visible", true);
            const auto transform = object.value("transform", uint32_t(0));
            output.size = {object.value("width", art ? double(art->source.w) : 0.0), object.value("height", art ? double(art->source.h) : 0.0)};
            const auto default_alignment = shape == "image" ? std::string("topleft") : object_alignments[output.tile];
            output.pivot = alignment(object.value("alignment", default_alignment), map.projection.kind == blit::MapProjectionKind::Isometric);
            if(!std::isfinite(output.position.x) || !std::isfinite(output.position.y) || !std::isfinite(output.rotation) || !std::isfinite(output.opacity) || output.opacity < 0 || output.opacity > 1 || !std::isfinite(output.size.x) || !std::isfinite(output.size.y) || output.size.x < 0 || output.size.y < 0 || transform > 15)
              throw NativeMapError(name, "Invalid native tile object render parameters.");
            output.transform = uint8_t(transform);
            objects.push_back(output);
          }
          const auto order = data.value("draw_order", std::string("topdown"));
          if(order == "topdown") std::stable_sort(objects.begin(), objects.end(), [](const auto &a, const auto &b) { return a.position.y < b.position.y; });
          else if(order != "index") throw NativeMapError(name, "Native object draw_order must be topdown or index.");
        }
      }
      blit::MapProjectionPoint overhang;
      for(const auto &[ref, tile] : asset.tiles) {
        const auto reach = blit::map_art_overhang(tile.draw_size, tile.offset, tile.box_size);
        overhang.x = std::max(overhang.x, reach.x); overhang.y = std::max(overhang.y, reach.y);
      }
      map.art_overhang = overhang;
      size_t cost = sizeof(NativeMapData) + sizeof(blit::Map) + asset.tiles.size() * (sizeof(decltype(asset.tiles)::value_type) + 4 * sizeof(void *)) + map.metadata.capacity() + map.flags.capacity();
      cost += asset.pages.capacity() * sizeof(NativeMapData::Page) + asset.image_layers.capacity() * sizeof(NativeMapData::ImageLayer);
      for(const auto &page : asset.pages) cost += page.image.capacity();
      cost += asset.object_layers.capacity() * sizeof(std::vector<NativeMapData::TileObject>);
      for(const auto &objects : asset.object_layers) cost += objects.capacity() * sizeof(NativeMapData::TileObject);
      cost += map.layer_order.capacity() * sizeof(std::string) + map.tilesets.capacity() * sizeof(blit::MapTileset);
      for(const auto &key : map.layer_order) cost += key.capacity();
      for(const auto &binding : map.tilesets) cost += binding.source.capacity() + binding.metadata.capacity();
      for(const auto &[key, layer] : map.layers) {
        cost += sizeof(layer) + 64 + key.capacity() + layer.name.capacity() + layer.metadata.capacity() + layer.blend_mode.capacity();
        cost += layer.tiles.capacity() * sizeof(blit::TileRef) + layer.transforms.capacity() + layer.chunks.capacity() * sizeof(blit::MapChunk);
        cost += layer.draw_cells.capacity() * sizeof(blit::MapDrawCell);
        for(const auto &chunk : layer.chunks) cost += chunk.tiles.capacity() * sizeof(blit::TileRef) + chunk.transforms.capacity();
      }
      cost += asset.animations.capacity() * sizeof(TileAnimation);
      for(const auto &animation : asset.animations) cost += animation.name.capacity() + animation.frames.capacity() * sizeof(TileFrame);
      for(const auto &[key, refs] : asset.properties) cost += key.capacity() + 64 + refs.count() * (sizeof(blit::TileRef) + 4 * sizeof(void *));
      cost += asset.solid_overrides.size() * (sizeof(decltype(asset.solid_overrides)::value_type) + 4 * sizeof(void *));
      cost += asset.solid_cells.capacity() * sizeof(SolidOverride) + asset.property_masks.memory_size();
      cost += asset.property_bits.capacity() * sizeof(std::string);
      for(const auto &property : asset.property_bits) cost += property.capacity();
      cost += asset.known_tiles.count() * (sizeof(blit::TileRef) + 4 * sizeof(void *));
      cost += asset.diagnostics.capacity() * sizeof(std::string);
      for(const auto &diagnostic : asset.diagnostics) cost += diagnostic.capacity();
      for(const auto &[ref, data] : asset.tile_metadata) cost += sizeof(decltype(asset.tile_metadata)::value_type) + 4 * sizeof(void *) + json_storage(data);
      for(const auto &[ref, tile] : asset.tiles) if(!tile.metadata.empty()) cost += json_storage(tile.metadata);
      asset.byte_cost = cost;
      return asset;
    } catch(const Json::exception &error) { throw NativeMapError(current, error.what()); }
  }
}
