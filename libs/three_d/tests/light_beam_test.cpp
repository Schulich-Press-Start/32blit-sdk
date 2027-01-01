#include "billboard_math.hpp"
#include "detail/light_beam.hpp"
#include "effects_test.hpp"

namespace {
using namespace sdk;
using namespace sdk::effects;

constexpr float length_of_beam = 3, widest = 1;

Affine3D aimed(float tilt, float scale) {
  Affine3D world;
  const float c = std::cos(tilt) * scale, s = std::sin(tilt) * scale;
  world.m = {c, -s, 0, 1, s, c, 0, 4, 0, 0, scale, -2};
  return world;
}

void quad_contains_the_axis_and_faces_the_eye() {
  for(const float tilt : {0.0f, 0.7f, -2.5f})
    for(const float scale : {1.0f, 0.5f})
      for(const Vec3D eye : {Vec3D{5, 1, 3}, Vec3D{-4, 2, -2}, Vec3D{1, 2, 9}}) {
        const Affine3D world = aimed(tilt, scale);
        const BeamPose beam = beam_pose(world, eye, length_of_beam, widest);
        CHECK(beam.opacity > 0 && beam.opacity <= 1);
        Billboard3DValue quad;
        quad.mode = BillboardMode3D::Fixed;
        quad.width = widest;
        quad.height = length_of_beam;
        quad.pivot_y = 1;
        Camera3DValue camera;
        camera.position = eye;
        camera.target = {1, 4, -2};
        Vec3D corner[4];
        CHECK(billboard_corners3d(beam.pose, quad, camera, corner));
        const auto middle = [&](int a, int b) { return Vec3D{(corner[a].x + corner[b].x) / 2, (corner[a].y + corner[b].y) / 2, (corner[a].z + corner[b].z) / 2}; };
        const Vec3D lamp = affine3d_point(world, {0, 0, 0}), end = affine3d_point(world, {0, -length_of_beam, 0});
        CHECK(length(vec3d_subtract(middle(2, 3), lamp)) < 1e-4f && length(vec3d_subtract(middle(0, 1), end)) < 1e-4f);
        // The eye lies in the plane through the axis that is square to the quad, in front of it.
        const Vec3D across = vec3d_subtract(corner[1], corner[0]), normal = vec3d_cross(across, vec3d_subtract(corner[3], corner[0]));
        const Vec3D to_eye = vec3d_subtract(eye, lamp);
        CHECK(std::fabs(vec3d_dot(across, to_eye)) < 1e-3 && vec3d_dot(normal, to_eye) > 0);
      }
}

void fades_instead_of_failing() {
  const Affine3D world = aimed(0, 1);
  const auto opacity = [&](Vec3D eye) { return beam_pose(world, eye, length_of_beam, widest).opacity; };
  CHECK(opacity({1, 9, -2}) == 0 && opacity({1, 4, -2}) == 0 && opacity({1, 3, -2}) == 0 && opacity({1, -9, -2}) == 0);
  CHECK(opacity({6, 3, -2}) == 1);
  float last = 1;
  for(float away = 2; away > 0; away -= 0.01f) {
    const float now = opacity({1 + away, 3, -2});
    CHECK(now <= last && last - now < 0.05f);
    last = now;
  }
  CHECK(last == 0);
  // A hidden beam still has a place, which the editor frames.
  for(const Vec3D eye : {Vec3D{1, 9, -2}, Vec3D{1, 4, -2}, Vec3D{1, -9, -2}}) {
    const Affine3D pose = beam_pose(world, eye, length_of_beam, widest).pose;
    Affine3D inverse;
    CHECK(affine3d_inverse(pose, inverse));
    CHECK(length(vec3d_subtract(affine3d_point(pose, {0, -length_of_beam, 0}), {1, 1, -2})) < 1e-4f);
  }
  Affine3D flat;
  flat.m.fill(0);
  CHECK(beam_pose(flat, {3, 3, 3}, 1, 1).opacity == 0 && beam_pose(world, {6, 3, -2}, 0, 1).opacity == 0);
}

void widths_follow_the_scale() {
  Affine3D wide;
  wide.m = {4, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
  const auto &m = beam_pose(wide, {0, 0, 9}, 1, 1).pose.m;
  CHECK(std::fabs(length({m[0], m[4], m[8]}) - 2) < 1e-4f && std::fabs(length({m[1], m[5], m[9]}) - 1) < 1e-4f);
  CHECK(beam_taper(.3f, 1) == beam_taper(.6f, 2) && beam_taper(1, .3f) == -beam_taper(.3f, 1));
}

void image_is_soft_and_grows() {
  std::vector<uint8_t> image(size_t(beam_image_width * beam_image_height) + 2, 0xee);
  build_beam_image(0.3f, 1, image.data() + 1);
  CHECK(image.front() == 0xee && image.back() == 0xee);
  const auto at = [&](int x, int y) { return int(image[size_t(1 + y * beam_image_width + x)]); };
  const auto wide = [&](int y) {
    int count = 0;
    for(int x = 0; x < beam_image_width; ++x) count += at(x, y) > 8;
    return count;
  };
  CHECK(wide(40) > wide(8) + beam_image_width / 5);
  CHECK(at(beam_image_width / 2, 10) > 180 && at(beam_image_width / 2, beam_image_height - 1) < 4);
  for(int y = 0; y < beam_image_height; ++y) {
    CHECK(at(0, y) < 24);
    const BeamRow row = beam_row(0.3f, 1, (float(y) + 0.5f) / float(beam_image_height));
    for(int x = 0; x < beam_image_width; ++x) {
      const float side = (float(x) + 0.5f) / float(beam_image_width) * 2 - 1, smooth = 255 * row.at(side);
      // The dither stays within one step of the picture's colours, and leaves the dark outside dark.
      CHECK(std::fabs(float(at(x, y)) - smooth) < 7.6f && (smooth > 0 || !at(x, y)));
      CHECK(row.at(side) == row.at(-side) && (side > 0 || row.at(side) <= row.at(side + 0.01f)));
    }
  }
}
}

int main() {
  quad_contains_the_axis_and_faces_the_eye();
  fades_instead_of_failing();
  widths_follow_the_scale();
  image_is_soft_and_grows();
  std::puts("light beam tests passed");
}
