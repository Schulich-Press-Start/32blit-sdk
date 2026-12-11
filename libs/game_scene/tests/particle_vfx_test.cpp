#include "engine/particle.hpp"
#include "../../tests/support/allocation_guard.hpp"
#include "../../tests/support/check.hpp"
#include "particle_draw.hpp"
#include "project_assets.hpp"
#include "vfx.hpp"
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <new>

namespace {
  using test_support::allocations;
  bool near(float a, float b, float error = .0001f) { return std::abs(a - b) <= error; }
}

namespace {
  using namespace blit;
  using namespace sdk::detail;
  using Json = nlohmann::json;

  ParticleConfig one() {
    ParticleConfig c;
    c.capacity = 1; c.burst = 1; c.lifetime_ms = {1000, 1000};
    c.speed = {10, 10}; c.direction = {0, 0};
    return c;
  }

  void motion_lifetime_and_independent_clocks() {
    auto c = one();
    c.gravity = Vec2(0, 10); c.size = {2, 2}; c.end_size = 0;
    c.color = {255, 0, 0, 255}; c.end_color = {0, 0, 255, 0};
    c.rotation = {1, 1}; c.angular_velocity = {2, 2};
    ParticleEmitter a, b;
    CHECK(a.prepare(c) && b.prepare(c));
    a.start(1000, Vec2(3, 4), 7); b.start(9000, Vec2(3, 4), 7);
    a.update(1500); b.update(9250);
    CHECK(near(a.particles()[0].pos.x, 8)); CHECK(near(a.particles()[0].pos.y, 5.25f));
    CHECK(near(b.particles()[0].pos.x, 5.5f));
    CHECK(near(a.particles()[0].size, 1)); CHECK(near(a.particles()[0].rotation, 2));
    CHECK(a.particles()[0].color.r == 128 && a.particles()[0].color.b == 128 && a.particles()[0].color.a == 128);
    a.update(1400); CHECK(near(a.particles()[0].age_ms, 500));
    b.update(9500); CHECK(near(a.particles()[0].pos.y, b.particles()[0].pos.y));
    a.update(2000); CHECK(!a.playing() && a.active_count() == 0);
    b.start(UINT32_MAX - 49, Vec2(), 7); b.update(50);
    CHECK(near(b.particles()[0].age_ms, 100)); CHECK(near(b.particles()[0].pos.x, 1));
    b.update(950); CHECK(!b.playing());
  }

  void deterministic_shapes_and_analytic_drag() {
    auto c = one(); c.capacity = c.burst = 24; c.speed = {2, 10};
    c.direction = {-3, 3}; c.shape = ParticleShape::Circle; c.radius = 5;
    c.drag = .7f; c.gravity = Vec2(4, 8);
    ParticleEmitter a, b, other;
    CHECK(a.prepare(c) && b.prepare(c) && other.prepare(c));
    a.start(100, Vec2(), 1234); b.start(7000, Vec2(), 1234); other.start(0, Vec2(), 5678);
    for(size_t i = 0; i < a.active_count(); ++i) {
      const auto &p = a.particles()[i];
      CHECK(p.pos.x * p.pos.x + p.pos.y * p.pos.y <= 25.0001f);
      CHECK(p.pos.x == b.particles()[i].pos.x && p.vel.y == b.particles()[i].vel.y);
    }
    CHECK(a.particles()[0].pos.x != other.particles()[0].pos.x);
    a.update(600); b.update(7100); b.update(7250); b.update(7500);
    for(size_t i = 0; i < a.active_count(); ++i) {
      CHECK(near(a.particles()[i].pos.x, b.particles()[i].pos.x));
      CHECK(near(a.particles()[i].pos.y, b.particles()[i].pos.y));
    }
    c.shape = ParticleShape::Rectangle; c.half_extents = Vec2(2, 3);
    CHECK(a.prepare(c)); a.start(0);
    for(size_t i = 0; i < a.active_count(); ++i)
      CHECK(std::abs(a.particles()[i].pos.x) <= 2 && std::abs(a.particles()[i].pos.y) <= 3);
    c = one(); c.speed = {0, 0}; c.gravity = Vec2(0, 10); c.drag = 1e-10f;
    CHECK(a.prepare(c)); a.start(0); a.update(500);
    CHECK(near(a.particles()[0].pos.y, 1.25f));
    c.drag = 2; CHECK(a.prepare(c)); a.start(0); a.update(500);
    CHECK(near(a.particles()[0].pos.y, float(10 * (.5 - (1 - std::exp(-1.0)) / 2) / 2)));
  }

  // A burst larger than the pool fills it once; later births wait for free slots.
  void bursts_fill_the_pool_and_stop_drains_or_clears() {
    auto c = one(); c.capacity = 2; c.burst = 9; c.rate = 1000; c.lifetime_ms = {100, 100}; c.duration_ms = 250;
    ParticleEmitter emitter;
    CHECK(emitter.prepare(c));
    const auto before = allocations;
    emitter.start(0, Vec2(10, 0), 42); CHECK(emitter.active_count() == 2);
    emitter.update(50); CHECK(emitter.active_count() == 2 && near(emitter.particles()[0].age_ms, 50));
    emitter.set_origin(Vec2(20, 0));
    emitter.update(100); CHECK(emitter.active_count() == 1 && near(emitter.particles()[0].pos.x, 20));
    emitter.update(102); CHECK(emitter.active_count() == 2);
    emitter.stop(); CHECK(!emitter.emitting()); emitter.update(202); CHECK(!emitter.playing());
    emitter.start(1000, Vec2(10, 0), 42); CHECK(emitter.active_count() == 2);
    emitter.stop(true); CHECK(!emitter.playing());
    CHECK(allocations == before);
  }

  void duration_ends_emission_at_its_last_scheduled_birth() {
    auto c = one(); c.capacity = 3; c.burst = 0; c.rate = 20; c.lifetime_ms = {100, 100}; c.duration_ms = 101;
    ParticleEmitter emitter;
    CHECK(emitter.prepare(c)); emitter.start(0); emitter.update(101);
    CHECK(!emitter.emitting() && emitter.active_count() == 2);
    CHECK(near(emitter.particles()[0].age_ms, 51) && near(emitter.particles()[1].age_ms, 1));
    emitter.update(200); CHECK(!emitter.playing());
    c.duration_ms = 50; CHECK(emitter.prepare(c)); emitter.start(0); emitter.update(50);
    CHECK(!emitter.playing());
  }

  void reserve_rejects_empty_and_oversized_pools_without_changing_storage() {
    ParticleEmitter emitter;
    CHECK(emitter.reserve(8));
    const auto *storage = emitter.particles();
    const auto capacity = emitter.reserved_capacity();
    CHECK(!emitter.reserve(0));
    CHECK(!emitter.reserve(65537));
    CHECK(emitter.particles() == storage && emitter.reserved_capacity() == capacity);
  }

  void prepare_within_reserved_capacity_does_not_allocate() {
    ParticleEmitter emitter;
    CHECK(emitter.reserve(8));
    const auto *storage = emitter.particles();
    const auto before = allocations;
    auto c = one();
    for(const uint32_t capacity : {8u, 1u, 5u}) { c.capacity = capacity; CHECK(emitter.prepare(c)); }
    CHECK(allocations == before && emitter.particles() == storage);
  }


  void fractional_schedule_boundaries_and_full_pool_partitions() {
    auto c = one();
    c.capacity = 2000; c.burst = 0; c.rate = 10000; c.duration_ms = 100;
    c.lifetime_ms = {1000, 1000}; c.speed = {1, 2};
    ParticleEmitter coarse, partitioned;
    CHECK(coarse.prepare(c) && partitioned.prepare(c));
    const auto before = allocations;
    coarse.start(0, Vec2(), 123); partitioned.start(0, Vec2(), 123);
    coarse.update(100);
    for(uint32_t time = 1; time <= 100; ++time) partitioned.update(time);
    CHECK(coarse.active_count() == 999 && !coarse.emitting());
    CHECK(partitioned.active_count() == 999 && !partitioned.emitting());
    CHECK(near(coarse.particles()[0].age_ms, 99.9f));
    CHECK(near(coarse.particles()[998].age_ms, .1f));
    for(size_t i = 0; i < coarse.active_count(); ++i) {
      CHECK(coarse.particles()[i].age_ms == partitioned.particles()[i].age_ms);
      CHECK(coarse.particles()[i].pos.x == partitioned.particles()[i].pos.x);
    }
    const auto first_velocity = coarse.particles()[0].vel.x;
    coarse.start(7000, Vec2(), 123); coarse.update(7100);
    CHECK(coarse.active_count() == 999 && coarse.particles()[0].vel.x == first_velocity);
    coarse.update(8100); CHECK(!coarse.playing());

    c.capacity = 1; c.lifetime_ms = {1, 1};
    CHECK(coarse.prepare(c) && partitioned.prepare(c));
    coarse.start(0, Vec2(), 456); partitioned.start(0, Vec2(), 456);
    coarse.update(100);
    for(uint32_t time = 1; time <= 100; ++time) partitioned.update(time);
    CHECK(coarse.active_count() == 1 && partitioned.active_count() == 1);
    CHECK(near(coarse.particles()[0].age_ms, .9f));
    CHECK(coarse.particles()[0].age_ms == partitioned.particles()[0].age_ms);
    CHECK(coarse.particles()[0].vel.x == partitioned.particles()[0].vel.x);
    const auto final_velocity = coarse.particles()[0].vel.x;
    coarse.stop(); coarse.update(101); CHECK(!coarse.playing());
    coarse.start(1000, Vec2(), 456); coarse.update(1100);
    CHECK(coarse.active_count() == 1 && near(coarse.particles()[0].age_ms, .9f));
    CHECK(coarse.particles()[0].vel.x == final_velocity);

    c.burst = 1;
    CHECK(coarse.prepare(c)); coarse.start(0); coarse.update(100);
    CHECK(!coarse.playing() && coarse.active_count() == 0);
    CHECK(allocations == before);
  }

  template<class Function> void rejects(Function f) {
    bool rejected = false;
    try { f(); } catch(const std::exception &) { rejected = true; }
    CHECK(rejected);
  }

  void native_and_descriptor_validation() {
    auto c = one(); ParticleEmitter emitter; CHECK(emitter.prepare(c)); emitter.start(0);
    auto bad = c; bad.lifetime_ms = {0, 1}; CHECK(!emitter.prepare(bad));
    CHECK(emitter.active_count() == 1 && emitter.config().lifetime_ms.min == 1000);
    bad = c; bad.capacity = 0; CHECK(!valid_particle_config(bad));
    bad = c; bad.speed = {2, 1}; CHECK(!valid_particle_config(bad));
    bad = c; bad.drag = std::numeric_limits<float>::quiet_NaN(); CHECK(!valid_particle_config(bad));
    bad = c; bad.shape = ParticleShape(100); CHECK(!valid_particle_config(bad));
    bad = c; bad.gravity.x = std::numeric_limits<float>::infinity(); CHECK(!valid_particle_config(bad));
    CHECK(!emitter.reserve(65537));
    auto json = write_particle_config(c);
    CHECK(write_particle_config(read_particle_config(json)) == json);
    rejects([&] { read_particle_config(Json{{"capacity", -1}}); });
    rejects([&] { read_particle_config(Json{{"capacity", 1.5}}); });
    rejects([&] { read_particle_config(Json{{"lifetime_ms", {100, 1}}}); });
    rejects([&] { read_particle_config(Json{{"color", {1, 2, 3, 256}}}); });
    rejects([&] { read_particle_config(Json{{"gravity", {1}}}); });
    rejects([&] { read_particle_config(Json{{"shape", "triangle"}}); });
    rejects([&] { read_particle_config(Json{{"draq", 1}}); });
    VfxDescriptor effect; effect.name = "Particles"; effect.layers.resize(1);
    effect.layers[0].sprite = "assets/dot"; effect.layers[0].particles = c; effect.layers[0].seed = UINT32_MAX;
    const auto written = write_vfx_descriptor(effect);
    CHECK(write_vfx_descriptor(read_vfx_descriptor(written)) == written);
    auto invalid = written; invalid["layers"][0]["seed"] = -1;
    rejects([&] { read_vfx_descriptor(invalid); });
    invalid = written; invalid["layers"][0].erase("particles");
    rejects([&] { read_vfx_descriptor(invalid); });
  }

  void sprite_rotation_tint_clip_and_per_particle_animation() {
    std::array<uint8_t, 4 * 3> input{255,255,255,255, 0,0,255,255, 255,0,0,0};
    Surface source(input.data(), PixelFormat::RGBA, {3, 1});
    std::array<uint8_t, 8 * 8 * 4> pixels{};
    Surface target(pixels.data(), PixelFormat::RGBA, {8, 8});
    target.pen = Pen(7, 8, 9); const auto pen = target.pen;
    Particle p; p.pos = Vec2(4, 4); p.size = 2; p.color = {255, 80, 40, 255}; p.rotation = 1.57079632679f;
    const auto before = allocations;
    draw_particle_sprite(target, source, {0,0,1,1}, p);
    CHECK(target.get_pixel(Point(3,3)).r == 255 && target.get_pixel(Point(3,3)).g == 80);
    CHECK(target.pen.r == pen.r && target.pen.g == pen.g && target.pen.b == pen.b);
    pixels.fill(0); target.clip = {4,4,1,1};
    draw_particle_sprite(target, source, {0,0,1,1}, p);
    CHECK(target.get_pixel(Point(4,4)).r == 255 && target.get_pixel(Point(3,3)).a == 0);
    pixels.fill(0); target.clip = {0,0,8,8};
    p.size = 1; p.rotation = 0; p.pos = Vec2(3.5f, 3.5f);
    draw_particle_sprite(target, source, {2,0,1,1}, p);
    CHECK(target.get_pixel(Point(3,3)).a == 0);
    p.pos = Vec2(1e20f, -1e20f); draw_particle_sprite(target, source, {0,0,1,1}, p);
    CHECK(allocations == before);
    pixels.fill(0); p.pos = Vec2(4.5f, 4); p.size = 1; p.rotation = 1.57079632679f; p.color = {255,255,255,255};
    draw_particle_sprite(target, source, {0,0,2,1}, p);
    CHECK(target.get_pixel(Point(4,3)).r == 255 && target.get_pixel(Point(4,4)).r == 0);
    CHECK(target.get_pixel(Point(4,4)).b == 255 && target.get_pixel(Point(3,4)).a == 0);
    CHECK(allocations == before);

    sdk::SpriteClip clip{true, {{0,60}, {1,90}}}; VfxAnimation animation(clip);
    VfxLayer layer; layer.clip = "blink";
    auto c = one(); c.capacity = 8; c.burst = 1; c.rate = 10;
    ParticleEmitter emitter; CHECK(emitter.prepare(c)); emitter.start(0); emitter.update(150);
    unsigned cells[2] = {99,99}, index = 0;
    for_each_vfx_particle(layer, emitter, &animation, [&](const Particle &, unsigned cell) { cells[index++] = cell; });
    CHECK(index == 2 && cells[0] == 0 && cells[1] == 0);
    emitter.update(175); index = 0;
    layer.clip_offset_ms = 25;
    for_each_vfx_particle(layer, emitter, &animation, [&](const Particle &, unsigned cell) { cells[index++] = cell; });
    CHECK(cells[0] == 0 && cells[1] == 1);
  }

  void timeline_audio_order_and_wrap() {
    VfxDescriptor effect; effect.duration_ms = 200;
    effect.cues = {{100,"late"}, {0,"first"}, {100,"same-time"}};
    VfxTimeline timeline; timeline.reserve(effect.cues.size()); timeline.prepare(effect);
    const auto before = allocations;
    const char *fired[3]{}; size_t count = 0;
    const auto play = [&](const std::string &cue) { fired[count++] = cue.c_str(); };
    timeline.start(UINT32_MAX - 49); timeline.update(UINT32_MAX - 49, effect, play);
    CHECK(count == 1 && std::string_view(fired[0]) == "first");
    CHECK(timeline.playing_at(149));
    CHECK(!timeline.playing_at(150) && !timeline.playing_at(151));
    CHECK(timeline.playing_at(UINT32_MAX - 50));
    CHECK(timeline.playing() && timeline.elapsed() == 0 && count == 1);
    timeline.update(50, effect, play);
    CHECK(count == 3 && std::string_view(fired[1]) == "late" && std::string_view(fired[2]) == "same-time");
    timeline.update(40, effect, play); CHECK(timeline.elapsed() == 100);
    CHECK(timeline.playing_at(149) && !timeline.playing_at(150));
    CHECK(timeline.playing_at(40) && timeline.elapsed() == 100 && count == 3);
    timeline.update(150, effect, play); CHECK(!timeline.playing());
    CHECK(!timeline.playing_at(149));
    count = 0; timeline.start(1000); timeline.update(1000, effect, play); timeline.stop();
    timeline.update(1200, effect, play); CHECK(count == 1);
    timeline.prepare(effect); CHECK(allocations == before);
  }

  struct Project {
    std::filesystem::path root;
    Project() {
      const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
      for(unsigned attempt = 0;; ++attempt) {
        root = std::filesystem::temp_directory_path() / ("blit-particle-vfx-" + std::to_string(stamp) + "-" + std::to_string(attempt));
        if(std::filesystem::create_directory(root)) break;
      }
      std::filesystem::create_directory(root / "assets");
    }
    ~Project() { std::error_code e; std::filesystem::remove_all(root, e); }
    void bytes(const char *path, const void *data, size_t size) {
      std::ofstream out(root / path, std::ios::binary);
      CHECK(bool(out.write(static_cast<const char *>(data), std::streamsize(size))));
    }
    void json(const char *path, const Json &json) { const auto text = json.dump(); bytes(path, text.data(), text.size()); }
  };

  void prepared_vfx_real_pixels_lifetime_and_asset_switch() {
    // Original two-pixel white/blue fixture, generated specifically for this test.
    constexpr uint8_t png[] = {137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,2,0,0,0,1,8,6,0,0,0,244,34,127,138,0,0,0,17,73,68,65,84,120,156,99,248,255,255,255,127,6,134,255,255,1,28,236,5,251,177,147,161,66,0,0,0,0,73,69,78,68,174,66,96,130};
    Project project;
    project.bytes("assets/dot.png", png, sizeof(png));
    project.json("assets/dot.sprite.json", Json::parse(R"({"image":"assets/dot.png","frame_width":1,"frame_height":1,"clips":{"blink":{"loop":false,"frames":[{"cell":0,"duration_ms":50},{"cell":1,"duration_ms":50}]}}})"));
    VfxDescriptor descriptor; descriptor.name = "Original burst"; descriptor.duration_ms = 500;
    VfxLayer layer; layer.sprite = "assets/dot"; layer.clip = "blink"; layer.particles = one();
    layer.particles->speed = {0,0}; layer.particles->size = {2,2}; layer.particles->lifetime_ms = {200,200};
    descriptor.layers.push_back(layer);
    project.json("assets/burst.vfx.json", write_vfx_descriptor(descriptor));
    descriptor.name = "Delayed"; descriptor.layers[0].start_ms = 100;
    descriptor.layers[0].particles->capacity = 8;
    project.json("assets/delayed.vfx.json", write_vfx_descriptor(descriptor));
    descriptor.name = "Composite"; descriptor.layers[0].start_ms = 0;
    VfxLayer overlay; overlay.sprite = "assets/dot"; overlay.cell = 1; overlay.x = overlay.y = -1;
    descriptor.layers.push_back(overlay);
    project.json("assets/composite.vfx.json", write_vfx_descriptor(descriptor));
    auto assets = std::make_shared<sdk::ProjectAssets>(project.root);
    std::string error;
    auto burst = sdk::Vfx::prepare("assets/burst.vfx.json", assets, error);
    auto delayed = sdk::Vfx::prepare("assets/delayed.vfx.json", assets, error);
    auto composite = sdk::Vfx::prepare("assets/composite.vfx.json", assets, error);
    CHECK(composite);
    CHECK(burst && delayed && error.empty()); CHECK(sdk::Vfx::asset_byte_cost(burst) > 0);
    sdk::Vfx a, b;
    const std::vector<std::shared_ptr<const sdk::VfxAsset>> catalogue{burst, delayed, composite};
    CHECK(a.reserve(catalogue) && b.reserve(catalogue));
    CHECK(a.load(burst) && b.load(burst)); CHECK(a.playback_byte_cost() > sizeof(a));
    sdk::Vfx narrow;
    CHECK(narrow.reserve({burst}) && narrow.load(burst)); CHECK(narrow.start(1000));
    std::array<uint8_t, 16 * 16 * 4> pixels{}; Surface target(pixels.data(), PixelFormat::RGBA, {16,16});
    std::weak_ptr<sdk::ProjectAssets> retained = assets;
    const auto reads = assets->stats().read_count;
    const auto before = allocations;
    CHECK(sdk::Vfx::reserve_byte_cost(catalogue) <= a.playback_byte_cost());
    CHECK(sdk::Vfx::reserve_byte_cost(catalogue) > 0);
    CHECK(a.can_load(burst) && a.can_load(delayed) && a.can_load(composite));
    CHECK(!narrow.can_load(delayed));
    CHECK(a.start(UINT32_MAX - 49, {4,4}, 42)); CHECK(b.start(10000, {9,9}, 99));
    CHECK(a.playing_at(449) && !a.playing_at(450) && !a.playing_at(451));
    CHECK(a.playing_at(UINT32_MAX - 50) && a.playing());
    CHECK(b.playing_at(10499) && !b.playing_at(10500));
    a.draw(target); CHECK(target.get_pixel(Point(3,3)).r == 255);
    a.update(10); pixels.fill(0); a.draw(target);
    CHECK(target.get_pixel(Point(3,3)).r == 0 && target.get_pixel(Point(3,3)).b == 255);
    b.update(10010); pixels.fill(0); b.draw(target); CHECK(target.get_pixel(Point(8,8)).r == 255);
    CHECK(b.playing_at(10499) && !b.playing_at(10500));
    CHECK(b.playing_at(10009) && b.playing());
    a.set_origin({12,12}); pixels.fill(0); a.draw(target);
    CHECK(target.get_pixel(Point(3,3)).b == 255 && target.get_pixel(Point(11,11)).a == 0);
    a.update(150); pixels.fill(0); a.draw(target); CHECK(target.get_pixel(Point(3,3)).a == 0);
    CHECK(a.load(delayed)); CHECK(a.start(1000, {4,4}, 42)); a.stop_emitting(); a.update(1100);
    pixels.fill(0); a.draw(target); CHECK(target.get_pixel(Point(3,3)).a == 0);
    CHECK(a.load(burst)); CHECK(a.start(2000, {4,4}, 42)); a.stop_emitting();
    pixels.fill(0); a.draw(target); CHECK(target.get_pixel(Point(3,3)).r == 255);
    a.update(2200); pixels.fill(0); a.draw(target); CHECK(target.get_pixel(Point(3,3)).a == 0);
    CHECK(a.load(delayed)); CHECK(a.start(3000, {4,4}, 42)); a.update(3100);
    pixels.fill(0); a.draw(target); CHECK(target.get_pixel(Point(3,3)).r == 255);
    a.stop(); CHECK(!a.playing()); CHECK(a.start(4000, {4,4}, 42)); a.update(4500); CHECK(!a.playing());
    CHECK(a.load(composite)); CHECK(a.start(4600, {4,4})); pixels.fill(0); a.draw(target);
    CHECK(target.get_pixel(Point(3,3)).b == 255 && target.get_pixel(Point(3,3)).r == 0);
    CHECK(target.get_pixel(Point(4,4)).r == 255);
    CHECK(a.load(delayed));
    CHECK(allocations == before && assets->stats().read_count == reads);
    CHECK(!narrow.load(delayed) && narrow.playing() && narrow.name() == "Original burst");
    CHECK(!a.load(std::shared_ptr<const sdk::VfxAsset>{}));
    CHECK(a.name() == "Delayed");
    CHECK(a.start(5000, {4,4}));
    CHECK(!sdk::Vfx::prepare("../bad.vfx.json", assets, error)); CHECK(!error.empty());
    CHECK(a.playing());
    CHECK(!a.reserve({nullptr}) && a.playing());
    assets.reset(); burst.reset(); delayed.reset(); CHECK(!retained.expired());
    pixels.fill(0); a.update(5100); a.draw(target); CHECK(target.get_pixel(Point(3,3)).r == 255);
  }

  void untransformed_sprite_fast_path_draws_the_transformed_pixels() {
    // Opaque, translucent and clear texels over a coloured background, so blending shows.
    std::array<uint8_t, 3 * 2 * 4> input{255,0,0,255, 0,255,0,128, 0,0,255,0,
                                        255,255,0,64, 10,20,30,255, 200,100,50,200};
    Surface source(input.data(), PixelFormat::RGBA, {3, 2});
    std::array<uint8_t, 8 * 8 * 4> fast_pixels{}, general_pixels{};
    Surface fast(fast_pixels.data(), PixelFormat::RGBA, {8, 8}), general(general_pixels.data(), PixelFormat::RGBA, {8, 8});
    const Vec2 positions[]{Vec2(4, 4), Vec2(3.5f, 3.5f), Vec2(3.2f, 4.7f), Vec2(.4f, -.6f), Vec2(7.9f, 2), Vec2(-5, 3)};
    for(const auto clip : {Rect(0, 0, 8, 8), Rect(2, 3, 3, 2)}) {
      for(const auto position : positions) {
        for(size_t i = 0; i < fast_pixels.size(); ++i) fast_pixels[i] = general_pixels[i] = uint8_t(i * 7);
        fast.clip = general.clip = clip;
        Particle p; p.pos = position;
        draw_particle_sprite(fast, source, {0, 0, 3, 2}, p, Vec2(.25f, 0));
        draw_particle_sprite_transformed(general, source, {0, 0, 3, 2}, p, Vec2(.25f, 0));
        CHECK(fast_pixels == general_pixels);
      }
    }
  }

  ParticleConfig dropped(float ground_y) {
    auto c = one();
    c.lifetime_ms = {5000, 5000}; c.speed = {0, 0}; c.gravity = Vec2(0, 100);
    c.ground.enabled = true; c.ground.y = ground_y;
    return c;
  }

  // Falls 50 px in 1 s to 100 px/s; restitution 0.5 rebounds at 50 px/s to a 12.5 px peak 0.5 s later,
  // then 25 px/s to a 3.125 px peak at 2.25 s. The ground is relative to the birth origin.
  void ground_bounce_height_time_and_update_independence() {
    auto c = dropped(50); c.ground.restitution = {.5f, .5f};
    ParticleEmitter coarse, fine;
    CHECK(coarse.prepare(c) && fine.prepare(c));
    const auto before = allocations;
    coarse.start(0, Vec2(3, 4)); fine.start(0, Vec2(3, 4));
    coarse.update(1500);
    CHECK(near(coarse.particles()[0].pos.y, 41.5f, .01f) && near(coarse.particles()[0].vel.y, 0, .01f));
    CHECK(coarse.particles()[0].pos.x == 3);
    coarse.update(2250);
    CHECK(near(coarse.particles()[0].pos.y, 54 - 3.125f, .01f));
    for(uint32_t time = 10; time <= 2250; time += 10) fine.update(time);
    CHECK(fine.particles()[0].pos.y == coarse.particles()[0].pos.y && fine.particles()[0].vel.y == coarse.particles()[0].vel.y);
    CHECK(allocations == before);
  }

  // Restitution 0 rests on a block, slides off its edge at x = 10 (t = 1 s) and lands on the lower ground.
  void ground_rest_slide_and_block_edge() {
    auto c = dropped(50); c.speed = {10, 10}; c.direction = {0, 0};
    c.ground.block_count = 1; c.ground.blocks[0] = {-100, 10, 20};
    ParticleEmitter emitter; CHECK(emitter.prepare(c)); emitter.start(0);
    emitter.update(900);
    CHECK(emitter.particles()[0].pos.y == 20 && near(emitter.particles()[0].pos.x, 9, .001f));
    CHECK(emitter.particles()[0].vel.y == 0);
    emitter.update(1200);
    CHECK(near(emitter.particles()[0].pos.x, 12, .001f) && near(emitter.particles()[0].pos.y, 22, .01f));
    emitter.update(3000);
    CHECK(emitter.particles()[0].pos.y == 50 && near(emitter.particles()[0].pos.x, 30, .01f));
    // Slide 0 stops a landing particle where it lands.
    c.ground.slide = 0; CHECK(emitter.prepare(c)); emitter.start(0);
    emitter.update(3000);
    CHECK(emitter.particles()[0].pos.y == 20 && near(emitter.particles()[0].pos.x, 6.3246f, .01f));
  }

  // A block's sides are walls. Resting on the ground at y = 50 and sliding right at 10 px/s, a particle
  // reaches the higher block at x = 20 (t = 2 s) and stops there instead of stepping up to its top.
  // Thrown right at 30 px/s, another reaches x = 20 at t = 2/3 s, 22 px down and below the block's
  // top at 10: it hits the side, stops moving sideways and falls to the ground beside the block.
  void ground_block_sides_are_walls() {
    auto c = dropped(50); c.speed = {10, 10}; c.direction = {0, 0};
    c.ground.block_count = 1; c.ground.blocks[0] = {20, 100, 30};
    ParticleEmitter emitter; CHECK(emitter.prepare(c)); emitter.start(0);
    emitter.update(1500);
    CHECK(emitter.particles()[0].pos.y == 50 && near(emitter.particles()[0].pos.x, 15, .001f));
    emitter.update(3000);
    CHECK(emitter.particles()[0].pos.y == 50 && near(emitter.particles()[0].pos.x, 20, .01f) && emitter.particles()[0].pos.x < 20);
    CHECK(emitter.particles()[0].vel.x == 0);
    c.speed = {30, 30}; c.ground.blocks[0] = {20, 100, 10};
    CHECK(emitter.prepare(c)); emitter.start(0);
    emitter.update(2000);
    CHECK(emitter.particles()[0].pos.y == 50 && near(emitter.particles()[0].pos.x, 20, .01f) && emitter.particles()[0].pos.x < 20);
  }

  // Random restitution and splash come from each particle's own stream: the same seed repeats them
  // however updates are split (for trajectories crossing the surface once per segment), and a different
  // seed changes them. A side entry into a raised block can be missed by a long update, so with blocks
  // only the same update sequence is promised to repeat.
  void ground_jitter_is_seeded_and_update_independent() {
    auto c = dropped(30); c.capacity = 64; c.burst = 0; c.rate = 40;
    c.shape = ParticleShape::Rectangle; c.half_extents = Vec2(20, 0); c.speed = {80, 120}; c.direction = {1.5f, 1.6f};
    c.ground.restitution = {0, .4f}; c.ground.slide = 0; c.ground.splash = {-15, 15};
    const auto run = [](ParticleEmitter &emitter, const ParticleConfig &config, uint32_t seed, uint32_t step) {
      CHECK(emitter.prepare(config));
      emitter.start(0, Vec2(), seed);
      for(uint32_t time = step; time < 2500; time += step) emitter.update(time);
      emitter.update(2500);
    };
    const auto same = [](const ParticleEmitter &a, const ParticleEmitter &b) {
      if(a.active_count() != b.active_count()) return false;
      for(size_t i = 0; i < a.active_count(); ++i)
        if(a.particles()[i].pos.x != b.particles()[i].pos.x || a.particles()[i].pos.y != b.particles()[i].pos.y) return false;
      return true;
    };
    ParticleEmitter coarse, fine, other;
    run(coarse, c, 9, 1000); run(fine, c, 9, 7); run(other, c, 10, 1000);
    CHECK(coarse.active_count() == 64 && same(coarse, fine) && !same(coarse, other));
    for(size_t i = 0; i < coarse.active_count(); ++i) CHECK(coarse.particles()[i].pos.y <= 30);
    c.ground.block_count = 1; c.ground.blocks[0] = {0, 10, 20};
    run(coarse, c, 9, 7); run(fine, c, 9, 7);
    CHECK(same(coarse, fine));
  }

  // a = 10 sin(2 pi t): v = 10 / (2 pi) (1 - cos 2 pi t), x = 10 / (2 pi) (t - sin(2 pi t) / (2 pi)).
  void wind_displacement_phase_and_drag() {
    auto c = one(); c.speed = {0, 0}; c.lifetime_ms = {3000, 3000};
    c.wind.amplitude = Vec2(10, 0); c.wind.period_ms = 1000;
    ParticleEmitter emitter; CHECK(emitter.prepare(c)); emitter.start(500, Vec2(1, 2));
    const float tau = 6.28318530718f;
    emitter.update(1000);
    CHECK(near(emitter.particles()[0].vel.x, 10 / tau * 2, .001f) && near(emitter.particles()[0].pos.x, 1 + 10 / tau * .5f, .001f));
    emitter.update(1500);
    CHECK(near(emitter.particles()[0].vel.x, 0, .001f) && near(emitter.particles()[0].pos.x, 1 + 10 / tau, .001f));
    CHECK(emitter.particles()[0].pos.y == 2);
    // A quarter-period phase makes it a cosine.
    c.wind.phase_ms = 250; CHECK(emitter.prepare(c)); emitter.start(0); emitter.update(250);
    CHECK(near(emitter.particles()[0].vel.x, 10 / tau, .001f));
    // With drag, against a fine numerical integration of v' = -k v + a(t).
    c.wind.phase_ms = 100; c.drag = .8f; c.speed = {5, 5}; c.direction = {0, 0}; c.gravity = Vec2(0, 3);
    CHECK(emitter.prepare(c)); emitter.start(0); emitter.update(1700);
    double x = 0, v = 5;
    for(int step = 0; step < 1700000; ++step) {
      const double t = (step + .5) * 1e-6, a = 10 * std::sin(6.283185307179586 * (t + .1));
      const double dv = (a - .8 * (v + .5e-6 * (a - .8 * v))) * 1e-6;
      x += (v + dv / 2) * 1e-6; v += dv;
    }
    CHECK(near(emitter.particles()[0].pos.x, float(x), .001f) && near(emitter.particles()[0].vel.x, float(v), .001f));
    auto bad = c; bad.wind.period_ms = 60001; CHECK(!valid_particle_config(bad));
    bad = c; bad.wind.phase_ms = 1001; CHECK(!valid_particle_config(bad));
  }

  // The box is added per axis to the speed/direction velocity, filling it uniformly.
  void velocity_box_bounds() {
    auto c = one(); c.capacity = c.burst = 256; c.speed = {0, 0};
    c.velocity_x = {-20, 20}; c.velocity_y = {-70, 10};
    ParticleEmitter emitter; CHECK(emitter.prepare(c)); emitter.start(0);
    float low_x = 0, high_x = 0, low_y = 0, high_y = 0;
    for(size_t i = 0; i < emitter.active_count(); ++i) {
      const auto v = emitter.particles()[i].vel;
      CHECK(v.x >= -20 && v.x <= 20 && v.y >= -70 && v.y <= 10);
      low_x = std::min(low_x, v.x); high_x = std::max(high_x, v.x); low_y = std::min(low_y, v.y); high_y = std::max(high_y, v.y);
    }
    CHECK(low_x < -18 && high_x > 18 && low_y < -67 && high_y > 7);
    c.speed = {10, 10}; c.direction = {0, 0}; c.velocity_x = {5, 5}; c.velocity_y = {0, 0};
    CHECK(emitter.prepare(c)); emitter.start(0);
    CHECK(emitter.particles()[0].vel.x == 15);
    auto bad = c; bad.velocity_y = {1, 0}; CHECK(!valid_particle_config(bad));
  }

  void color_ramp_sampling_and_validation() {
    auto c = one(); c.speed = {0, 0};
    c.color = {255, 255, 255, 255}; c.end_color = {0, 0, 0, 0};
    c.color_stop_count = 2; c.color_stops[0] = {.25f, {255, 0, 0, 255}}; c.color_stops[1] = {.5f, {0, 0, 255, 255}};
    ParticleEmitter emitter; CHECK(emitter.prepare(c)); emitter.start(0);
    const auto at = [&](uint32_t time) { emitter.update(time); return emitter.particles()[0].color; };
    auto color = at(125); CHECK(color.r == 255 && color.g == 128 && color.b == 128 && color.a == 255);
    color = at(250); CHECK(color.r == 255 && color.g == 0 && color.b == 0);
    color = at(375); CHECK(color.r == 128 && color.g == 0 && color.b == 128);
    color = at(750); CHECK(color.r == 0 && color.b == 128 && color.a == 128);
    auto bad = c; bad.color_stops[1].at = .25f; CHECK(!valid_particle_config(bad));
    bad = c; bad.color_stops[0].at = 0; CHECK(!valid_particle_config(bad));
    bad = c; bad.color_stops[1].at = 1; CHECK(!valid_particle_config(bad));
    bad = c; bad.color_stop_count = 5; CHECK(!valid_particle_config(bad));
    bad = c; bad.ground.restitution = {0, 1.5f}; CHECK(!valid_particle_config(bad));
    bad = c; bad.ground.block_count = 1; bad.ground.blocks[0] = {5, 4, 0}; CHECK(!valid_particle_config(bad));
  }

  void new_fields_round_trip_and_reject_misspellings() {
    auto c = dropped(240); c.ground.restitution = {0, .1f}; c.ground.slide = 0; c.ground.splash = {-15, 15};
    c.ground.block_count = 1; c.ground.blocks[0] = {20, 46, 210};
    c.wind.amplitude = Vec2(3, 0); c.wind.period_ms = 6283; c.wind.phase_ms = 10;
    c.color_stop_count = 1; c.color_stops[0] = {.5f, {1, 2, 3, 4}};
    c.velocity_x = {-20, 20}; c.velocity_y = {-70, 10};
    const auto json = write_particle_config(c);
    const auto read = read_particle_config(json);
    CHECK(read.ground.enabled && read.ground.block_count == 1 && read.ground.blocks[0].right == 46);
    CHECK(read.wind.period_ms == 6283 && read.color_stop_count == 1 && read.color_stops[0].color.b == 3);
    CHECK(read.velocity_x.min == -20 && read.velocity_y.max == 10);
    CHECK(write_particle_config(read) == json);
    // Unused operations are not written, so older recipes keep their exact text.
    const auto plain = write_particle_config(one());
    CHECK(!plain.contains("ground") && !plain.contains("wind") && !plain.contains("color_stops"));
    CHECK(!read_particle_config(plain).ground.enabled);
    rejects([&] { read_particle_config(Json{{"ground", {{"bounce", 1}}}}); });
    rejects([&] { read_particle_config(Json{{"wind", {{"period_ms", 1.5}}}}); });
    rejects([&] { read_particle_config(Json{{"color_stops", {{{"at", .5}}}}}); });
    Json five_blocks = Json::array();
    for(int i = 0; i < 5; ++i) five_blocks.push_back(Json{{"x", {1, 2}}, {"top", 1}});
    rejects([&] { read_particle_config(Json{{"ground", Json{{"blocks", five_blocks}}}}); });

    VfxDescriptor effect; effect.name = "Rain"; effect.layers.resize(1);
    effect.layers[0].sprite = "assets/dot"; effect.layers[0].particles = c; effect.layers[0].streak = {25, 3, 140};
    const auto written = write_vfx_descriptor(effect);
    CHECK(read_vfx_descriptor(written).layers[0].streak.tail_alpha == 140);
    CHECK(write_vfx_descriptor(read_vfx_descriptor(written)) == written);
    auto invalid = written; invalid["layers"][0].erase("particles"); invalid["layers"][0].erase("seed");
    rejects([&] { read_vfx_descriptor(invalid); });
    invalid = written; invalid["layers"][0]["streak"]["max_length"] = 65;
    rejects([&] { read_vfx_descriptor(invalid); });
  }

  // 100 px/s for 30 ms is 3 px, capped at 2: copies 2 and 1 px behind, fading towards tail_alpha 51 / 255.
  void streak_copies_trail_velocity_and_fade() {
    auto c = one(); c.speed = {100, 100}; c.direction = {1.57079632679f, 1.57079632679f};
    ParticleEmitter emitter; CHECK(emitter.prepare(c)); emitter.start(0, Vec2(5, 5));
    VfxLayer layer; layer.streak = {30, 2, 51};
    Vec2 positions[4]; uint8_t alphas[4]; size_t count = 0;
    const auto record = [&](const Particle &p, unsigned) { positions[count] = p.pos; alphas[count++] = p.color.a; };
    for_each_vfx_particle(layer, emitter, nullptr, record);
    CHECK(count == 3);
    CHECK(near(positions[0].y, 3) && near(positions[1].y, 4) && near(positions[2].y, 5) && near(positions[0].x, 5));
    CHECK(alphas[0] == 51 && alphas[1] == 153 && alphas[2] == 255);
    c.speed = {10, 10}; CHECK(emitter.prepare(c)); emitter.start(0); count = 0;
    for_each_vfx_particle(layer, emitter, nullptr, record);
    CHECK(count == 1);
  }

  // Disc layers are the primitive particle draw: Surface::circle/pixel pixels, inside the clip, one blend per pixel.
  void disc_layers_draw_surface_primitives_within_the_clip() {
    constexpr int size = 24;
    std::array<uint8_t, size * size * 4> disc_pixels{}, circle_pixels{};
    Surface discs(disc_pixels.data(), PixelFormat::RGBA, {size, size}), circles(circle_pixels.data(), PixelFormat::RGBA, {size, size});
    const auto background = [&] { for(size_t i = 0; i < disc_pixels.size(); ++i) disc_pixels[i] = circle_pixels[i] = uint8_t(i * 13); };
    VfxLayer layer; layer.disc_count = 1; layer.discs[0] = {1, 255};
    Particle p; p.color = {200, 150, 50, 100};
    discs.pen = Pen(1, 2, 3); const auto before = allocations;
    for(int radius = 1; radius <= 8; ++radius) {
      background();
      p.size = float(radius) + .7f; p.pos = Vec2(11.3f, 12.8f);
      draw_particle_discs(discs, layer, p);
      circles.pen = Pen(200, 150, 50, 100); circles.circle(Point(11, 12), radius);
      CHECK(disc_pixels == circle_pixels);
    }
    CHECK(discs.pen.r == 1 && discs.pen.g == 2 && discs.pen.b == 3);
    // Translucent discs blend each covered pixel exactly once: over black every covered pixel is equal.
    for(int radius = 1; radius <= 9; ++radius) {
      disc_pixels.fill(0); p.size = float(radius); p.pos = Vec2(12, 12);
      draw_particle_discs(discs, layer, p);
      const Pen once = discs.get_pixel(Point(12, 12));
      for(int y = 0; y < size; ++y) for(int x = 0; x < size; ++x) {
        const Pen pixel = discs.get_pixel(Point(x, y));
        CHECK(pixel.a == 0 || (pixel.r == once.r && pixel.g == once.g && pixel.b == once.b && pixel.a == once.a));
      }
    }
    // Radius 0 is the one pixel containing the particle, also left of and above the origin.
    disc_pixels.fill(0); layer.discs[0].scale = 0; p.size = 5; p.color = {10, 20, 30, 255};
    p.pos = Vec2(2.9f, 3.2f); draw_particle_discs(discs, layer, p);
    p.pos = Vec2(5.5f, 7.5f); draw_particle_discs(discs, layer, p, Vec2(.5f, 3));
    p.pos = Vec2(-.5f, 3); draw_particle_discs(discs, layer, p);
    int lit = 0;
    for(int y = 0; y < size; ++y) for(int x = 0; x < size; ++x) lit += discs.get_pixel(Point(x, y)).a != 0;
    CHECK(lit == 2 && discs.get_pixel(Point(2, 3)).b == 30 && discs.get_pixel(Point(4, 4)).g == 20);
    // Discs draw in order with their own alpha: a faint bloom under an opaque core pixel.
    disc_pixels.fill(0); layer.disc_count = 2; layer.discs[0] = {1, 16}; layer.discs[1] = {0, 255};
    p.size = 2; p.pos = Vec2(12, 12); p.color = {255, 255, 255, 255};
    draw_particle_discs(discs, layer, p);
    CHECK(discs.get_pixel(Point(12, 12)).r == 255 && discs.get_pixel(Point(12, 12)).a == 255);
    CHECK(discs.get_pixel(Point(13, 12)).a == 16 && discs.get_pixel(Point(15, 12)).a == 0);
    // A clip limits the circle; inside it the pixels match the unclipped draw.
    layer.disc_count = 1; layer.discs[0] = {1, 255}; p.size = 6; p.color = {90, 80, 70, 200};
    background(); draw_particle_discs(circles, layer, p);
    const auto expected_pixels = circle_pixels;
    background(); discs.clip = {10, 10, 4, 4}; draw_particle_discs(discs, layer, p); discs.clip = {0, 0, size, size};
    for(size_t i = 0; i < disc_pixels.size(); ++i) {
      const int x = int(i / 4 % size), y = int(i / 4 / size);
      const bool inside = x >= 10 && x < 14 && y >= 10 && y < 14;
      CHECK(disc_pixels[i] == (inside ? expected_pixels[i] : uint8_t(i * 13)));
    }
    // Editor zoom: a pixel becomes a zoom-sized square at its magnified place.
    disc_pixels.fill(0); layer.discs[0].scale = 0; p.pos = Vec2(3.5f, 2.2f);
    draw_particle_discs(discs, layer, p, Vec2(1, 0), 3);
    lit = 0;
    for(int y = 0; y < size; ++y) for(int x = 0; x < size; ++x) lit += discs.get_pixel(Point(x, y)).a != 0;
    CHECK(lit == 9 && discs.get_pixel(Point(6, 6)).a && discs.get_pixel(Point(8, 8)).a);
    p.pos = Vec2(1e20f, -1e20f); draw_particle_discs(discs, layer, p);
    CHECK(allocations == before);
  }

  // A disc layer needs no sprite asset at all, and its descriptor round-trips.
  void disc_layer_descriptor_and_runtime_without_sprite() {
    VfxDescriptor effect; effect.name = "Rain"; effect.duration_ms = 500; effect.layers.resize(1);
    auto &layer = effect.layers[0];
    layer.particles = one(); layer.particles->speed = {0, 0};
    layer.disc_count = 2; layer.discs[0] = {.5f, 16}; layer.discs[1] = {0, 255};
    const auto written = write_vfx_descriptor(effect);
    CHECK(!written["layers"][0].contains("sprite") && !written["layers"][0].contains("cell"));
    const auto read = read_vfx_descriptor(written);
    CHECK(read.layers[0].disc_count == 2 && read.layers[0].discs[0].scale == .5f && read.layers[0].discs[0].alpha == 16);
    CHECK(write_vfx_descriptor(read) == written);
    const auto with = [&](auto change) { auto json = written; change(json["layers"][0]); return json; };
    rejects([&] { read_vfx_descriptor(with([](Json &l) { l["sprite"] = "assets/dot"; })); });
    rejects([&] { read_vfx_descriptor(with([](Json &l) { l["cell"] = 0; })); });
    rejects([&] { read_vfx_descriptor(with([](Json &l) { l.erase("particles"); l.erase("seed"); })); });
    rejects([&] { read_vfx_descriptor(with([](Json &l) { l["discs"] = Json::array(); })); });
    rejects([&] { read_vfx_descriptor(with([](Json &l) { for(int i = 0; i < 3; ++i) l["discs"].push_back(Json::object()); })); });
    rejects([&] { read_vfx_descriptor(with([](Json &l) { l["discs"][0]["scale"] = -1; })); });
    rejects([&] { read_vfx_descriptor(with([](Json &l) { l["discs"][0]["alpha"] = 256; })); });
    rejects([&] { read_vfx_descriptor(with([](Json &l) { l["discs"][0]["radius"] = 1; })); });
    CHECK(read_vfx_descriptor(with([](Json &l) { l["discs"] = Json::array({Json::object()}); })).layers[0].discs[0].alpha == 255);

    Project project;
    project.json("assets/rain.vfx.json", written);
    std::string error;
    const auto asset = sdk::Vfx::prepare("assets/rain.vfx.json", std::make_shared<sdk::ProjectAssets>(project.root), error);
    CHECK(asset && error.empty());
    sdk::Vfx vfx; CHECK(vfx.load(asset) && vfx.start(1000, {5, 6}));
    std::array<uint8_t, 16 * 16 * 4> pixels{}; Surface target(pixels.data(), PixelFormat::RGBA, {16, 16});
    vfx.update(1010); vfx.draw(target, {1, 1});
    CHECK(target.get_pixel(Point(4, 5)).a == 255 && target.get_pixel(Point(5, 5)).a == 0);
  }

  // Unrotated, unscaled tinted sprites take a direct texel walk with the general path's pixels.
  void unscaled_tinted_sprite_matches_the_general_walk() {
    std::array<uint8_t, 3 * 2 * 4> input{255,0,0,255, 0,255,0,128, 0,0,255,0,
                                        255,255,0,64, 10,20,30,255, 200,100,50,200};
    Surface source(input.data(), PixelFormat::RGBA, {3, 2});
    std::array<uint8_t, 8 * 8 * 4> direct_pixels{}, general_pixels{};
    Surface direct(direct_pixels.data(), PixelFormat::RGBA, {8, 8}), general(general_pixels.data(), PixelFormat::RGBA, {8, 8});
    const Vec2 positions[]{Vec2(4, 4), Vec2(3.5f, 3.5f), Vec2(3.2f, 4.7f), Vec2(.4f, -.6f), Vec2(7.9f, 2), Vec2(-5, 3)};
    for(const auto clip : {Rect(0, 0, 8, 8), Rect(2, 3, 3, 2)}) {
      for(const auto position : positions) {
        for(size_t i = 0; i < direct_pixels.size(); ++i) direct_pixels[i] = general_pixels[i] = uint8_t(i * 7);
        direct.clip = general.clip = clip;
        Particle p; p.pos = position; p.color = {200, 120, 255, 180};
        draw_particle_sprite(direct, source, {0, 0, 3, 2}, p, Vec2(.25f, 0));
        // A negligible rotation forces the general inverse-transform walk.
        p.rotation = 1e-30f;
        draw_particle_sprite(general, source, {0, 0, 3, 2}, p, Vec2(.25f, 0));
        CHECK(direct_pixels == general_pixels);
      }
    }
  }
}

int main() {
  motion_lifetime_and_independent_clocks();
  deterministic_shapes_and_analytic_drag();
  bursts_fill_the_pool_and_stop_drains_or_clears();
  duration_ends_emission_at_its_last_scheduled_birth();
  reserve_rejects_empty_and_oversized_pools_without_changing_storage();
  prepare_within_reserved_capacity_does_not_allocate();
  fractional_schedule_boundaries_and_full_pool_partitions();
  native_and_descriptor_validation();
  sprite_rotation_tint_clip_and_per_particle_animation();
  untransformed_sprite_fast_path_draws_the_transformed_pixels();
  timeline_audio_order_and_wrap();
  prepared_vfx_real_pixels_lifetime_and_asset_switch();
  ground_bounce_height_time_and_update_independence();
  ground_rest_slide_and_block_edge();
  ground_block_sides_are_walls();
  ground_jitter_is_seeded_and_update_independent();
  wind_displacement_phase_and_drag();
  velocity_box_bounds();
  color_ramp_sampling_and_validation();
  new_fields_round_trip_and_reject_misspellings();
  streak_copies_trail_velocity_and_fade();
  disc_layers_draw_surface_primitives_within_the_clip();
  disc_layer_descriptor_and_runtime_without_sprite();
  unscaled_tinted_sprite_matches_the_general_walk();
  std::puts("particle_vfx_test: passed");
}
