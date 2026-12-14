#pragma once

namespace blit {
  inline MapProjectionPoint map_art_pivot(MapProjectionPoint box_size, MapProjectionPoint art_size,
                                          MapProjectionPoint alignment, MapProjectionPoint offset) {
    if(box_size.x <= 0 || box_size.y <= 0) box_size = art_size;
    return {alignment.x * box_size.x - (box_size.x - art_size.x) * detail::map_half - offset.x,
            alignment.y * box_size.y - (box_size.y - art_size.y) * detail::map_half - offset.y};
  }

  inline MapProjectionPoint map_tile_position(const MapProjection &projection, Point cell, MapProjectionPoint art_size,
                                              MapProjectionPoint offset, MapProjectionPoint box_size) {
    const auto origin = projection.cell_to_world_precise(cell.x, cell.y);
    const auto pivot = map_art_pivot(box_size, art_size,
      {projection.kind == MapProjectionKind::Isometric ? detail::map_half : 0, 1}, offset);
    return {origin.x - pivot.x, origin.y + projection.cell_height - pivot.y};
  }

  inline MapProjectionPoint map_art_overhang(MapProjectionPoint art_size, MapProjectionPoint offset, MapProjectionPoint box_size) {
    if(box_size.x <= 0 || box_size.y <= 0) box_size = art_size;
    const double radius = std::hypot(art_size.x, art_size.y) * detail::map_half;
    return {std::abs(offset.x) + box_size.x * detail::map_half + radius,
            std::abs(offset.y) + box_size.y * detail::map_half + radius};
  }

  inline Rect map_tile_rect(const MapProjection &projection, Point cell, Size art_size, Point offset) {
    if(art_size.w <= 0 || art_size.h <= 0) return {};
    const auto p = map_tile_position(projection, cell, art_size, offset);
    const auto x = int32_t(std::clamp(std::floor(p.x), double(INT32_MIN), double(INT32_MAX)));
    const auto y = int32_t(std::clamp(std::floor(p.y), double(INT32_MIN), double(INT32_MAX)));
    return {x, y, int32_t(std::clamp<double>(std::ceil(p.x + art_size.w) - x, 0, double(INT32_MAX))),
                  int32_t(std::clamp<double>(std::ceil(p.y + art_size.h) - y, 0, double(INT32_MAX)))};
  }

  namespace detail {
    inline Rect map_view_clip(Rect clip, Point destination, MapProjectionRect viewport) {
      const auto left = std::max<int32_t>(clip.x, destination.x), top = std::max<int32_t>(clip.y, destination.y);
      const double right = std::min(double(clip.x) + clip.w, double(destination.x) + viewport.w);
      const double bottom = std::min(double(clip.y) + clip.h, double(destination.y) + viewport.h);
      if(right <= left || bottom <= top) return {left, top, 0, 0};
      return {left, top, int32_t(std::ceil(right) - left), int32_t(std::ceil(bottom) - top)};
    }

    inline std::array<double, 6> map_art_matrix(MapProjectionPoint anchor, MapProjectionPoint pivot, MapProjectionPoint size,
                                               uint8_t transform, bool hexagonal, double degrees, double scale) {
      constexpr double radians = 0.017453292519943295769L;
      const double angle = degrees * radians, c = std::cos(angle), s = std::sin(angle);
      const double rotation = hexagonal ? ((transform & 1 ? 60 : 0) + (transform & 8 ? 120 : 0)) * radians : 0;
      const double hc = std::cos(rotation), hs = std::sin(rotation);
      const auto forward = [&](double x, double y) {
        if(hexagonal) { const auto xx = x * hc - y * hs; y = x * hs + y * hc; x = xx; }
        else if(transform & 1) std::swap(x, y);
        if(transform & 4) x = -x;
        if(transform & 2) y = -y;
        x += size.x * detail::map_half - pivot.x; y += size.y * detail::map_half - pivot.y;
        x *= scale; y *= scale;
        return MapProjectionPoint{anchor.x + x * c - y * s, anchor.y + x * s + y * c};
      };
      const auto p0 = forward(-size.x * detail::map_half, -size.y * detail::map_half);
      const auto p1 = forward(size.x * detail::map_half, -size.y * detail::map_half);
      const auto p3 = forward(-size.x * detail::map_half, size.y * detail::map_half);
      return {p1.x - p0.x, p1.y - p0.y, p3.x - p0.x, p3.y - p0.y, p0.x, p0.y};
    }
    inline std::array<MapProjectionPoint, 4> map_art_corners(const std::array<double, 6> &m) {
      return {MapProjectionPoint{m[4], m[5]}, {m[4] + m[0], m[5] + m[1]},
              {m[4] + m[0] + m[2], m[5] + m[1] + m[3]}, {m[4] + m[2], m[5] + m[3]}};
    }
  }

  /// UV order is top-left, top-right, bottom-right, bottom-left, including reflections.
  inline std::array<Vec2, 4> map_art_quad(MapProjectionPoint anchor, MapProjectionPoint pivot, MapProjectionPoint size,
                                        uint8_t transform, bool hexagonal, double degrees = 0, double scale = 1) {
    const auto corners = detail::map_art_corners(detail::map_art_matrix(anchor, pivot, size, transform, hexagonal, degrees, scale));
    std::array<Vec2, 4> result;
    for(unsigned i = 0; i < 4; ++i) result[i] = Vec2(float(corners[i].x), float(corners[i].y));
    return result;
  }

  /// Anchor is the destination of pivot (in drawn, unrotated pixels). Flag transforms
  /// act about the art centre; object rotation then acts about the chosen pivot.
  inline void draw_map_art(Surface &dest, const MapTileArt &art, MapProjectionPoint anchor, MapProjectionPoint pivot,
                           MapProjectionPoint draw_size, uint8_t transform, bool hexagonal, double degrees, double scale,
                           MapArtPixelWriter writer, void *writer_context) {
    if(!art.surface || art.source.empty() || draw_size.x <= 0 || draw_size.y <= 0 ||
       !std::isfinite(draw_size.x) || !std::isfinite(draw_size.y) ||
       !std::isfinite(anchor.x) || !std::isfinite(anchor.y) || !std::isfinite(pivot.x) ||
       !std::isfinite(pivot.y) || !std::isfinite(degrees) || !std::isfinite(scale) || scale <= 0 || art.source.x < 0 || art.source.y < 0 ||
       int64_t(art.source.x) + art.source.w > art.surface->bounds.w ||
       int64_t(art.source.y) + art.source.h > art.surface->bounds.h) return;
    const double left = double(anchor.x) - pivot.x, top = double(anchor.y) - pivot.y;
    // A translated 1:1 image snaps its position before the exact copy, as opposed
    // to resizing (where coverage is rounded but source coordinates remain affine).
    if(!transform && degrees == 0 && scale == 1 &&
       draw_size.x == art.source.w && draw_size.y == art.source.h) {
      const double x = std::round(left), y = std::round(top);
      if(!writer && x >= INT32_MIN && y >= INT32_MIN && x + art.source.w <= INT32_MAX && y + art.source.h <= INT32_MAX) {
        dest.blit(art.surface, art.source, {int32_t(x), int32_t(y)}, 0);
        return;
      }
      anchor = {x + pivot.x, y + pivot.y};
    }
    const auto matrix = detail::map_art_matrix(anchor, pivot, draw_size, transform, hexagonal, degrees, scale);
    const auto corners = detail::map_art_corners(matrix);
    const double determinant = matrix[0] * matrix[3] - matrix[1] * matrix[2];
    if(!std::isfinite(determinant) || determinant == 0) return;
    double x0 = (std::numeric_limits<double>::max)(), y0 = x0, x1 = -x0, y1 = -x0;
    for(const auto &p : corners) {
      x0 = std::min(x0, double(p.x)); x1 = std::max(x1, double(p.x));
      y0 = std::min(y0, double(p.y)); y1 = std::max(y1, double(p.y));
    }
    // Axis-aligned aliased image coverage rounds destination edges independently.
    // Sampling still uses the original affine transform and clamps the covered edge:
    // a last pixel whose centre is exactly on the fractional bottom/right is not a hole.
    // This is the nearest-image contract used by Qt's drawImage scale fallback.
    const bool axis_aligned = (matrix[1] == 0 && matrix[2] == 0) || (matrix[0] == 0 && matrix[3] == 0);
    const double coverage_x0 = axis_aligned ? std::round(x0) : std::floor(x0);
    const double coverage_y0 = axis_aligned ? std::round(y0) : std::floor(y0);
    const double coverage_x1 = axis_aligned ? std::round(x1) : std::ceil(x1);
    const double coverage_y1 = axis_aligned ? std::round(y1) : std::ceil(y1);
    const int begin_x = int(std::max<double>(std::max<int32_t>(0, dest.clip.x), std::min<double>(dest.bounds.w, coverage_x0)));
    const int begin_y = int(std::max<double>(std::max<int32_t>(0, dest.clip.y), std::min<double>(dest.bounds.h, coverage_y0)));
    const int end_x = int(std::min<double>(std::min<int64_t>(dest.bounds.w, int64_t(dest.clip.x) + dest.clip.w), std::max<double>(0, coverage_x1)));
    const int end_y = int(std::min<double>(std::min<int64_t>(dest.bounds.h, int64_t(dest.clip.y) + dest.clip.h), std::max<double>(0, coverage_y1)));
    // Nearest affine scanlines use the same 16.16 phase/increment convention as
    // bounded image fetch: quantize once at the clipped scanline start, then step.
    // This defines exact source-boundary ties without a floating coverage epsilon.
    const double sample_step_x = detail::map_sample_fixed(matrix[3] / determinant * art.source.w);
    const double sample_step_y = detail::map_sample_fixed(-matrix[1] / determinant * art.source.h);
    for(int y = begin_y; y < end_y; ++y) {
      const double initial_x = begin_x + detail::map_half - matrix[4], initial_y = y + detail::map_half - matrix[5];
      double source_x = detail::map_sample_fixed((matrix[3] * initial_x - matrix[2] * initial_y) / determinant * art.source.w);
      double source_y = detail::map_sample_fixed((matrix[0] * initial_y - matrix[1] * initial_x) / determinant * art.source.h);
      for(int x = begin_x; x < end_x; ++x, source_x += sample_step_x, source_y += sample_step_y) {
        double sampled_x, sampled_y;
        if(axis_aligned) {
          sampled_x = detail::map_sample_index(source_x, art.source.w);
          sampled_y = detail::map_sample_index(source_y, art.source.h);
        } else {
          const double dx = x + detail::map_half - matrix[4], dy = y + detail::map_half - matrix[5];
          const double u = (matrix[3] * dx - matrix[2] * dy) / determinant;
          const double v = (matrix[0] * dy - matrix[1] * dx) / determinant;
          if(u < 0 || u >= 1 || v < 0 || v >= 1) continue;
          sampled_x = std::floor(u * art.source.w);
          sampled_y = std::floor(v * art.source.h);
        }
        const Point sample(art.source.x + int(std::clamp<double>(sampled_x, 0, art.source.w - 1)),
                           art.source.y + int(std::clamp<double>(sampled_y, 0, art.source.h - 1)));
        if(writer) writer(writer_context, dest, {x, y}, art.surface->get_pixel(sample));
        else dest.bbf(art.surface, art.surface->offset(sample), &dest, dest.offset(x, y), 1, 1);
      }
    }
  }

  namespace detail {
    inline void prepare_map_draw_order(std::vector<MapDrawCell> &output, const MapLayer &layer,
                                       const MapProjection &projection, MapRenderOrder order) {
      output.clear();
      if(projection.kind == MapProjectionKind::Orthogonal && layer.chunks.empty()) return;
      const auto append = [&](Rect bounds, uint32_t chunk, size_t count) {
        for(size_t index = 0; index < count; ++index) {
          const Point cell(int32_t(int64_t(bounds.x) + int64_t(index % size_t(bounds.w))),
                           int32_t(int64_t(bounds.y) + int64_t(index / size_t(bounds.w))));
          // Art is bottom-anchored at the projected cell origin, not its skewed centre.
          const double depth = projection.cell_to_world_precise(cell.x, cell.y).y + projection.cell_height;
          output.push_back({cell, chunk, uint32_t(index), depth});
        }
      };
      size_t count = layer.tiles.size();
      for(const auto &chunk : layer.chunks) count += chunk.tiles.size();
      output.reserve(count);
      if(!layer.tiles.empty()) append(layer.map->bounds, UINT32_MAX, layer.tiles.size());
      for(size_t i = 0; i < layer.chunks.size(); ++i) append(layer.chunks[i].bounds, uint32_t(i), layer.chunks[i].tiles.size());
      const bool orthogonal = projection.kind == MapProjectionKind::Orthogonal;
      const bool reverse_x = orthogonal && ((unsigned(order) & 2) != 0);
      const bool reverse_y = orthogonal && ((unsigned(order) & 1) != 0);
      std::sort(output.begin(), output.end(), [&](const MapDrawCell &a, const MapDrawCell &b) {
        if(a.depth != b.depth) return a.depth < b.depth;
        const auto ax = projection.cell_center_precise(a.cell).x, bx = projection.cell_center_precise(b.cell).x;
        if(ax != bx) return reverse_x != reverse_y ? ax > bx : ax < bx;
        return a.cell.y != b.cell.y ? a.cell.y < b.cell.y : a.cell.x < b.cell.x;
      });
    }
  }

  inline void MapLayer::prepare_draw_order() {
    if(map) detail::prepare_map_draw_order(draw_cells, *this, map->projection, map->render_order);
  }

  template<class Visit>
  inline void MapLayer::for_each_visible_tile(MapProjectionRect viewport, MapProjectionPoint overhang, Visit &&visit) const {
    if(!map || viewport.empty() || kind != MapLayerKind::Tile) return;
    const auto candidates = map->visible_cells(viewport, overhang, {0, double(map->projection.cell_height)});
    const bool orthogonal = map->projection.kind == MapProjectionKind::Orthogonal;
    const bool reverse_x = orthogonal && ((unsigned(map->render_order) & 2) != 0);
    const bool reverse_y = orthogonal && ((unsigned(map->render_order) & 1) != 0);
    const auto inside = [](MapCellBounds r, Point p) {
      return p.x >= r.x && p.y >= r.y && int64_t(p.x) < int64_t(r.x) + r.w && int64_t(p.y) < int64_t(r.y) + r.h;
    };
    if(!draw_cells.empty()) {
      const double top = double(viewport.y) - std::max(overhang.y, double(map->projection.cell_height));
      const double bottom = double(viewport.y) + viewport.h + std::max(overhang.y, double(map->projection.cell_height));
      auto begin = std::lower_bound(draw_cells.begin(), draw_cells.end(), top,
        [](const MapDrawCell &cell, double depth) { return cell.depth < depth; });
      const auto end = std::upper_bound(begin, draw_cells.end(), bottom,
        [](double depth, const MapDrawCell &cell) { return depth < cell.depth; });
      const auto emit = [&](const MapDrawCell &cell) {
        if(!inside(candidates, cell.cell)) return;
        const auto &refs = cell.chunk == UINT32_MAX ? tiles : chunks[cell.chunk].tiles;
        const auto &bits = cell.chunk == UINT32_MAX ? transforms : chunks[cell.chunk].transforms;
        const auto ref = refs[cell.index];
        if(ref) visit(cell.cell, ref, cell.index < bits.size() ? bits[cell.index] : uint8_t(0), map->cell_rect(cell.cell));
      };
      if(reverse_y) { auto it = end; while(it != begin) emit(*--it); }
      else for(auto it = begin; it != end; ++it) emit(*it);
      return;
    }
    const auto region = [&](Rect bounds, const auto &refs, const auto &bits) {
      const int64_t left = std::max<int64_t>(candidates.x, bounds.x), top = std::max<int64_t>(candidates.y, bounds.y);
      const int64_t right = std::min(int64_t(candidates.x) + candidates.w, int64_t(bounds.x) + bounds.w);
      const int64_t bottom = std::min(int64_t(candidates.y) + candidates.h, int64_t(bounds.y) + bounds.h);
      if(left >= right || top >= bottom) return;
      const int64_t first_y = reverse_y ? bottom - 1 : top, end_y = reverse_y ? top - 1 : bottom;
      const int64_t first_x = reverse_x ? right - 1 : left, end_x = reverse_x ? left - 1 : right;
      for(int64_t y = first_y; y != end_y; y += reverse_y ? -1 : 1)
        for(int64_t x = first_x; x != end_x; x += reverse_x ? -1 : 1) {
        const size_t index = size_t(y - bounds.y) * bounds.w + size_t(x - bounds.x);
        if(index < refs.size() && refs[index]) {
          const Point cell{int32_t(x), int32_t(y)};
          visit(cell, refs[index], index < bits.size() ? bits[index] : uint8_t(0), map->cell_rect(cell));
        }
      }
    };
    if(!tiles.empty()) region(map->bounds, tiles, transforms);
    for(const auto &chunk : chunks) region(chunk.bounds, chunk.tiles, chunk.transforms);
  }

  inline void MapLayer::draw(Surface &dest, const std::vector<MapTileArt> &art, MapProjectionRect viewport,
                             Point destination, const TileFrameMap *frames) const {
    if(!map || viewport.empty()) return;
    const auto clip = dest.clip;
    dest.clip = detail::map_view_clip(clip, destination, viewport);
    if(!dest.clip.empty()) for_each_visible_tile(viewport, map->art_overhang, [&](Point cell, TileRef ref, uint8_t bits, Rect) {
      ref = frames ? (*frames)[ref] : ref;
      if(!ref) return;
      const auto found = std::lower_bound(art.begin(), art.end(), ref,
        [](const MapTileArt &tile, TileRef value) { return tile.ref < value; });
      if(found == art.end() || found->ref != ref) return;
      const auto &tile = *found;
      const auto size = tile.draw_size.x > 0 && tile.draw_size.y > 0 ? tile.draw_size : MapProjectionPoint(tile.source.size());
      const auto position = map_tile_position(map->projection, cell, size, tile.offset, tile.box_size);
      draw_map_art(dest, tile, {double(destination.x) + position.x - viewport.x,
                               double(destination.y) + position.y - viewport.y}, {}, size, bits,
                   map->projection.kind == MapProjectionKind::Hexagonal);
    });
    dest.clip = clip;
  }

  inline void MapLayer::draw(Surface &dest, Surface &atlas, MapProjectionRect viewport, Point destination, const TileFrameMap *frames) const {
    if(!map || viewport.empty()) return;
    const auto size = map->cell_size();
    if(size.w <= 0 || size.h <= 0 || atlas.bounds.w % size.w || atlas.bounds.h % size.h) return;
    const int columns = atlas.bounds.w / size.w, rows = atlas.bounds.h / size.h;
    if(!columns || !rows) return;
    const uint64_t count = uint64_t(columns) * rows;
    const auto clip = dest.clip;
    dest.clip = detail::map_view_clip(clip, destination, viewport);
    const auto reach = map_art_overhang(size);
    if(!dest.clip.empty()) for_each_visible_tile(viewport, reach, [&](Point cell, TileRef ref, uint8_t bits, Rect) {
      ref = frames ? (*frames)[ref] : ref;
      if(!ref || ref > count) return;
      const auto index = ref - 1;
      const MapTileArt art{&atlas, {int(index % columns) * size.w, int(index / columns) * size.h, size.w, size.h}, {}, {}};
      const auto position = map_tile_position(map->projection, cell, size);
      draw_map_art(dest, art, {double(destination.x) + position.x - viewport.x,
                              double(destination.y) + position.y - viewport.y}, {}, size, bits,
                   map->projection.kind == MapProjectionKind::Hexagonal);
    });
    dest.clip = clip;
  }
}
