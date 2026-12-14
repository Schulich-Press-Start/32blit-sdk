#include "../map_edit.hpp"
#include "check.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
void sparse_negative_stamps_preserve_native_references_and_undo_storage() {
  blit::Map map({0,0,0,0});map.infinite=true;map.add_layer("Ground",{});
  const editor::TileStamp stamp{2,1,{300,UINT32_MAX}};
  editor::visit_map_rectangle(map,stamp,{-4,-3},{-1,-3},[&](blit::Point cell,blit::TileRef tile) {CHECK(map.set_tile("Ground",cell,tile));});
  auto &layer=map.layers.at("Ground");
  CHECK(layer.tiles.empty());CHECK(layer.tile_at({-4,-3})==300);CHECK(layer.tile_at({-3,-3})==UINT32_MAX);CHECK(layer.tile_at({-2,-3})==300);CHECK(layer.tile_at({-1,-3})==UINT32_MAX);
  const auto picked=editor::map_stamp(map,layer,{-3,-3},{-4,-3});
  CHECK((picked.tiles==std::vector<blit::TileRef>{300,UINT32_MAX}));
  CHECK(layer.stores_cell({-3,-3}));editor::restore_cell(map,"Ground",{-3,-3},0,0,false);
  CHECK(!layer.stores_cell({-3,-3}));CHECK(layer.tile_at({-3,-3})==0);CHECK(layer.tile_at({-4,-3})==300);
  editor::restore_cell(map,"Ground",{-3,-3},UINT32_MAX,0,true);CHECK(layer.tile_at({-3,-3})==UINT32_MAX);
  const auto encoded=blit::write_map(map);CHECK(!encoded.empty());const auto saved=blit::load_tiled_map(encoded.data(),encoded.size());CHECK(saved);
  CHECK(saved->layers.at("Ground").tile_at({-3,-3})==UINT32_MAX);CHECK(saved->layers.at("Ground").tiles.empty());
}
void sparse_flood_is_bounded_and_matches_transforms() {
  blit::Map map({0,0,0,0});map.infinite=true;map.add_layer("Ground",{});
  CHECK(map.set_tile("Ground",{-2,-2},70000));CHECK(map.set_tile("Ground",{-1,-2},70000));CHECK(map.set_tile("Ground",{-1,-1},70000,4));CHECK(map.set_tile("Ground",{5,5},70000));
  std::vector<std::pair<blit::Point,blit::TileRef>> region;
  editor::map_flood(map,map.layers.at("Ground"),{-2,-2},editor::TileStamp::single(UINT32_MAX),region);
  CHECK(region.size()==2);for(const auto &[point,tile]:region) {CHECK(point.y==-2 && (point.x==-2 || point.x==-1));CHECK(tile==UINT32_MAX);}
  const auto before=blit::write_map(map);bool rejected=false;
  try {editor::map_flood(map,map.layers.at("Ground"),{0,0},editor::TileStamp::single(1),region);} catch(const std::runtime_error &) {rejected=true;}
  CHECK(rejected);CHECK(blit::write_map(map)==before);
}
void extreme_rectangles_reject_before_mutating_and_cell_keys_roundtrip() {
  blit::Map map({0,0,0,0});map.infinite=true;map.add_layer("Ground",{});bool visited=false,rejected=false;
  try {editor::visit_map_rectangle(map,editor::TileStamp::single(1),{INT32_MIN,INT32_MIN},{INT32_MAX,INT32_MAX},[&](auto,auto) {visited=true;});} catch(const std::runtime_error &) {rejected=true;}
  CHECK(rejected && !visited);CHECK(map.layers.at("Ground").chunks.empty());
  for(const auto point:{blit::Point(INT32_MIN,INT32_MAX),blit::Point(-1,-1),blit::Point(0,0)}) {const auto decoded=editor::key_cell(editor::cell_key(point));CHECK(decoded.x==point.x && decoded.y==point.y);}
}
void layer_property_undo_preserves_source_metadata_and_signed_map_coordinates() {
  blit::Map map({-2,-1,2,2});map.add_layer("Ground",std::vector<blit::TileRef>(4));auto &layer=map.layers.at("Ground");layer.metadata=R"({"typed":{"author":"original"}})";
  const auto before=editor::LayerProperties::read(layer);auto edited=before;
  edited.opacity=.5f;edited.offset=blit::Vec2(-3,4);edited.parallax=blit::Vec2(.5f,1.25f);edited.tint=0x70a0d0ff;edited.blend="multiply";edited.locked=true;edited.write(layer);
  auto bytes=blit::write_map(map);auto saved=blit::load_tiled_map(bytes.data(),bytes.size());CHECK(saved);
  CHECK(editor::LayerProperties::read(saved->layers.at("Ground"))==edited);CHECK(saved->bounds.x==-2 && saved->bounds.y==-1);CHECK(saved->layers.at("Ground").metadata==layer.metadata);
  before.write(layer);CHECK(editor::LayerProperties::read(layer)==before);CHECK(layer.metadata==R"({"typed":{"author":"original"}})");
}
void wide_stamp_phase_clips_without_wrapping_at_cell_domain_edge() {
  blit::Map map({0,0,0,0});CHECK(map.set_cell_size({1,1}));map.infinite=true;map.add_layer("Ground",{});
  const editor::TileStamp stamp{2,1,{300,UINT32_MAX}};int64_t x=0,y=0;
  editor::stroke_anchor(stamp,int64_t(INT32_MIN)+1,0,INT32_MIN,0,x,y);CHECK(x==int64_t(INT32_MIN)-1);
  editor::visit_map_stamp(map,stamp,{x,y},[&](blit::Point point,blit::TileRef tile) {CHECK(map.set_tile("Ground",point,tile));});
  CHECK(map.layers.at("Ground").tile_at({INT32_MIN,0})==UINT32_MAX);CHECK(!map.layers.at("Ground").stores_cell({INT32_MAX,0}));
}
}
int main() {
  sparse_negative_stamps_preserve_native_references_and_undo_storage();sparse_flood_is_bounded_and_matches_transforms();extreme_rectangles_reject_before_mutating_and_cell_keys_roundtrip();layer_property_undo_preserves_source_metadata_and_signed_map_coordinates();wide_stamp_phase_clips_without_wrapping_at_cell_domain_edge();std::puts("Sparse map paint / undo / persistence tests passed");
}
