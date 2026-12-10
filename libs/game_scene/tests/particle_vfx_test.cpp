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
  std::puts("particle_vfx_test: passed");
}
