#pragma once
#include "tile_tools.hpp"
#include "../32blit/types/map.hpp"
#include <set>
#include <stdexcept>

namespace editor {
inline uint64_t cell_key(blit::Point p) {return uint64_t(uint32_t(p.x))<<32|uint32_t(p.y);}
inline blit::Point key_cell(uint64_t key) {return {int32_t(uint32_t(key>>32)),int32_t(uint32_t(key))};}
inline bool editable_cell(const blit::Map &map,blit::Point p) {
  return map.infinite || (p.x>=map.bounds.x && p.y>=map.bounds.y && int64_t(p.x)<int64_t(map.bounds.x)+map.bounds.w && int64_t(p.y)<int64_t(map.bounds.y)+map.bounds.h);
}
inline void restore_cell(blit::Map &map,const std::string &key,blit::Point p,blit::TileRef tile,uint8_t transform,bool stored) {
  auto &layer=map.layers.at(key);
  if(!stored) {
    const auto found=std::find_if(layer.chunks.begin(),layer.chunks.end(),[&](const auto &chunk) {return chunk.bounds.x==p.x && chunk.bounds.y==p.y && chunk.bounds.w==1 && chunk.bounds.h==1;});
    if(found!=layer.chunks.end()) {layer.chunks.erase(found);layer.prepare_draw_order();return;}
  }
  if(!map.set_tile(key,p,tile,transform)) throw std::runtime_error("Cannot restore map cell within native resource limits.");
}
struct MapBrushAnchor {
  int64_t x=0,y=0;
  constexpr MapBrushAnchor(int64_t x=0,int64_t y=0):x(x),y(y) {}
  constexpr MapBrushAnchor(blit::Point point):x(point.x),y(point.y) {}
};
template<class Visit> void visit_map_stamp(const blit::Map &map,const TileStamp &stamp,MapBrushAnchor anchor,Visit &&visit) {
  for(int y=0;y<stamp.height;++y) for(int x=0;x<stamp.width;++x) {
    const int64_t cx=int64_t(anchor.x)+x,cy=int64_t(anchor.y)+y;
    if(cx<INT32_MIN || cx>INT32_MAX || cy<INT32_MIN || cy>INT32_MAX) continue;
    const blit::Point p{int32_t(cx),int32_t(cy)};
    if(editable_cell(map,p)) visit(p,stamp.at(x,y));
  }
}
template<class Visit> void visit_map_rectangle(const blit::Map &map,const TileStamp &stamp,blit::Point a,blit::Point b,Visit &&visit) {
  int64_t left=std::min(a.x,b.x),top=std::min(a.y,b.y),right=std::max(a.x,b.x),bottom=std::max(a.y,b.y);
  const auto anchor_x=left,anchor_y=top;
  if(!map.infinite) {left=std::max(left,int64_t(map.bounds.x));top=std::max(top,int64_t(map.bounds.y));right=std::min(right,int64_t(map.bounds.x)+map.bounds.w-1);bottom=std::min(bottom,int64_t(map.bounds.y)+map.bounds.h-1);}
  if(right<left || bottom<top) return;
  if(uint64_t(right-left+1)>blit::MapCodecLimits::max_cells/uint64_t(bottom-top+1)) throw std::runtime_error("Rectangle exceeds the native stored-cell limit. Paint a smaller area.");
  for(auto y=top;y<=bottom;++y) for(auto x=left;x<=right;++x) visit(blit::Point(int32_t(x),int32_t(y)),stamp.repeated(x-anchor_x,y-anchor_y));
}
inline TileStamp map_stamp(const blit::Map &map,const blit::MapLayer &layer,blit::Point a,blit::Point b) {
  int64_t left=std::min(a.x,b.x),top=std::min(a.y,b.y),right=std::max(a.x,b.x),bottom=std::max(a.y,b.y);
  if(!map.infinite) {left=std::max(left,int64_t(map.bounds.x));top=std::max(top,int64_t(map.bounds.y));right=std::min(right,int64_t(map.bounds.x)+map.bounds.w-1);bottom=std::min(bottom,int64_t(map.bounds.y)+map.bounds.h-1);}
  if(right<left || bottom<top) return {};
  if(uint64_t(right-left+1)>65536/uint64_t(bottom-top+1)) throw std::runtime_error("Stamp selection exceeds 65536 cells. Select a smaller area.");
  TileStamp stamp{int(right-left+1),int(bottom-top+1),{}};stamp.tiles.reserve(size_t(stamp.width)*stamp.height);
  for(auto y=top;y<=bottom;++y) for(auto x=left;x<=right;++x) stamp.tiles.push_back(layer.tile_at({int32_t(x),int32_t(y)}));
  return stamp;
}
inline void map_flood(const blit::Map &map,const blit::MapLayer &layer,blit::Point start,const TileStamp &stamp,
                      std::vector<std::pair<blit::Point,blit::TileRef>> &region) {
  region.clear();if(!editable_cell(map,start)) return;
  const auto tile=layer.tile_at(start);const auto transform=layer.transform_at(start);
  if(map.infinite && !tile) throw std::runtime_error("An infinite empty region has no fill boundary. Use Rectangle to choose a bounded area.");
  std::set<uint64_t> seen;std::vector<blit::Point> queue;queue.push_back(start);seen.insert(cell_key(start));
  for(size_t head=0;head<queue.size();++head) {
    const auto p=queue[head];region.emplace_back(p,stamp.repeated(int64_t(p.x)-start.x,int64_t(p.y)-start.y));
    for(auto offset:{blit::Point(1,0),blit::Point(-1,0),blit::Point(0,1),blit::Point(0,-1)}) {
      const int64_t x=int64_t(p.x)+offset.x,y=int64_t(p.y)+offset.y;
      if(x<INT32_MIN || x>INT32_MAX || y<INT32_MIN || y>INT32_MAX) continue;
      const blit::Point next{int32_t(x),int32_t(y)};
      if(!editable_cell(map,next) || layer.tile_at(next)!=tile || layer.transform_at(next)!=transform || !seen.insert(cell_key(next)).second) continue;
      if(queue.size()==blit::MapCodecLimits::max_cells) throw std::runtime_error("Fill exceeds the native stored-cell limit.");
      queue.push_back(next);
    }
  }
}
struct LayerProperties {
  bool visible=true,locked=false;
  float opacity=1;
  blit::Vec2 offset{},parallax{1,1};
  uint32_t tint=0xffffffffu;
  std::string blend="normal";
  static LayerProperties read(const blit::MapLayer &layer) {return {layer.visible,layer.locked,layer.opacity,layer.offset,layer.parallax,layer.tint,layer.blend_mode};}
  bool operator==(const LayerProperties &other) const {return visible==other.visible && locked==other.locked && opacity==other.opacity && offset.x==other.offset.x && offset.y==other.offset.y && parallax.x==other.parallax.x && parallax.y==other.parallax.y && tint==other.tint && blend==other.blend;}
  bool operator!=(const LayerProperties &other) const {return !(*this==other);}
  void write(blit::MapLayer &layer) const {layer.visible=visible;layer.locked=locked;layer.opacity=opacity;layer.offset=offset;layer.parallax=parallax;layer.tint=tint;layer.blend_mode=blend;}
};
}
