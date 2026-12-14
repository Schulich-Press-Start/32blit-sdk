#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <set>
#include <utility>
#include "map.hpp"

namespace blit {
  namespace {
    bool valid_utf8(const uint8_t *data, std::size_t size) {
      while(size) {
        const uint8_t first = *data++;
        --size;
        if(first < 0x80) continue;
        if(first < 0xc2 || first > 0xf4) return false;
        const std::size_t count = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        if(size < count || (first == 0xe0 && data[0] < 0xa0) ||
           (first == 0xed && data[0] >= 0xa0) || (first == 0xf0 && data[0] < 0x90) ||
           (first == 0xf4 && data[0] >= 0x90)) return false;
        for(std::size_t i = 0; i < count; ++i) if((data[i] & 0xc0) != 0x80) return false;
        data += count; size -= count;
      }
      return true;
    }

    bool valid_text(const std::string &text) {
      return text.size() <= MapCodecLimits::max_text && text.find('\0') == text.npos &&
             valid_utf8(reinterpret_cast<const uint8_t *>(text.data()), text.size());
    }

    uint64_t area(Rect rect) { return rect.w > 0 && rect.h > 0 ? uint64_t(rect.w) * uint32_t(rect.h) : 0; }
    bool valid_rect(Rect rect, bool empty = false) {
      return rect.w >= 0 && rect.h >= 0 && (empty || (rect.w && rect.h)) &&
             int64_t(rect.x) + rect.w <= INT32_MAX && int64_t(rect.y) + rect.h <= INT32_MAX;
    }
    bool contains(Rect rect, Point cell) {
      return cell.x >= rect.x && cell.y >= rect.y && int64_t(cell.x) < int64_t(rect.x) + rect.w &&
             int64_t(cell.y) < int64_t(rect.y) + rect.h;
    }
    Rect intersect(Rect a, Rect b) {
      const auto x = std::max<int64_t>(a.x, b.x), y = std::max<int64_t>(a.y, b.y);
      const auto r = std::min(int64_t(a.x) + a.w, int64_t(b.x) + b.w);
      const auto d = std::min(int64_t(a.y) + a.h, int64_t(b.y) + b.h);
      return {int32_t(x), int32_t(y), int32_t(std::max<int64_t>(0, r - x)), int32_t(std::max<int64_t>(0, d - y))};
    }
    size_t index_at(Rect bounds, Point cell) { return size_t(int64_t(cell.y) - bounds.y) * bounds.w + size_t(int64_t(cell.x) - bounds.x); }

    struct Reader {
      const uint8_t *data;
      size_t left;
      bool ok = true;
      uint32_t word(unsigned bytes = 4) {
        if(left < bytes) { ok = false; return 0; }
        uint32_t value = 0;
        for(unsigned i = 0; i < bytes; ++i) value |= uint32_t(*data++) << (8 * i);
        left -= bytes; return value;
      }
      int32_t signed_word() {
        const auto value = word();
        return value <= INT32_MAX ? int32_t(value) : -1 - int32_t(UINT32_MAX - value);
      }
      float real() { const auto bits = word(); float result; std::memcpy(&result, &bits, 4); return result; }
      Rect rect() { const auto x = signed_word(), y = signed_word(), w = signed_word(), h = signed_word(); return {x, y, w, h}; }
      std::string text() {
        const auto count = word();
        if(!ok || count > MapCodecLimits::max_text || count > left ||
           std::memchr(data, 0, count) || !valid_utf8(data, count)) { ok = false; return {}; }
        std::string result(reinterpret_cast<const char *>(data), count);
        data += count; left -= count; return result;
      }
      bool cells(uint32_t count, std::vector<TileRef> &tiles, std::vector<uint8_t> &transforms, bool legacy = false) {
        const unsigned stride = legacy ? 2 : 5;
        if(!ok || count > MapCodecLimits::max_cells || count > left / stride) { ok = false; return false; }
        tiles.resize(count);
        for(auto &tile : tiles) tile = word(legacy ? 1 : 4);
        transforms.assign(data, data + count);
        data += count; left -= count;
        return true;
      }
    };

    struct Writer {
      std::vector<uint8_t> bytes{'B', 'T', 'M', 'P', 3, 0, 0, 0};
      void word(uint32_t value, unsigned count = 4) { for(unsigned i = 0; i < count; ++i) bytes.push_back(uint8_t(value >> (i * 8))); }
      void real(float value) { uint32_t bits; std::memcpy(&bits, &value, 4); word(bits); }
      void rect(Rect value) { word(uint32_t(value.x)); word(uint32_t(value.y)); word(uint32_t(value.w)); word(uint32_t(value.h)); }
      void text(const std::string &value) { word(uint32_t(value.size())); bytes.insert(bytes.end(), value.begin(), value.end()); }
      void cells(const std::vector<TileRef> &tiles, const std::vector<uint8_t> &transforms) {
        for(auto ref : tiles) word(ref);
        bytes.insert(bytes.end(), transforms.begin(), transforms.end());
      }
    };

    bool projected_rect_valid(const MapProjection &projection, Rect cells) {
      if(cells.empty()) return true;
      double x0 = (std::numeric_limits<double>::max)(), y0 = x0, x1 = -x0, y1 = -x0;
      for(int dy : {0, 1}) for(int dx : {0, 1}) {
        const int32_t x = int32_t(int64_t(cells.x) + (dx ? cells.w - 1 : 0));
        const int32_t y = int32_t(int64_t(cells.y) + (dy ? cells.h - 1 : 0));
        for(int parity = 0; parity < (projection.staggered() ? 2 : 1); ++parity) {
          Point cell(x, y);
          if(parity && projection.stagger_axis == MapStaggerAxis::X && cells.w > 1) cell.x += dx ? -1 : 1;
          if(parity && projection.stagger_axis == MapStaggerAxis::Y && cells.h > 1) cell.y += dy ? -1 : 1;
          std::array<MapProjectionPoint, 6> vertices;
          const auto count = projection.cell_polygon(cell, vertices);
          for(unsigned i = 0; i < count; ++i) {
            const auto &p = vertices[i];
            if(p.x < INT32_MIN || p.x > INT32_MAX || p.y < INT32_MIN || p.y > INT32_MAX) return false;
            x0 = std::min(x0, p.x); x1 = std::max(x1, p.x);
            y0 = std::min(y0, p.y); y1 = std::max(y1, p.y);
          }
        }
      }
      return std::ceil(x1) - std::floor(x0) <= INT32_MAX && std::ceil(y1) - std::floor(y0) <= INT32_MAX;
    }

    bool valid_map(const Map &map, size_t &encoded_size) {
      if(!valid_rect(map.bounds, map.infinite) || !map.projection.valid() || unsigned(map.render_order) > 3 ||
         !projected_rect_valid(map.projection, map.bounds) || !valid_text(map.metadata) ||
         map.layers.size() > MapCodecLimits::max_layers || map.layer_order.size() != map.layers.size() ||
         map.tilesets.size() > MapCodecLimits::max_tilesets) return false;
      encoded_size = 68 + map.metadata.size();
      uint64_t previous_end = 0;
      std::vector<const MapTileset *> ranges;
      ranges.reserve(map.tilesets.size());
      for(const auto &set : map.tilesets) {
        if(set.source.empty() || !valid_text(set.source) || !valid_text(set.metadata)) return false;
        if(!set.tile_count) {
          // Metadata-only empty binding reserves no IDs.
          if(set.first_ref) return false;
        } else {
          const uint64_t end = uint64_t(set.first_ref) + set.tile_count;
          if(!set.first_ref || set.first_ref < previous_end || end > uint64_t(UINT32_MAX) + 1) return false;
          previous_end = end;
          ranges.push_back(&set);
        }
        encoded_size += 16 + set.source.size() + set.metadata.size();
        if(encoded_size > MapCodecLimits::max_bytes) return false;
      }
      const auto valid_ref = [&](TileRef ref) {
        if(!ref || map.tilesets.empty()) return true;
        auto it = std::upper_bound(ranges.begin(), ranges.end(), ref,
          [](TileRef ref, const MapTileset *set) { return ref < set->first_ref; });
        if(it == ranges.begin()) return false;
        --it;
        return uint64_t(ref) - (*it)->first_ref < (*it)->tile_count;
      };
      uint64_t cell_count = 0, chunk_count = 0;
      std::set<std::string_view> names;
      std::vector<int32_t> ancestors;
      for(size_t i = 0; i < map.layer_order.size(); ++i) {
        const auto &key = map.layer_order[i];
        const auto found = map.layers.find(key);
        if(key.empty() || !valid_text(key) || !names.insert(key).second || found == map.layers.end()) return false;
        const auto &layer = found->second;
        if(!valid_text(layer.name) || !valid_text(layer.metadata) || !valid_text(layer.blend_mode) || layer.blend_mode.empty() ||
           unsigned(layer.kind) > unsigned(MapLayerKind::Group) || layer.parent < -1 || layer.parent >= int32_t(i) ||
           !std::isfinite(layer.opacity) || layer.opacity < 0 || layer.opacity > 1 ||
           !std::isfinite(layer.offset.x) || !std::isfinite(layer.offset.y) ||
           !std::isfinite(layer.parallax.x) || !std::isfinite(layer.parallax.y)) return false;
        while(!ancestors.empty() && ancestors.back() != layer.parent) ancestors.pop_back();
        if(layer.parent >= 0 && ancestors.empty()) return false;
        if(layer.kind == MapLayerKind::Group) ancestors.push_back(int32_t(i));
        if((!layer.tiles.empty() && (map.infinite || !layer.chunks.empty() || layer.tiles.size() != area(map.bounds))) ||
           (layer.kind != MapLayerKind::Tile && (!layer.tiles.empty() || !layer.chunks.empty()))) return false;
        encoded_size += 60 + key.size() + layer.name.size() + layer.blend_mode.size() + layer.metadata.size();
        const auto plane = [&](const std::vector<TileRef> &tiles, const std::vector<uint8_t> &transforms) {
          cell_count += tiles.size();
          if(cell_count > MapCodecLimits::max_cells || transforms.size() != tiles.size()) return false;
          const uint8_t max_transform = map.projection.kind == MapProjectionKind::Hexagonal ? 15 : 7;
          for(size_t j = 0; j < tiles.size(); ++j) if(!valid_ref(tiles[j]) || transforms[j] > max_transform) return false;
          encoded_size += tiles.size() * 5;
          return encoded_size <= MapCodecLimits::max_bytes;
        };
        if(!plane(layer.tiles, layer.transforms)) return false;
        chunk_count += layer.chunks.size();
        if(chunk_count > MapCodecLimits::max_chunks) return false;
        // Sweep line: no quadratic pair scan for valid large sparse maps.
        std::vector<const MapChunk *> sorted;
        sorted.reserve(layer.chunks.size());
        for(const auto &chunk : layer.chunks) {
          if(!valid_rect(chunk.bounds) || !projected_rect_valid(map.projection, chunk.bounds) ||
             area(chunk.bounds) != chunk.tiles.size() || !plane(chunk.tiles, chunk.transforms)) return false;
          encoded_size += 16;
          sorted.push_back(&chunk);
        }
        std::sort(sorted.begin(), sorted.end(), [](const MapChunk *a, const MapChunk *b) {
          return a->bounds.y < b->bounds.y;
        });
        std::multimap<int64_t, const MapChunk *> ending;
        std::map<int32_t, const MapChunk *> active;
        for(const auto *chunk : sorted) {
          while(!ending.empty() && ending.begin()->first <= chunk->bounds.y) {
            active.erase(ending.begin()->second->bounds.x); ending.erase(ending.begin());
          }
          auto next = active.lower_bound(chunk->bounds.x);
          if(next != active.end() && int64_t(chunk->bounds.x) + chunk->bounds.w > next->first) return false;
          if(next != active.begin()) {
            const auto &before = std::prev(next)->second->bounds;
            if(int64_t(before.x) + before.w > chunk->bounds.x) return false;
          }
          active.emplace(chunk->bounds.x, chunk);
          ending.emplace(int64_t(chunk->bounds.y) + chunk->bounds.h, chunk);
        }
      }
      return encoded_size <= MapCodecLimits::max_bytes;
    }
  }

  std::unique_ptr<Map> load_tiled_map(const uint8_t *data, std::size_t size) {
    if(!data || size < 8 || size > MapCodecLimits::max_bytes || std::memcmp(data, "BTMP", 4)) return nullptr;
    Reader reader{data + 4, size - 4};
    const auto version = reader.word(2);
    if(version < 1 || version > 3) return nullptr;
    auto map = std::make_unique<Map>(Rect{});
    uint32_t layers;
    uint64_t total_cells = 0, total_chunks = 0;
    if(version < 3) {
      const auto width = reader.word(2), height = reader.word(2);
      layers = reader.word(2);
      if(!width || !height || !layers || layers > MapCodecLimits::max_layers) return nullptr;
      map->bounds = {0, 0, int32_t(width), int32_t(height)};
      total_cells = uint64_t(width) * height * layers;
      if(total_cells > MapCodecLimits::max_cells) return nullptr;
      map->flags.resize(size_t(width) * height);
    } else {
      const auto order = reader.word(2);
      if(order > 3) return nullptr;
      map->render_order = MapRenderOrder(order);
      map->bounds = reader.rect();
      map->projection.cell_width = int(reader.word()); map->projection.cell_height = int(reader.word());
      map->projection.kind = MapProjectionKind(reader.word(1));
      map->projection.stagger_axis = MapStaggerAxis(reader.word(1));
      map->projection.stagger_index = MapStaggerIndex(reader.word(1));
      const auto infinite = reader.word(1);
      if(infinite > 1) return nullptr;
      map->infinite = infinite != 0;
      map->projection.hex_side_length = int(reader.word());
      map->projection.origin.x = reader.signed_word(); map->projection.origin.y = reader.signed_word();
      map->projection.skew_x = reader.real(); map->projection.skew_y = reader.real();
      if(!reader.ok || !valid_rect(map->bounds, map->infinite) || !map->projection.valid()) return nullptr;
      map->metadata = reader.text();
      const auto sets = reader.word();
      if(sets > MapCodecLimits::max_tilesets || sets > reader.left / 16) return nullptr;
      map->tilesets.reserve(sets);
      for(uint32_t i = 0; i < sets && reader.ok; ++i) {
        MapTileset set;
        set.first_ref = reader.word(); set.tile_count = reader.word();
        set.source = reader.text(); set.metadata = reader.text(); map->tilesets.push_back(std::move(set));
      }
      layers = reader.word();
      if(layers > MapCodecLimits::max_layers || layers > reader.left / 56) return nullptr;
    }
    map->layer_order.reserve(layers);
    for(uint32_t i = 0; i < layers && reader.ok; ++i) {
      std::string key;
      MapLayer layer;
      layer.map = map.get();
      if(version < 3) {
        const auto count = reader.word(1);
        if(!count || count > reader.left || std::memchr(reader.data, 0, count) || !valid_utf8(reader.data, count)) return nullptr;
        key.assign(reinterpret_cast<const char *>(reader.data), count);
        reader.data += count; reader.left -= count;
        layer.name = key; layer.layer = version == 2 ? reader.signed_word() : int32_t(layers - i);
        if(!reader.cells(uint32_t(area(map->bounds)), layer.tiles, layer.transforms, true)) return nullptr;
      } else {
        key = reader.text(); layer.name = reader.text(); layer.layer = reader.signed_word(); layer.parent = reader.signed_word();
        layer.kind = MapLayerKind(reader.word(1));
        const auto visible = reader.word(1), locked = reader.word(1), reserved = reader.word(1);
        if(visible > 1 || locked > 1 || reserved) return nullptr;
        layer.visible = visible != 0; layer.locked = locked != 0;
        layer.opacity = reader.real(); layer.offset.x = reader.real(); layer.offset.y = reader.real();
        layer.parallax.x = reader.real(); layer.parallax.y = reader.real(); layer.tint = reader.word();
        layer.blend_mode = reader.text(); layer.metadata = reader.text();
        const auto dense = reader.word();
        total_cells += dense;
        if(total_cells > MapCodecLimits::max_cells || !reader.cells(dense, layer.tiles, layer.transforms)) return nullptr;
        const auto chunks = reader.word();
        total_chunks += chunks;
        if(total_chunks > MapCodecLimits::max_chunks || chunks > reader.left / 21) return nullptr;
        layer.chunks.reserve(chunks);
        for(uint32_t j = 0; j < chunks && reader.ok; ++j) {
          MapChunk chunk; chunk.bounds = reader.rect();
          const auto count = area(chunk.bounds);
          total_cells += count;
          if(!valid_rect(chunk.bounds) || total_cells > MapCodecLimits::max_cells ||
             !reader.cells(uint32_t(count), chunk.tiles, chunk.transforms)) return nullptr;
          layer.chunks.push_back(std::move(chunk));
        }
      }
      if(!reader.ok || key.empty() || !map->layers.emplace(key, std::move(layer)).second) return nullptr;
      map->layer_order.push_back(std::move(key));
    }
    size_t encoded_size;
    if(!reader.ok || reader.left || !valid_map(*map, encoded_size)) return nullptr;
    if(version == 3 && !map->infinite && area(map->bounds) <= MapCodecLimits::max_cells)
      map->flags.resize(size_t(area(map->bounds)));
    for(auto &entry : map->layers) entry.second.prepare_draw_order();
    return map;
  }

  std::vector<uint8_t> write_map(const Map &map) {
    size_t size;
    if(!valid_map(map, size)) return {};
    Writer writer; writer.bytes.reserve(size);
    writer.bytes[6] = uint8_t(map.render_order);
    writer.rect(map.bounds); writer.word(uint32_t(map.projection.cell_width)); writer.word(uint32_t(map.projection.cell_height));
    writer.word(unsigned(map.projection.kind), 1); writer.word(unsigned(map.projection.stagger_axis), 1);
    writer.word(unsigned(map.projection.stagger_index), 1); writer.word(map.infinite, 1);
    writer.word(uint32_t(map.projection.hex_side_length));
    writer.word(uint32_t(map.projection.origin.x)); writer.word(uint32_t(map.projection.origin.y));
    writer.real(map.projection.skew_x); writer.real(map.projection.skew_y); writer.text(map.metadata);
    writer.word(uint32_t(map.tilesets.size()));
    for(const auto &set : map.tilesets) {
      writer.word(set.first_ref); writer.word(set.tile_count); writer.text(set.source); writer.text(set.metadata);
    }
    writer.word(uint32_t(map.layer_order.size()));
    for(const auto &key : map.layer_order) {
      const auto &layer = map.layers.at(key);
      writer.text(key); writer.text(layer.name); writer.word(uint32_t(layer.layer)); writer.word(uint32_t(layer.parent));
      writer.word(unsigned(layer.kind), 1); writer.word(layer.visible, 1); writer.word(layer.locked, 1); writer.word(0, 1);
      writer.real(layer.opacity); writer.real(layer.offset.x); writer.real(layer.offset.y);
      writer.real(layer.parallax.x); writer.real(layer.parallax.y); writer.word(layer.tint);
      writer.text(layer.blend_mode); writer.text(layer.metadata);
      writer.word(uint32_t(layer.tiles.size())); writer.cells(layer.tiles, layer.transforms);
      writer.word(uint32_t(layer.chunks.size()));
      for(const auto &chunk : layer.chunks) { writer.rect(chunk.bounds); writer.cells(chunk.tiles, chunk.transforms); }
    }
    return std::move(writer.bytes);
  }

  bool Map::set_tile(const std::string &key, Point cell, TileRef tile, uint8_t transform) {
    if(transform > (projection.kind == MapProjectionKind::Hexagonal ? 15 : 7)) return false;
    if(tile && !tilesets.empty()) {
      const auto set = std::find_if(tilesets.begin(), tilesets.end(), [tile](const MapTileset &set) {
        return set.tile_count && tile >= set.first_ref && uint64_t(tile) - set.first_ref < set.tile_count;
      });
      if(set == tilesets.end()) return false;
    }
    const auto found = layers.find(key);
    if(found == layers.end() || found->second.kind != MapLayerKind::Tile) return false;
    auto &layer = found->second;
    const auto set = [&](Rect bounds, auto &tiles, auto &transforms) {
      if(!contains(bounds, cell)) return false;
      const auto index = index_at(bounds, cell);
      if(index >= tiles.size() || index >= transforms.size()) return false;
      tiles[index] = tile; transforms[index] = transform; return true;
    };
    if(!layer.tiles.empty()) return set(bounds, layer.tiles, layer.transforms);
    for(auto &chunk : layer.chunks) if(contains(chunk.bounds, cell)) return set(chunk.bounds, chunk.tiles, chunk.transforms);
    if(!infinite) return false;
    if(!tile && !transform) return true;
    if(!valid_rect({cell.x, cell.y, 1, 1}) || !projected_rect_valid(projection, {cell.x, cell.y, 1, 1})) return false;
    uint64_t cells = 0, chunks = 0;
    for(const auto &entry : layers) {
      cells += entry.second.tiles.size(); chunks += entry.second.chunks.size();
      for(const auto &chunk : entry.second.chunks) cells += chunk.tiles.size();
    }
    if(cells >= MapCodecLimits::max_cells || chunks >= MapCodecLimits::max_chunks) return false;
    // Painting outside existing chunks adds one bounded cell, not a huge dense extent.
    layer.chunks.push_back({{cell.x, cell.y, 1, 1}, {tile}, {transform}});
    layer.prepare_draw_order();
    return true;
  }

  std::string_view scene_map_path(std::string_view scene) {
    const auto first_break = scene.find('\n');
    if (first_break == std::string_view::npos)
      return {};

    auto without_cr = [](std::string_view line) {
      if (!line.empty() && line.back() == '\r')
        line.remove_suffix(1);
      return line;
    };
    auto header = without_cr(scene.substr(0, first_break));
    const auto space = [](char value) { return value == ' ' || value == '\t'; };
    if(header.size() < 6 || header.substr(0, 5) != "scene" || !space(header[5])) return {};
    header.remove_prefix(5);
    while(!header.empty() && space(header.front())) header.remove_prefix(1);
    if(header.size() < 2 || header.front() != '1' || !space(header[1])) return {};
    header.remove_prefix(1);
    while(!header.empty() && space(header.front())) header.remove_prefix(1);
    if(header.empty() || header.front() == '#') return {};

    scene.remove_prefix(first_break + 1);
    const auto marker = without_cr(scene.substr(0, scene.find('\n')));
    constexpr std::string_view prefix = "# blit-map ";
    if (marker.substr(0, prefix.size()) != prefix)
      return {};
    return marker.substr(prefix.size());
  }


  void Map::add_layer(std::string name, std::vector<TileRef> tiles) {
    const auto inserted = layers.try_emplace(name);
    auto &layer = inserted.first->second;
    layer.map = this; layer.name = name; layer.tiles = std::move(tiles);
    layer.transforms.resize(layer.tiles.size());
    if(inserted.second) layer_order.push_back(std::move(name));
    layer.prepare_draw_order();
  }

  void Map::add_layer(std::string name, const std::vector<uint8_t> &tiles) {
    add_layer(std::move(name), std::vector<TileRef>(tiles.begin(), tiles.end()));
  }

  Map::Map(Rect bounds) : bounds(bounds) {
    if(valid_rect(bounds, true) && area(bounds) <= MapCodecLimits::max_cells) flags.resize(size_t(area(bounds)));
  }

  bool Map::set_tile_size(int size) { return set_cell_size({size, size}); }

  bool Map::set_cell_size(Size size) {
    auto candidate = projection;
    candidate.cell_width = size.w; candidate.cell_height = size.h;
    if(!candidate.valid() || !projected_rect_valid(candidate, bounds)) return false;
    std::vector<std::pair<MapLayer *, std::vector<MapDrawCell>>> prepared;
    for(auto &entry : layers) {
      auto &layer = entry.second;
      for(const auto &chunk : layer.chunks) if(!projected_rect_valid(candidate, chunk.bounds)) return false;
      const bool needs_cache = (candidate.kind != MapProjectionKind::Orthogonal || !layer.chunks.empty()) &&
                               (!layer.tiles.empty() || !layer.chunks.empty());
      if(needs_cache || !layer.draw_cells.empty()) {
        if(prepared.empty()) prepared.reserve(layers.size());
        prepared.emplace_back(&layer, std::vector<MapDrawCell>{});
        detail::prepare_map_draw_order(prepared.back().second, layer, candidate, render_order);
      }
    }
    projection = candidate;
    for(auto &cache : prepared) cache.first->draw_cells.swap(cache.second);
    return true;
  }

  Rect Map::pixel_bounds() const {
    auto pixels = projection.bounds(bounds);
    if(!infinite) return pixels;
    bool any = !pixels.empty();
    for(const auto &entry : layers) for(const auto &chunk : entry.second.chunks) {
      const auto next = projection.bounds(chunk.bounds);
      if(!any) { pixels = next; any = true; continue; }
      const auto x = std::min(pixels.x, next.x), y = std::min(pixels.y, next.y);
      const auto r = std::max(int64_t(pixels.x) + pixels.w, int64_t(next.x) + next.w);
      const auto b = std::max(int64_t(pixels.y) + pixels.h, int64_t(next.y) + next.h);
      pixels = {x, y, int32_t(std::min<int64_t>(INT32_MAX, r - x)), int32_t(std::min<int64_t>(INT32_MAX, b - y))};
    }
    return pixels;
  }

  MapCellBounds Map::visible_cells(MapProjectionRect viewport, MapProjectionPoint art_overhang, MapProjectionPoint anchor_offset) const {
    const auto cells = projection.visible_cells(viewport, art_overhang, anchor_offset);
    return infinite ? cells : cells.intersection(bounds);
  }

  int32_t Map::tile_index(Point cell) const {
    if(!contains(bounds, cell)) return -1;
    const uint64_t index = uint64_t(int64_t(cell.y) - bounds.y) * uint32_t(bounds.w) + uint64_t(int64_t(cell.x) - bounds.x);
    return index <= INT32_MAX ? int32_t(index) : -1;
  }

  void MapLayer::add_flags(TileRef tile, uint8_t flags) {
    if(!flags) return;
    for(size_t i = 0; i < tiles.size() && i < map->flags.size(); ++i)
      if(tiles[i] == tile) map->flags[i] |= flags;
    for(auto &chunk : chunks) {
      if(std::find(chunk.tiles.begin(), chunk.tiles.end(), tile) == chunk.tiles.end()) continue;
      if(chunk.flags.empty()) chunk.flags.resize(chunk.tiles.size());
      for(size_t i = 0; i < chunk.tiles.size(); ++i) if(chunk.tiles[i] == tile) {
        chunk.flags[i] |= flags;
        const Point cell(int32_t(int64_t(chunk.bounds.x) + int64_t(i % size_t(chunk.bounds.w))),
                         int32_t(int64_t(chunk.bounds.y) + int64_t(i / size_t(chunk.bounds.w))));
        const auto index = map->tile_index(cell);
        if(index >= 0 && size_t(index) < map->flags.size()) map->flags[size_t(index)] |= flags;
      }
    }
  }

  void MapLayer::mipmap_texture_span(Surface *dest, Point s, uint16_t c, Surface *sprites, Vec2 swc, Vec2 ewc) {
    if(!c) return;
    dest->alpha = 255;
    if(sprites->mipmaps.empty() || (map->tile_size() % 2)) {
      texture_span(dest, s, c, sprites, swc, ewc);
      return;
    }
    // calculate the mipmap index to use for drawing
    float span_length = (ewc - swc).length();
    float mipmap = ((span_length / float(c)) / 2.0f);
    unsigned last = static_cast<unsigned>(std::min<std::size_t>(15, sprites->mipmaps.size() - 1));
    while(map->tile_size() % (1 << last)) --last;
    auto mipmap_index = static_cast<unsigned>(std::min(mipmap, float(last)));
    const uint8_t blend = (mipmap - floorf(mipmap)) * 255;
    texture_span(dest, s, c, sprites->mipmaps[mipmap_index], swc, ewc, mipmap_index);

    if (++mipmap_index <= last) {
      dest->alpha = blend;
      texture_span(dest, s, c, sprites->mipmaps[mipmap_index], swc, ewc, mipmap_index);
    }
  }

  void MapLayer::texture_span(Surface *dest, Point s, uint16_t c, Surface *sprites, Vec2 swc, Vec2 ewc, uint8_t mipmap_index) {
    BlitBlendFunc bbf = dest->bbf;

    const auto world = map->pixel_size();
    const int size = map->tile_size();
    if(!c || mipmap_index >= 16 || size % (1 << mipmap_index)) return;
    const int tile_size = size >> mipmap_index;
    const int count = atlas_tile_count(sprites->bounds.w, sprites->bounds.h, tile_size);
    if(!count) return;
    const int columns = sprites->bounds.w / tile_size;

    Vec2 wc = swc;
    Vec2 dwc = (ewc - swc) / float(c);
    for (int x = s.x; x < s.x + c; x++) {
      if (wc.x >= 0 && wc.x < world.w && wc.y >= 0 && wc.y < world.h) {
        const Point pixel(wc.x, wc.y);
        const Point pt(pixel.x / size, pixel.y / size);

        const int64_t tile_id = int64_t(tile_at(pt)) - 1;

        if (tile_id >= 0 && tile_id < count) {
          const Point sp(tile_id % columns * tile_size, tile_id / columns * tile_size);

          Point uv((pixel.x % size) >> mipmap_index, (pixel.y % size) >> mipmap_index);

          // apply uv transform for tile
          uint8_t transform = transform_at(pt);
          if (transform & 0b010) { uv.y = (tile_size - 1) - uv.y; }
          if (transform & 0b100) { uv.x = (tile_size - 1) - uv.x; }
          if (transform & 0b001) std::swap(uv.x, uv.y);

          Point t = sp + uv;

          bbf(sprites, sprites->offset(t), dest, dest->offset(x, s.y), 1, 1);
        }
      }

      wc += dwc;
    }
  }

  void MapLayer::add_flags(const std::vector<TileRef> &tiles, uint8_t flags) {
    for(auto tile : tiles) add_flags(tile, flags);
  }

  bool MapLayer::stores_cell(Point cell) const {
    if(!tiles.empty() && contains(map->bounds, cell)) return index_at(map->bounds, cell) < tiles.size();
    for(const auto &chunk : chunks) if(contains(chunk.bounds, cell)) return true;
    return false;
  }

  TileRef MapLayer::tile_at(Point cell) const {
    if(!tiles.empty() && contains(map->bounds, cell)) {
      const auto index = index_at(map->bounds, cell);
      return index < tiles.size() ? tiles[index] : 0;
    }
    for(const auto &chunk : chunks) if(contains(chunk.bounds, cell)) return chunk.tiles[index_at(chunk.bounds, cell)];
    return 0;
  }

  uint8_t MapLayer::transform_at(Point cell) const {
    if(!tiles.empty() && contains(map->bounds, cell)) {
      const auto index = index_at(map->bounds, cell);
      return index < transforms.size() ? transforms[index] : 0;
    }
    for(const auto &chunk : chunks) if(contains(chunk.bounds, cell)) {
      const auto index = index_at(chunk.bounds, cell);
      return index < chunk.transforms.size() ? chunk.transforms[index] : 0;
    }
    return 0;
  }

  uint8_t Map::get_flags(Point cell) const {
    const auto index = tile_index(cell);
    if(index >= 0 && size_t(index) < flags.size()) return flags[size_t(index)];
    uint8_t result = 0;
    for(const auto &entry : layers) for(const auto &chunk : entry.second.chunks)
      if(!chunk.flags.empty() && contains(chunk.bounds, cell)) result |= chunk.flags[index_at(chunk.bounds, cell)];
    return result;
  }

  bool Map::has_flag(Point cell, uint8_t flag) const { return (get_flags(cell) & flag) != 0; }

  void Map::tiles_in_rect(Rect viewport, std::function<void(Point)> visit) {
    const auto cells = visible_cells(viewport);
    if(!infinite) {
      for(int64_t y = cells.y; y < int64_t(cells.y) + cells.h; ++y)
        for(int64_t x = cells.x; x < int64_t(cells.x) + cells.w; ++x) visit({int32_t(x), int32_t(y)});
      return;
    }
    // Iterate stored cells only; sparse world extents never become dense work.
    for(const auto &entry : layers) for(const auto &chunk : entry.second.chunks) {
      const auto region = cells.intersection(chunk.bounds);
      for(int64_t y = region.y; y < int64_t(region.y) + region.h; ++y)
        for(int64_t x = region.x; x < int64_t(region.x) + region.w; ++x) visit({int32_t(x), int32_t(y)});
    }
  }
}
