// Water in finished frames: against a mesh in its place, and against the same pass over one band as high
// as the frame, so every BLIT3D_BANDS and BLIT3D_RENDER_THREADS must give that one picture.
#include "three_d.hpp"
#include "detail/water.hpp"
#include "effects_test.hpp"
#include "graphics/surface.hpp"

#include <array>
#include <memory>

namespace {
using namespace sdk;
using namespace sdk::effects;

const int width = Renderer3D::render_width(), height = Renderer3D::render_height();

struct Picture {
  std::vector<uint16_t> color, depth;
  bool operator==(const Picture &other) const { return color == other.color && depth == other.depth; }
};

struct World {
  Error3D error{};
  std::unique_ptr<Renderer3D> renderer;
  std::vector<uint16_t> storage = std::vector<uint16_t>(size_t(width) * size_t(height));
  blit::Surface surface{reinterpret_cast<uint8_t *>(storage.data()), blit::PixelFormat::RGB565, blit::Size(width, height)};
  Instance3D wall, sheet;

  World() {
    renderer = Renderer3D::create({}, error);
    CHECK(renderer && renderer->set_depth_capture(true, error) && renderer->prepare_environment(error));
    wall = place({Vec3D{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}});
    sheet = place({Vec3D{-.5f, 0, -.5f}, {.5f, 0, -.5f}, {.5f, 0, .5f}, {-.5f, 0, .5f}});
    Transform3DValue at;
    at.position = {-.7f, .4f, -3};
    at.scale = {.6f, .6f, .6f};
    CHECK(renderer->set_transform(wall, at, error));
  }
  Instance3D place(const std::array<Vec3D, 4> &corners) {
    std::array<Vertex3D, 4> vertices{};
    for(size_t i = 0; i < 4; ++i) {
      vertices[i].position = corners[i];
      vertices[i].normal = {0, 1, 0};
    }
    const uint32_t indices[] = {0, 1, 2, 0, 2, 3};
    const auto mesh = renderer->create_mesh({vertices.data(), 4, indices, 6}, error);
    const auto instance = renderer->create_instance(mesh, {}, error);
    CHECK(mesh && instance);
    return instance;
  }
  // The sheet takes the water's place.
  void lay_sheet(const Water3DValue &water) {
    Transform3DValue at;
    at.position = water.position;
    at.rotation_y = std::sin(water.yaw / 2);
    at.rotation_w = std::cos(water.yaw / 2);
    at.scale = {water.size_x, 1, water.size_z};
    CHECK(renderer->set_transform(sheet, at, error));
  }
  Picture draw(const Camera3DValue &camera, std::vector<Instance3D> instances, const Water3DValue *water) {
    Environment3DValue around;
    if(water) {
      around.water[0] = *water;
      around.water_count = 1;
    }
    CHECK(renderer->set_camera(camera, error) && renderer->set_environment(around, error));
    CHECK(renderer->render_scene(surface, instances.data(), instances.size(), nullptr, 0, error));
    return {storage, {renderer->depth_capture(), renderer->depth_capture() + storage.size()}};
  }
};

Water3DValue pool() {
  Water3DValue water;
  water.position = {0, 0, -4};
  water.size_x = 5;
  water.size_z = 3;
  water.yaw = .4f;
  water.phase = .2f;
  return water;
}

struct Look {
  const char *name;
  Water3DValue water;
  Camera3DValue camera;
};
std::vector<Look> looks() {
  Water3DValue lake = pool();
  lake.size_x = lake.size_z = 30;
  std::vector<Look> result{
    {"across", pool(), effects_test::camera({0, 2, 0}, 0, -20)},
    {"from above", pool(), effects_test::camera({.2f, 5, -4}, 30, -89)},
    {"at the edge", pool(), effects_test::camera({0, 1.2f, -2.4f}, 0, -35)},
    {"up close", lake, effects_test::camera({.3f, .3f, -4}, 20, -30)},
    {"in the near plane", lake, effects_test::camera({.3f, .05f, -4}, 20, -10)},
    {"along the surface", lake, effects_test::camera({.3f, .2f, -4}, 200, 0)},
  };
  result.push_back(result.front());
  result.back().name = "shaking";
  result.back().camera.up = {.15f, 1, 0};
  return result;
}

void lies_where_a_mesh_would() {
  World world;
  for(const Look &look : looks()) {
    world.lay_sheet(look.water);
    const Picture mesh = world.draw(look.camera, {world.sheet}, nullptr), water = world.draw(look.camera, {}, &look.water);
    int covered = 0;
    for(int y = 1; y + 1 < height; ++y)
      for(int x = 1; x + 1 < width; ++x) {
        const size_t i = size_t(y) * size_t(width) + size_t(x);
        // The two may own a pixel on the outline differently, and depth ends far away.
        bool inside = true, outside = true;
        for(const size_t near : {i, i - 1, i + 1, i - size_t(width), i + size_t(width)}) {
          inside &= mesh.depth[near] > 1;
          outside &= mesh.depth[near] == 0;
        }
        if(outside) CHECK(water.depth[i] <= 1);
        if(!inside) continue;
        ++covered;
        // One step, and right at the lens the rounding of the mesh's own large triangles.
        if(std::abs(int(water.depth[i]) - int(mesh.depth[i])) > 1 + mesh.depth[i] / 8192) {
          std::fprintf(stderr, "%s: %d,%d has depth %d, a mesh has %d\n", look.name, x, y, water.depth[i], mesh.depth[i]);
          std::exit(1);
        }
      }
    CHECK(covered > width * height / 40);
  }
}

void bands_and_lanes_give_one_picture() {
  World world;
  NoiseTile ripples;
  build_noise_tile(ripples, 2);
  const auto swapped = [](uint16_t p) { return uint16_t(p << 11 | (p & 0x07e0) | p >> 11); };
  std::vector<WaterSpan> spans(static_cast<size_t>(height));
  for(const Look &look : looks())
    for(const bool round : {false, true}) {
      Water3DValue water = look.water;
      water.round = round;
      const Picture drawn = world.draw(look.camera, {world.wall}, &water);
      Picture expected = world.draw(look.camera, {world.wall}, nullptr);
      const Picture before = expected;
      PreparedWater prepared;
      const View view = effects_test::view(look.camera, width, height);
      CHECK(prepare_water(water, {}, view, RedBits::High, spans.data(), prepared));
      for(auto &pixel : expected.color) pixel = swapped(pixel);
      draw_water({expected.color.data(), size_t(width), expected.depth.data(), size_t(width), width, 0, height}, prepared, spans.data(), ripples);
      for(auto &pixel : expected.color) pixel = swapped(pixel);
      CHECK(drawn == expected && !(drawn == before));
      // What the wall covers stays as it was.
      for(size_t i = 0; i < drawn.color.size(); ++i) if(drawn.depth[i] == before.depth[i]) CHECK(drawn.color[i] == before.color[i]);
    }
}

void a_wall_hides_what_is_behind_it() {
  World world;
  const auto camera = effects_test::camera({0, 2, 0}, 0, -20);
  Water3DValue water = pool();
  const Picture wall = world.draw(camera, {world.wall}, nullptr), open = world.draw(camera, {}, &water), both = world.draw(camera, {world.wall}, &water);
  int hidden = 0, in_front = 0;
  for(size_t i = 0; i < wall.depth.size(); ++i) {
    const bool behind = wall.depth[i] >= open.depth[i];
    CHECK(both.depth[i] == (behind ? wall.depth[i] : open.depth[i]));
    if(behind) CHECK(both.color[i] == wall.color[i]);
    hidden += behind && open.depth[i];
    in_front += !behind && wall.depth[i];
  }
  // The wall stands in the water, so some of it is under the surface.
  CHECK(hidden > 50 && in_front > 5);
}
}

int main() {
  lies_where_a_mesh_would();
  bands_and_lanes_give_one_picture();
  a_wall_hides_what_is_behind_it();
  std::puts("water render tests passed");
}
