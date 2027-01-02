// The .vfx3d.json format: reading, writing, limits and what an error says.
#include "vfx3d_descriptor.hpp"
#include "vfx_descriptor.hpp"
#include "../../tests/support/check.hpp"

#include <cstdio>
#include <string>

namespace {
using namespace sdk::detail;
using Json = nlohmann::json;

// Every kind of layer and every field, as a user would write it.
const char *const launch_pad = R"({
  "name": "Launch Pad", "duration_ms": 2000, "loop": true, "warm": true,
  "layers": [
    { "name": "Band", "mesh": "assets/vfx/band.mesh.json", "start_ms": 0, "offset": [0, 0.02, 0],
      "show": { "duration_ms": 333, "every_ms": 333, "middle_size": 2, "end_size": 3.7, "move": [0, 1.3, 0], "ease": "smooth",
                "rotation": 10, "angular_velocity": 45, "scroll": [0, 0.5], "glow": 0.8, "end_glow": 1,
                "color": [120, 200, 255, 230], "color_stops": [{ "at": 0.5, "color": [90, 160, 255, 200] }], "end_color": [40, 110, 255, 0] } },
    { "name": "Ring", "texture": "assets/vfx/ring.png", "facing": "flat", "axis": [0, 1, 0], "start_ms": 333, "seed": 2,
      "particles": { "shape": "point", "burst": 0, "rate": 1.5, "direction": [0, 1, 0], "spread": 0, "lifetime_ms": [1200, 1200],
                     "speed": [0.85, 0.85], "size": [0.45, 0.45], "middle_size": 1.25, "end_size": 1.7, "glow": 0.8, "end_glow": 1,
                     "color": [120, 200, 255, 0], "color_stops": [{ "at": 0.15, "color": [120, 200, 255, 230] }], "end_color": [40, 110, 255, 0] } },
    { "name": "Column", "start_ms": 0,
      "beam": { "duration_ms": 2000, "direction": [0, 1, 0], "length": 1.8, "width": 0.9, "end_width": 1.2, "color": [90, 170, 255, 70], "end_color": [90, 170, 255, 70] } },
    { "name": "Glow", "start_ms": 0, "offset": [0, 0.4, 0],
      "light": { "kind": "spot", "duration_ms": 2000, "strength": 1.2, "range": 3, "angle": 50, "softness": 0.3, "direction": [0, -1, 0], "end_size": 0.5,
                 "color": [70, 150, 255, 200], "end_color": [70, 150, 255, 255] } },
    { "name": "Burst", "look": "spark", "facing": "stretch", "stretch_ms": 30, "start_ms": 0, "seed": 3,
      "particles": { "shape": "ring", "radius": 0.4, "burst": 24, "burst_once": true, "rate": 0, "direction": "outward", "spread": 35,
                     "lifetime_ms": [350, 700], "speed": [1.5, 3], "gravity": [0.5, -4, 0], "drag": 0.8, "size": [0.012, 0.02], "end_size": 0.5,
                     "glow": 1, "color": [220, 240, 255, 255], "end_color": [60, 130, 255, 0] } },
    { "name": "Leaves", "sprite": "assets/leaf", "clip": "fall", "clip_offset_ms": 20, "start_ms": 100, "seed": 4,
      "particles": { "shape": "box", "half_extents": [2, 0.1, 2], "burst": 3, "rate": 4, "duration_ms": 500, "direction": [0, -1, 0], "spread": 20,
                     "lifetime_ms": [1000, 2500], "speed": [0.2, 0.4], "size": [0.1, 0.2], "rotation": [0, 360], "angular_velocity": [-90, 90],
                     "sway": 0.3, "sway_ms": 1200, "floor": "rest", "color": [255, 255, 255, 255], "end_color": [255, 255, 255, 0] } }
  ],
  "audio": "assets/audio/pad.audio.json", "cues": [{ "at_ms": 0, "cue": "hum" }]
})";

void a_file_reads_back_as_it_was_written() {
  const auto source = Json::parse(launch_pad);
  const auto effect = read_vfx3d_descriptor(source);
  CHECK(write_vfx3d_descriptor(effect) == source);
  CHECK(effect.loop && effect.warm && effect.layers.size() == 6 && effect.cues.size() == 1);
  const auto &band = effect.layers[0], &burst = effect.layers[4];
  CHECK(band.kind == Vfx3DKind::Show && band.picture == Vfx3DPicture::Mesh && band.show.smooth && band.show.life.every_ms == 333);
  CHECK(!band.solid_mesh());
  CHECK(band.show.life.size_at(.5f) == 2 && band.show.life.size_at(1) == 3.7f && band.show.life.color_at(.5f).g == 160);
  CHECK(burst.particles.outward && burst.particles.push_x == .5f && burst.particles.lift == -4 && burst.particles.end_glow == 1);
  CHECK(effect.layers[3].light.spot && effect.layers[3].light.life.size_at(1) == .5f);
}

void few_fields_are_enough() {
  const auto effect = read_vfx3d_descriptor(Json::parse(R"({"name":"Hit","duration_ms":500,"layers":[
    {"look":"puff","particles":{"burst":5,"color":[9,8,7,255]}}, {"mesh":"rock.mesh.json","start_ms":100,"show":{}}, {"light":{}}]})"));
  CHECK(!effect.loop && effect.layers[0].particles.burst == 5);
  // One colour alone stays, and a part without a length lasts as long as the effect.
  CHECK(effect.layers[0].particles.end_color.g == 8 && effect.layers[0].particles.end_color.a == 255);
  CHECK(effect.layers[1].show.life.duration_ms == 400 && effect.layers[1].solid_mesh() && !effect.layers[1].show.life.every_ms);
  const auto written = write_vfx3d_descriptor(effect);
  CHECK(write_vfx3d_descriptor(read_vfx3d_descriptor(written)) == written);
  CHECK(read_vfx3d_descriptor(Json::parse(R"({"name":"Empty","duration_ms":1})")).layers.empty());
}

void every_layer_becomes_a_recipe_with_enough_room() {
  const auto effect = read_vfx3d_descriptor(Json::parse(launch_pad));
  const auto ring = vfx3d_recipe(effect, effect.layers[1]), burst = vfx3d_recipe(effect, effect.layers[4]), leaves = vfx3d_recipe(effect, effect.layers[5]);
  CHECK(ring.loop && ring.layers[0].burst_every_ms == 2000 && ring.layers[0].streak_ms == 0);
  CHECK(burst.loop && burst.layers[0].burst_every_ms == 0 && burst.layers[0].streak_ms == 30);
  CHECK(!leaves.loop && leaves.duration_ms == 500);
  CHECK(vfx3d_capacity(effect, effect.layers[1]) == 2);
  CHECK(vfx3d_capacity(effect, effect.layers[4]) == 24);
  // Some leaves of one round still fall in the next.
  CHECK(vfx3d_capacity(effect, effect.layers[5]) == 2 * (3 + 2));
}

template<class Change> std::string problem(Change &&change) {
  auto json = Json::parse(launch_pad);
  change(json);
  try {
    read_vfx3d_descriptor(json);
  } catch(const std::exception &error) { return error.what(); }
  return {};
}
bool has(const std::string &text, const char *part) { return text.find(part) != text.npos; }

void an_error_names_the_layer_and_the_field() {
  const auto layer = [](size_t index, auto &&change) { return problem([&](Json &json) { change(json["layers"][index]); }); };
  auto text = layer(1, [](Json &l) { l["particles"]["rate"] = 2000; });
  CHECK(has(text, "Layer 2 (Ring)") && has(text, "particles.rate from 0 to 1000"));
  text = layer(1, [](Json &l) { l["particles"]["speeed"] = 1; });
  CHECK(has(text, "'speeed'"));
  text = layer(4, [](Json &l) { l["particles"]["shape"] = "cone"; });
  CHECK(has(text, "point, disc, ring, box, sphere"));
  CHECK(has(layer(1, [](Json &l) { l["particles"]["lifetime_ms"] = {900, 100}; }), "smaller number first"));
  CHECK(has(layer(1, [](Json &l) { l["particles"]["rate"] = 1000; }), "Too many particles"));
  CHECK(has(layer(1, [](Json &l) { l["particles"]["direction"] = {0, 0, 0}; }), "must not be zero"));
  CHECK(has(layer(5, [](Json &l) { l["particles"]["follow"] = true; }), "cannot come to rest"));
  CHECK(has(layer(0, [](Json &l) { l["show"]["every_ms"] = 200; }), "before it starts again"));
  CHECK(has(layer(0, [](Json &l) { l["show"]["duration_ms"] = 2001; }), "show.duration_ms from 1 to 2000"));
  CHECK(has(layer(0, [](Json &l) { l["facing"] = "flat"; }), "facing"));
  CHECK(has(layer(0, [](Json &l) { l["texture"] = "a.png"; }), "exactly one"));
  CHECK(has(layer(0, [](Json &l) { l["mesh"] = "../a.mesh.json"; }), ".mesh.json"));
  CHECK(has(layer(2, [](Json &l) { l["look"] = "soft"; }), "no picture"));
  CHECK(has(layer(2, [](Json &l) { l["light"] = Json::object(); }), "exactly one"));
  CHECK(has(layer(4, [](Json &l) { l["look"] = "puff"; }), "only spark"));
  CHECK(has(layer(5, [](Json &l) { l["cell"] = 1; }), "either"));
  CHECK(!layer(3, [](Json &l) { l["start_ms"] = 2000; }).empty());
  CHECK(has(problem([](Json &json) { for(int i = 0; i < 2; ++i) json["layers"].push_back(json["layers"][3]); }), "two lights"));
  CHECK(has(problem([](Json &json) { for(int i = 0; i < 3; ++i) json["layers"].push_back(json["layers"][0]); }), "8 layers"));
  CHECK(has(problem([](Json &json) { json["cues"][0]["at_ms"] = 3000; }), "Cue 1"));
  CHECK(has(problem([](Json &json) { json["lop"] = true; }), "'lop'"));
}

void each_dimension_keeps_to_its_own_files() {
  CHECK(is_vfx3d_path("assets/vfx/pad.vfx3d.json") && !is_vfx3d_path("assets/vfx/pad.vfx.json") && !is_vfx3d_path("../pad.vfx3d.json"));
  CHECK(!vfx_has_suffix("assets/vfx/pad.vfx3d.json", ".vfx.json"));
  bool refused = false;
  try {
    read_vfx_descriptor(Json::parse(launch_pad));
  } catch(const std::exception &) { refused = true; }
  CHECK(refused);
}
}

int main() {
  a_file_reads_back_as_it_was_written();
  few_fields_are_enough();
  every_layer_becomes_a_recipe_with_enough_room();
  an_error_names_the_layer_and_the_field();
  each_dimension_keeps_to_its_own_files();
  std::puts("3D effect files passed");
}
