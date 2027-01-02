#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <new>

namespace sdk::shadow_detail {

// Faces that share welded vertices. Every vertex and every face belongs to one part.
struct Part {
  uint32_t vertex_begin = 0, vertex_end = 0;
  uint32_t face_begin = 0, face_end = 0;
  uint32_t rim_begin = 0, rim_end = 0;
  // Draw every face: half of them could not be proved complete, or the proof costs more than it saves.
  bool whole = false;
};

struct Surface {
  const int16_t *positions = nullptr;
  const uint16_t *faces = nullptr;
  const uint16_t *rims = nullptr;
  const Part *parts = nullptr;
  uint32_t vertex_count = 0, face_count = 0, part_count = 0;
};

// The shadow copy of a mesh: positions welded across chunks and UV seams, faces grouped into parts.
//
// Seen along the light, give each face +1 or -1 by its winding. The sum of the faces over a ground
// point depends only on the edges that no opposite face cancels: it equals the sum over any other
// triangles with the same open edges. `rims` holds such triangles, a fan per loop of open edges. If
// all of them wind one way, that sum never has the other sign, so wherever a face of the other
// winding casts a shadow, a face of this winding does too, and the others need not be drawn. A
// closed part has no rims and can use either half. Edges shared by inconsistently wound or by more
// than two faces simply stay open; they need no special case.
class Geometry {
public:
  // `position(i)` returns the quantised position of source vertex i as std::array<int16_t, 3>.
  // A posed mesh keeps what it needs to notice that welded vertices moved apart.
  template<class Position>
  bool build(Position &&position, uint32_t source_count, const uint32_t *indices, uint32_t index_count, bool posed) {
    const uint32_t source_faces = index_count / 3;
    uint32_t table_size = 16;
    while(table_size < source_count * 2) table_size *= 2;
    std::unique_ptr<uint32_t[]> table, weld, parent, first_source, renumber, part_of;
    if(!allocate(table, table_size) || !allocate(weld, source_count) || !allocate(parent, source_count) ||
       !allocate(first_source, source_count) || !allocate(renumber, source_count) || !allocate(part_of, source_count)) return false;
    std::fill_n(table.get(), table_size, none);
    std::fill_n(weld.get(), source_count, none);
    uint32_t welded = 0;
    for(uint32_t i = 0; i < source_faces * 3; ++i) {
      const uint32_t source = indices[i];
      if(weld[source] != none) continue;
      const std::array<int16_t, 3> value = position(source);
      uint32_t slot = hash(value) & (table_size - 1);
      while(table[slot] != none && position(first_source[table[slot]]) != value) slot = (slot + 1) & (table_size - 1);
      if(table[slot] == none) {
        table[slot] = welded;
        parent[welded] = welded;
        first_source[welded++] = source;
      }
      weld[source] = table[slot];
    }

    uint32_t face_count = 0;
    const auto corner = [&](uint32_t face, uint32_t k) { return weld[indices[face * 3 + k]]; };
    const auto flat = [&](uint32_t face) {
      const uint32_t a = corner(face, 0), b = corner(face, 1), c = corner(face, 2);
      return a == b || b == c || c == a;
    };
    for(uint32_t face = 0; face < source_faces; ++face) {
      if(flat(face)) continue;
      ++face_count;
      const uint32_t root = find(parent.get(), corner(face, 0));
      parent[find(parent.get(), corner(face, 1))] = root;
      parent[find(parent.get(), corner(face, 2))] = root;
    }

    // Parts in order of their first face, so related geometry stays close in memory.
    std::fill_n(part_of.get(), source_count, none);
    uint32_t part_count = 0;
    for(uint32_t face = 0; face < source_faces; ++face) {
      if(flat(face)) continue;
      uint32_t &part = part_of[find(parent.get(), corner(face, 0))];
      if(part == none) part = part_count++;
    }
    if(!allocate(parts_, part_count) || !allocate(faces_, size_t(face_count) * 3)) return false;
    std::fill_n(renumber.get(), source_count, none);
    for(uint32_t face = 0; face < source_faces; ++face) {
      if(flat(face)) continue;
      Part &part = parts_[part_of[find(parent.get(), corner(face, 0))]];
      ++part.face_end;
      for(uint32_t k = 0; k < 3; ++k)
        if(renumber[corner(face, k)] == none) {
          renumber[corner(face, k)] = 0;
          ++part.vertex_end;
        }
    }
    uint32_t vertex_count = 0;
    face_count = 0;
    for(uint32_t i = 0; i < part_count; ++i) {
      Part &part = parts_[i];
      const uint32_t vertices = part.vertex_end, faces = part.face_end;
      part.vertex_begin = part.vertex_end = vertex_count;
      part.face_begin = part.face_end = face_count;
      vertex_count += vertices;
      face_count += faces;
    }
    std::unique_ptr<uint32_t[]> source_of;
    if(!allocate(positions_, size_t(vertex_count) * 3) || !allocate(source_of, vertex_count)) return false;
    std::fill_n(renumber.get(), source_count, none);
    for(uint32_t face = 0; face < source_faces; ++face) {
      if(flat(face)) continue;
      Part &part = parts_[part_of[find(parent.get(), corner(face, 0))]];
      uint16_t *out = faces_.get() + size_t(part.face_end++) * 3;
      for(uint32_t k = 0; k < 3; ++k) {
        uint32_t &vertex = renumber[corner(face, k)];
        if(vertex == none) {
          vertex = part.vertex_end++;
          source_of[vertex] = first_source[corner(face, k)];
          const std::array<int16_t, 3> value = position(source_of[vertex]);
          std::copy(value.begin(), value.end(), positions_.get() + size_t(vertex) * 3);
        }
        out[k] = uint16_t(vertex);
      }
    }
    if(!build_rims(part_count, vertex_count, face_count)) return false;
    surface_ = {positions_.get(), faces_.get(), rims_.get(), parts_.get(), vertex_count, face_count, part_count};
    vertex_capacity_ = vertex_count;
    face_capacity_ = face_count;
    if(!posed) return true;

    // Skinning can pull welded vertices apart. Then the source vertices are drawn as one whole part.
    vertex_capacity_ = std::max(vertex_count, source_count);
    face_capacity_ = source_faces;
    uint32_t duplicates = 0;
    for(uint32_t i = 0; i < source_count; ++i)
      if(weld[i] != none && renumber[weld[i]] != none && source_of[renumber[weld[i]]] != i) ++duplicates;
    if(!allocate(duplicates_, duplicates) || !allocate(source_faces_, size_t(source_faces) * 3)) return false;
    for(uint32_t i = 0; i < source_count; ++i) {
      if(weld[i] == none || renumber[weld[i]] == none) continue;
      const uint32_t original = source_of[renumber[weld[i]]];
      if(original != i) duplicates_[duplicate_count_++] = {uint16_t(i), uint16_t(original)};
    }
    for(uint32_t i = 0; i < source_faces * 3; ++i) source_faces_[i] = uint16_t(indices[i]);
    source_of_ = std::move(source_of);
    source_part_ = {0, source_count, 0, source_faces, 0, 0, true};
    source_count_ = source_count;
    return true;
  }

  // Takes the quantised xyz of every source vertex, which must outlive the returned surface.
  void repose(const int16_t *source) noexcept {
    bool together = true;
    for(uint32_t i = 0; together && i < duplicate_count_; ++i)
      together = std::equal(source + size_t(duplicates_[i][0]) * 3, source + size_t(duplicates_[i][0]) * 3 + 3,
                            source + size_t(duplicates_[i][1]) * 3);
    if(!together) {
      posed_ = {source, source_faces_.get(), nullptr, &source_part_, source_count_, source_part_.face_end, 1};
      split_ = true;
      return;
    }
    split_ = false;
    for(uint32_t i = 0; i < surface_.vertex_count; ++i)
      std::copy_n(source + size_t(source_of_[i]) * 3, 3, positions_.get() + size_t(i) * 3);
  }

  const Surface &surface() const noexcept { return split_ ? posed_ : surface_; }
  // Largest counts surface() can report, for reserving per-instance storage once.
  uint32_t vertex_capacity() const noexcept { return vertex_capacity_; }
  uint32_t face_capacity() const noexcept { return face_capacity_; }

private:
  static constexpr uint32_t none = 0xffffffffu;
  struct Edge {
    uint32_t key;
    int32_t count;
  };

  template<class T> static bool allocate(std::unique_ptr<T[]> &target, size_t count) {
    target.reset(new(std::nothrow) T[count]{});
    return bool(target);
  }
  // From Pip3D's Mesh.cpp (MIT, Copyright (c) 2026 Pisppus).
  static uint32_t hash(const std::array<int16_t, 3> &value) noexcept {
    uint32_t h = uint32_t(uint16_t(value[0])) * 0x9e3779b1u;
    h ^= uint32_t(uint16_t(value[1])) * 0x85ebca77u;
    h ^= uint32_t(uint16_t(value[2])) * 0xc2b2ae3du;
    h = (h ^ (h >> 16)) * 0x7feb352du;
    return h ^ (h >> 15);
  }
  static uint32_t find(uint32_t *parent, uint32_t i) noexcept {
    while(parent[i] != i) i = parent[i] = parent[parent[i]];
    return i;
  }

  bool build_rims(uint32_t part_count, uint32_t vertex_count, uint32_t face_count) {
    std::unique_ptr<Edge[]> edges;
    std::unique_ptr<uint32_t[]> parent;
    if(!allocate(edges, size_t(face_count) * 3) || !allocate(parent, vertex_count)) return false;
    for(uint32_t i = 0; i < face_count * 3; ++i) {
      const uint32_t a = faces_[i], b = faces_[i % 3 == 2 ? i - 2 : i + 1];
      edges[i] = a < b ? Edge{a << 16 | b, 1} : Edge{b << 16 | a, -1};
    }
    std::sort(edges.get(), edges.get() + size_t(face_count) * 3, [](const Edge &a, const Edge &b) { return a.key < b.key; });
    uint32_t open = 0;
    for(uint32_t i = 0; i < face_count * 3;) {
      Edge sum{edges[i].key, 0};
      for(; i < face_count * 3 && edges[i].key == sum.key; ++i) sum.count += edges[i].count;
      if(sum.count) edges[open++] = sum;
    }
    if(!allocate(rims_, size_t(open) * 3)) return false;
    for(uint32_t i = 0; i < vertex_count; ++i) parent[i] = i;
    for(uint32_t i = 0; i < open; ++i) parent[find(parent.get(), edges[i].key >> 16)] = find(parent.get(), edges[i].key & 0xffffu);

    // Keys start with the lower vertex, and parts own consecutive vertices, so each part's edges are consecutive.
    uint32_t rims = 0, edge = 0;
    for(uint32_t i = 0; i < part_count; ++i) {
      Part &part = parts_[i];
      const uint32_t begin = edge;
      while(edge < open && (edges[edge].key >> 16) < part.vertex_end) ++edge;
      part.rim_begin = rims;
      for(uint32_t vertex = part.vertex_begin; begin != edge && vertex < part.vertex_end; ++vertex)
        if(parent[vertex] == vertex) rims = add_fan(edges.get() + begin, edge - begin, parent.get(), vertex, rims);
      // Testing a rim costs about as much as testing a face, and at most half of the faces can go.
      if(rims - part.rim_begin >= part.face_end - part.face_begin) {
        part.whole = true;
        rims = part.rim_begin;
      }
      part.rim_end = rims;
    }
    return true;
  }

  // Fans one loop from the vertex that makes its triangles agree best. Every choice is correct; a
  // poor one only draws faces that were not needed.
  uint32_t add_fan(const Edge *edges, uint32_t count, uint32_t *parent, uint32_t root, uint32_t rims) {
    constexpr uint32_t max_candidates = 32;
    uint32_t candidates[max_candidates], candidate_count = 0;
    std::array<float, 3> area{};
    for(uint32_t i = 0; i < count; ++i) {
      if(find(parent, edges[i].key >> 16) != root) continue;
      const auto [a, b] = directed(edges[i]);
      const auto normal = cross(root, a, b);
      for(int k = 0; k < 3; ++k) area[k] += normal[k];
      if(candidate_count < max_candidates) candidates[candidate_count++] = a;
    }
    uint32_t apex = root;
    float best = -1e38f;
    for(uint32_t c = 0; c < candidate_count; ++c) {
      float worst = 1e38f;
      for(uint32_t i = 0; i < count && worst > best; ++i) {
        if(find(parent, edges[i].key >> 16) != root) continue;
        const auto [a, b] = directed(edges[i]);
        if(a == candidates[c] || b == candidates[c]) continue;
        const auto normal = cross(candidates[c], a, b);
        worst = std::min(worst, normal[0] * area[0] + normal[1] * area[1] + normal[2] * area[2]);
      }
      if(worst > best) {
        best = worst;
        apex = candidates[c];
      }
    }
    for(uint32_t i = 0; i < count; ++i) {
      if(find(parent, edges[i].key >> 16) != root) continue;
      const auto [a, b] = directed(edges[i]);
      if(a == apex || b == apex) continue;
      uint16_t *out = rims_.get() + size_t(rims++) * 3;
      out[0] = uint16_t(apex);
      out[1] = uint16_t(a);
      out[2] = uint16_t(b);
    }
    return rims;
  }
  static std::array<uint32_t, 2> directed(const Edge &edge) noexcept {
    const uint32_t low = edge.key >> 16, high = edge.key & 0xffffu;
    return edge.count > 0 ? std::array<uint32_t, 2>{low, high} : std::array<uint32_t, 2>{high, low};
  }
  std::array<float, 3> cross(uint32_t p, uint32_t a, uint32_t b) const noexcept {
    const auto delta = [&](uint32_t v, int k) { return float(positions_[size_t(v) * 3 + k] - positions_[size_t(p) * 3 + k]); };
    return {delta(a, 1) * delta(b, 2) - delta(a, 2) * delta(b, 1), delta(a, 2) * delta(b, 0) - delta(a, 0) * delta(b, 2),
            delta(a, 0) * delta(b, 1) - delta(a, 1) * delta(b, 0)};
  }

  std::unique_ptr<int16_t[]> positions_;
  std::unique_ptr<uint16_t[]> faces_, rims_;
  std::unique_ptr<Part[]> parts_;
  Surface surface_;
  uint32_t vertex_capacity_ = 0, face_capacity_ = 0;

  // Posed meshes only.
  std::unique_ptr<uint32_t[]> source_of_;
  std::unique_ptr<std::array<uint16_t, 2>[]> duplicates_;
  std::unique_ptr<uint16_t[]> source_faces_;
  uint32_t duplicate_count_ = 0, source_count_ = 0;
  Part source_part_;
  Surface posed_;
  bool split_ = false;
};

}
