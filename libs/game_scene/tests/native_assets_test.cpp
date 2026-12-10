#include "game_scene.hpp"
#include "map_compositor.hpp"
#include "project_assets.hpp"
#include "scene_text.hpp"
#include "tile_props.hpp"
#include "engine/api_private.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <new>
#include <vector>

namespace {
  uint32_t clock_time = 1000;
  size_t allocations = 0;
  void *allocate(size_t size) { ++allocations; if(auto *p = std::malloc(size ? size : 1)) return p; throw std::bad_alloc(); }
  [[noreturn]] void fail(const char *text, int line) { std::fprintf(stderr, "native_assets_test.cpp:%d: %s\n", line, text); std::exit(1); }
#define CHECK(x) do { if(!(x)) fail(#x, __LINE__); } while(false)
  const blit::APIConst graphics_api = [] {
    blit::APIConst api{};
    api.now = [] { return clock_time; };
    api.random = [] { return uint32_t(1); };
    api.get_us_timer = [] { return clock_time * 1000; };
    api.get_max_us_timer = [] { return UINT32_MAX; };
    api.debug = [](const char *text) { std::fprintf(stderr, "%s\n", text); };
    return api;
  }();
  blit::APIData input_data;
}
namespace blit { const APIConst &api = graphics_api; APIData &api_data = input_data; }
void *operator new(size_t size) { return allocate(size); }
void *operator new[](size_t size) { return allocate(size); }
void *operator new(size_t size, const std::nothrow_t &) noexcept { try { return allocate(size); } catch(...) { return nullptr; } }
void *operator new[](size_t size, const std::nothrow_t &) noexcept { try { return allocate(size); } catch(...) { return nullptr; } }
void operator delete(void *p) noexcept { std::free(p); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete(void *p, size_t) noexcept { std::free(p); }
void operator delete[](void *p, size_t) noexcept { std::free(p); }
void operator delete(void *p, const std::nothrow_t &) noexcept { std::free(p); }
void operator delete[](void *p, const std::nothrow_t &) noexcept { std::free(p); }

namespace {
  constexpr uint8_t red_png[]{137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,2,0,0,0,2,8,6,0,0,0,114,182,13,36,0,0,0,17,73,68,65,84,120,156,99,248,207,192,240,31,132,25,96,12,0,71,202,7,249,103,89,110,183,0,0,0,0,73,69,78,68,174,66,96,130};
  constexpr uint8_t green_png[]{137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,2,0,0,0,2,8,6,0,0,0,114,182,13,36,0,0,0,14,73,68,65,84,120,156,99,96,248,15,133,48,6,0,67,206,7,249,247,162,226,239,0,0,0,0,73,69,78,68,174,66,96,130};
  struct Project {
    std::filesystem::path previous = std::filesystem::current_path(), root;
    Project() {
      root = std::filesystem::temp_directory_path() / ("blit-native-assets-" + std::to_string(std::chrono::high_resolution_clock::now().time_since_epoch().count()));
      CHECK(std::filesystem::create_directories(root / "assets"));
      put("assets/red.png", std::string(reinterpret_cast<const char *>(red_png), sizeof(red_png)));
      put("assets/green.png", std::string(reinterpret_cast<const char *>(green_png), sizeof(green_png)));
      put("assets/red.sprite.json", R"({"image":"assets/red.png","frame_width":2,"frame_height":2,"clips":{}})");
      put("assets/green.sprite.json", R"({"image":"assets/green.png","frame_width":2,"frame_height":2,"clips":{}})");
      put("blit-project.json", R"({"scene":"main.scene"})");
      std::filesystem::current_path(root); clock_time = 1000;
    }
    ~Project() { std::filesystem::current_path(previous); std::error_code error; std::filesystem::remove_all(root, error); }
    void put(const char *path, const std::string &text) {
      std::ofstream out(root / path, std::ios::binary); out.write(text.data(), std::streamsize(text.size())); out.close(); CHECK(bool(out));
    }
    void map(const char *path, const blit::Map &map) {
      const auto bytes = blit::write_map(map); CHECK(!bytes.empty());
      put(path, std::string(reinterpret_cast<const char *>(bytes.data()), bytes.size()));
    }
  };
  struct Frame {
    std::vector<uint8_t> pixels;
    blit::Surface surface;
    explicit Frame(int w, int h) : pixels(size_t(w) * h * 4), surface(pixels.data(), blit::PixelFormat::RGBA, {w,h}) {}
    void clear() { std::fill(pixels.begin(), pixels.end(), uint8_t(0)); }
    blit::Pen pixel(int x, int y) { return surface.get_pixel(blit::Point(x,y)); }
    bool red(int x, int y) { const auto p = pixel(x,y); return p.r > 240 && p.g < 10 && p.a > 240; }
  };
  void add_layer(blit::Map &map, const char *key, blit::MapLayer layer) {
    layer.map = &map; layer.name = key; map.layers.emplace(key, std::move(layer)); map.layer_order.emplace_back(key);
  }

  void sparse_pages_projection_queries_and_transactional_scene_load() {
    Project project;
    project.put("assets/red.tileset.json", R"({"tile_width":4,"tile_height":2,"pages":[{"image":"assets/red.png"}],"tile_art":{"1":{"page":0,"source":[0,0,2,2]}}})");
    project.put("assets/green.tileset.json", R"({"tile_width":4,"tile_height":2,"pages":[{"image":"assets/green.png"}],"tile_art":{"1":{"page":0,"source":[0,0,2,2]}},"properties":["solid"],"tiles":{"1":{"solid":true}}})");
    blit::Map map({-2,-1,4,3});
    CHECK(map.set_cell_size({4,2})); map.infinite = true;
    map.projection.kind = blit::MapProjectionKind::Isometric; map.projection.origin = {8,4};
    map.tilesets = {{1,1,"assets/red.tileset.json", "{}"}, {UINT32_MAX,1,"assets/green.tileset.json", "{}"}};
    blit::MapLayer ground;
    ground.chunks = {{{-2,-1,1,1}, {1}, {0}}, {{1,1,1,1}, {UINT32_MAX}, {0}}};
    add_layer(map, "ground", std::move(ground));
    project.map("assets/world.map", map);
    project.put("assets/world.map.json", R"({"solid_overrides":[{"x":-4,"y":-1,"solid":true}]})");
    project.put("main.scene", "scene 1 World\n# blit-map assets/world.map\nentity camera\n Transform2D\n Camera2D clamp_to_map=false\nentity actor\n Transform2D\n Sprite asset=assets/red\n");
    sdk::GameScene game(8); CHECK(game.open());
    CHECK(game.map_cell_size().w == 4 && game.map_cell_size().h == 2);
    CHECK(game.tilemap()->layers.at("ground").chunks.size() == 2);
    CHECK(game.tile_has_property({1,1}, "solid"));
    CHECK(game.tile_has_property({-4,-1}, "solid"));
    CHECK(!game.tile_has_property({-2,-1}, "solid"));
    Frame frame(16,12); CHECK(game.draw_to(frame.surface, 0));
    CHECK(frame.red(5,1)); CHECK(frame.pixel(7,6).g == 255);
    CHECK(frame.red(5,3));
    auto *sprite_position = game.position("actor");
    auto *sprite = game.world.get<sdk::Sprite>(game.world.find("actor"));
    sprite_position->x = 7; sprite_position->y = 2;
    frame.clear(); CHECK(game.draw_to(frame.surface,0)); CHECK(frame.red(7,6));
    sprite->layer = 2;
    frame.clear(); CHECK(game.draw_to(frame.surface,0)); CHECK(frame.pixel(7,6).g == 255);
    sprite->layer = 0; sprite->offset_x = 1; sprite->clip_bottom = .5f;
    frame.clear(); CHECK(game.draw_to(frame.surface,0)); CHECK(frame.pixel(7,6).g == 255 && frame.red(8,6) && frame.pixel(8,7).g == 255);
    sprite_position->x = sprite_position->y = 0; sprite->offset_x = sprite->clip_bottom = 0;
    blit::Point camera; CHECK(game.camera_origin("camera", {4,4}, camera)); CHECK(camera.x == 6 && camera.y == 2);
    sdk::Transform2D actor; actor.x = -20; actor.y = -2;
    sdk::BoxCollider2D box; box.width = 2; box.height = 1;
    const auto moved = game.move_against_tiles(actor, box, blit::Vec2(10,0));
    CHECK(moved.hit_x && std::abs(actor.x + 18) < .001f);
    const auto hit = game.sweep({-20,-2,-18,-1}, blit::Vec2(10,0));
    CHECK(hit.kind == sdk::SceneHitKind::Tile && hit.tile.x == -4 && hit.tile.y == -1);
    CHECK(std::abs(hit.contact.fraction - .2f) < .0001f);
    const auto assets = game.project_assets();
    const auto prepared = assets->tilemap("assets/world.map");
    CHECK(prepared->tiles.size() == 2 && prepared->prepared_tiles.back().ref == UINT32_MAX);
    CHECK(prepared == assets->tilemap("assets/world.map"));
    const auto reads = assets->stats().read_count, allocated = allocations;
    for(int i = 0; i < 10; ++i) { frame.clear(); CHECK(game.draw_to(frame.surface, uint32_t(i * 16))); CHECK(game.tile_has_property({-4,-1}, "solid")); }
    CHECK(allocations == allocated && assets->stats().read_count == reads);
    const auto old_camera = game.world.find("camera");
    project.put("assets/green.tileset.json", R"({"image":"assets/missing.png"})");
    CHECK(!game.open()); CHECK(game.world.alive(old_camera));
    frame.clear(); CHECK(game.draw_to(frame.surface,0)); CHECK(frame.pixel(7,6).g == 255);
  }

  void legacy_map_and_baked_image_objects() {
    Project project;
    const uint8_t legacy[]{'B','T','M','P',1,0,1,0,1,0,1,0,1,'g',1,0};
    project.put("main.map", std::string(reinterpret_cast<const char *>(legacy), sizeof(legacy)));
    project.put("main.map.json", R"({"tileset":"assets/old.tileset.json"})");
    project.put("assets/old.tileset.json", R"({"image":"assets/red.png","tile_size":2})");
    project.put("main.scene", "scene 1 Legacy\n");
    sdk::GameScene game; CHECK(game.open()); Frame frame(8,8);
    CHECK(game.draw_to(frame.surface,0)); CHECK(frame.red(0,0)); CHECK(game.tile_size() == 2);
    blit::Map map({0,0,4,4}); CHECK(map.set_cell_size({2,2}));
    blit::MapLayer objects; objects.kind = blit::MapLayerKind::Object;
    objects.metadata = R"({"draw_order":"index","objects":[{"shape":"image","image":"assets/green.png","x":4,"y":2,"width":2,"height":2,"alignment":"topleft","rotation":90,"opacity":0.5}]})";
    add_layer(map, "baked", std::move(objects)); project.map("objects.map",map);
    project.put("main.scene", "scene 1 Baked\n# blit-map objects.map\n"); CHECK(game.open());
    frame.clear(); CHECK(game.draw_to(frame.surface,0));
    const auto p = frame.pixel(2,2); CHECK(p.g == 255 && std::abs(int(p.a)-128) <= 1);
    CHECK(frame.pixel(4,2).a == 0);
  }

  void blend_reference_pixels_and_bounded_scaled_compositing() {
    std::array<uint8_t,16> source{};
    for(size_t i=0;i<source.size();i+=4) { source[i]=192; source[i+1]=64; source[i+2]=128; source[i+3]=255; }
    blit::Surface sheet(source.data(), blit::PixelFormat::RGBA, {2,2});
    auto asset = std::make_shared<sdk::NativeMapAsset>(); asset->map = std::make_unique<blit::Map>(blit::Rect(0,0,1,1));
    asset->prepared_pages.push_back(&sheet); asset->image_layers.push_back({0,{},true,true});
    blit::MapLayer image; image.kind = blit::MapLayerKind::Image; add_layer(*asset->map,"image",std::move(image));
    sdk::MapCompositor compositor; Frame frame(129,4);
    struct Reference { const char *mode; int r,g,b; };
    // Fixed W3C separable-blend reference values for B=(64,128,192), S=(192,64,128).
    constexpr Reference references[]{
      {"normal",192,64,128},{"add",255,192,255},{"multiply",48,32,96},{"screen",208,160,224},
      {"overlay",96,65,192},{"darken",64,64,128},{"lighten",192,128,192},{"color-dodge",255,171,255},
      {"color-burn",1,0,129},{"hard-light",161,64,192},{"soft-light",96,96,192},{"difference",128,64,64},{"exclusion",160,128,127}
    };
    for(const auto &reference : references) {
      auto &layer = asset->map->layers.at("image"); layer.blend_mode=reference.mode; compositor.prepare(asset);
      frame.surface.pen = {64,128,192}; frame.surface.clear();
      compositor.draw(frame.surface, {-100000,-100000,172,6}, {}, 0, .75f);
      for(int y=0;y<4;++y) for(int x=0;x<129;++x) {
        const auto p = frame.pixel(x,y);
        CHECK(std::abs(int(p.r)-reference.r)<=1 && std::abs(int(p.g)-reference.g)<=1 && std::abs(int(p.b)-reference.b)<=1 && p.a==255);
      }
    }
    auto &layer = asset->map->layers.at("image"); layer.blend_mode="multiply"; layer.opacity=.5f; layer.tint=0xff80ffffu;
    compositor.prepare(asset); frame.clear(); compositor.draw(frame.surface,{0,0,2,2});
    auto p=frame.pixel(0,0); CHECK(p.r==192 && p.g==32 && p.b==128 && std::abs(int(p.a)-128)<=1);
    const auto allocated=allocations;
    for(unsigned i=0;i<8;++i) compositor.draw(frame.surface,{-100000,-100000,172,6},{},0,.75f);
    CHECK(allocations==allocated);
    auto grouped = std::make_shared<sdk::NativeMapAsset>();
    grouped->map = std::make_unique<blit::Map>(blit::Rect(0,0,1,1)); grouped->prepared_pages.push_back(&sheet);
    blit::MapLayer group; group.kind=blit::MapLayerKind::Group; group.opacity=.5f; group.tint=0x80ffffffu; group.offset=blit::Vec2(2,1); group.blend_mode="multiply";
    add_layer(*grouped->map,"group",std::move(group));
    blit::MapLayer child; child.kind=blit::MapLayerKind::Image; child.parent=0; child.opacity=.5f; child.tint=0xffff80ffu; child.offset=blit::Vec2(1,0);
    add_layer(*grouped->map,"child",std::move(child)); grouped->image_layers.resize(2); grouped->image_layers[1].page=0;
    compositor.prepare(grouped); frame.surface.pen={64,128,192}; frame.surface.clear(); compositor.draw(frame.surface,{0,0,129,4});
    p=frame.pixel(3,1); CHECK(std::abs(int(p.r)-72)<=1 && std::abs(int(p.g)-112)<=1 && std::abs(int(p.b)-160)<=1);
    p=frame.pixel(2,1); CHECK(p.r==64 && p.g==128 && p.b==192);
    grouped->map->layers.at("group").visible=false; compositor.prepare(grouped);
    frame.surface.pen={64,128,192}; frame.surface.clear(); compositor.draw(frame.surface,{0,0,129,4});
    p=frame.pixel(3,1); CHECK(p.r==64 && p.g==128 && p.b==192);
  }

  void tiled_primary_group_reference() {
    // Original fixture/provenance: tools/blit-tools/tests/fixtures/tiled12/group-reference.tmj + catalog.json.
    // Expected pixels are from the official Tiled 1.12.2 rasterizer, not this compositor.
    std::array<uint8_t,12> pixels{{100,160,220,255,200,40,80,255,40,200,120,255}};
    blit::Surface page(pixels.data(),blit::PixelFormat::RGBA,{3,1});
    auto asset=std::make_shared<sdk::NativeMapAsset>(); asset->map=std::make_unique<blit::Map>(blit::Rect(0,0,6,1));
    CHECK(asset->map->set_cell_size({1,1})); asset->prepared_pages.push_back(&page);
    for(unsigned i=0;i<3;++i) asset->prepared_tiles.push_back({&page,{int(i),0,1,1},{},{},i+1});
    constexpr int parents[]{-1,-1,1,1,-1,4,4,-1,7,7};
    constexpr const char *refs[]{"111111","000000","200000","330000","000000","002000","003300","000000","000020","000033"};
    for(unsigned i=0;i<10;++i) {
      blit::MapLayer layer; layer.parent=parents[i]; layer.layer=10-int(i);
      if(i==1||i==4||i==7) { layer.kind=blit::MapLayerKind::Group; layer.opacity=.5f; }
      else for(unsigned x=0;x<6;++x) layer.tiles.push_back(unsigned(refs[i][x]-'0'));
      if(i==1||i==7||i==9) layer.blend_mode="multiply";
      const auto name="layer"+std::to_string(i); add_layer(*asset->map,name.c_str(),std::move(layer));
    }
    sdk::MapCompositor compositor; compositor.prepare(asset); Frame frame(6,1); compositor.draw(frame.surface,{0,0,6,1});
    constexpr int expected[][3]{{95,150,135},{70,180,170},{95,150,135},{70,180,170},{87,89,111},{58,143,162}};
    for(int x=0;x<6;++x) { const auto p=frame.pixel(x,0); CHECK(std::abs(int(p.r)-expected[x][0])<=1 && std::abs(int(p.g)-expected[x][1])<=1 && std::abs(int(p.b)-expected[x][2])<=1 && p.a==255); }
  }

  void clipped_art_and_projection_surface_regressions() {
    Frame wide(512,1), pixel(2,2);
    for(unsigned x=0;x<512;++x) { wide.pixels[x*4+(x>=256?0:1)]=255; wide.pixels[x*4+3]=255; }
    blit::MapTileArt art{&wide.surface,{0,0,512,1},{},{},1};
    blit::draw_map_art(pixel.surface,art,blit::Vec2(-300,0),blit::Vec2(),{512,1},0,false);
    CHECK(pixel.red(0,0));

    Frame atlas(100,2); for(size_t i=0;i<atlas.pixels.size();i+=4) { atlas.pixels[i]=255; atlas.pixels[i+3]=255; }
    blit::Map rectangular({0,0,1,11}); CHECK(rectangular.set_cell_size({100,2}));
    std::vector<blit::TileRef> refs(11); refs[10]=1; rectangular.add_layer("ground",std::move(refs));
    rectangular.layers.at("ground").transforms.resize(11); rectangular.layers.at("ground").transforms[10]=1;
    pixel.clear(); rectangular.layers.at("ground").draw(pixel.surface,atlas.surface,{49,0,2,2});
    CHECK(pixel.red(0,0) && pixel.red(1,1));

    Frame red(32,18); for(size_t i=0;i<red.pixels.size();i+=4) { red.pixels[i]=255; red.pixels[i+3]=255; }
    auto oblique=std::make_shared<sdk::NativeMapAsset>(); oblique->map=std::make_unique<blit::Map>(blit::Rect(0,0,1,1));
    CHECK(oblique->map->set_cell_size({32,18})); oblique->map->projection.kind=blit::MapProjectionKind::Oblique; oblique->map->projection.skew_y=1000;
    oblique->map->add_layer("ground",{1}); oblique->map->art_overhang={37,37};
    oblique->prepared_tiles.push_back({&red.surface,{0,0,32,18},{},{},1});
    sdk::MapCompositor compositor; compositor.prepare(oblique); Frame output(32,18); compositor.draw(output.surface,{0,0,32,18});
    CHECK(output.red(0,0) && output.red(31,17));
    output.clear(); compositor.draw(output.surface,{0,0,32,18},{},0,.5f); CHECK(output.red(0,0) && output.red(15,8));

    auto broad=std::make_shared<sdk::NativeMapAsset>(); broad->map=std::make_unique<blit::Map>(blit::Rect(0,0,1,1));
    CHECK(broad->map->set_cell_size({1,1})); broad->map->projection.kind=blit::MapProjectionKind::Oblique; broad->map->projection.skew_x=1000000000;
    broad->map->add_layer("ground",{1}); broad->map->art_overhang={3,3}; broad->prepared_tiles.push_back({&red.surface,{0,0,2,2},{},{},1});
    compositor.prepare(broad); output.clear(); compositor.draw(output.surface,{0,0,320,240}); CHECK(output.red(0,0));
    output.clear(); compositor.draw(output.surface,{0,0,320,240},{},0,2); CHECK(output.red(0,0));
  }

  void native_offset_overflow_is_transactional() {
    Project project;
    blit::Map map({0,0,1,1}); CHECK(map.set_cell_size({2,2})); map.tilesets={{1,1,"assets/offset.tileset.json","{}"}}; map.add_layer("ground",{1});
    project.map("main.map",map); project.put("main.scene","scene 1 Offsets\nentity keeper\n Transform2D\n");
    nlohmann::json descriptor={{"tile_width",2},{"tile_height",2},{"pages",{{{"image","assets/red.png"}}}},
      {"tile_offset",{INT32_MAX,INT32_MIN}},{"tile_art",{{"1",{{"page",0},{"source",{0,0,2,2}},{"offset",{-INT32_MAX,INT32_MAX}}}}}}};
    project.put("assets/offset.tileset.json",descriptor.dump()); sdk::GameScene game(4); CHECK(game.open());
    auto owner=game.project_assets()->tilemap("main.map"); CHECK(owner->tiles.at(1).offset.x==0 && owner->tiles.at(1).offset.y==-1);
    const auto keeper=game.world.find("keeper");
    descriptor["tile_art"]["1"]["offset"]={1,0}; project.put("assets/offset.tileset.json",descriptor.dump());
    CHECK(!game.open()); CHECK(game.world.alive(keeper)); CHECK(std::strstr(game.last_error()->message,"offset"));
    Frame frame(2,2); CHECK(game.draw_to(frame.surface,0)); CHECK(frame.red(0,0));
    descriptor["tile_art"]["1"]["offset"]={0,-1}; project.put("assets/offset.tileset.json",descriptor.dump());
    CHECK(!game.open()); CHECK(game.world.alive(keeper));
    descriptor["tile_art"]["1"]["offset"]={0,0}; project.put("assets/offset.tileset.json",descriptor.dump()); CHECK(game.open());
    owner=game.project_assets()->tilemap("main.map"); CHECK(owner->tiles.at(1).offset.x==INT32_MAX && owner->tiles.at(1).offset.y==INT32_MIN);
    map.metadata="{\"nested\":"+std::string(70,'[')+"0"+std::string(70,']')+"}"; project.map("main.map",map);
    const auto retained=game.world.find("keeper"); CHECK(!game.open()); CHECK(game.world.alive(retained)); CHECK(std::strstr(game.last_error()->message,"nesting"));
  }

  void empty_and_imageless_native_tilesets() {
    Project project;
    project.put("assets/empty.tileset.json",R"({"tile_width":0,"tile_height":0,"pages":[],"tile_art":{},"metadata":{"class":"Empty"}})");
    project.put("assets/animated.tileset.json",R"({"tile_width":2,"tile_height":2,"object_alignment":"bottomright","pages":[{"image":"assets/green.png"}],"tile_art":{"3":{"page":0,"source":[0,0,2,2]}},"tile_metadata":{"1":{"class":"CollisionOnly"},"2":{}},"properties":["solid"],"tiles":{"1":{"solid":true},"2":{"solid":true}},"animations":[{"name":"cycle","cell":2,"frames":[{"cell":1,"duration_ms":100},{"cell":3,"duration_ms":100}]}]})");
    project.put("assets/metadata.tileset.json",R"({"tile_width":0,"tile_height":0,"pages":[],"tile_art":{},"properties":["door"],"tiles":{"1":{"door":true}},"animations":[{"name":"inert","cell":1,"frames":[{"cell":1,"duration_ms":1}]}]})");
    blit::Map map({0,0,2,1}); CHECK(map.set_cell_size({2,2}));
    map.tilesets={{0,0,"assets/empty.tileset.json","{\"class\":\"Empty\"}"},{10,3,"assets/animated.tileset.json","{}"},{20,3,"assets/metadata.tileset.json","{}"}};
    map.add_layer("ground",{11,0}); blit::MapLayer objects; objects.kind=blit::MapLayerKind::Object;
    objects.metadata=R"({"objects":[{"shape":"tile","tile_ref":11,"x":6,"y":2}]})"; add_layer(map,"objects",std::move(objects));
    project.map("main.map",map); project.put("main.scene","scene 1 Imageless\nentity keeper\n Transform2D\n");
    sdk::GameScene game(4); CHECK(game.open());
    const auto asset=game.project_assets()->tilemap("main.map"); CHECK(asset->map->tilesets.front().first_ref==0 && asset->map->tilesets.front().tile_count==0);
    CHECK(asset->tiles.size()==1 && asset->properties.at("door")[20]);
    CHECK(asset->has_tile(10)&&asset->has_tile(11)&&asset->has_tile(12)&&asset->has_tile(20)&&!asset->has_tile(21));
    CHECK(asset->tile_metadata.at(10).at("class")=="CollisionOnly" && !asset->diagnostics.empty());
    Frame frame(6,2); CHECK(game.draw_to(frame.surface,0)); CHECK(std::all_of(frame.pixels.begin(),frame.pixels.end(),[](uint8_t p){return p==0;}));
    CHECK(game.tile_has_property({0,0},"solid"));
    frame.clear(); CHECK(game.draw_to(frame.surface,100)); CHECK(frame.pixel(0,0).g==255 && frame.pixel(4,0).g==255);
    map.layers.at("ground").tiles[0]=10; project.map("main.map",map); CHECK(game.open()); CHECK(game.tile_has_property({0,0},"solid"));
    frame.clear(); CHECK(game.draw_to(frame.surface,100)); CHECK(frame.pixel(0,0).a==0 && frame.pixel(4,0).g==255);
    const auto keeper=game.world.find("keeper"); map.layers.at("ground").tiles[0]=21; project.map("main.map",map);
    CHECK(!game.open()); CHECK(game.world.alive(keeper));
    frame.clear(); CHECK(game.draw_to(frame.surface,100)); CHECK(frame.pixel(4,0).g==255);
  }

  void tile_property_bits_and_finite_solid_overrides() {
    Project project;
    project.put("assets/props.tileset.json",R"({"tile_width":0,"tile_height":0,"pages":[],"tile_art":{},"properties":["door","solid"],"tiles":{"1":{"door":true,"solid":true},"2":{"door":true}}})");
    blit::Map map({0,0,3,1}); CHECK(map.set_cell_size({2,2}));
    map.tilesets={{1,2,"assets/props.tileset.json","{}"}};
    map.add_layer("ground",{1,2,1});
    project.map("main.map",map);
    project.put("main.map.json",R"({"solid_overrides":[{"x":1,"y":0,"solid":true},{"x":2,"y":0,"solid":false}]})");
    project.put("main.scene","scene 1 Props\nentity keeper\n Transform2D\n");
    sdk::GameScene game(4); CHECK(game.open());
    const uint32_t solid=game.tile_property_bit("solid"), door=game.tile_property_bit("door");
    CHECK(solid && door && solid!=door && !game.tile_property_bit("ladder"));
    CHECK(game.tile_has_property({0,0},solid) && game.tile_has_property({0,0},door));
    // Overrides decide "solid" in both directions, and leave other properties alone.
    CHECK(game.tile_has_property({1,0},solid) && game.tile_has_property({1,0},door));
    CHECK(!game.tile_has_property({2,0},solid) && game.tile_has_property({2,0},door));
    CHECK(!game.tile_has_property({2,0},"solid") && game.tile_has_property({2,0},"door"));
    CHECK(!game.tile_has_property({3,0},door) && !game.tile_has_property({-1,0},solid));
    CHECK(!game.tile_has_property({0,0},uint32_t(0)));
  }

  const char *effect_scene = "scene 1 Effects\nentity a\n Transform2D x=4 y=4\n ParticleEmitter2D asset=assets/spark.vfx.json\n"
    "entity b\n Transform2D x=12 y=4\n ParticleEmitter2D asset=assets/spark.vfx.json\n"
    "entity c\n Transform2D x=20 y=4\n Vfx2D asset=assets/green.vfx.json playing=false\n";
  void authored_effect_slots_transactional_budgets_and_wrap() {
    Project project;
    project.put("assets/spark.vfx.json", R"({"name":"Spark","duration_ms":300,"layers":[{"sprite":"assets/red","cell":0,"particles":{"capacity":4,"burst":1,"lifetime_ms":[80,80],"speed":[0,0]}}]})");
    project.put("assets/green.vfx.json", R"({"name":"Green","duration_ms":100,"layers":[{"sprite":"assets/green","cell":0}]})");
    project.put("main.scene", effect_scene);
    sdk::GameScene game(256); game.set_effect_limits({2,128*1024}); CHECK(game.open());
    CHECK(game.active_effect_playbacks()==2); CHECK(game.effect_playback_bytes()<128*1024);
    auto a=game.world.find("a"), b=game.world.find("b"), c=game.world.find("c");
    CHECK(game.update_effects(1030)); Frame frame(32,12); CHECK(game.draw_to(frame.surface,1030));
    CHECK(frame.red(3,3) && frame.red(11,3));
    auto before=frame.pixels;
    game.world.get<sdk::Vfx2D>(c)->playing=true;
    auto assets=game.project_assets(); const auto reads=assets->stats().read_count;
    auto allocated=allocations;
    CHECK(!game.update_effects(1035)); CHECK(*game.last_error()->message); CHECK(allocations==allocated && assets->stats().read_count==reads);
    frame.clear(); CHECK(game.draw_to(frame.surface,1035)); CHECK(frame.pixels==before);
    game.world.get<sdk::Vfx2D>(c)->playing=false; CHECK(game.update_effects(1040));
    auto *emitter=game.world.get<sdk::ParticleEmitter2D>(a); std::strcpy(emitter->asset,"assets/unknown.vfx.json");
    allocated=allocations; CHECK(!game.update_effects(1045)); CHECK(allocations==allocated && assets->stats().read_count==reads);
    std::strcpy(emitter->asset,"assets/spark.vfx.json"); emitter->emitting=false; CHECK(game.update_effects(1050));
    emitter->emitting=true; CHECK(game.update_effects(1060)); CHECK(game.update_effects(1090));
    frame.clear(); CHECK(game.draw_to(frame.surface,1090)); CHECK(frame.red(3,3) && !frame.red(11,3));
    game.set_effect_limits({2,1}); CHECK(!game.open()); CHECK(game.world.alive(a)&&game.world.alive(b)); CHECK(game.update_effects(1100));
    game.set_effect_limits({1,128*1024}); CHECK(!game.open()); CHECK(game.world.alive(a));
    game.set_effect_limits({2,128*1024}); clock_time=UINT32_MAX-20; CHECK(game.open());
    CHECK(game.update_effects(UINT32_MAX-10)); CHECK(game.update_effects(9));
    frame.clear(); CHECK(game.draw_to(frame.surface,9)); CHECK(frame.red(3,3)&&frame.red(11,3));
    game.reset_effects_clock(1000); CHECK(game.update_effects(1000));
    frame.clear(); CHECK(game.draw_to(frame.surface,1000)); CHECK(frame.red(3,3));
    CHECK(game.update_effects(1070)); frame.clear(); CHECK(game.draw_to(frame.surface,1070)); CHECK(!frame.red(3,3));
    CHECK(game.update_effects(1400)); CHECK(game.active_effect_playbacks()==0);
    auto effect=game.world.get<sdk::Vfx2D>(game.world.find("c")); effect->playing=true;
    allocated=allocations; CHECK(game.update_effects(1410)); CHECK(game.active_effect_playbacks()==1);
    frame.clear(); CHECK(game.draw_to(frame.surface,1410)); CHECK(frame.pixel(20,4).g==255); CHECK(allocations==allocated);
    project.put("main.scene","scene 1 Empty\n"); game.set_effect_limits({0,0}); CHECK(game.open()); CHECK(game.effect_playback_bytes()==0);
  }

  void exact_expiry_reuses_one_active_slot() {
    Project project;
    project.put("assets/green.vfx.json",R"({"name":"Green","duration_ms":100,"layers":[{"sprite":"assets/green","cell":0}]})");
    project.put("main.scene","scene 1 Slot\nentity a\n Transform2D x=2 y=2\n Vfx2D asset=assets/green.vfx.json\nentity b\n Transform2D x=8 y=2\n Vfx2D asset=assets/green.vfx.json playing=false\n");
    sdk::GameScene game(8); game.set_effect_limits({1,65536}); CHECK(game.open()); CHECK(game.update_effects(1099));
    auto *next=game.world.get<sdk::Vfx2D>(game.world.find("b")); next->playing=true;
    Frame frame(16,8); const auto allocated=allocations;
    CHECK(game.update_effects(1100)); CHECK(game.active_effect_playbacks()==1); CHECK(game.draw_to(frame.surface,1100));
    CHECK(frame.pixel(2,2).a==0 && frame.pixel(8,2).g==255 && allocations==allocated);
    CHECK(game.update_effects(1200)); CHECK(game.active_effect_playbacks()==0); CHECK(game.update_effects(1210)); CHECK(game.active_effect_playbacks()==0);
  }

  void compare_capture(Frame &frame,const nlohmann::json &capture,int tolerance=0) {
    const int width=capture.at("size")[0],height=capture.at("size")[1]; CHECK(frame.surface.bounds.w==width && frame.surface.bounds.h==height);
    for(size_t p=0;p<size_t(width)*height;++p) for(size_t c=0;c<4;++c) {
      const int expected=capture.at("pixels")[p][c];
      if(std::abs(int(frame.pixels[p*4+c])-expected)>tolerance) {
        std::fprintf(stderr,"primary raster (%zu,%zu) channel%zu actual%u expected%d\n",p%width,p/width,c,frame.pixels[p*4+c],expected); CHECK(false);
      }
    }
  }

  void primary_half_repeat_and_writer_contract() {
    const auto fixtures=std::filesystem::u8path(NATIVE_ASSET_FIXTURE_DIR);
    sdk::ProjectAssets half(fixtures/"half"); const auto image=half.image("two.png");
    auto asset=std::make_shared<sdk::NativeMapAsset>(); asset->map=std::make_unique<blit::Map>(blit::Rect(0,0,8,16)); CHECK(asset->map->set_cell_size({1,1}));
    asset->prepared_pages.push_back(&image->surface); blit::MapLayer objects; objects.kind=blit::MapLayerKind::Object; add_layer(*asset->map,"objects",std::move(objects)); asset->object_layers.resize(1);
    constexpr double positions[][4]{{.5,2,2,1},{-.5,5,2,1},{.5,8,2.5,1.5},{-.5,11,2.5,1.5},{4,14,2,1}};
    for(const auto &p:positions) { sdk::NativeMapData::TileObject object; object.page=0; object.position={p[0],p[1]}; object.pivot={0,1}; object.size={p[2],p[3]}; asset->object_layers[0].push_back(object); }
    sdk::MapCompositor compositor;
    for(int zoom:{1,2}) {
      const auto capture=half.json("half.scale"+std::to_string(zoom)+".rgba.json"); Frame plain{int((*capture)["size"][0]),int((*capture)["size"][1])};
      asset->map->layers.at("objects").blend_mode="normal"; compositor.prepare(asset); compositor.draw(plain.surface,{0,0,8,16},{},0,float(zoom)); compare_capture(plain,*capture);
      asset->map->layers.at("objects").blend_mode="multiply"; compositor.prepare(asset); Frame hooked(plain.surface.bounds.w,plain.surface.bounds.h); compositor.draw(hooked.surface,{0,0,8,16},{},0,float(zoom)); compare_capture(hooked,*capture);
    }
    uint8_t indices[]{1,2}; blit::Pen palette[]{{0,0,0,0},{25,75,125,128},{200,100,50,255}}; blit::Surface paletted(indices,blit::PixelFormat::P,{2,1}); paletted.palette=palette;
    blit::MapTileArt art{&paletted,{0,0,2,1},{},{},1}; Frame plain(2,1),hooked(2,1); bool semi=false;
    blit::draw_map_art(plain.surface,art,{0,0},{},{2,1},0,false);
    blit::draw_map_art(hooked.surface,art,{0,0},{},{2,1},0,false,0,1,+[](void *context,blit::Surface &target,blit::Point point,blit::Pen source) {
      *static_cast<bool *>(context)|=source.a==128; target.pen=source; target.pixel(point);
    },&semi);
    CHECK(semi && plain.pixels==hooked.pixels && hooked.pixel(0,0).a==128);
    sdk::ProjectAssets repeat(fixtures/"repeat"); const auto page=repeat.image("two.png");
    auto repeated=std::make_shared<sdk::NativeMapAsset>(); repeated->map=std::make_unique<blit::Map>(blit::Rect(0,0,8,4)); repeated->prepared_pages.push_back(&page->surface);
    blit::MapLayer layer; layer.kind=blit::MapLayerKind::Image; layer.offset=blit::Vec2(.5f,1); add_layer(*repeated->map,"repeat",std::move(layer)); repeated->image_layers.push_back({0,{},true,false}); compositor.prepare(repeated);
    for(const auto entry:{std::pair{"1",1.f},std::pair{"2",2.f},std::pair{"0.75",.75f}}) { const auto capture=repeat.json(std::string("repeat.scale")+entry.first+".rgba.json"); Frame frame{int((*capture)["size"][0]),int((*capture)["size"][1])}; compositor.draw(frame.surface,{0,0,8,4},{},0,entry.second); compare_capture(frame,*capture); }
    sdk::ProjectAssets negative(fixtures/"negative"); const auto one=negative.image("one.png"); repeated->prepared_pages[0]=&one->surface; repeated->image_layers[0]={0,{},true,true}; repeated->map->layers.at("repeat").offset=blit::Vec2(-.5f,-.5f); compositor.prepare(repeated);
    const auto capture=negative.json("negative.scale0.125.rgba.json"); Frame small(8,8); const auto allocated=allocations;
    for(unsigned i=0;i<16;++i) compositor.draw(small.surface,{0,0,64,64},{},0,.125f); CHECK(allocations==allocated); compare_capture(small,*capture);
  }

  void primary_blend_case_catalog(const std::filesystem::path &directory,const char *name) {
    sdk::ProjectAssets fixtures(directory); const auto catalog=fixtures.json(name); size_t cases=0; std::array<int,4> maximum{};
    const auto packed=[](const nlohmann::json &rgba) { return (rgba[0].get<uint32_t>()<<24)|(rgba[1].get<uint32_t>()<<16)|(rgba[2].get<uint32_t>()<<8)|rgba[3].get<uint32_t>(); };
    for(const auto &test:catalog->at("cases")) {
      std::array<uint8_t,4> pixels{}; for(size_t c=0;c<4;++c) pixels[c]=test.at("source_rgba")[c].get<uint8_t>(); blit::Surface source(pixels.data(),blit::PixelFormat::RGBA,{1,1});
      auto asset=std::make_shared<sdk::NativeMapAsset>(); asset->map=std::make_unique<blit::Map>(blit::Rect(0,0,1,1)); CHECK(asset->map->set_cell_size({1,1})); asset->prepared_pages.push_back(&source);
      const auto variant=test.value("variant",std::string("leaf"));
      if(variant=="parent") { blit::MapLayer parent; parent.kind=blit::MapLayerKind::Group; parent.opacity=test.value("parent_opacity",1.f); if(test.contains("parent_tint_rgba")) parent.tint=packed(test["parent_tint_rgba"]); add_layer(*asset->map,"parent",std::move(parent)); }
      blit::MapLayer layer; layer.kind=variant=="object"?blit::MapLayerKind::Object:blit::MapLayerKind::Image; layer.parent=variant=="parent"?0:-1; layer.opacity=test.value("leaf_opacity",1.f); layer.blend_mode=test.at("mode").get<std::string>(); if(test.contains("tint_rgba")) layer.tint=packed(test["tint_rgba"]);
      const size_t index=asset->map->layer_order.size(); add_layer(*asset->map,"leaf",std::move(layer));
      if(variant=="object") { asset->object_layers.resize(index+1); sdk::NativeMapData::TileObject object; object.page=0; object.size={1,1}; object.opacity=test.value("object_opacity",1.f); asset->object_layers[index].push_back(object); }
      else { asset->image_layers.resize(index+1); asset->image_layers[index].page=0; }
      Frame output(1,1); const auto &back=test.at("backdrop_rgba"); output.surface.pen={back[0].get<int>(),back[1].get<int>(),back[2].get<int>(),back[3].get<int>()}; output.surface.clear(); sdk::MapCompositor compositor; compositor.prepare(asset); compositor.draw(output.surface,{0,0,1,1});
      const bool rich=test["mode"]!="normal" || test["source_rgba"][3]!=255 || test.value("leaf_opacity",1.f)!=1 || test.value("parent_opacity",1.f)!=1 || test.value("object_opacity",1.f)!=1 || test.contains("tint_rgba") || test.contains("parent_tint_rgba");
      for(size_t c=0;c<4;++c) {
        const int error=std::abs(int(output.pixels[c])-test["expected_rgba"][c].get<int>()); maximum[c]=std::max(maximum[c],error);
        if(error>(rich?(c==3?1:2):0)) { std::fprintf(stderr,"blend primary %s case%zu mode%s variant%s channel%zu actual%u expected%d\n",name,cases,test["mode"].get_ref<const std::string &>().c_str(),variant.c_str(),c,output.pixels[c],test["expected_rgba"][c].get<int>()); CHECK(false); }
      }
      ++cases;
    }
    std::printf("%zu primary blend/tint cases matched: %s maxRGBA=%d,%d,%d,%d\n",cases,name,maximum[0],maximum[1],maximum[2],maximum[3]);
  }

  void leaf_overlap_and_clipped_parallax() {
    Frame red(2,1),green(2,1); red.surface.pen={200,40,80}; red.surface.clear(); green.surface.pen={40,200,120}; green.surface.clear();
    auto asset=std::make_shared<sdk::NativeMapAsset>(); asset->map=std::make_unique<blit::Map>(blit::Rect(0,0,2,1)); CHECK(asset->map->set_cell_size({1,1})); asset->map->add_layer("leaf",{1,2}); asset->map->layers.at("leaf").opacity=.5f; asset->prepared_tiles={{&red.surface,{0,0,2,1},{},{},1},{&green.surface,{0,0,2,1},{},{},2}};
    sdk::MapCompositor compositor; compositor.prepare(asset); Frame output(3,1); output.surface.pen={100,160,220}; output.surface.clear(); compositor.draw(output.surface,{0,0,3,1});
    constexpr int expected[][3]{{150,100,150},{95,150,135},{70,180,170}};
    for(int x=0;x<3;++x) { const auto p=output.pixel(x,0); CHECK(std::abs(p.r-expected[x][0])<=1 && std::abs(p.g-expected[x][1])<=1 && std::abs(p.b-expected[x][2])<=1); }
    asset->map->layers.at("leaf").kind=blit::MapLayerKind::Object; asset->object_layers.resize(1);
    for(unsigned i=0;i<2;++i) { const auto ref=i+1; sdk::NativeMapData::TileArt data; data.source={0,0,2,1}; asset->tiles.emplace(ref,data); sdk::NativeMapData::TileObject object; object.tile=ref; object.position={double(i),1}; object.pivot={0,1}; object.size={2,1}; asset->object_layers[0].push_back(object); }
    compositor.prepare(asset); output.surface.pen={100,160,220}; output.surface.clear(); compositor.draw(output.surface,{0,0,3,1});
    for(int x=0;x<3;++x) { const auto p=output.pixel(x,0); CHECK(std::abs(p.r-expected[x][0])<=1 && std::abs(p.g-expected[x][1])<=1 && std::abs(p.b-expected[x][2])<=1); }
    Project project; blit::Map map({0,0,4,1}); CHECK(map.set_cell_size({2,2})); blit::MapLayer image; image.kind=blit::MapLayerKind::Image; image.parallax=blit::Vec2(.5f,1); image.metadata=R"({"image":"assets/red.png","x":4,"y":0})"; add_layer(map,"image",std::move(image)); project.map("main.map",map); project.put("main.scene","scene 1 Parallax\n"); sdk::GameScene game(4); CHECK(game.open()); Frame full(8,2),clipped(8,2); CHECK(game.draw_to(full.surface,0,{4,0})); clipped.surface.clip={2,0,2,2}; CHECK(game.draw_to(clipped.surface,0,{4,0})); CHECK(full.red(2,0)&&clipped.red(2,0)&&clipped.red(3,1)&&clipped.pixel(1,0).a==0);
  }

  void scene_map_includes_and_ambiguity() {
    Project project;
    project.put("assets/red.tileset.json",R"({"image":"assets/red.png","tile_size":2})");
    project.put("assets/green.tileset.json",R"({"image":"assets/green.png","tile_size":2})");
    blit::Map map({0,0,1,1}); CHECK(map.set_cell_size({2,2})); map.tilesets={{1,1,"assets/red.tileset.json","{}"}}; map.add_layer("ground",{1});
    project.map("assets/shared.map",map); project.put("generated.scene","scene 1 Generated\n# blit-map assets/shared.map\n");
    project.put("main.scene","scene 1 Authored\ninclude generated.scene\nentity keeper\n Transform2D x=2\n");
    sdk::GameScene game(8); CHECK(game.open()); Frame frame(2,2); CHECK(game.draw_to(frame.surface,0)); CHECK(frame.red(0,0));
    char snapshot[4096]; const auto length=game.scene_runtime()->save(snapshot,sizeof(snapshot)); CHECK(length>0);
    map.tilesets[0].source="assets/green.tileset.json"; project.map("assets/other.map",map);
    project.put("generated.scene","scene 1 Generated\n# blit-map assets/other.map\n");
    game.position("keeper")->x=90; sdk::SceneError error; CHECK(game.scene_runtime()->restore({snapshot,size_t(length)},error));
    CHECK(game.position("keeper")->x==2); frame.clear(); CHECK(game.draw_to(frame.surface,0)); CHECK(frame.red(0,0));
    CHECK(game.open()); frame.clear(); CHECK(game.draw_to(frame.surface,0)); CHECK(frame.pixel(0,0).g==255);
    project.put("generated.scene","scene 1 Generated\n# blit-map assets/shared.map\n");
    project.put("other.scene","scene 1 Other\n# blit-map assets/other.map\n");
    project.put("main.scene","scene 1 Ambiguous\ninclude generated.scene\ninclude other.scene\nentity keeper\n Transform2D\n");
    const auto retained=game.world.find("keeper"); CHECK(!game.open()); CHECK(game.world.alive(retained)); CHECK(std::strstr(game.last_error()->message,"different native maps"));
    project.map("main.map",map); CHECK(game.open()); frame.clear(); CHECK(game.draw_to(frame.surface,0)); CHECK(frame.pixel(0,0).g==255);
    project.put("plain.scene","scene 1 Plain\n"); CHECK(game.open(nullptr,"plain.scene")); CHECK(!game.tilemap());
  }

  void fractional_fit_primary_pixels() {
    Project project;
    constexpr uint8_t png[]{137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,3,0,0,0,2,8,6,0,0,0,157,116,102,26,0,0,0,34,73,68,65,84,120,156,99,96,96,96,248,175,202,203,254,223,75,138,239,63,3,183,188,240,127,3,29,169,255,161,150,138,255,1,88,235,8,8,108,45,191,222,0,0,0,0,73,69,78,68,174,66,96,130};
    project.put("assets/fit.png",{reinterpret_cast<const char *>(png),sizeof(png)});
    project.put("assets/fit.tileset.json",R"({"tile_width":3,"tile_height":2,"render_size":"grid","fill_mode":"preserve-aspect-fit","tile_offset":[1,-1],"pages":[{"image":"assets/fit.png"}],"tile_art":{"1":{"page":0,"source":[0,0,3,2]}}})");
    blit::Map map({0,0,4,3}); CHECK(map.set_cell_size({4,4})); map.tilesets={{1,1,"assets/fit.tileset.json","{}"}};
    std::vector<blit::TileRef> refs(12); refs[5]=1; map.add_layer("grid",std::move(refs));
    blit::MapLayer objects; objects.kind=blit::MapLayerKind::Object;
    objects.metadata=R"({"objects":[{"shape":"tile","tile_ref":1,"x":9,"y":10,"width":5,"height":5,"alignment":"bottomleft"}]})"; add_layer(map,"objects",std::move(objects));
    project.map("main.map",map); project.put("main.scene","scene 1 Fit\n"); sdk::GameScene game(4); CHECK(game.open());
    Frame frame(16,12); CHECK(game.draw_to(frame.surface,0)); std::vector<uint8_t> expected(frame.pixels.size());
    // Official Tiled1.12.2 fit-reference.tmj pixels; common offset is applied ONCE.
    constexpr int samples[][6]{{5,3,0,0,0,255},{6,3,0,0,0,255},{7,3,37,13,7,255},{8,3,74,26,14,255},{5,4,0,0,0,255},{6,4,0,0,0,255},{7,4,37,13,7,255},{8,4,74,26,14,255},{11,4,0,0,0,255},{12,4,37,13,7,255},{13,4,37,13,7,255},{14,4,74,26,14,255},{15,4,74,26,14,255},{5,5,11,31,19,255},{6,5,11,31,19,255},{7,5,48,44,26,255},{8,5,85,57,33,255},{11,5,0,0,0,255},{12,5,37,13,7,255},{13,5,37,13,7,255},{14,5,74,26,14,255},{15,5,74,26,14,255},{11,6,11,31,19,255},{12,6,48,44,26,255},{13,6,48,44,26,255},{14,6,85,57,33,255},{15,6,85,57,33,255},{11,7,11,31,19,255},{12,7,48,44,26,255},{13,7,48,44,26,255},{14,7,85,57,33,255},{15,7,85,57,33,255}};
    for(const auto &sample:samples) for(unsigned c=0;c<4;++c) expected[(size_t(sample[1])*16+sample[0])*4+c]=uint8_t(sample[c+2]);
    for(size_t i=0;i<expected.size();++i) if(frame.pixels[i]!=expected[i]) {
      std::fprintf(stderr,"fractional fit pixel (%zu,%zu) channel%zu actual%u expected%u\n",(i/4)%16,(i/4)/16,i%4,frame.pixels[i],expected[i]); CHECK(false);
    }
    const auto asset=game.project_assets()->tilemap("main.map"); CHECK(std::abs(asset->tiles.at(1).draw_size.y-8.0/3)<1e-12);
    sdk::NativeMapReader reader{
      [&](std::string_view path,size_t limit){return *game.project_assets()->text(path,limit);},
      [&](std::string_view path){return std::filesystem::exists(game.project_assets()->path(path));},
      [&](std::string_view path,int key){return game.project_assets()->image(path,key)->surface.bounds;},12};
    bool rejected=false; try { sdk::prepare_native_map("main.map",reader); } catch(const sdk::NativeMapError &e) { rejected=std::strstr(e.what(),"image_budget"); } CHECK(rejected);
  }

  void consume_staged_native(const std::filesystem::path &root) {
    sdk::ProjectAssets assets(root); const auto map=assets.tilemap("generated/file-payload.generated.map");
    CHECK(map->tile_has_property({0,0},"solid"));
    const auto flags=assets.text("generated/file-payload.generated.map.props"); sdk::TileProps props;
    CHECK(props.load(reinterpret_cast<const uint8_t *>(flags->data()),flags->size(),0xb88b96fb24bd00bfULL)); CHECK(props.has(1,1u));
    bool binary=false,text=false,semicolon=false;
    for(const auto &property:map->tile_metadata.at(1).at("properties")) {
      if(property.value("type",std::string{})!="file" || !property.contains("resolved") || property["resolved"]=="") continue;
      const auto path=property["resolved"].get<std::string>(); const auto bytes=assets.text(path);
      if(path=="authoring/rules.bin") { std::string expected="BLIT-original-rule-payload"; expected.append("\0\1\x80\xff",4); CHECK(*bytes==expected); binary=true; }
      else if(path=="authoring/rules.txt") { CHECK(*bytes=="Original authoring rule text.\n"); text=true; }
      else if(path=="authoring/rules;extra.txt") { CHECK(*bytes=="Original semicolon-named payload.\n"); semicolon=true; }
      else CHECK(false);
    }
    CHECK(binary&&text&&semicolon); sdk::MapCompositor compositor; compositor.prepare(map); Frame frame(16,16); compositor.draw(frame.surface,{0,0,16,16});
    bool visible=false; for(size_t i=3;i<frame.pixels.size();i+=4) visible|=frame.pixels[i]!=0; CHECK(visible);
    std::puts("staged native map rendered, sparse BTP2 flag queried, and original binary/text/semicolon payloads consumed");
  }

  void imported_native_join(const std::filesystem::path &root) {
    Project project;
    std::filesystem::copy(root/"generated",project.root/"generated",std::filesystem::copy_options::recursive);
    sdk::ProjectAssets references(root); sdk::GameScene game(64);
    constexpr const char *names[]{"isometric","sparse","oblique","baked","group-reference","metadata-only","infinite-flat","transparent","imageless-placed","fit-reference"};
    for(const char *name:names) {
      const auto scene="generated/"+std::string(name)+".generated.scene"; CHECK(game.open(nullptr,scene)); CHECK(game.tilemap());
      const auto &map=*game.tilemap(); Frame frame(64,64); const auto bounds=map.pixel_bounds(); CHECK(game.draw_to(frame.surface,0,{bounds.x,bounds.y}));
      if(std::strcmp(name,"isometric")==0) CHECK(map.projection.kind==blit::MapProjectionKind::Isometric);
      if(std::strcmp(name,"oblique")==0) CHECK(map.projection.kind==blit::MapProjectionKind::Oblique);
      if(std::strcmp(name,"sparse")==0||std::strcmp(name,"infinite-flat")==0) {
        CHECK(map.infinite); for(const auto &[key,layer]:map.layers) if(layer.kind==blit::MapLayerKind::Tile) CHECK(layer.tiles.empty()&&!layer.chunks.empty());
      }
      if(std::strcmp(name,"transparent")==0) for(size_t i=3;i<frame.pixels.size();i+=4) CHECK(frame.pixels[i]==0);
      if(std::strcmp(name,"imageless-placed")==0) {
        Frame timing(16,8); CHECK(game.draw_to(timing.surface,0)); auto p=timing.pixel(8,7); CHECK(p.r==100&&p.g==160&&p.b==220&&p.a==255);
        CHECK(game.tile_has_property({0,0},"solid")); timing.clear(); CHECK(game.draw_to(timing.surface,100));
        p=timing.pixel(8,7); CHECK(p.r==200&&p.g==40&&p.b==80&&p.a==255); CHECK(game.tile_has_property({0,0},"solid"));
      }
      if(std::strcmp(name,"group-reference")==0||std::strcmp(name,"fit-reference")==0) {
        const auto golden=references.json(std::string(name)+".rgba.json"); const int w=(*golden)["size"][0],h=(*golden)["size"][1]; Frame actual(w,h); CHECK(game.draw_to(actual.surface,0));
        for(size_t i=0;i<size_t(w)*h;++i) for(size_t c=0;c<4;++c) CHECK(std::abs(int(actual.pixels[i*4+c])-(*golden)["pixels"][i][c].get<int>())<=(c==3?0:1));
        if(std::strcmp(name,"fit-reference")==0) {
          const auto doubled=references.json("fit-reference.scale2.rgba.json"); const auto asset=game.project_assets()->tilemap("generated/fit-reference.generated.map"); sdk::MapCompositor compositor; compositor.prepare(asset); Frame twice(w*2,h*2); compositor.draw(twice.surface,{0,0,double(w),double(h)},{},0,2);
          for(size_t i=0;i<size_t(w*h*4);++i) for(size_t c=0;c<4;++c) CHECK(std::abs(int(twice.pixels[i*4+c])-(*doubled)["pixels"][i][c].get<int>())<=(c==3?0:1));
        }
      }
    }
    std::puts("all10 actual host-converted native scenes loaded and rendered; primary group/fit references matched");
  }
}

int main(int argc, char **argv) {
  if(argc==3&&std::strcmp(argv[1],"--consume-staged")==0) { consume_staged_native(std::filesystem::u8path(argv[2])); return 0; }
  sparse_pages_projection_queries_and_transactional_scene_load();
  legacy_map_and_baked_image_objects();
  blend_reference_pixels_and_bounded_scaled_compositing();
  tiled_primary_group_reference();
  clipped_art_and_projection_surface_regressions();
  native_offset_overflow_is_transactional();
  empty_and_imageless_native_tilesets();
  tile_property_bits_and_finite_solid_overrides();
  authored_effect_slots_transactional_budgets_and_wrap();
  exact_expiry_reuses_one_active_slot();
  scene_map_includes_and_ambiguity();
  fractional_fit_primary_pixels();
  primary_half_repeat_and_writer_contract();
  leaf_overlap_and_clipped_parallax();
  primary_blend_case_catalog(std::filesystem::u8path(NATIVE_ASSET_FIXTURE_DIR)/"blend","blend-grid.cases.json");
  primary_blend_case_catalog(std::filesystem::u8path(NATIVE_ASSET_FIXTURE_DIR)/"tint","tint.cases.json");
  if(argc>1) imported_native_join(std::filesystem::absolute(std::filesystem::u8path(argv[1])));
  std::puts("native map/effect asset integration passed");
}
