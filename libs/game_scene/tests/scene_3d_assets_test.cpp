#include "project_assets.hpp"
#include "../../world/builtin_defaults.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace {
  namespace fs = std::filesystem;
  using Json = nlohmann::json;
  [[noreturn]] void fail(const char *expression, int line) {
    std::fprintf(stderr, "scene_3d_assets_test.cpp:%d: assertion failed: %s\n", line, expression);
    std::exit(EXIT_FAILURE);
  }
  #define CHECK(expression) do { if(!(expression)) fail(#expression, __LINE__); } while(false)

  constexpr unsigned char opaque_png[] = {0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0,0,0,0x0d,0x49,0x48,0x44,0x52,0,0,0,2,0,0,0,2,8,6,0,0,0,0x72,0xb6,0x0d,0x24,0,0,0,0x13,0x49,0x44,0x41,0x54,0x78,0x9c,0x63,0xf8,0xcf,0xc0,0xf0,0x1f,0x0c,0x19,0x18,0xfe,0x83,1,0,0x49,0xc8,9,0xf7,0x14,0x63,0x32,0x9d,0,0,0,0,0x49,0x45,0x4e,0x44,0xae,0x42,0x60,0x82};
  constexpr unsigned char alpha_png[] = {0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0,0,0,0x0d,0x49,0x48,0x44,0x52,0,0,0,1,0,0,0,1,8,6,0,0,0,0x1f,0x15,0xc4,0x89,0,0,0,0x0d,0x49,0x44,0x41,0x54,0x78,0x9c,0x63,0xf8,0xcf,0xc0,0xf0,0x0f,0,4,0xff,1,0xfe,0xfb,0x6c,0x5c,0x98,0,0,0,0,0x49,0x45,0x4e,0x44,0xae,0x42,0x60,0x82};
  constexpr unsigned char non_pot_png[] = {0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0,0,0,0x0d,0x49,0x48,0x44,0x52,0,0,0,3,0,0,0,1,8,6,0,0,0,0x1b,0xe0,0x14,0xb4,0,0,0,0x0e,0x49,0x44,0x41,0x54,0x78,0x9c,0x63,0x60,0x60,0x60,0xf8,0x0f,0xc3,0,0x0e,0xfe,2,0xfe,0x20,0x59,0xbe,0xec,0,0,0,0,0x49,0x45,0x4e,0x44,0xae,0x42,0x60,0x82};
  // Original 6 x 3 RGBA sheet: rectangular 2 x 3 cells, opaque black,
  // transparent coloured pixels and intermediate alpha values.
  constexpr unsigned char sprite_png[] = {
    0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0x00,0x00,0x00,0x0d,0x49,0x48,0x44,0x52,
    0x00,0x00,0x00,0x06,0x00,0x00,0x00,0x03,0x08,0x06,0x00,0x00,0x00,0xb0,0x01,0x7e,
    0xfb,0x00,0x00,0x00,0x4a,0x49,0x44,0x41,0x54,0x78,0x9c,0x1d,0xc8,0x21,0x0e,0x80,
    0x30,0x10,0x05,0xd1,0x4f,0x82,0x58,0x81,0xa8,0x40,0xac,0x40,0xac,0x40,0x54,0x56,
    0x56,0x56,0x56,0xf6,0x46,0xf4,0xe4,0x0c,0x29,0x66,0x5e,0x32,0x92,0x04,0x12,0x42,
    0xf3,0x07,0xda,0xea,0xda,0x80,0xb0,0xdd,0xb6,0x64,0xe9,0xf1,0xc3,0xdf,0x48,0x81,
    0xf2,0x99,0x29,0x5e,0x66,0xbd,0xaa,0x5a,0x34,0xfa,0xdd,0x19,0x79,0xf0,0x01,0x85,
    0x68,0x1c,0xf5,0x6e,0xe6,0x76,0xf1,0x00,0x00,0x00,0x00,0x49,0x45,0x4e,0x44,0xae,
    0x42,0x60,0x82
  };

  struct Project {
    fs::path root;
    Project() {
      const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
      for(unsigned attempt = 0;; ++attempt) {
        root = fs::temp_directory_path() / ("blit_scene3d_assets_" + std::to_string(stamp) + "_" + std::to_string(attempt));
        if(fs::create_directory(root)) break;
      }
      fs::create_directory(root / "assets");
    }
    ~Project() { std::error_code error; fs::remove_all(root, error); }
    void bytes(const std::string &name, const void *data, size_t size) {
      std::ofstream output(root / fs::u8path(name), std::ios::binary);
      CHECK(bool(output.write(static_cast<const char *>(data), std::streamsize(size))));
    }
    void json(const std::string &name, const Json &value) {
      const auto text = value.dump();
      bytes(name, text.data(), text.size());
    }
  };

  Json mesh_descriptor() {
    return Json::parse(R"({"version":1,"vertices":[[0,0,0,0,0,1,0,0],[1,0,0,0,0,1,1,0],[1,1,0,0,0,1,1,1],[0,1,0,0,0,1,0,1]],"primitives":[{"name":"front red","indices":[0,1,2],"material":"assets/red.material.json"},{"name":"front blue","indices":[0,2,3],"material":"assets/blue.material.json"},{"name":"shared red","indices":[0,1,3],"material":"assets/red.material.json"}]})");
  }

  Json sprite_descriptor() {
    return Json::parse(R"({"image":"assets/sprite.png","frame_width":2,"frame_height":3,"clips":{"idle":{"loop":true,"frames":[{"cell":0,"duration_ms":100},{"cell":2,"duration_ms":200}]},"once":{"loop":false,"frames":[{"cell":1,"duration_ms":50}]}}})");
  }

  std::vector<unsigned char> gray_jpeg() {
    // Baseline 1x1 grayscale JPEG: unit quantization, zero DC, immediate EOB.
    std::vector<unsigned char> bytes{0xff,0xd8,0xff,0xdb,0,0x43,0};
    bytes.insert(bytes.end(), 64, 1);
    const unsigned char frame[] = {0xff,0xc0,0,0x0b,8,0,1,0,1,1,1,0x11,0,0xff,0xc4,0,0x26};
    bytes.insert(bytes.end(), std::begin(frame), std::end(frame));
    for(unsigned char table : {0x00,0x10}) {
      bytes.push_back(table); bytes.push_back(1);
      bytes.insert(bytes.end(), 15, 0); bytes.push_back(0);
    }
    const unsigned char scan[] = {0xff,0xda,0,8,1,1,0,0,63,0,0x3f,0xff,0xd9};
    bytes.insert(bytes.end(), std::begin(scan), std::end(scan));
    return bytes;
  }

  void populate(Project &project) {
    project.bytes("assets/checker.png", opaque_png, sizeof(opaque_png));
    project.bytes("assets/alpha.png", alpha_png, sizeof(alpha_png));
    project.bytes("assets/nonpot.png", non_pot_png, sizeof(non_pot_png));
    project.bytes("assets/sprite.png", sprite_png, sizeof(sprite_png));
    project.json("assets/actor.sprite.json", sprite_descriptor());
    const auto jpeg = gray_jpeg();
    project.bytes("assets/gray.jpg", jpeg.data(), jpeg.size());
    project.json("assets/red.material.json", Json{{"version",1},{"color",{255,0,0}},{"texture","assets/checker.png"}});
    project.json("assets/blue.material.json", Json{{"version",1},{"color",{0,0,255}},{"texture","assets/checker.png"}});
    project.json("assets/model.mesh.json", mesh_descriptor());
  }

  template<class F> void rejects(F load, std::string_view file, std::string_view reason) {
    try {
      load();
      CHECK(false);
    } catch(const sdk::ProjectAssetError &error) {
      CHECK(error.path == file);
      CHECK(std::string_view(error.what()).find(reason) != std::string_view::npos);
    }
  }

  void reusable_texture_pixels_preserve_source() {
    uint8_t rgba[48]{};
    constexpr uint8_t alphas[] = {255,0,128,64,255,1,254,127,255};
    for(int y = 0; y < 3; ++y) {
      for(int x = 0; x < 3; ++x) {
        auto *pixel = rgba + y * 16 + x * 4;
        pixel[0] = uint8_t(x * 80);
        pixel[1] = uint8_t(y * 80);
        pixel[2] = uint8_t((x + y) * 40);
        pixel[3] = alphas[y * 3 + x];
      }
      std::fill_n(rgba + y * 16 + 12, 4, uint8_t(0xbb));
    }
    blit::Surface source(rgba, blit::PixelFormat::RGBA, {3,3});
    source.row_stride = 16;
    // Drawing state is not part of the stored pixel planes.
    source.alpha = 1;
    sdk::TexturePixels3D texture;
    sdk::prepare_texture_pixels3d(source, texture);
    CHECK(texture.width == 4 && texture.height == 4);
    CHECK(texture.source_width == 3 && texture.source_height == 3);
    CHECK(texture.pixels.size() == 16 && texture.alpha.size() == 16);
    for(size_t y = 0; y < 4; ++y) {
      for(size_t x = 0; x < 4; ++x) {
        const size_t index = y * 4 + x;
        if(x < 3 && y < 3) {
          const auto *pixel = rgba + y * 16 + x * 4;
          const uint16_t expected = uint16_t((pixel[0] >> 3) | ((pixel[1] >> 2) << 5) | ((pixel[2] >> 3) << 11));
          CHECK(texture.pixels[index] == expected && texture.alpha[index] == pixel[3]);
        } else {
          CHECK(texture.pixels[index] == 0 && texture.alpha[index] == 0);
        }
      }
    }
    // Genuine black.
    CHECK(texture.pixels[0] == 0 && texture.alpha[0] == 255);
    // Coloured hole.
    CHECK(texture.pixels[1] != 0 && texture.alpha[1] == 0);
    CHECK(texture.alpha[2] == 128 && texture.alpha[6] == 1);
    CHECK(texture.byte_cost == sizeof(sdk::TexturePixels3D) + texture.pixels.capacity() * sizeof(uint16_t)
                              + texture.alpha.capacity() * sizeof(uint8_t));
    const auto *pixels = texture.pixels.data();
    const auto *alpha = texture.alpha.data();
    const auto pixel_capacity = texture.pixels.capacity(), alpha_capacity = texture.alpha.capacity();
    const auto cost = texture.byte_cost;
    rgba[1] = 255;
    rgba[3] = 127;
    sdk::prepare_texture_pixels3d(source, texture);
    CHECK(texture.pixels.data() == pixels && texture.alpha.data() == alpha);
    CHECK(texture.pixels.capacity() == pixel_capacity && texture.alpha.capacity() == alpha_capacity);
    CHECK(texture.byte_cost == cost && texture.pixels[0] == 0x07e0 && texture.alpha[0] == 127);

    // A changed source grid within the same padded grid must clear stale padding.
    source.bounds.w = 4;
    sdk::prepare_texture_pixels3d(source, texture);
    CHECK(texture.source_width == 4 && texture.alpha[3] == 0xbb);
    source.bounds.w = 3;
    sdk::prepare_texture_pixels3d(source, texture);
    CHECK(texture.alpha[3] == 0 && texture.pixels[3] == 0);
    CHECK(texture.pixels.data() == pixels && texture.alpha.data() == alpha);

    uint16_t rgb565[] = {0,0x001f,0x07e0,0xffff,0xf800,0x0821,0xffff,0xffff};
    blit::Surface opaque(reinterpret_cast<uint8_t *>(rgb565), blit::PixelFormat::RGB565, {3,2});
    opaque.row_stride = 8;
    sdk::prepare_texture_pixels3d(opaque, texture);
    CHECK(texture.width == 4 && texture.height == 2 && texture.source_width == 3 && texture.source_height == 2);
    CHECK(texture.pixels == std::vector<uint16_t>({0,0x001f,0x07e0,0,0xf800,0x0821,0xffff,0}));
    CHECK(texture.alpha == std::vector<uint8_t>({255,255,255,0,255,255,255,0}));
    sdk::prepare_texture_pixels3d(opaque, texture);
    CHECK(texture.pixels.data() == pixels && texture.alpha.data() == alpha);
  }

  void invalid_texture_packing_is_transactional() {
    uint8_t rgba[] = {0,0,0,255};
    blit::Surface source(rgba, blit::PixelFormat::RGBA, {1,1});
    sdk::TexturePixels3D texture;
    sdk::prepare_texture_pixels3d(source, texture);
    const auto pixels = texture.pixels;
    const auto alpha = texture.alpha;
    const auto cost = texture.byte_cost;
    const auto *pixel_data = texture.pixels.data();
    const auto *alpha_data = texture.alpha.data();
    auto rejected = [&] {
      try { sdk::prepare_texture_pixels3d(source, texture); CHECK(false); }
      catch(const std::domain_error &) {}
      CHECK(texture.width == 1 && texture.height == 1 && texture.source_width == 1 && texture.source_height == 1);
      CHECK(texture.pixels == pixels && texture.alpha == alpha && texture.byte_cost == cost);
      CHECK(texture.pixels.data() == pixel_data && texture.alpha.data() == alpha_data);
    };
    source.bounds.w = 0; rejected();
    source.bounds.w = -1; rejected();
    source.bounds.w = 2049; rejected();
    source.bounds.w = 1;
    source.bounds.h = 2049; rejected();
    source.bounds.h = 1;
    source.format = blit::PixelFormat::RGB; rejected();
    source.format = blit::PixelFormat::RGBA;
    source.pixel_stride = 3; rejected();
    source.pixel_stride = 4;
    source.row_stride = 3; rejected();
    source.row_stride = 4;
    source.data = nullptr; rejected();
    source.data = rgba;
    sdk::TexturePixels3D over_budget;
    over_budget.alpha.reserve(sdk::ProjectAssets::asset_limit);
    const auto *reserved = over_budget.alpha.data();
    try { sdk::prepare_texture_pixels3d(source, over_budget); CHECK(false); }
    catch(const std::domain_error &) {}
    CHECK(over_budget.width == 0 && over_budget.height == 0 && over_budget.byte_cost == 0);
    CHECK(over_budget.pixels.empty() && over_budget.alpha.empty() && over_budget.alpha.data() == reserved);
  }

  // Packing pads to a power of two, caches by normalised path and never pins the packed planes.
  void sprite_packing_pads_and_caches_without_rereading() {
    Project project;
    populate(project);
    sdk::ProjectAssets assets(project.root);
    auto source = assets.sprite("assets/actor");
    auto image = assets.image("assets/sprite.png");
    const auto counts = assets.stats();
    CHECK(counts.read_count == 2 && counts.decode_count == 2);
    auto packed = assets.sprite3d("assets/actor");
    CHECK(packed->sprite == source && source->image == image);
    CHECK(packed == assets.sprite3d("assets/./actor"));
    CHECK(assets.stats().read_count == counts.read_count && assets.stats().decode_count == counts.decode_count);
    const auto &texture = packed->texture;
    CHECK(texture.width == 8 && texture.height == 4 && texture.source_width == 6 && texture.source_height == 3);
    CHECK(source->clips.frame_width == 2 && source->clips.frame_height == 3);
    CHECK(source->clips.clips.at("idle").frames[1].cell == 2 && !source->clips.clips.at("once").loop);
    CHECK(texture.pixels[0] == 0 && texture.alpha[0] == 255);
    CHECK(texture.pixels[1] == 0x001f && texture.alpha[1] == 255);
    CHECK(texture.pixels[2] == 0x07e0 && texture.alpha[2] == 128);
    CHECK(texture.pixels[3] == 0xf800 && texture.alpha[3] == 0);
    CHECK(texture.pixels[4] == 0xffff && texture.alpha[4] == 64);
    CHECK(texture.pixels[8 + 2] == 0x0821 && texture.alpha[8 + 2] == 1);
    for(size_t y = 0; y < 4; ++y)
      for(size_t x = 0; x < 8; ++x)
        if(x >= 6 || y >= 3) CHECK(texture.pixels[y * 8 + x] == 0 && texture.alpha[y * 8 + x] == 0);
    std::weak_ptr<const sdk::SpriteAsset3D> weak_packed = packed;
    packed.reset();
    // Index never pins packed planes.
    CHECK(weak_packed.expired());
    const auto again = assets.sprite3d("assets/actor");
    CHECK(again->sprite == source && assets.stats().read_count == counts.read_count);
    CHECK(assets.stats().decode_count == counts.decode_count);
  }

  // Packed sprites keep their source alive after the service ends; a new service sees new files.
  void packed_sprites_outlive_their_service_and_reload_as_new_generations() {
    Project project;
    populate(project);
    std::shared_ptr<const sdk::SpriteAsset3D> snapshot;
    std::weak_ptr<const sdk::SpriteAsset> weak_sprite;
    std::weak_ptr<sdk::ImageAsset> weak_image;
    {
      sdk::ProjectAssets assets(project.root);
      snapshot = assets.sprite3d("assets/actor");
      weak_sprite = snapshot->sprite;
      weak_image = assets.image("assets/sprite.png");
    }
    // Ownership outlives service.
    CHECK(!weak_sprite.expired() && !weak_image.expired());
    auto changed = sprite_descriptor();
    changed["frame_width"] = 1;
    changed["frame_height"] = 1;
    project.json("assets/actor.sprite.json", changed);
    project.bytes("assets/sprite.png", non_pot_png, sizeof(non_pot_png));
    sdk::ProjectAssets next(project.root);
    const auto fresh = next.sprite3d("assets/actor");
    CHECK(fresh != snapshot && fresh->sprite != snapshot->sprite && fresh->sprite->image != snapshot->sprite->image);
    CHECK(fresh->texture.source_width == 3 && fresh->texture.source_height == 1);
    CHECK(fresh->texture.width == 4 && fresh->texture.height == 1);
    CHECK(snapshot->texture.source_width == 6 && snapshot->texture.source_height == 3);
    CHECK(snapshot->sprite->clips.frame_width == 2 && snapshot->texture.alpha[2] == 128);
    CHECK(next.stats().read_count == 2 && next.stats().decode_count == 2);
    snapshot.reset();
    CHECK(weak_sprite.expired() && weak_image.expired());
  }

  void sprite_grid_and_clip_validation() {
    Project project, outside;
    populate(project);
    sdk::ProjectAssets assets(project.root);
    auto descriptor = sprite_descriptor();
    auto reject = [&](std::string_view reason) {
      project.json("assets/bad.sprite.json", descriptor);
      rejects([&] { assets.sprite3d("assets/bad"); }, "assets/bad.sprite.json", reason);
    };
    descriptor["frame_width"] = 4; reject("complete cells");
    descriptor = sprite_descriptor();
    descriptor["frame_height"] = 2; reject("complete cells");
    descriptor = sprite_descriptor();
    descriptor["clips"]["idle"]["frames"][1]["cell"] = 3; reject("outside the PNG");
    descriptor = sprite_descriptor();
    descriptor["frame_width"] = 0; reject("Frame dimensions");
    descriptor = sprite_descriptor();
    descriptor["clips"]["idle"]["frames"][0]["duration_ms"] = 0; reject("Invalid frame cell or duration");
    descriptor = sprite_descriptor();
    descriptor["clips"]["idle"]["loop"] = 1; reject("loop setting");
    descriptor = sprite_descriptor();
    descriptor["clips"]["idle"]["frames"] = Json::array(); reject("1 to 1024 frames");
    rejects([&] { assets.sprite3d(""); }, "", "sprite stem");
    rejects([&] { assets.sprite3d("."); }, ".", "sprite stem");
    rejects([&] { assets.sprite3d("assets/../../escape"); }, "assets/../../escape.sprite.json", "inside the project");
    const auto absolute = (outside.root / "actor").u8string();
    rejects([&] { assets.sprite3d(absolute); }, absolute + ".sprite.json", "project");
    const std::string embedded_nul("assets/actor\0suffix", 19);
    rejects([&] { assets.sprite3d(embedded_nul); }, embedded_nul + ".sprite.json", "project-relative");
    const auto valid = assets.sprite3d("assets/actor");
    CHECK(valid->sprite->clips.frame_width == 2 && valid->texture.source_width == 6);
  }

  void shared_values_and_lifetimes() {
    Project project;
    populate(project);
    sdk::ProjectAssets assets(project.root);
    auto bytes = assets.text("assets/model.mesh.json");
    auto dom = assets.json("assets/model.mesh.json");
    auto rgba = assets.image("assets/checker.png");
    std::weak_ptr<const std::string> weak_bytes = bytes;
    std::weak_ptr<const Json> weak_dom = dom;
    std::weak_ptr<sdk::ImageAsset> weak_rgba = rgba;
    auto mesh = assets.mesh3d("assets/model.mesh.json");
    CHECK(mesh->vertices.size() == 4);
    // Descriptors without "colors" keep their exact old form.
    CHECK(mesh->colors.empty());
    CHECK(mesh->vertices[2].position.x == 1 && mesh->vertices[2].position.y == 1);
    CHECK(mesh->vertices[2].u == 1 && mesh->vertices[2].v == 1);
    CHECK(mesh->primitives.size() == 3);
    CHECK(mesh->primitives[0].indices == std::vector<uint32_t>({0,1,2}));
    CHECK(mesh->primitives[1].indices == std::vector<uint32_t>({0,2,3}));
    CHECK(mesh->primitives[1].name == "front blue");
    const auto red = mesh->primitives[0].material, blue = mesh->primitives[1].material;
    CHECK(red && blue && red != blue);
    CHECK(red == mesh->primitives[2].material);
    CHECK(red->color.r == 255 && red->color.b == 0);
    CHECK(blue->color.r == 0 && blue->color.b == 255);
    CHECK(red->texture && red->texture == blue->texture);
    CHECK(red->texture->width == 2 && red->texture->height == 2);
    CHECK(red->texture->pixels == std::vector<uint16_t>({0x001f,0x07e0,0xf800,0xffff}));
    const auto counts = assets.stats();
    CHECK(counts.read_count == 4 && counts.decode_count == 4);
    CHECK(assets.mesh3d("assets/model.mesh.json") == mesh);
    CHECK(assets.material3d("assets/red.material.json") == red);
    CHECK(assets.texture3d("assets/checker.png") == red->texture);
    CHECK(assets.stats().read_count == counts.read_count && assets.stats().decode_count == counts.decode_count);
    CHECK(red->byte_cost == blue->byte_cost);
    CHECK(mesh->byte_cost >= sizeof(sdk::MeshAsset3D) + mesh->vertices.capacity() * sizeof(sdk::Vertex3D)
                            + mesh->primitives.capacity() * sizeof(sdk::MeshPrimitive3D) + 9 * sizeof(uint32_t));
    CHECK(red->byte_cost < sizeof(sdk::MaterialAsset3D) + red->texture->byte_cost);
    bytes.reset(); dom.reset(); rgba.reset();
    CHECK(weak_bytes.expired() && weak_dom.expired() && weak_rgba.expired());

    // 2D color-key owners remain distinct from the opaque 3D image decode.
    const auto keyed = assets.image("assets/checker.png", 0xff0000);
    CHECK(keyed->pixels.get()[3] == 0);
    CHECK(assets.texture3d("assets/checker.png") == red->texture);
    CHECK(red->texture->pixels[0] == 0x001f);

    std::weak_ptr<const sdk::MeshAsset3D> weak_mesh = mesh;
    mesh.reset();
    CHECK(weak_mesh.expired());
    auto reload = assets.mesh3d("assets/model.mesh.json");
    // color-key PNG and expired mesh descriptor
    CHECK(assets.stats().read_count == counts.read_count + 2);
    CHECK(reload->primitives[0].material == red);
  }

  void malformed_values_are_transactional() {
    Project project;
    populate(project);
    sdk::ProjectAssets assets(project.root);
    const auto valid = assets.mesh3d("assets/model.mesh.json");
    const auto original = mesh_descriptor();
    std::vector<std::pair<Json,std::string>> malformed;
    auto add = [&](const Json &value, const char *reason) { malformed.emplace_back(value, reason); };
    Json value = original;
    value["version"] = 1.0; add(value, "integer");
    value = original; value["vertices"][0] = Json::array({0,0,0}); add(value, "exactly");
    value = original; value["vertices"][0][0] = true; add(value, "finite number");
    value = original; value["vertices"][0][0] = 1000001; add(value, "1000000");
    value = original; value["vertices"][0][5] = 0; add(value, "nonzero");
    value = original; value["vertices"][0][5] = 1e-100; add(value, "nonzero float");
    value = original; value["colors"] = Json::array({{255,0,0},{0,255,0},{0,0,255}}); add(value, "one [r,g,b] entry per vertex");
    value = original; value["colors"] = Json::array({{255,0,0},{0,255,0},{0,0,255},{1,2}}); add(value, "three integer");
    value = original; value["colors"] = Json::array({{255,0,0},{0,255,0},{0,0,255},{1,2,256}}); add(value, "255");
    value = original; value["colors"] = "red"; add(value, "one [r,g,b] entry per vertex");
    value = original; value["primitives"] = Json::array(); add(value, "1..64");
    value = original; value["primitives"] = Json::array();
    for(int i = 0; i < 65; ++i) value["primitives"].push_back(original["primitives"][0]);
    add(value, "1..64");
    value = original; value["primitives"][0]["indices"] = Json::array({0,1}); add(value, "divisible");
    value = original; value["primitives"][0]["indices"] = Json::array({0,1,4}); add(value, "between");
    value = original; value["primitives"][0]["indices"] = Json::array({0,1,-1}); add(value, "between");
    value = original; value["primitives"][0]["indices"] = Json::array({0,1,2.0}); add(value, "integer");
    value = original; value["primitives"][0]["indices"] = Json::array({0,0,2}); add(value, "degenerate");
    value = original; value["vertices"][2][0] = 2; value["vertices"][2][1] = 0; add(value, "degenerate");
    value = original; value["primitives"][0]["material"] = "../outside.material.json"; add(value, "project-relative");
    value = original; value["primitives"][0]["material"] = std::string(64,'a'); add(value, "63 UTF-8");
    value = original; value["primitives"][0]["indices"] = Json::array();
    for(size_t i = 0; i < 196608; ++i) value["primitives"][0]["indices"].push_back(i % 3);
    add(value, "196605");
    for(size_t i = 0; i < malformed.size(); ++i) {
      const auto name = "assets/bad" + std::to_string(i) + ".mesh.json";
      project.json(name, malformed[i].first);
      rejects([&] { assets.mesh3d(name); }, name, malformed[i].second);
      CHECK(assets.mesh3d("assets/model.mesh.json") == valid);
      CHECK(valid->primitives[0].indices == std::vector<uint32_t>({0,1,2}));
    }
    project.json("assets/bad.material.json", Json{{"version",1},{"color",{255,0.0,0}}});
    rejects([&] { assets.material3d("assets/bad.material.json"); }, "assets/bad.material.json", "integer");
    project.json("assets/bad.material.json", Json{{"version",1},{"color",{256,0,0}}});
    rejects([&] { assets.material3d("assets/bad.material.json"); }, "assets/bad.material.json", "255");
    project.json("assets/bad.material.json", Json{{"version",1},{"reflection","Silver"}});
    rejects([&] { assets.material3d("assets/bad.material.json"); }, "assets/bad.material.json", "Chrome");
    project.json("assets/bad.material.json", Json{{"version",1},{"reflection","Picture"}});
    rejects([&] { assets.material3d("assets/bad.material.json"); }, "assets/bad.material.json", "reflection_picture");
    project.json("assets/bad.material.json", Json{{"version",1},{"reflection","Gold"},{"reflection_strength",1.5}});
    rejects([&] { assets.material3d("assets/bad.material.json"); }, "assets/bad.material.json", "between 0 and 1");
    // What the editor writes reads back the same, with a short decimal; None leaves nothing behind.
    Json shiny{{"version",1},{"texture",""}};
    const Json matt = shiny;
    sdk::MaterialReflection3D reflection;
    reflection.look = sdk::ReflectionLook3D::Picture;reflection.picture = "assets/checker.png";
    reflection.strength = .7f;reflection.tint = {10,20,30};
    sdk::ProjectAssets::set_material_reflection3d(shiny, reflection);
    CHECK(shiny.dump().find("0.7,") != std::string::npos);
    project.json("assets/shiny.material.json", shiny);
    const auto read_back = assets.material3d("assets/shiny.material.json");
    CHECK(read_back->reflection.look == reflection.look && read_back->reflection.strength == .7f && read_back->reflection.tint.g == 20);
    CHECK(read_back->reflection_picture == assets.texture3d("assets/checker.png"));
    sdk::ProjectAssets::set_material_reflection3d(shiny, {});
    CHECK(shiny == matt);
    project.json("assets/cutout.material.json", Json{{"version",1},{"texture","assets/alpha.png"}});
    const auto cutout = assets.material3d("assets/cutout.material.json");
    CHECK(cutout->texture->alpha.size() == 1 && cutout->texture->alpha[0] < 255);
    CHECK(assets.texture3d("assets/checker.png")->alpha.empty());
    rejects([&] { assets.texture3d("assets/nonpot.png"); }, "assets/nonpot.png", "powers of two");
    const char invalid_image[] = "not PNG or JPEG";
    project.bytes("assets/broken.png", invalid_image, sizeof(invalid_image));
    rejects([&] { assets.texture3d("assets/broken.png"); }, "assets/broken.png", "decode PNG/JPEG");
    CHECK(assets.mesh3d("assets/model.mesh.json") == valid);

    // A new generation may see a bad file; it cannot alter a previously held owner.
    project.json("assets/model.mesh.json", malformed.front().first);
    sdk::ProjectAssets replacement(project.root);
    rejects([&] { replacement.mesh3d("assets/model.mesh.json"); }, "assets/model.mesh.json", "integer");
    CHECK(valid->vertices.size() == 4 && valid->primitives.size() == 3);
    CHECK(assets.mesh3d("assets/model.mesh.json") == valid);
  }

  void defaults_paths_and_safe_normals() {
    Project project;
    populate(project);
    auto descriptor = mesh_descriptor();
    descriptor["vertices"][0][5] = std::numeric_limits<float>::max();
    descriptor["vertices"][1][5] = std::numeric_limits<float>::denorm_min();
    descriptor["primitives"][0].erase("material");
    descriptor["primitives"][1]["material"] = "";
    project.json("assets/model.mesh.json", descriptor);
    project.json("assets/white.material.json", Json{{"version",1}});
    sdk::ProjectAssets assets(project.root);
    const auto mesh = assets.mesh3d("assets/model.mesh.json");
    CHECK(mesh->vertices[0].normal.z == 1 && mesh->vertices[1].normal.z == 1);
    CHECK(!mesh->primitives[0].material && !mesh->primitives[1].material);
    const auto white = assets.material3d("assets/white.material.json");
    CHECK(white->color.r == 255 && white->color.g == 255 && white->color.b == 255 && !white->texture);
    const auto counts = assets.stats();
    rejects([&] { assets.texture3d("../outside.png"); }, "../outside.png", "project-relative");
    rejects([&] { assets.mesh3d(std::string(64,'x')); }, std::string(64,'x'), "63 UTF-8");
    CHECK(assets.stats().read_count == counts.read_count && assets.stats().decode_count == counts.decode_count);
    const auto jpeg = assets.texture3d("assets/gray.jpg");
    CHECK(jpeg->width == 1 && jpeg->height == 1 && jpeg->pixels == std::vector<uint16_t>({0x8410}));
  }

  void cached_paths_revalidate_confinement() {
    Project project, outside;
    populate(project);
    populate(outside);
    sdk::ProjectAssets assets(project.root);
    // Real directory symlinks also exercise Windows reparse-point traversal when
    // available (Developer Mode or the symlink privilege may be required).
    std::error_code error;
    fs::create_directory_symlink(outside.root / "assets", project.root / "probe", error);
    if(error) {
      std::fprintf(stderr, "scene_3d_assets_test: skipping symlink confinement checks: %s\n", error.message().c_str());
      return;
    }
    CHECK(fs::remove(project.root / "probe"));

    // Pin all cache layers first: rejection must precede even a live owner hit.
    const auto text = assets.text("assets/model.mesh.json");
    const auto json = assets.json("assets/model.mesh.json");
    const auto image = assets.image("assets/checker.png");
    const auto texture = assets.texture3d("assets/checker.png");
    const auto material = assets.material3d("assets/red.material.json");
    const auto mesh = assets.mesh3d("assets/model.mesh.json");
    const auto sprite = assets.sprite3d("assets/actor");
    const auto counts = assets.stats();
    auto reject_consumers = [&](const std::string &prefix) {
      const auto mesh_name = prefix + "model.mesh.json";
      const auto image_name = prefix + "checker.png";
      const auto material_name = prefix + "red.material.json";
      const auto sprite_stem = prefix + "actor";
      rejects([&] { assets.text(mesh_name); }, mesh_name, "inside the project");
      rejects([&] { assets.json(mesh_name); }, mesh_name, "inside the project");
      rejects([&] { assets.image(image_name); }, image_name, "inside the project");
      rejects([&] { assets.texture3d(image_name); }, image_name, "inside the project");
      rejects([&] { assets.material3d(material_name); }, material_name, "inside the project");
      rejects([&] { assets.mesh3d(mesh_name); }, mesh_name, "inside the project");
      rejects([&] { assets.sprite3d(sprite_stem); }, sprite_stem + ".sprite.json", "inside the project");
      CHECK(assets.stats().read_count == counts.read_count);
      CHECK(assets.stats().decode_count == counts.decode_count);
    };

    // Re-resolving a cached absolute target alone would miss this retargeting:
    // the old target still exists inside the project and has live owners.
    fs::create_directory_symlink(project.root / "assets", project.root / "alias");
    CHECK(assets.text("alias/model.mesh.json") == text);
    CHECK(assets.image("alias/checker.png") == image);
    CHECK(assets.material3d("alias/red.material.json") == material);
    CHECK(assets.sprite3d("alias/actor") == sprite);
    CHECK(fs::remove(project.root / "alias"));
    fs::create_directory_symlink(outside.root / "assets", project.root / "alias");
    reject_consumers("alias/");

    // Cache absent paths, then make their missing parent point outside.
    assets.path("missing/model.mesh.json");
    assets.path("missing/checker.png");
    assets.path("missing/red.material.json");
    assets.path("missing/actor.sprite.json");
    fs::create_directory_symlink(outside.root / "assets", project.root / "missing");
    reject_consumers("missing/");

    // Replace an existing, cached directory without changing any resource name.
    fs::rename(project.root / "assets", project.root / "saved_assets");
    fs::create_directory_symlink(outside.root / "assets", project.root / "assets");
    reject_consumers("assets/");
    CHECK(mesh->vertices.size() == 4 && material->texture == texture);
    CHECK(image->surface.bounds.w == 2 && !text->empty() && json->is_object());
    CHECK(fs::remove(project.root / "assets"));
    fs::rename(project.root / "saved_assets", project.root / "assets");
    CHECK(assets.text("assets/model.mesh.json") == text);
    CHECK(assets.json("assets/model.mesh.json") == json);
    CHECK(assets.image("assets/checker.png") == image);
    CHECK(assets.texture3d("assets/checker.png") == texture);
    CHECK(assets.material3d("assets/red.material.json") == material);
    CHECK(assets.mesh3d("assets/model.mesh.json") == mesh);
    CHECK(assets.sprite3d("assets/actor") == sprite);

    // A live sprite must also revalidate its shared PNG dependency.
    fs::rename(project.root / "assets/sprite.png", project.root / "assets/saved_sprite.png");
    fs::create_directory(project.root / "assets/sprite.png");
    rejects([&] { assets.sprite3d("assets/actor"); }, "assets/sprite.png", "regular file");
    CHECK(assets.stats().read_count == counts.read_count && assets.stats().decode_count == counts.decode_count);
    CHECK(fs::remove(project.root / "assets/sprite.png"));
    fs::rename(project.root / "assets/saved_sprite.png", project.root / "assets/sprite.png");
    CHECK(assets.sprite3d("assets/actor") == sprite);

    // An unchanged descriptor cannot conceal a PNG retargeted outside.
    fs::rename(project.root / "assets/sprite.png", project.root / "assets/saved_sprite.png");
    error.clear();
    fs::create_symlink(outside.root / "assets/sprite.png", project.root / "assets/sprite.png", error);
    if(error) {
      std::fprintf(stderr, "scene_3d_assets_test: skipping sprite PNG symlink check: %s\n", error.message().c_str());
    } else {
      rejects([&] { assets.sprite3d("assets/actor"); }, "assets/sprite.png", "inside the project");
      CHECK(assets.stats().read_count == counts.read_count && assets.stats().decode_count == counts.decode_count);
      CHECK(fs::remove(project.root / "assets/sprite.png"));
    }
    fs::rename(project.root / "assets/saved_sprite.png", project.root / "assets/sprite.png");

    // A live owner does not make a replacement directory a valid resource.
    fs::rename(project.root / "assets/checker.png", project.root / "assets/saved.png");
    fs::create_directory(project.root / "assets/checker.png");
    rejects([&] { assets.image("assets/checker.png"); }, "assets/checker.png", "regular file");
    rejects([&] { assets.texture3d("assets/checker.png"); }, "assets/checker.png", "regular file");
    CHECK(assets.stats().read_count == counts.read_count && assets.stats().decode_count == counts.decode_count);

    // An absent leaf replaced by a file symlink must also be rejected.
    assets.path("absent.png");
    error.clear();
    fs::create_symlink(outside.root / "assets/checker.png", project.root / "absent.png", error);
    if(error) {
      std::fprintf(stderr, "scene_3d_assets_test: skipping file symlink check: %s\n", error.message().c_str());
    } else {
      rejects([&] { assets.image("absent.png"); }, "absent.png", "inside the project");
      rejects([&] { assets.texture3d("absent.png"); }, "absent.png", "inside the project");
      CHECK(assets.stats().read_count == counts.read_count && assets.stats().decode_count == counts.decode_count);
    }
  }


  void component_conversion_boundaries() {
    sdk::Transform3D pose;
    sdk::Transform3DValue transform;
    pose.rotation_w = std::numeric_limits<float>::max();
    CHECK(!sdk::to_transform3d_value(pose, transform));
    CHECK(transform.rotation_w == 1);
    pose.rotation_w = std::numeric_limits<float>::denorm_min();
    CHECK(!sdk::to_transform3d_value(pose, transform));
    CHECK(transform.rotation_w == 1);
    pose.rotation_w = 0;
    transform.position.x = 42;
    CHECK(sdk::to_transform3d_value(pose, transform));
    CHECK(transform.position.x == 42);
    pose = {};
    sdk::Camera3DValue camera;
    CHECK(!sdk::to_camera3d_value(pose, {}, camera));
    CHECK(camera.target.z == -1 && camera.up.y == 1);
    sdk::Camera3D rounded_camera;
    rounded_camera.near_plane = .3f; rounded_camera.far_plane = .4f;
    CHECK(!sdk::validate_camera3d(rounded_camera));
    sdk::Camera3D invalid_camera;
    invalid_camera.near_plane = 1000000;
    invalid_camera.far_plane = 1000000;
    CHECK(sdk::validate_camera3d(invalid_camera));
    sdk::Light3D light;
    sdk::Light3DValue converted;
    light.r = 256; converted.intensity = 42;
    CHECK(sdk::to_light3d_value(pose, light, converted));
    CHECK(converted.intensity == 42);
    CHECK(!sdk::MeshRenderer3D{}.cast_shadows && !sdk::Light3D{}.cast_shadows);
    light={};light.cast_shadows=true;light.shadow_plane_y=-2;light.shadow_opacity=.75f;
    CHECK(!sdk::to_light3d_value(pose,light,converted));
    CHECK(converted.shadows.enabled && converted.shadows.plane_y==-2 && converted.shadows.opacity==.75f);
    light.kind=sdk::LightKind3D::Point;
    CHECK(sdk::to_light3d_value(pose,light,converted));CHECK(converted.shadows.enabled);
    CHECK(std::strstr(sdk::validate_light3d(light),"point-light shadows are unsupported"));
    light={};light.shadow_plane_y=std::numeric_limits<float>::infinity();CHECK(sdk::validate_light3d(light));
    light={};light.shadow_opacity=-.01f;CHECK(sdk::validate_light3d(light));
    light.shadow_opacity=1.01f;CHECK(sdk::validate_light3d(light));
    light.shadow_opacity=std::numeric_limits<float>::quiet_NaN();CHECK(sdk::validate_light3d(light));
    sdk::Motion3D motion;
    motion.angular_x = std::numeric_limits<float>::infinity();
    CHECK(sdk::validate_motion3d(motion));

    // Zone boxes: the pass cannot place a camera inside a box with no interior, so a
    // zero, negative or unrepresentable half extent is refused before the scene sees it.
    sdk::Zone3D room;
    CHECK(!sdk::validate_zone3d(room));
    for(float bad:{0.0f,-1.0f,std::numeric_limits<float>::infinity(),
                   -std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
      room={};room.half_x=bad;CHECK(sdk::validate_zone3d(room));
      room={};room.half_y=bad;CHECK(sdk::validate_zone3d(room));
      room={};room.half_z=bad;CHECK(sdk::validate_zone3d(room));
    }
    room={};room.half_x=room.half_y=room.half_z=1000000;CHECK(!sdk::validate_zone3d(room));
    room.half_x=1000001;CHECK(sdk::validate_zone3d(room));
    // Bounds follow the pose's position and its scale; a zone is axis-aligned, so its
    // rotation must not move the box - the corner values below are what an unrotated
    // 8x4x8 box at the same pose gives even though this pose is turned 90 degrees.
    pose.x=2;pose.y=1;pose.z=-4;pose.scale_x=2;pose.scale_y=.5f;pose.scale_z=1;
    pose.rotation_y=.7071067812f;pose.rotation_w=.7071067812f;
    float min_x,min_y,min_z,max_x,max_y,max_z=42;
    room={};room.half_x=4;room.half_y=2;room.half_z=4;
    CHECK(!sdk::to_zone3d_bounds(pose,room,min_x,min_y,min_z,max_x,max_y,max_z));
    CHECK(min_x==-6 && max_x==10 && min_y==0 && max_y==2 && min_z==-8 && max_z==0);
    // A refused conversion leaves the corners untouched.
    room.half_y=0;
    CHECK(sdk::to_zone3d_bounds(pose,room,min_x,min_y,min_z,max_x,max_y,max_z));
    CHECK(max_z==0);
    pose.scale_y=std::numeric_limits<float>::quiet_NaN();
    room.half_y=2;
    CHECK(std::strstr(sdk::to_zone3d_bounds(pose,room,min_x,min_y,min_z,max_x,max_y,max_z),"Transform3D"));

    // An opening must have two rooms and a size; two invalid handles are legal because
    // an authored decode leaves Entity fields unset until the scene resolves links.
    sdk::Portal3D door;
    CHECK(!sdk::validate_portal3d(door));
    for(float bad:{0.0f,-1.0f,std::numeric_limits<float>::infinity(),
                   std::numeric_limits<float>::quiet_NaN()}) {
      door={};door.width=bad;CHECK(sdk::validate_portal3d(door));
      door={};door.height=bad;CHECK(sdk::validate_portal3d(door));
    }
    CHECK(sdk::builtin_component_defaults(*sdk::component_info<sdk::Zone3D>()));
    CHECK(sdk::builtin_component_defaults(*sdk::component_info<sdk::Portal3D>()));
    CHECK(sdk::builtin_component_defaults(*sdk::component_info<sdk::ZoneMember3D>()));
  }

  // A skinned mesh carries one [bone_a,weight_a,bone_b,weight_b] row per vertex. Weights are
  // 256ths summing to 255, and the decoder stores the heavier bone first so the runtime blend
  // needs no sorting; an author may write either order.
  void skin_weights_round_trip_and_normalise_order() {
    Project project;
    populate(project);
    auto descriptor = mesh_descriptor();
    // The model fixture has four vertices: two written heavy-first, one written light-first
    // (which must be swapped), and one rigid vertex that repeats its bone.
    descriptor["skin"] = Json::array({
      Json::array({0, 200, 1, 55}),
      Json::array({1, 128, 0, 127}),
      Json::array({3, 255, 3, 0}),
      Json::array({31, 0, 30, 255}),
    });
    project.json("assets/skinned.mesh.json", descriptor);
    sdk::ProjectAssets assets(project.root);
    const auto plain = assets.mesh3d("assets/model.mesh.json");
    const auto mesh = assets.mesh3d("assets/skinned.mesh.json");
    CHECK(mesh->skin.size() == mesh->vertices.size());
    CHECK(mesh->skin[0].bones[0] == 0 && mesh->skin[0].bones[1] == 1);
    CHECK(mesh->skin[0].weights[0] == 200 && mesh->skin[0].weights[1] == 55);
    CHECK(mesh->skin[1].bones[0] == 1 && mesh->skin[1].bones[1] == 0);
    CHECK(mesh->skin[1].weights[0] == 128 && mesh->skin[1].weights[1] == 127);
    CHECK(mesh->skin[2].bones[0] == 3 && mesh->skin[2].bones[1] == 3 && mesh->skin[2].weights[0] == 255);
    CHECK(mesh->skin[2].weights[1] == 0);
    CHECK(mesh->skin[3].bones[0] == 30 && mesh->skin[3].bones[1] == 31);
    CHECK(mesh->skin[3].weights[0] == 255 && mesh->skin[3].weights[1] == 0);
    for(const auto &entry : mesh->skin) CHECK(unsigned(entry.weights[0]) + entry.weights[1] == 255);
    // Skin leaves every other field exactly as an unskinned load decoded it.
    CHECK(mesh->primitives.size() == plain->primitives.size());
    CHECK(mesh->primitives[1].indices == plain->primitives[1].indices);
    CHECK(mesh->vertices[2].position.x == plain->vertices[2].position.x);
    CHECK(mesh->colors.empty() && plain->colors.empty());
    CHECK(mesh->byte_cost >= plain->byte_cost + mesh->skin.size() * sizeof(sdk::SkinVertex3D));

    std::vector<std::pair<Json,std::string>> malformed;
    auto add = [&](const Json &value, const char *reason) { malformed.emplace_back(value, reason); };
    Json bad = descriptor;
    bad["skin"] = Json::array({Json::array({0,200,1,55}),Json::array({1,128,0,127}),Json::array({3,255,3,0})});
    add(bad, "one [bone_a,weight_a,bone_b,weight_b] entry per vertex");
    bad = descriptor; bad["skin"][0] = Json::array({0,200,1}); add(bad, "exactly [bone_a,weight_a,bone_b,weight_b]");
    bad = descriptor; bad["skin"][0] = Json::array({0,200,1,54}); add(bad, "sum to exactly 255");
    bad = descriptor; bad["skin"][0] = Json::array({0,200,1,-1}); add(bad, "between 0 and 255");
    bad = descriptor; bad["skin"][0] = Json::array({0,200,32,55}); add(bad, "between 0 and 31");
    bad = descriptor; bad["skin"][0] = "bone"; add(bad, "exactly [bone_a,weight_a,bone_b,weight_b]");
    for(size_t i = 0; i < malformed.size(); ++i) {
      const auto name = "assets/badskin" + std::to_string(i) + ".mesh.json";
      project.json(name, malformed[i].first);
      rejects([&] { assets.mesh3d(name); }, name, malformed[i].second);
      CHECK(assets.mesh3d("assets/skinned.mesh.json") == mesh);
    }
  }

  // A skeleton is 1..32 bones in parent-first order; an animation is named clips of per-bone
  // keyframe tracks. Both are loaded by their own loader and checked by the editor before save.
  void skeleton_and_animation_decode_and_reject_bad_values() {
    Project project;
    std::fflush(stderr);
    populate(project);
    const auto skeleton = Json::parse(R"({"version":1,"bones":[
      {"name":"hips"},
      {"name":"spine","parent":0,"rest":[0,0.4,0, 0,0,0,1, 1,1,1]},
      {"name":"arm_l","parent":1,"rest":[0.2,0.8,0, 0,0.70710678,0,0.70710678, 1,1,1],
       "inverse_bind":[-1,0,0,0, 0,-1,0,-0.8, 0,0,1,0]}]})");
    project.json("assets/actor.skel.json", skeleton);
    const auto animation = Json::parse(R"({"version":1,"clips":[
      {"name":"walk","duration":1.0,"tracks":[
        {"bone":1,"keys":[[0, 0,0.4,0, 0,0,0,1, 1,1,1],[0.5, 0,0.45,0, 0,0.1,0,0.99498744, 1,1,1],
                          [1.0, 0,0.4,0, 0,0,0,1, 1,1,1]]},
        {"bone":2,"keys":[[0, 0.2,0.8,0, 0,0.70710678,0,0.70710678, 1,1,1],
                          [1.0, 0.2,0.8,0, 0,0.3,0,0.95390576, 1,1,1]]}]},
      {"name":"idle","tracks":[{"bone":0,"keys":[[0, 0,0,0, 0,0,0,1, 1,1,1],[2.0, 0,0.05,0, 0,0,0,1, 1,1,1]]}]}]})");
    project.json("assets/actor.anim3d.json", animation);

    sdk::ProjectAssets assets(project.root);
    const auto rig = assets.skeleton3d("assets/actor.skel.json");
    CHECK(rig->bones.size() == 3);
    CHECK(rig->bones[0].name == "hips" && rig->bones[0].parent == -1);
    CHECK(rig->bones[1].name == "spine" && rig->bones[1].parent == 0);
    CHECK(rig->bones[1].rest.position.y == 0.4f && rig->bones[1].rest.rotation_w == 1);
    CHECK(rig->bones[2].parent == 1);
    CHECK(!rig->bones[0].has_bind && !rig->bones[1].has_bind);
    // The descriptor names the inverse bind row-major; it is kept as the twelve numbers an
    // Affine3D would hold, so the runtime can multiply without reordering.
    CHECK(rig->bones[2].has_bind);
    CHECK(rig->bones[2].bind[0] == -1 && rig->bones[2].bind[5] == -1 && rig->bones[2].bind[11] == 0);
    CHECK(rig->bones[2].bind[7] == -0.8f);
    // An unnormalised quaternion is normalised on the way in, like a mesh normal: this fixture's
    // 90-degree arm rotation comes through with unit length and its sign unchanged.
    const auto &arm = rig->bones[2].rest;
    const double length = std::sqrt(double(arm.rotation_x) * arm.rotation_x + double(arm.rotation_y) * arm.rotation_y +
                                   double(arm.rotation_z) * arm.rotation_z + double(arm.rotation_w) * arm.rotation_w);
    CHECK(std::fabs(length - 1.0) < 1e-6);
    CHECK(arm.rotation_y > 0.7f && arm.rotation_w > 0.7f && arm.rotation_x == 0);

    const auto clips = assets.animation3d("assets/actor.anim3d.json");
    CHECK(clips->clips.size() == 2);
    CHECK(clips->clips[0].name == "walk" && clips->clips[0].duration == 1.0f);
    CHECK(clips->clips[0].tracks.size() == 2);
    CHECK(clips->clips[0].tracks[0].bone == 1 && clips->clips[0].tracks[0].keys.size() == 3);
    CHECK(clips->clips[0].tracks[1].keys.size() == 2);
    CHECK(clips->clips[0].tracks[0].keys[1].time == 0.5f);
    CHECK(clips->clips[0].tracks[0].keys[1].pose.position.y == 0.45f);
    // An unlisted duration is inferred from the last key.
    CHECK(clips->clips[1].name == "idle" && clips->clips[1].duration == 2.0f);

    // Loading both counts as file work, and a second load is a cache hit.
    const auto before = assets.stats();
    CHECK(assets.skeleton3d("assets/actor.skel.json") == rig);
    CHECK(assets.animation3d("assets/actor.anim3d.json") == clips);
    CHECK(assets.stats().read_count == before.read_count);
    CHECK(assets.stats().decode_count == before.decode_count);

    std::vector<std::pair<Json,std::string>> bad_skeletons;
    auto add_bone = [&](const Json &value, const char *reason) { bad_skeletons.emplace_back(value, reason); };
    Json bad = skeleton;
    bad["bones"] = Json::array(); add_bone(bad, "1..32");
    bad = skeleton; bad["bones"][1]["parent"] = 2; add_bone(bad, "an earlier bone");
    bad = skeleton; bad["bones"][1]["parent"] = 1; add_bone(bad, "an earlier bone");
    bad = skeleton; bad["bones"][0]["parent"] = 0; add_bone(bad, "the first bone has no parent");
    bad = skeleton; bad["bones"][0]["parent"] = -2; add_bone(bad, "the first bone has no parent");
    bad = skeleton; bad["bones"][1]["rest"] = Json::array({0,0.4,0}); add_bone(bad, "[x,y,z,rx,ry,rz,rw,sx,sy,sz]");
    bad = skeleton; bad["bones"][1]["rest"][6] = 0; add_bone(bad, "quaternion must be nonzero");
    bad = skeleton; bad["bones"][2]["inverse_bind"] = Json::array({0,0,0,0, 0,0,0,0, 0,0,0,0});
    add_bone(bad, "invertible");
    bad = skeleton; bad["bones"][2]["inverse_bind"] = Json::array({1,0,0,0,0,1,0,0,0,0,1}); add_bone(bad, "twelve numbers");
    for(size_t i = 0; i < bad_skeletons.size(); ++i) {
      const auto name = "assets/bad" + std::to_string(i) + ".skel.json";
      project.json(name, bad_skeletons[i].first);
      rejects([&] { assets.skeleton3d(name); }, name, bad_skeletons[i].second);
      CHECK(assets.skeleton3d("assets/actor.skel.json") == rig);
    }

    std::vector<std::pair<Json,std::string>> bad_clips;
    auto add_clip = [&](const Json &value, const char *reason) { bad_clips.emplace_back(value, reason); };
    bad = animation; bad["clips"] = Json::array(); add_clip(bad, "1..16");
    bad = animation; bad["clips"][1]["name"] = "walk"; add_clip(bad, "duplicates an earlier clip");
    bad = animation; bad["clips"][0].erase("name"); add_clip(bad, "name is required");
    bad = animation; bad["clips"][0]["tracks"] = Json::array(); add_clip(bad, "1..32 bone tracks");
    bad = animation; bad["clips"][0]["tracks"][0].erase("bone"); add_clip(bad, ".bone is required");
    bad = animation; bad["clips"][0]["tracks"][0]["bone"] = 32; add_clip(bad, "between 0 and 31");
    bad = animation; bad["clips"][0]["tracks"][0]["keys"] = Json::array(); add_clip(bad, "1..256 keyframes");
    bad = animation; bad["clips"][0]["tracks"][0]["keys"][1][0] = 0;
    add_clip(bad, "greater than the previous key");
    bad = animation; bad["clips"][0]["tracks"][0]["keys"][1][0] = -1; add_clip(bad, "must not be negative");
    bad = animation; bad["clips"][0]["tracks"][0]["keys"][0] = Json::array({0,0,0,0,0,0,1,1,1});
    add_clip(bad, "[time,x,y,z,rx,ry,rz,rw,sx,sy,sz]");
    bad = animation; bad["clips"][0]["duration"] = 0.5;
    add_clip(bad, "at least the last keyframe time");
    bad = animation; bad["clips"][1]["duration"] = 0; add_clip(bad, "greater than zero");
    for(size_t i = 0; i < bad_clips.size(); ++i) {
      const auto name = "assets/bad" + std::to_string(i) + ".anim3d.json";
      project.json(name, bad_clips[i].first);
      rejects([&] { assets.animation3d(name); }, name, bad_clips[i].second);
      CHECK(assets.animation3d("assets/actor.anim3d.json") == clips);
    }
  }

  void vertex_colors_round_trip() {
    Project project;
    populate(project);
    auto descriptor = mesh_descriptor();
    descriptor["colors"] = Json::array({{255,0,0},{0,128,0},{0,0,255},{12,34,56}});
    project.json("assets/colored.mesh.json", descriptor);
    sdk::ProjectAssets assets(project.root);
    const auto plain = assets.mesh3d("assets/model.mesh.json");
    const auto mesh = assets.mesh3d("assets/colored.mesh.json");
    CHECK(mesh->colors.size() == mesh->vertices.size());
    for(size_t i = 0; i < mesh->colors.size(); ++i) {
      const auto &row = descriptor["colors"][i];
      CHECK(mesh->colors[i].r == row[0] && mesh->colors[i].g == row[1] && mesh->colors[i].b == row[2]);
    }
    // Colours leave every other field as an uncoloured load would decode it.
    CHECK(mesh->primitives.size() == plain->primitives.size());
    CHECK(mesh->primitives[1].indices == plain->primitives[1].indices);
    CHECK(mesh->vertices[2].position.x == plain->vertices[2].position.x && mesh->vertices[2].u == plain->vertices[2].u);
    CHECK(mesh->byte_cost >= plain->byte_cost + mesh->colors.size() * sizeof(sdk::Color3D));
  }
}

int main() {
  shared_values_and_lifetimes();
  reusable_texture_pixels_preserve_source();
  invalid_texture_packing_is_transactional();
  sprite_packing_pads_and_caches_without_rereading();
  packed_sprites_outlive_their_service_and_reload_as_new_generations();
  sprite_grid_and_clip_validation();
  malformed_values_are_transactional();
  vertex_colors_round_trip();
  skin_weights_round_trip_and_normalise_order();
  skeleton_and_animation_decode_and_reject_bad_values();
  defaults_paths_and_safe_normals();
  cached_paths_revalidate_confinement();
  component_conversion_boundaries();
  std::puts("scene_3d_assets_test: passed");
}
