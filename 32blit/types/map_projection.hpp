#pragma once

#include <array>
#include <cmath>
#include <limits>
#include "rect.hpp"
#include "vec2.hpp"
#include "tile_geometry.hpp"

namespace blit {
  enum class MapProjectionKind : uint8_t { Orthogonal, Isometric, Staggered, Hexagonal, Oblique };
  enum class MapStaggerAxis : uint8_t { X, Y };
  enum class MapStaggerIndex : uint8_t { Even, Odd };
  struct MapProjectionPoint {
    double x = 0, y = 0;
    constexpr MapProjectionPoint(double x = 0, double y = 0) : x(x), y(y) {}
    MapProjectionPoint(Vec2 point) : x(point.x), y(point.y) {}
    constexpr MapProjectionPoint(Point point) : x(point.x), y(point.y) {}
    constexpr MapProjectionPoint(Size size) : x(size.w), y(size.h) {}
  };

  struct MapProjectionRect {
    double x = 0, y = 0, w = 0, h = 0;
    constexpr MapProjectionRect(double x = 0, double y = 0, double w = 0, double h = 0) : x(x), y(y), w(w), h(h) {}
    constexpr MapProjectionRect(Rect rect) : x(rect.x), y(rect.y), w(rect.w), h(rect.h) {}
    bool empty() const {
      return !(w > 0 && h > 0) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w) || !std::isfinite(h);
    }
  };

  /// Half-open cell endpoints stay wide until intersected with actual storage.
  struct MapCellBounds {
    int64_t x = 0, y = 0, w = 0, h = 0;
    bool empty() const { return w <= 0 || h <= 0; }
    bool contains(Point cell) const {
      return cell.x >= x && cell.y >= y && int64_t(cell.x) < x + w && int64_t(cell.y) < y + h;
    }
    bool fits_cell_budget(uint64_t maximum) const {
      return empty() || uint64_t(w) <= maximum / uint64_t(h);
    }
    MapCellBounds intersection(Rect bounds) const {
      const auto left = std::max<int64_t>(x, bounds.x), top = std::max<int64_t>(y, bounds.y);
      const auto right = std::min(x + w, int64_t(bounds.x) + bounds.w);
      const auto bottom = std::min(y + h, int64_t(bounds.y) + bounds.h);
      return {left, top, std::max<int64_t>(0, right - left), std::max<int64_t>(0, bottom - top)};
    }
  };

  struct MapProjection {
    MapProjectionKind kind = MapProjectionKind::Orthogonal;
    int cell_width = default_tile_size, cell_height = default_tile_size;
    MapStaggerAxis stagger_axis = MapStaggerAxis::Y;
    MapStaggerIndex stagger_index = MapStaggerIndex::Odd;
    int hex_side_length = 0;
    Point origin{};
    float skew_x = 0, skew_y = 0;

    bool valid() const {
      if(!valid_tile_size(cell_width) || !valid_tile_size(cell_height) ||
         unsigned(kind) > unsigned(MapProjectionKind::Oblique) || unsigned(stagger_axis) > 1 ||
         unsigned(stagger_index) > 1 || !std::isfinite(skew_x) || !std::isfinite(skew_y)) return false;
      if(kind == MapProjectionKind::Hexagonal && (hex_side_length < 0 ||
         hex_side_length > (stagger_axis == MapStaggerAxis::X ? cell_width : cell_height))) return false;
      return kind != MapProjectionKind::Oblique ||
             std::abs(double(cell_width) * cell_height - double(skew_x) * skew_y) >= 1e-6;
    }

    bool staggered() const { return kind == MapProjectionKind::Staggered || kind == MapProjectionKind::Hexagonal; }
    bool shifted(int32_t index) const { return (index % 2 != 0) == (stagger_index == MapStaggerIndex::Odd); }
    double step() const {
      return ((stagger_axis == MapStaggerAxis::X ? cell_width : cell_height) +
              (kind == MapProjectionKind::Hexagonal ? hex_side_length : 0)) * 0.5;
    }

    /// Isometric: top diamond vertex. Staggered/hexagonal: cell bounding-box origin.
    /// Fractional staggered coordinates are local to the selected cell's bounding box.
    MapProjectionPoint cell_to_world_precise(double x, double y) const {
      double px, py;
      if(kind == MapProjectionKind::Isometric) {
        px = (x - y) * cell_width * 0.5;
        py = (x + y) * cell_height * 0.5;
      } else if(staggered()) {
        const double ix = std::floor(x), iy = std::floor(y);
        if(stagger_axis == MapStaggerAxis::X) {
          px = ix * step() + (x - ix) * cell_width;
          py = y * cell_height + (shifted(integer(ix)) ? cell_height * 0.5 : 0);
        } else {
          px = x * cell_width + (shifted(integer(iy)) ? cell_width * 0.5 : 0);
          py = iy * step() + (y - iy) * cell_height;
        }
      } else {
        px = x * cell_width + (kind == MapProjectionKind::Oblique ? y * skew_x : 0);
        py = y * cell_height + (kind == MapProjectionKind::Oblique ? x * skew_y : 0);
      }
      return {px + origin.x, py + origin.y};
    }

    Vec2 cell_to_world(Vec2 cell) const {
      const auto p = cell_to_world_precise(cell.x, cell.y);
      return Vec2(float(p.x), float(p.y));
    }

    MapProjectionPoint world_to_cell_precise(double px, double py) const {
      const double x = px - origin.x, y = py - origin.y;
      if(kind == MapProjectionKind::Isometric)
        return {x / cell_width + y / cell_height, y / cell_height - x / cell_width};
      if(kind == MapProjectionKind::Oblique) {
        const double det = double(cell_width) * cell_height - double(skew_x) * skew_y;
        return {(x * cell_height - y * skew_x) / det, (y * cell_width - x * skew_y) / det};
      }
      if(staggered()) {
        const auto cell = pick(px, py);
        const auto at = cell_to_world_precise(cell.x, cell.y);
        return {cell.x + (px - at.x) / cell_width, cell.y + (py - at.y) / cell_height};
      }
      return {x / cell_width, y / cell_height};
    }

    Vec2 world_to_cell(Vec2 world) const {
      const auto p = world_to_cell_precise(world.x, world.y);
      return Vec2(float(p.x), float(p.y));
    }

    MapProjectionPoint cell_center_precise(Point cell) const {
      if(!staggered()) return cell_to_world_precise(double(cell.x) + 0.5, double(cell.y) + 0.5);
      const auto p = cell_to_world_precise(cell.x, cell.y);
      return {p.x + cell_width * 0.5, p.y + cell_height * 0.5};
    }

    Vec2 cell_center(Point cell) const {
      const auto p = cell_center_precise(cell);
      return Vec2(float(p.x), float(p.y));
    }

    unsigned cell_polygon(Point cell, std::array<MapProjectionPoint, 6> &vertices) const {
      if(!staggered()) {
        const double x = cell.x, y = cell.y;
        vertices[0] = cell_to_world_precise(x, y);
        vertices[1] = cell_to_world_precise(x + 1, y);
        vertices[2] = cell_to_world_precise(x + 1, y + 1);
        vertices[3] = cell_to_world_precise(x, y + 1);
        return 4;
      }
      const auto p = cell_to_world_precise(cell.x, cell.y);
      const double w = cell_width, h = cell_height;
      if(stagger_axis == MapStaggerAxis::X) {
        const double side = kind == MapProjectionKind::Hexagonal ? hex_side_length : 0;
        const double cut = (w - side) * 0.5;
        vertices = {MapProjectionPoint{p.x + cut, p.y}, {p.x + w - cut, p.y}, {p.x + w, p.y + h * 0.5},
                    {p.x + w - cut, p.y + h}, {p.x + cut, p.y + h}, {p.x, p.y + h * 0.5}};
      } else {
        const double side = kind == MapProjectionKind::Hexagonal ? hex_side_length : 0;
        const double cut = (h - side) * 0.5;
        vertices = {MapProjectionPoint{p.x + w * 0.5, p.y}, {p.x + w, p.y + cut}, {p.x + w, p.y + h - cut},
                    {p.x + w * 0.5, p.y + h}, {p.x, p.y + h - cut}, {p.x, p.y + cut}};
      }
      return 6;
    }

    unsigned cell_polygon(Point cell, std::array<Vec2, 6> &vertices) const {
      std::array<MapProjectionPoint, 6> precise;
      const auto count = cell_polygon(cell, precise);
      for(unsigned i = 0; i < count; ++i) vertices[i] = Vec2(float(precise[i].x), float(precise[i].y));
      return count;
    }

    Point pick(Vec2 world) const { return pick(world.x, world.y); }

    Point pick(double px, double py) const {
      if(!staggered()) {
        const auto cell = world_to_cell_precise(px, py);
        return {integer(std::floor(cell.x)), integer(std::floor(cell.y))};
      }
      const double x = px - origin.x, y = py - origin.y;
      const int32_t bx = integer(std::floor(x / (stagger_axis == MapStaggerAxis::X ? step() : cell_width)));
      const int32_t by = integer(std::floor(y / (stagger_axis == MapStaggerAxis::Y ? step() : cell_height)));
      // Descending coordinates give shared edges a deterministic half-open owner.
      for(int dy = 1; dy >= -2; --dy) for(int dx = 1; dx >= -2; --dx) {
        if(int64_t(bx) + dx < INT32_MIN || int64_t(bx) + dx > INT32_MAX ||
           int64_t(by) + dy < INT32_MIN || int64_t(by) + dy > INT32_MAX) continue;
        const Point cell(bx + dx, by + dy);
        std::array<MapProjectionPoint, 6> vertices;
        const auto count = cell_polygon(cell, vertices);
        bool positive = false, negative = false;
        for(unsigned i = 0; i < count; ++i) {
          const auto &a = vertices[i], &b = vertices[(i + 1) % count];
          const double cross = (b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x);
          positive |= cross > 1e-7;
          negative |= cross < -1e-7;
        }
        if(!(positive && negative)) return cell;
      }
      return {bx, by};
    }

    Rect cell_rect(Point cell) const {
      std::array<MapProjectionPoint, 6> vertices;
      const auto count = cell_polygon(cell, vertices);
      double x0 = vertices[0].x, x1 = x0, y0 = vertices[0].y, y1 = y0;
      for(unsigned i = 1; i < count; ++i) {
        x0 = std::min(x0, double(vertices[i].x)); x1 = std::max(x1, double(vertices[i].x));
        y0 = std::min(y0, double(vertices[i].y)); y1 = std::max(y1, double(vertices[i].y));
      }
      return rectangle(x0, y0, x1, y1);
    }

    Rect bounds(Rect cells) const {
      if(cells.empty()) return {};
      double x0 = (std::numeric_limits<double>::max)(), y0 = x0, x1 = -x0, y1 = -x0;
      for(int dy : {0, 1}) for(int dx : {0, 1}) {
        const int32_t x = integer(double(cells.x) + (dx ? cells.w - 1 : 0));
        const int32_t y = integer(double(cells.y) + (dy ? cells.h - 1 : 0));
        for(int parity = 0; parity < (staggered() ? 2 : 1); ++parity) {
          Point cell(x, y);
          if(parity && stagger_axis == MapStaggerAxis::X && cells.w > 1) cell.x += dx ? -1 : 1;
          if(parity && stagger_axis == MapStaggerAxis::Y && cells.h > 1) cell.y += dy ? -1 : 1;
          std::array<MapProjectionPoint, 6> vertices;
          const auto count = cell_polygon(cell, vertices);
          for(unsigned i = 0; i < count; ++i) {
            x0 = std::min(x0, double(vertices[i].x)); x1 = std::max(x1, double(vertices[i].x));
            y0 = std::min(y0, double(vertices[i].y)); y1 = std::max(y1, double(vertices[i].y));
          }
        }
      }
      return rectangle(x0, y0, x1, y1);
    }

    MapCellBounds visible_cells(MapProjectionRect viewport, MapProjectionPoint art_overhang = {}, MapProjectionPoint anchor_offset = {}) const {
      if(viewport.empty()) return {};
      const double left = double(viewport.x) - std::max(0.0, art_overhang.x) - anchor_offset.x;
      const double right = double(viewport.x) + viewport.w + std::max(0.0, art_overhang.x) - anchor_offset.x;
      const double top = double(viewport.y) - std::max(0.0, art_overhang.y) - anchor_offset.y;
      const double bottom = double(viewport.y) + viewport.h + std::max(0.0, art_overhang.y) - anchor_offset.y;
      double x0 = (std::numeric_limits<double>::max)(), y0 = x0, x1 = -x0, y1 = -x0;
      for(double y : {top, bottom}) for(double x : {left, right}) {
        MapProjectionPoint p;
        if(staggered()) {
          p = {(x - origin.x) / (stagger_axis == MapStaggerAxis::X ? step() : cell_width),
               (y - origin.y) / (stagger_axis == MapStaggerAxis::Y ? step() : cell_height)};
        } else p = world_to_cell_precise(x, y);
        x0 = std::min(x0, p.x); x1 = std::max(x1, p.x);
        y0 = std::min(y0, p.y); y1 = std::max(y1, p.y);
      }
      const auto left_cell = cell_boundary(std::floor(x0) - 2), top_cell = cell_boundary(std::floor(y0) - 2);
      const auto right_cell = cell_boundary(std::ceil(x1) + 2), bottom_cell = cell_boundary(std::ceil(y1) + 2);
      return {left_cell, top_cell, std::max<int64_t>(0, right_cell - left_cell), std::max<int64_t>(0, bottom_cell - top_cell)};
    }

  private:
    static int64_t cell_boundary(double value) {
      if(!(value >= INT32_MIN)) return INT32_MIN;
      constexpr int64_t end = int64_t(INT32_MAX) + 1;
      return value >= double(end) ? end : int64_t(value);
    }
    static int32_t integer(double v) {
      if(!(v >= INT32_MIN)) return INT32_MIN;
      if(v >= INT32_MAX) return INT32_MAX;
      return int32_t(v);
    }
    static Rect rectangle(double x0, double y0, double x1, double y1) {
      const auto x = integer(std::floor(x0)), y = integer(std::floor(y0));
      return {x, y, integer(std::ceil(x1) - x), integer(std::ceil(y1) - y)};
    }
  };
}
