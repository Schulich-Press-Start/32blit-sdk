#include "vfx3d_starts.hpp"
#include "asset_folders.hpp"
#include "project_file_publication.hpp"

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>

namespace editor {
  namespace {
    using namespace sdk::detail;
    namespace fs = std::filesystem;
    constexpr float pi = 3.14159265f;

    struct Start {
      const char *name, *hint;
      // The effect as a file, or null for a preset of ParticleEmitter3D.
      const char *json;
      sdk::ParticlePreset3D preset;
      bool loop;
    };
    constexpr Start starts[] = {
      {"Empty", "No layers. Add your own.", R"({"name":"Empty","duration_ms":1000,"loop":true})", {}, true},
      {"Fire", "Flames with a few embers.", nullptr, sdk::ParticlePreset3D::Fire, true},
      {"Smoke", "A slow column that spreads out.", nullptr, sdk::ParticlePreset3D::Smoke, true},
      {"Sparks", "Short bursts of falling streaks.", nullptr, sdk::ParticlePreset3D::Sparks, true},
      {"Steam", "A fast white jet.", nullptr, sdk::ParticlePreset3D::Steam, true},
      {"Explosion", "A fireball that turns to smoke. Plays once.", nullptr, sdk::ParticlePreset3D::Explosion, false},
      {"Launch Pad", "Rising rings, a shaft of light and sparks on a pad.", R"({
        "name":"Launch Pad","duration_ms":1600,"loop":true,"warm":true,"layers":[
        {"name":"Shaft","start_ms":0,"beam":{"length":1.6,"width":0.8,"end_width":1.1,"color":[90,170,255,90]}},
        {"name":"Rising rings","texture":"assets/vfx/ring.png","facing":"flat","start_ms":0,"offset":[0,0.03,0],
         "particles":{"rate":1.875,"spread":0,"lifetime_ms":[1100,1100],"speed":[0.9,0.9],"size":[0.45,0.45],"end_size":1.5,"glow":0.9,
          "color":[120,200,255,0],"color_stops":[{"at":0.15,"color":[120,200,255,230]}],"end_color":[40,110,255,0]}},
        {"name":"Edge","mesh":"assets/vfx/band.mesh.json","start_ms":0,"offset":[0,0.01,0],
         "show":{"duration_ms":1600,"size":0.55,"angular_velocity":40,"glow":0.9,"color":[120,200,255,150]}},
        {"name":"Sparks","look":"spark","facing":"stretch","stretch_ms":40,"start_ms":0,"seed":3,
         "particles":{"shape":"ring","radius":0.42,"rate":14,"spread":6,"lifetime_ms":[400,900],"speed":[0.8,1.6],"size":[0.012,0.02],"glow":1,
          "color":[220,240,255,255],"end_color":[60,130,255,0]}},
        {"name":"Glow","start_ms":0,"offset":[0,0.5,0],"light":{"range":3,"strength":1,"color":[70,150,255,255]}}]})", {}, true},
      {"Rising Rings", "Rings and a band that shoot up and grow. Plays once.", R"({
        "name":"Rising Rings","duration_ms":700,"layers":[
        {"name":"Band","mesh":"assets/vfx/band.mesh.json","start_ms":0,
         "show":{"duration_ms":333,"size":0.6,"end_size":1.8,"move":[0,1.1,0],"ease":"smooth","angular_velocity":90,"glow":0.9,
          "color":[150,220,255,230],"end_color":[50,120,255,0]}},
        {"name":"Ring 1","texture":"assets/vfx/ring.png","facing":"flat","start_ms":60,"offset":[0,0.05,0],
         "show":{"duration_ms":333,"size":0.3,"end_size":3.7,"move":[0,1.2,0],"ease":"smooth","glow":1,"color":[190,235,255,255],"end_color":[50,120,255,0]}},
        {"name":"Ring 2","texture":"assets/vfx/ring.png","facing":"flat","start_ms":180,"offset":[0,0.05,0],
         "show":{"duration_ms":333,"size":0.3,"end_size":2.8,"move":[0,1.5,0],"ease":"smooth","glow":1,"color":[190,235,255,255],"end_color":[50,120,255,0]}},
        {"name":"Flash","start_ms":0,"offset":[0,0.5,0],"light":{"duration_ms":400,"range":4,"strength":2,"color":[120,200,255,255],"end_color":[60,130,255,0]}}]})", {}, false},
      {"Shockwave", "A ring that races over the ground, with dust. Plays once.", R"({
        "name":"Shockwave","duration_ms":800,"layers":[
        {"name":"Wave","texture":"assets/vfx/ring.png","facing":"flat","start_ms":0,"offset":[0,0.05,0],
         "show":{"duration_ms":450,"size":0.3,"end_size":10,"glow":0.8,"color":[255,240,210,255],"end_color":[255,170,90,0]}},
        {"name":"Dust","look":"puff","start_ms":0,"offset":[0,0.1,0],
         "particles":{"shape":"ring","radius":0.3,"burst":18,"direction":"outward","spread":8,"lifetime_ms":[400,800],"speed":[3,5],"drag":3.5,
          "size":[0.12,0.2],"end_size":2.2,"color":[190,175,150,170],"end_color":[160,150,135,0]}},
        {"name":"Flash","start_ms":0,"offset":[0,0.4,0],"light":{"duration_ms":250,"range":4,"strength":2,"color":[255,220,170,255],"end_color":[255,170,90,0]}}]})", {}, false},
      {"Magic Circle", "A turning sign on the ground with rising lights.", R"({
        "name":"Magic Circle","duration_ms":4000,"loop":true,"warm":true,"layers":[
        {"name":"Sign","texture":"assets/vfx/circle.png","facing":"flat","start_ms":0,"offset":[0,0.03,0],
         "show":{"duration_ms":4000,"size":1,"angular_velocity":30,"glow":0.8,"color":[200,130,255,230]}},
        {"name":"Inner sign","texture":"assets/vfx/circle.png","facing":"flat","start_ms":0,"offset":[0,0.05,0],
         "show":{"duration_ms":4000,"size":0.5,"angular_velocity":-45,"glow":0.9,"color":[255,190,255,200]}},
        {"name":"Lights","look":"soft","start_ms":0,
         "particles":{"shape":"disc","radius":0.9,"rate":12,"spread":0,"lifetime_ms":[900,1600],"speed":[0.3,0.7],"sway":0.05,"sway_ms":900,
          "size":[0.025,0.05],"glow":1,"color":[220,160,255,255],"end_color":[120,80,255,0]}},
        {"name":"Glow","start_ms":0,"offset":[0,0.3,0],"light":{"range":3,"strength":0.9,"color":[190,110,255,255]}}]})", {}, true},
      {"Muzzle Flash", "A short flash along the y axis. Plays once.", R"({
        "name":"Muzzle Flash","duration_ms":120,"layers":[
        {"name":"Star","texture":"assets/vfx/star.png","start_ms":0,"offset":[0,0.05,0],
         "show":{"duration_ms":60,"size":0.14,"end_size":1.5,"rotation":20,"glow":1,"color":[255,245,200,255],"end_color":[255,150,50,120]}},
        {"name":"Tongue","look":"soft","start_ms":0,
         "particles":{"burst":5,"spread":8,"lifetime_ms":[50,90],"speed":[1.5,4],"size":[0.04,0.07],"end_size":0.4,"glow":1,
          "color":[255,225,140,255],"end_color":[255,110,30,0]}},
        {"name":"Sparks","look":"spark","facing":"stretch","stretch_ms":25,"start_ms":0,"seed":2,
         "particles":{"burst":4,"spread":25,"lifetime_ms":[70,160],"speed":[3,6],"size":[0.006,0.01],"glow":1,"color":[255,240,190,255],"end_color":[255,130,40,0]}},
        {"name":"Flash","start_ms":0,"light":{"duration_ms":80,"range":4,"strength":2,"color":[255,210,130,255],"end_color":[255,150,60,0]}}]})", {}, false},
      {"Charge Glow", "A ball of light that grows while rings close in on it. Plays once.", R"({
        "name":"Charge Glow","duration_ms":1200,"layers":[
        {"name":"Core","texture":"assets/vfx/glow.png","start_ms":0,
         "show":{"duration_ms":1200,"size":0.05,"end_size":5,"glow":1,"color":[120,220,255,160],"end_color":[230,250,255,255]}},
        {"name":"Closing rings","texture":"assets/vfx/ring.png","start_ms":0,
         "show":{"duration_ms":300,"every_ms":300,"size":0.45,"end_size":0.15,"glow":1,"color":[90,190,255,0],"end_color":[190,240,255,230]}},
        {"name":"Crackle","look":"spark","facing":"stretch","stretch_ms":30,"start_ms":200,
         "particles":{"shape":"sphere","radius":0.05,"rate":30,"direction":"outward","spread":30,"lifetime_ms":[80,180],"speed":[1,2],"size":[0.006,0.01],"glow":1,
          "color":[220,245,255,255],"end_color":[90,180,255,0]}},
        {"name":"Glow","start_ms":0,"light":{"duration_ms":1200,"range":1,"end_size":3,"strength":1.5,"color":[90,190,255,120],"end_color":[160,230,255,255]}}]})", {}, false},
      {"Bullet Hit", "Sparks and dust that fly off a wall along the y axis. Plays once.", R"({
        "name":"Bullet Hit","duration_ms":500,"layers":[
        {"name":"Flash","texture":"assets/vfx/star.png","start_ms":0,"offset":[0,0.04,0],
         "show":{"duration_ms":70,"size":0.12,"end_size":0.5,"glow":1,"color":[255,240,190,255],"end_color":[255,150,60,0]}},
        {"name":"Sparks","look":"spark","facing":"stretch","stretch_ms":35,"start_ms":0,
         "particles":{"burst":10,"spread":60,"lifetime_ms":[150,350],"speed":[2,5],"gravity":[0,-9,0],"size":[0.006,0.012],"glow":1,
          "color":[255,235,180,255],"end_color":[255,110,30,0]}},
        {"name":"Dust","look":"puff","start_ms":0,"seed":2,
         "particles":{"burst":4,"spread":30,"lifetime_ms":[250,500],"speed":[0.3,0.9],"drag":3,"size":[0.04,0.07],"end_size":2.5,
          "color":[170,165,155,170],"end_color":[150,145,140,0]}}]})", {}, false},
      {"Debris", "Solid chunks that fall and come to rest, with dust. Plays once.", R"({
        "name":"Debris","duration_ms":2000,"layers":[
        {"name":"Chunks","mesh":"assets/vfx/chunk.mesh.json","start_ms":0,
         "particles":{"shape":"sphere","radius":0.15,"burst":12,"spread":50,"lifetime_ms":[1400,2000],"speed":[2,4],"gravity":[0,-9.8,0],"floor":"rest",
          "size":[0.04,0.1],"end_size":0.6,"rotation":[0,360],"angular_velocity":[-500,500],"color":[150,140,130,255]}},
        {"name":"Dust","look":"puff","start_ms":0,"seed":2,
         "particles":{"shape":"disc","radius":0.25,"burst":8,"spread":70,"lifetime_ms":[500,1000],"speed":[0.5,1.2],"drag":2,"size":[0.12,0.2],"end_size":2,
          "color":[165,155,145,190],"end_color":[150,145,140,0]}}]})", {}, false},
      {"Falling Leaves", "Leaves that sway down over an area and lie on the ground.", R"({
        "name":"Falling Leaves","duration_ms":5000,"loop":true,"warm":true,"layers":[
        {"name":"Leaves","texture":"assets/vfx/leaf.png","start_ms":0,"offset":[0,2.5,0],
         "particles":{"shape":"box","half_extents":[2,0.3,2],"rate":5,"direction":[0,-1,0],"spread":15,"lifetime_ms":[3500,5000],"speed":[0.45,0.7],
          "sway":0.25,"sway_ms":1700,"size":[0.06,0.1],"rotation":[0,360],"angular_velocity":[-120,120],
          "color":[226,150,50,255],"color_stops":[{"at":0.85,"color":[190,90,35,255]}],"end_color":[150,70,30,0]}}]})", {}, true},
    };

    // White pictures, so that a layer's colours decide how they look; cover(x, y) is the opacity at -1 to 1.
    template<class Cover> std::string picture(int width, int height, Cover &&cover) {
      std::vector<uint8_t> pixels(size_t(width) * size_t(height) * 4, 255);
      for(int y = 0; y < height; ++y)
        for(int x = 0; x < width; ++x) {
          // Four samples per pixel keep thin lines smooth.
          float sum = 0;
          for(int i = 0; i < 4; ++i)
            sum += std::clamp(float(cover((float(x) + .25f + .5f * float(i & 1)) / float(width) * 2 - 1, (float(y) + .25f + .5f * float(i >> 1)) / float(height) * 2 - 1)), 0.0f, 1.0f);
          pixels[(size_t(y) * size_t(width) + size_t(x)) * 4 + 3] = uint8_t(sum * .25f * 255 + .5f);
        }
      std::string bytes;
      const auto add = [](void *context, void *data, int size) { static_cast<std::string *>(context)->append(static_cast<const char *>(data), size_t(size)); };
      if(!stbi_write_png_to_func(add, &bytes, width, height, 4, pixels.data(), width * 4)) throw std::runtime_error("Cannot create a picture for the effect.");
      return bytes;
    }
    float length(float x, float y) { return std::sqrt(x * x + y * y); }
    // 1 on a line `away` from it, fading to 0 at half its width.
    float line(float away, float width) { return (1 - std::fabs(away) / (width * .5f)) * 2; }

    nlohmann::json band_mesh() {
      using Json = nlohmann::json;
      Json vertices = Json::array(), indices = Json::array();
      constexpr int sides = 5;
      for(int side = 0; side <= sides; ++side) {
        const float turn = float(side) / sides * 2 * pi, x = std::cos(turn), z = std::sin(turn);
        for(const bool top : {false, true}) {
          const float radius = top ? 1.12f : 1;
          vertices.push_back({effect_number(x * radius), top ? .6 : 0.0, effect_number(z * radius), effect_number(x), 0, effect_number(z), side, top ? 0 : 1});
        }
      }
      for(int side = 0; side < sides; ++side) {
        const int a = side * 2;
        for(const int corner : {a, a + 1, a + 2, a + 2, a + 1, a + 3}) indices.push_back(corner);
      }
      return {{"version", 1}, {"vertices", vertices}, {"primitives", {{{"indices", indices}, {"material", "assets/vfx/band.material.json"}}}}};
    }
    // An uneven lump with eight flat sides.
    nlohmann::json chunk_mesh() {
      using Json = nlohmann::json;
      constexpr float corners[6][3] = {{1, .1f, 0}, {-.8f, 0, .2f}, {.1f, .7f, .1f}, {0, -.8f, -.1f}, {.2f, -.1f, .9f}, {-.1f, .1f, -1}};
      constexpr int faces[8][3] = {{0, 2, 4}, {4, 2, 1}, {1, 2, 5}, {5, 2, 0}, {4, 3, 0}, {1, 3, 4}, {5, 3, 1}, {0, 3, 5}};
      Json vertices = Json::array(), indices = Json::array();
      for(const auto &face : faces) {
        const auto *a = corners[face[0]], *b = corners[face[2]], *c = corners[face[1]];
        float normal[3], size = 0;
        for(int i = 0; i < 3; ++i) {
          const int j = (i + 1) % 3, k = (i + 2) % 3;
          normal[i] = (b[j] - a[j]) * (c[k] - a[k]) - (b[k] - a[k]) * (c[j] - a[j]);
          size += normal[i] * normal[i];
        }
        size = std::sqrt(size);
        const float out = (normal[0] * a[0] + normal[1] * a[1] + normal[2] * a[2]) < 0 ? -1.0f : 1.0f;
        const float *order[3] = {a, out > 0 ? b : c, out > 0 ? c : b};
        for(const auto *corner : order) {
          indices.push_back(vertices.size());
          vertices.push_back({effect_number(corner[0]), effect_number(corner[1]), effect_number(corner[2]), effect_number(normal[0] / size * out),
                              effect_number(normal[1] / size * out), effect_number(normal[2] / size * out), 0, 0});
        }
      }
      return {{"version", 1}, {"vertices", vertices}, {"primitives", {{{"indices", indices}}}}};
    }

    std::vector<EffectStartFile> files_for(const std::string &path) {
      const std::string folder = "assets/vfx/";
      if(path == folder + "ring.png")
        return {{path, picture(128, 128, [](float x, float y) { const float away = length(x, y); return std::max(line(away - .86f, .14f), (1 - std::fabs(away - .8f) * 5) * .45f); })}};
      if(path == folder + "glow.png")
        return {{path, picture(64, 64, [](float x, float y) { const float left = std::max(1 - length(x, y), 0.0f); return left * left * 1.6f; })}};
      if(path == folder + "star.png")
        return {{path, picture(64, 64, [](float x, float y) {
          const float away = length(x, y), turn = std::atan2(y, x), reach = .42f + .5f * std::pow(std::fabs(std::cos(turn * 3.5f)), 6.0f);
          return (1 - away / reach) * 2.2f;
        })}};
      if(path == folder + "circle.png")
        return {{path, picture(128, 128, [](float x, float y) {
          const float away = length(x, y), turn = std::atan2(y, x);
          float cover = std::max(line(away - .94f, .05f), line(away - .78f, .04f));
          // Marks between the rings and two triangles inside them.
          if(away > .8f && away < .92f) cover = std::max(cover, line(std::remainder(turn, pi / 6) * away, .05f));
          for(const float tip : {0.0f, pi}) {
            const float part = std::remainder(turn - tip, 2 * pi / 3);
            cover = std::max(cover, line(std::cos(part) * away - .38f, .04f));
          }
          return away > .97f ? 0 : cover;
        })}};
      if(path == folder + "leaf.png")
        return {{path, picture(32, 32, [](float x, float y) {
          // Two arcs that meet at the tips, with a lighter middle line.
          const float half = .5f * (1 - y * y);
          return std::fabs(y) > .95f ? 0 : std::fabs(x) < .05f ? .7f : (half - std::fabs(x)) * 12;
        })}};
      if(path == folder + "chunk.mesh.json") return {{path, chunk_mesh().dump() + '\n'}};
      if(path == folder + "band.mesh.json")
        return {{path, band_mesh().dump() + '\n'},
                {folder + "band.material.json", "{\n  \"version\": 1,\n  \"color\": [255, 255, 255],\n  \"texture\": \"assets/vfx/band.png\"\n}\n"},
                {folder + "band.png", picture(16, 32, [](float, float y) { const float up = .5f - y * .5f; return (1 - up) * (1 - up); })}};
      return {};
    }

    Vfx3DDescriptor from_recipe(const sdk::ParticleRecipe3D &recipe, std::string name, uint32_t seed) {
      constexpr const char *looks[] = {"Glow", "Puffs", "Sparks"};
      Vfx3DDescriptor effect;
      bool timed = false;
      float longest = 1;
      effect.name = std::move(name);
      effect.loop = effect.warm = recipe.loop;
      effect.duration_ms = recipe.loop ? 1000 : std::max(recipe.duration_ms, 1u);
      for(uint32_t i = 0; recipe.loop && i < recipe.layer_count; ++i) if(recipe.layers[i].burst_every_ms) effect.duration_ms = recipe.layers[i].burst_every_ms;
      for(uint32_t i = 0; i < recipe.layer_count; ++i) {
        const auto &from = recipe.layers[i];
        auto &layer = effect.layers.emplace_back();
        layer.name = looks[size_t(from.shape)];
        // The numbers ParticleEffect3D gives the layers of one recipe.
        layer.seed = seed + i * 0x9e3779b9u;
        layer.particles = from;
        timed = timed || from.rate > 0;
        longest = std::max(longest, from.life_ms.max);
        layer.burst_once = recipe.loop && from.burst && !from.burst_every_ms;
        if(from.streak_ms > 0) {
          layer.facing = sdk::ParticleFacing3D::Stretch;
          layer.stretch_ms = from.streak_ms;
        }
      }
      // Without a stream of births only the timeline cares how long the effect is, so let it show all of it.
      if(!recipe.loop && !timed) effect.duration_ms = uint32_t(longest);
      return effect;
    }
  }

  const std::vector<EffectStart3D> &effect_starts3d() {
    static const std::vector<EffectStart3D> list = [] {
      std::vector<EffectStart3D> result;
      for(const auto &start : starts) result.push_back({start.name, start.hint});
      return result;
    }();
    return list;
  }

  Vfx3DDescriptor make_effect_start3d(size_t index) {
    const auto &start = starts[std::min(index, std::size(starts) - 1)];
    if(start.json) return read_vfx3d_descriptor(nlohmann::json::parse(start.json));
    sdk::ParticleSettings3D settings;
    settings.preset = start.preset;
    settings.loop = start.loop;
    return from_recipe(sdk::particle_recipe3d(settings), start.name, 1);
  }

  Vfx3DDescriptor make_emitter_effect3d(const sdk::ParticleEmitter3D &emitter, std::string name) {
    return from_recipe(sdk::particle_recipe3d(sdk::to_particle_settings3d(emitter)), std::move(name), emitter.seed);
  }

  Vfx3DDescriptor make_effect_from_2d(const VfxDescriptor &flat, float pixels_per_metre,
                                      const std::function<std::pair<float, float>(const std::string &)> &frame_size) {
    Vfx3DDescriptor effect;
    effect.name = flat.name;
    effect.duration_ms = flat.duration_ms;
    effect.audio = flat.audio;
    effect.cues = flat.cues;
    const float metre = 1 / std::max(pixels_per_metre, .001f);
    const auto scaled = [](blit::ParticleRange range, float by) { return blit::ParticleRange{range.min * by, range.max * by}; };
    for(const auto &from : flat.layers) {
      if(effect.layers.size() == vfx3d_layer_limit) break;
      auto &layer = effect.layers.emplace_back();
      layer.start_ms = from.start_ms;
      layer.seed = from.seed;
      layer.offset = {float(from.x) * metre, float(-from.y) * metre, 0};
      // Half of the picture, whose longer side counts as its size.
      float half = .5f;
      if(!from.disc_count) {
        const auto [width, height] = frame_size(from.sprite);
        half = std::max(width, height) * .5f;
        layer.picture = Vfx3DPicture::Sprite;
        layer.asset = from.sprite;
        layer.clip = from.clip;
        layer.cell = from.cell;
        layer.clip_offset_ms = from.clip_offset_ms;
        if(!from.particles) {
          // A 2D layer starts at its top left corner; a particle is centred.
          layer.kind = Vfx3DKind::Show;
          layer.offset.x += width * .5f * metre;
          layer.offset.y -= height * .5f * metre;
          layer.show.life.duration_ms = flat.duration_ms - from.start_ms;
          layer.show.life.size = half * metre;
          layer.show.life.color = layer.show.life.end_color = {255, 255, 255, 255};
          continue;
        }
      } else for(unsigned i = 0; i < from.disc_count; ++i) half = i ? std::max(half, from.discs[i].scale) : std::max(from.discs[i].scale, .5f);

      const auto &p = *from.particles;
      auto &to = layer.particles;
      to.shape = from.streak.ms ? sdk::ParticleShape3D::Spark : sdk::ParticleShape3D::Soft;
      if(from.disc_count && from.streak.ms) {
        layer.facing = sdk::ParticleFacing3D::Stretch;
        layer.stretch_ms = float(from.streak.ms);
      }
      to.burst = std::min(p.burst, sdk::max_particles3d);
      to.rate = std::min(p.rate, 1000.0f);
      layer.emit_ms = p.duration_ms >= flat.duration_ms - from.start_ms ? 0 : p.duration_ms;
      to.life_ms = {std::clamp(p.lifetime_ms.min, 1.0f, 60000.0f), std::clamp(p.lifetime_ms.max, 1.0f, 60000.0f)};
      if(p.shape == blit::ParticleShape::Circle) {
        to.spawn = sdk::ParticleSpawn3D::Sphere;
        to.radius = p.radius * metre;
      } else if(p.shape == blit::ParticleShape::Rectangle) {
        to.spawn = sdk::ParticleSpawn3D::Box;
        to.box = {p.half_extents.x * metre, p.half_extents.y * metre, 0};
      }
      // 2D adds a speed along an angle and a separate speed along x and y; 3D has one direction with a spread.
      const auto middle = [](blit::ParticleRange range) { return (range.min + range.max) * .5f; };
      const float turn = std::min(p.direction.max - p.direction.min, 2 * pi) * .5f, angle = middle(p.direction);
      const float share = turn > 1e-3f ? std::sin(turn) / turn : 1, along = middle(p.speed) * share;
      const float x = std::cos(angle) * along + middle(p.velocity_x), y = std::sin(angle) * along + middle(p.velocity_y);
      const float way = std::sqrt(x * x + y * y), width = std::max(p.velocity_x.max - p.velocity_x.min, p.velocity_y.max - p.velocity_y.min) * .5f;
      const bool own = way > middle(p.speed) * .05f;
      to.direction = own ? sdk::Vec3D{x / way, -y / way, 0} : sdk::Vec3D{0, 1, 0};
      const float sideways = way > 0 ? std::atan2(width, way) : 0;
      to.spread = std::clamp(std::max(own || turn >= pi * .99f ? turn : pi, sideways) * 180 / pi, 0.0f, 180.0f);
      const float extra = own ? std::max(way - along, 0.0f) : 0;
      to.speed = {std::max(p.speed.min + extra, 0.0f) * metre, std::max(p.speed.max + extra, 0.0f) * metre};
      to.push_x = p.gravity.x * metre;
      to.lift = -p.gravity.y * metre;
      to.drag = std::clamp(p.drag, 0.0f, 100.0f);
      to.size = scaled(p.size, half * metre);
      to.end_size = std::min(p.end_size, 100.0f);
      if(!from.disc_count) {
        to.rotation = {-p.rotation.max * 180 / pi, -p.rotation.min * 180 / pi};
        to.spin = {-p.angular_velocity.max * 180 / pi, -p.angular_velocity.min * 180 / pi};
      }
      if(p.wind.period_ms) {
        // How far a push that swings with this period moves something.
        const float swing = float(p.wind.period_ms) * .001f / (2 * pi);
        to.sway = std::min(std::max(std::fabs(p.wind.amplitude.x), std::fabs(p.wind.amplitude.y)) * swing * swing * metre, 100.0f);
        to.sway_ms = float(std::min(p.wind.period_ms, 60000u));
      }
      if(p.ground.enabled) {
        to.land = true;
        layer.offset.y += std::max(p.ground.y, 0.0f) * metre;
      }
      to.color = p.color;
      to.end_color = p.end_color;
      to.stop_count = std::min(p.color_stop_count, 3u);
      std::copy_n(p.color_stops, to.stop_count, to.stops);
      if(from.disc_count) {
        const auto fade = [&](blit::ParticleColor &color) { color.a = uint8_t(color.a * from.discs[0].alpha / 255); };
        fade(to.color);
        fade(to.end_color);
        for(uint32_t stop = 0; stop < to.stop_count; ++stop) fade(to.stops[stop].color);
      }
      while(vfx3d_capacity(effect, layer) > sdk::max_particles3d) to.rate *= .5f, to.burst /= 2;
    }
    return effect;
  }

  std::vector<EffectStartFile> effect_start_files3d(const Vfx3DDescriptor &effect) {
    std::vector<EffectStartFile> files;
    for(const auto &layer : effect.layers)
      if(std::none_of(files.begin(), files.end(), [&](const auto &file) { return file.path == layer.asset; }))
        for(auto &file : files_for(layer.asset)) files.push_back(std::move(file));
    return files;
  }

  void add_effect_start_files(const fs::path &root, const std::vector<EffectStartFile> &files) {
    for(const auto &file : files) {
      const auto path = fs::u8path(file.path);
      std::error_code error;
      if(fs::exists(root / path, error)) continue;
      ensure_asset_folder(root, path.parent_path());
      write_new_file(new_project_file(root, path), file.bytes.data(), file.bytes.size());
    }
  }
}
