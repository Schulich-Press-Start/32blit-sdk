#include "ui_screen.hpp"
#include "../../tests/support/allocation_guard.hpp"
#include "../../tests/support/check.hpp"
#include "world_ui_panel.hpp"
#include "project_assets.hpp"
#include "sprite_render.hpp"
#include <limits>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <new>
#include <string>
#include <vector>
#include <type_traits>
#include <utility>


namespace {
  using Json = nlohmann::json;
  namespace fs = std::filesystem;
  using test_support::allocations;

  Json button(const char *id, int x, int y, int w = 8, int h = 8) {
    return {{"id",id},{"kind","button"},{"x",x},{"y",y},{"w",w},{"h",h}};
  }
  Json layout(std::initializer_list<Json> widgets, int width = 40, int height = 24) {
    return {{"width",width},{"height",height},{"widgets",std::vector<Json>(widgets)}};
  }

  // The removed load(path, project_root) call must not compile: a path string would otherwise
  // convert to a JSON string and load as a broken layout.
  template<class Path, class = void> struct loads_with_root : std::false_type {};
  template<class Path> struct loads_with_root<Path, std::void_t<decltype(
    std::declval<sdk::UiScreen &>().load(std::declval<Path>(), std::declval<const fs::path &>()))>> : std::true_type {};
  static_assert(!loads_with_root<std::string>::value, "a std::string path must not bind to load(json, root)");
  static_assert(!loads_with_root<const char *>::value, "a C string path must not bind to load(json, root)");
  static_assert(!loads_with_root<std::string_view>::value, "a string_view path must not bind to load(json, root)");
  static_assert(loads_with_root<const Json &>::value, "a decoded layout still loads with a project root");

  struct Project {
    fs::path root;
    Project() {
      const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
      for(unsigned attempt = 0;; ++attempt) {
        root = fs::temp_directory_path() / ("blit_ui_test_" + std::to_string(stamp) + "_" + std::to_string(attempt));
        if(fs::create_directory(root)) break;
      }
      fs::create_directory(root / "assets");
    }
    ~Project() { std::error_code error; fs::remove_all(root, error); }
    void json(const char *name, const Json &document) {
      std::ofstream output(root / name, std::ios::binary);
      output << document.dump();
      CHECK(bool(output));
    }
  };

  void pointer_boundaries_and_capture() {
    sdk::UiScreen screen;
    CHECK(screen.canvas_width() == 0 && screen.canvas_height() == 0);
    CHECK(screen.pointer(0, 0, true).activated.empty());
    CHECK(screen.load(layout({button("left",2,2), button("right",16,2)}), {}));
    CHECK(screen.canvas_width() == 40 && screen.canvas_height() == 24);
    CHECK(screen.focused_id() == "left");
    auto result = screen.pointer(16, 2, false);
    CHECK(result.changed && !result.captured && result.activated.empty());
    CHECK(screen.focused_id() == "right");
    CHECK(!screen.pointer(16, 2, false).changed);
    // Right boundary is excluded.
    CHECK(!screen.pointer(24, 2, true).captured);
    // A press outside cannot drag in.
    CHECK(screen.pointer(23, 2, false).activated.empty());
    CHECK(screen.pointer(16, 2, true).captured);
    CHECK(screen.pointer(16, 2, true).activated.empty());
    result = screen.pointer(23, 9, false);
    CHECK(result.captured && result.activated == "right");
    CHECK(screen.pointer(23, 9, false).activated.empty());
    // Bottom boundary is excluded.
    CHECK(!screen.pointer(23, 10, true).captured);
    screen.pointer(23, 10, false);

    CHECK(screen.pointer(2, 2, true).captured);
    // Capture remains owned while cancelled.
    CHECK(screen.pointer(-1, 2, true).captured);
    CHECK(screen.pointer(2, 2, true).activated.empty());
    result = screen.pointer(2, 2, false);
    // Re-entry does not undo cancellation.
    CHECK(result.captured && result.activated.empty());
    CHECK(screen.pointer(2, 2, true).captured);
    result = screen.pointer(16, 2, false);
    // Cannot release on another button.
    CHECK(result.captured && result.activated.empty());
    CHECK(screen.focused_id() == "right");
    CHECK(!screen.pointer(40, 0, true).captured);
    screen.pointer(40, 0, false);
  }

  void paint_order_disabled_and_canvas_clipping() {
    auto back = button("back",0,0,12,12);
    auto front = button("front",0,0,12,12);
    back["layer"] = 10;
    // Existing renderer convention: lower layers paint last.
    front["layer"] = -2;
    sdk::UiScreen screen;
    CHECK(screen.load(layout({front,back}), {}));
    screen.pointer(1,1,true);
    CHECK(screen.pointer(1,1,false).activated == "front");
    front["enabled"] = false;
    CHECK(screen.load(layout({back,front}), {}));
    CHECK(screen.focused_id() == "back");
    CHECK(!screen.pointer(1,1,true).captured);
    CHECK(screen.pointer(1,1,false).activated.empty());
    front["enabled"] = true;
    front.erase("layer");
    back.erase("layer");
    CHECK(screen.load(layout({back,front}), {}));
    screen.pointer(1,1,true);
    // Equal-layer authored order.
    CHECK(screen.pointer(1,1,false).activated == "front");
    CHECK(screen.load(layout({button("partial",-4,-4,8,8),button("off",40,0)}), {}));
    CHECK(screen.focused_id() == "partial");
    CHECK(!screen.pointer(-1,0,true).captured);
    screen.pointer(-1,0,false);
    CHECK(screen.pointer(0,0,true).captured);
    CHECK(screen.pointer(0,0,false).activated == "partial");
    // Off-canvas buttons are not focusable.
    CHECK(screen.navigate(1,0,true).activated == "partial");
  }

  void navigation_focus_and_transactional_reload() {
    auto disabled = button("disabled",8,0);
    disabled["enabled"] = false;
    auto document = layout({button("origin",0,0),disabled,button("right",24,0),button("diagonal",8,16)});
    document["initial_focus"] = "disabled";
    sdk::UiScreen screen;
    CHECK(screen.load(document, {}));
    CHECK(screen.focused_id() == "origin");
    auto result = screen.navigate(1,1,true);
    // Horizontal wins; same lane wins.
    CHECK(result.changed && result.activated == "right");
    // No wrap.
    CHECK(!screen.navigate(1,0,false).changed);
    CHECK(screen.navigate(0,1,false).changed);
    CHECK(screen.focused_id() == "diagonal");
    screen.reset_focus();
    CHECK(screen.focused_id() == "origin");
    screen.pointer(0,0,true);
    result = screen.navigate(1,0,true);
    CHECK(result.captured && result.activated == "right");
    // Navigation cancels an in-flight press.
    CHECK(screen.pointer(0,0,false).activated.empty());

    screen.pointer(0,0,true);
    auto invalid = document;
    invalid["width"] = 0;
    CHECK(!screen.load(invalid, {}) && !screen.last_error().empty());
    // Failed load preserved capture too.
    CHECK(screen.pointer(0,0,false).activated == "origin");
    screen.pointer(0,0,true);
    CHECK(screen.load(document, {}) && screen.last_error().empty());
    // Successful load resets capture.
    CHECK(screen.pointer(0,0,false).activated.empty());
    CHECK(screen.load(layout({disabled}), {}));
    CHECK(screen.focused_id().empty() && screen.navigate(1,1,true).activated.empty());

    document = layout({button("first",0,0),button("tie1",16,4),button("tie2",16,-4)});
    CHECK(screen.load(document, {}));
    // Deterministic authored-order distance ties.
    CHECK(screen.navigate(1,0,true).activated == "tie1");

    Project project;
    document["initial_focus"] = "tie2";
    project.json("assets/menu.ui.json",document);
    CHECK(screen.load(*sdk::ProjectAssets(project.root).json("assets/menu.ui.json"),project.root));
    CHECK(screen.focused_id() == "tie2" && screen.canvas_width() == 40);
    document["font"] = "../outside.font";
    CHECK(!screen.load(document,project.root));
    CHECK(screen.focused_id() == "tie2");
    document["font"] = "assets/missing.font";
    CHECK(!screen.load(document,project.root));
    CHECK(screen.focused_id() == "tie2");
  }

  void centered_draw_preserves_destination_state() {
    sdk::UiScreen screen;
    auto document = layout({button("button",0,0,8,8)},8,8);
    CHECK(screen.load(document, {}));
    std::vector<uint8_t> pixels(16 * 12 * 4, 0);
    blit::Surface surface(pixels.data(),blit::PixelFormat::RGBA,{16,12});
    surface.clip = {5,3,3,3};
    surface.pen = {11,22,33,44};
    screen.draw(surface);
    CHECK(surface.clip.x == 5 && surface.clip.y == 3 && surface.clip.w == 3 && surface.clip.h == 3);
    CHECK(surface.pen.r == 11 && surface.pen.g == 22 && surface.pen.b == 33 && surface.pen.a == 44);
    CHECK(pixels[(3 * 16 + 5) * 4 + 3] == 255);
    CHECK(pixels[(3 * 16 + 4) * 4 + 3] == 0);
    CHECK(pixels[(2 * 16 + 5) * 4 + 3] == 0);
  }

  void shared_rgba_source_over() {
    uint8_t pixels[16]{};
    blit::Surface dest(pixels,blit::PixelFormat::RGBA,{4,1});
    const blit::Pen red{255,0,0,128}, blue{0,0,255,128}, black{0,0,0,255}, transparent{9,8,7,0};
    dest.pbf(&red,&dest,0,1);
    CHECK(pixels[0] == 255 && pixels[1] == 0 && pixels[2] == 0 && pixels[3] == 128);
    dest.pbf(&blue,&dest,0,1);
    CHECK(pixels[0] == 85 && pixels[2] == 170 && pixels[3] == 192);
    dest.pbf(&transparent,&dest,0,1);
    CHECK(pixels[0] == 85 && pixels[2] == 170 && pixels[3] == 192);
    dest.pbf(&black,&dest,0,1);
    CHECK(pixels[0] == 0 && pixels[1] == 0 && pixels[2] == 0 && pixels[3] == 255);
    dest.pbf(&red,&dest,0,1);
    // Opaque destination fast path.
    CHECK(pixels[0] == 128 && pixels[3] == 255);
    dest.alpha = 0;
    dest.pbf(&black,&dest,0,1);
    CHECK(pixels[0] == 128 && pixels[3] == 255);
    // Empty spans are harmless.
    dest.pbf(&black,&dest,0,0);

    uint8_t mask_pixels[]{0,255,128,1};
    blit::Surface mask(mask_pixels,blit::PixelFormat::M,{4,1});
    dest.mask = &mask;
    dest.alpha = 128;
    for(auto &channel : pixels) channel = 0;
    dest.pbf(&red,&dest,0,4);
    CHECK(pixels[3] == 0 && pixels[7] == 64 && pixels[11] == 32 && pixels[15] == 0);
    // Global/mask alpha must not darken straight RGB.
    CHECK(pixels[4] == 255 && pixels[8] == 255);
    dest.alpha = 255;
    dest.pbf(&black,&dest,3,1);
    // Small nonzero coverage is not discarded.
    CHECK(pixels[15] == 1);

    uint8_t source_pixels[]{255,0,0,128, 0,0,255,128, 19,20,21,0, 0,0,0,255};
    blit::Surface source(source_pixels,blit::PixelFormat::RGBA,{4,1});
    dest.mask = nullptr;
    for(auto &channel : pixels) channel = 0;
    dest.bbf(&source,0,&dest,0,1,1);
    dest.bbf(&source,1,&dest,0,1,1);
    CHECK(pixels[0] == 85 && pixels[2] == 170 && pixels[3] == 192);
    dest.bbf(&source,2,&dest,0,1,1);
    CHECK(pixels[0] == 85 && pixels[2] == 170 && pixels[3] == 192);
    dest.bbf(&source,3,&dest,0,1,1);
    CHECK(pixels[0] == 0 && pixels[2] == 0 && pixels[3] == 255);
    dest.alpha = 0;
    dest.bbf(&source,0,&dest,0,1,1);
    CHECK(pixels[0] == 0 && pixels[3] == 255);
    dest.alpha = 128;
    dest.mask = &mask;
    for(auto &channel : pixels) channel = 0;
    dest.bbf(&source,0,&dest,0,3,0);
    CHECK(pixels[3] == 0 && pixels[7] == 64 && pixels[11] == 32);

    uint8_t rgb_pixels[]{255,0,0, 0,0,0};
    blit::Surface rgb(rgb_pixels,blit::PixelFormat::RGB,{2,1});
    dest.alpha = 255;
    dest.mask = nullptr;
    for(auto &channel : pixels) channel = 0;
    dest.bbf(&rgb,1,&dest,0,2,-1);
    CHECK(pixels[0] == 0 && pixels[3] == 255 && pixels[4] == 255 && pixels[7] == 255);
    uint8_t indices[]{1,0};
    blit::Pen palette[]{red,black};
    blit::Surface indexed(indices,blit::PixelFormat::P,{2,1});
    indexed.palette = palette;
    for(auto &channel : pixels) channel = 0;
    dest.bbf(&indexed,0,&dest,0,2,1);
    CHECK(pixels[0] == 0 && pixels[3] == 255 && pixels[4] == 255 && pixels[7] == 128);
  }

  // Panels composite straight alpha, pad to a power of two and keep their texture when a load fails.
  void world_panel_composites_alpha_and_failed_loads_keep_the_texture() {
    Project project;
    auto opaque = button("black",1,1,5,5);
    opaque["kind"] = "panel";
    opaque["style"] = {{"fill",{0,0,0,255}},{"border",{0,0,0,255}}};
    auto red = button("red",7,1,5,5);
    red["kind"] = "panel";
    red["style"] = {{"fill",{255,0,0,128}},{"border",{0,0,0,0}}};
    auto blue = button("blue",8,2,3,3);
    blue["kind"] = "panel";
    blue["style"] = {{"fill",{0,0,255,128}},{"border",{0,0,0,0}}};
    project.json("assets/alpha.ui.json",layout({opaque,red,blue},13,9));
    sdk::ProjectAssets assets(project.root);
    sdk::WorldUiPanel panel;
    CHECK(panel.width() == 0 && panel.texture().pixels.empty());
    CHECK(panel.load(assets,"assets/alpha.ui.json") && panel.last_error().empty());
    CHECK(panel.width() == 13 && panel.height() == 9);
    const auto &texture = panel.texture();
    CHECK(texture.width == 16 && texture.height == 16 && texture.source_width == 13 && texture.source_height == 9);
    CHECK(texture.alpha[0] == 0);
    // Real opaque black.
    CHECK(texture.pixels[3 * 16 + 3] == 0 && texture.alpha[3 * 16 + 3] == 255);
    CHECK(texture.pixels[2 * 16 + 8] == 0x001f && texture.alpha[2 * 16 + 8] == 128);
    // Source-over, not squared alpha.
    CHECK(texture.pixels[3 * 16 + 9] == 0xa80a && texture.alpha[3 * 16 + 9] == 192);
    // Padding is transparent.
    CHECK(texture.alpha[13] == 0 && texture.alpha[9 * 16] == 0);
    const auto *alpha_pixels = texture.alpha.data();
    CHECK(!panel.load(assets,"../outside.ui.json") && !panel.last_error().empty());
    CHECK(panel.width() == 13 && panel.texture().alpha.data() == alpha_pixels);
    project.json("assets/invalid.ui.json",{{"width",0},{"height",10},{"widgets",Json::array()}});
    CHECK(!panel.load(assets,"assets/invalid.ui.json"));
    CHECK(panel.texture().alpha.data() == alpha_pixels);
    project.json("assets/oversized.ui.json",layout({},2049,1));
    CHECK(!panel.load(assets,"assets/oversized.ui.json"));
    CHECK(panel.width() == 13);
  }

  // Pointer and focus changes re-rasterize into the panel's existing storage.
  void world_panel_redraws_into_cached_storage() {
    Project project;
    auto a = button("a",1,1), b = button("b",16,1);
    a["text"] = "wrapped text";
    a["wrap"] = true;
    b["text"] = "B";
    project.json("assets/buttons.ui.json",layout({a,b}));
    sdk::ProjectAssets assets(project.root);
    sdk::WorldUiPanel panel;
    CHECK(panel.load(assets,"assets/buttons.ui.json"));
    const auto *colors = panel.texture().pixels.data();
    const auto *alpha = panel.texture().alpha.data();
    const auto color_capacity = panel.texture().pixels.capacity();
    const auto alpha_capacity = panel.texture().alpha.capacity();
    const auto reads = assets.stats().read_count;
    const auto before = allocations;
    panel.pointer(1,1,false);
    for(int i = 0; i < 32; ++i) {
      // An actual pointer move may transfer controller focus.
      panel.pointer(1,1,false);
      auto result = panel.pointer(16,1,false);
      CHECK(result.changed && !result.captured);
      CHECK(!panel.pointer(16,1,false).changed);
      CHECK(panel.pointer(16,1,true).captured);
      CHECK(panel.pointer(16,1,false).activated == "b");
      CHECK(panel.navigate(-1,0,false).changed);
      CHECK(panel.navigate(0,0,true).activated == "a");
    }
    // Includes all focus-change rasterization and packing.
    CHECK(allocations == before);
    CHECK(panel.texture().pixels.data() == colors && panel.texture().alpha.data() == alpha);
    CHECK(panel.texture().pixels.capacity() == color_capacity && panel.texture().alpha.capacity() == alpha_capacity);
    // No per-pointer file reads or decodes.
    CHECK(assets.stats().read_count == reads);
  }

  void stationary_pointer_preserves_controller_focus() {
    sdk::UiScreen screen;CHECK(screen.load(layout({button("a",0,0),button("b",16,0)}),{}));
    screen.pointer(1,1,false);CHECK(screen.focused_id()=="a");
    CHECK(screen.navigate(1,0,false).changed);CHECK(screen.focused_id()=="b");
    CHECK(!screen.pointer(1,1,false).changed);CHECK(screen.focused_id()=="b");
    CHECK(screen.navigate(0,0,true).activated=="b");
    CHECK(screen.pointer(2,1,false).changed);CHECK(screen.focused_id()=="a");
  }

  void sprite_bottom_crop_preserves_pixels_and_placement() {
    uint8_t source_pixels[4 * 4 * 4]{};
    for(int y = 0; y < 4; ++y) {
      for(int x = 0; x < 4; ++x) {
        const int index = (y * 4 + x) * 4;
        source_pixels[index] = uint8_t(10 + y * 4 + x);
        source_pixels[index + 3] = 255;
      }
    }
    uint8_t pixels[8 * 8 * 4]{};
    blit::Surface sheet(source_pixels, blit::PixelFormat::RGBA, {4,4});
    blit::Surface target(pixels, blit::PixelFormat::RGBA, {8,8});
    sdk::SpriteClips asset;
    asset.frame_width = 2;
    asset.frame_height = 4;
    asset.clips["idle"] = {true, {{0,10}, {1,10}}};
    sdk::Sprite sprite{};
    sprite.offset_x = -0.5f;
    sprite.offset_y = 0.5f;
    sdk::Transform2D transform{};
    transform.x = 4.75f;
    transform.y = 1.75f;
    // Existing unrotated renderer semantics stay unchanged.
    transform.rotation = 1;
    const auto draw = [&](float crop, unsigned time, bool flip, unsigned visible_rows) {
      for(auto &channel : pixels) channel = 0;
      sprite.clip_bottom = crop;
      const auto before = allocations;
      CHECK(sdk::draw_sprite(target, sheet, asset, transform, sprite, {1,1}, time, flip));
      CHECK(allocations == before);
      const int cell_x = time == 10 ? 2 : 0;
      for(int y = 0; y < 8; ++y) {
        for(int x = 0; x < 8; ++x) {
          const int index = (y * 8 + x) * 4;
          const bool visible = x >= 3 && x < 5 && y >= 1 && unsigned(y - 1) < visible_rows;
          CHECK(pixels[index + 3] == (visible ? 255 : 0));
          if(visible) {
            const int source_x = cell_x + (flip ? 4 - x : x - 3);
            CHECK(pixels[index] == 10 + (y - 1) * 4 + source_x);
          }
        }
      }
    };
    draw(0, 0, false, 4);
    draw(0.25f, 0, false, 3);
    draw(0.25f, 10, true, 3);
    // Only complete removed pixel rows are rounded down.
    draw(0.24f, 0, true, 4);
    draw(0.375f, 10, false, 3);
    draw(0.99f, 0, false, 1);
    draw(1, 10, true, 0);
    for(float invalid : {-0.01f, 1.01f, std::numeric_limits<float>::infinity(),
                         -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
      sprite.clip_bottom = invalid;
      CHECK(!sdk::draw_sprite(target, sheet, asset, transform, sprite, {1,1}, 0));
      for(auto channel : pixels) CHECK(channel == 0);
      // Offscreen culling must not accept invalid clipping.
      transform.x = 1000;
      CHECK(!sdk::draw_sprite(target, sheet, asset, transform, sprite, {1,1}, 0));
      transform.x = 4.75f;
    }
  }
}

int main() {
  pointer_boundaries_and_capture();
  paint_order_disabled_and_canvas_clipping();
  navigation_focus_and_transactional_reload();
  centered_draw_preserves_destination_state();
  shared_rgba_source_over();
  world_panel_composites_alpha_and_failed_loads_keep_the_texture();
  world_panel_redraws_into_cached_storage();
  stationary_pointer_preserves_controller_focus();
  sprite_bottom_crop_preserves_pixels_and_placement();
  std::puts("UiScreen and WorldUiPanel behavior passed.");
}
