#pragma once
#include "../libs/three_d/three_d.hpp"
#include <imgui.h>
#include <algorithm>
#include <cmath>

namespace editor::view3d {
/// @brief World-space vector or point, in metres.
using Vec = sdk::Vec3D;
/// @brief A camera drawn into a screen rectangle.
struct Frame {
    /// The authoring camera.
    sdk::Camera3DValue camera;
    /// Screen position and size of the image, in pixels.
    ImVec2 top, size;
};
/// @brief Component-wise sum.
inline Vec add(Vec a,Vec b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
/// @brief Component-wise difference, a - b.
inline Vec sub(Vec a,Vec b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
/// @brief Scales a vector.
inline Vec mul(Vec a,float b) { return {a.x*b,a.y*b,a.z*b}; }
/// @brief Dot product.
inline float dot(Vec a,Vec b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
/// @brief Right-handed cross product, a x b.
inline Vec cross(Vec a,Vec b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
/// @brief Normalizes a vector.
/// @param v Vector to normalize.
/// @return The unit vector, or the zero vector when `v` has no usable length.
inline Vec unit(Vec v) {
    const float squared=dot(v,v);
    return squared>0&&std::isfinite(squared)?mul(v,1.f/std::sqrt(squared)):Vec{};
}
/// @brief Rotates a vector by a unit quaternion.
/// @param x Quaternion x.
/// @param y Quaternion y.
/// @param z Quaternion z.
/// @param w Quaternion w.
/// @param v Vector to rotate.
/// @return The rotated vector.
inline Vec rotate(float x,float y,float z,float w,Vec v) {
    const Vec q{x,y,z};
    const Vec twice=mul(cross(q,v),2);
    return add(v,add(mul(twice,w),cross(q,twice)));
}
/// @brief True when every component is finite.
/// @param value Vector to check.
/// @return False for NaN or infinite components.
inline bool finite(Vec value) noexcept {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

/// @brief Camera directions in world space.
struct Basis { Vec forward, right, up; };
/// @brief Builds the view directions of a camera.
/// @param camera Camera position, target and up hint.
/// @return Forward, right and up; zero vectors when the camera is degenerate.
inline Basis camera_basis(const sdk::Camera3DValue &camera) {
    const Vec forward=unit(sub(camera.target,camera.position));
    const Vec right=unit(cross(forward,camera.up));
    return {forward,right,cross(right,forward)};
}

/// @brief The perspective used by every editor 3D overlay: world points to pixels, and pixels back to rays.
///
/// The camera basis and focal length are computed once, so drawing many points costs one dot product each.
struct Projection {
    /// Camera position and its unit view directions.
    Vec position{}, forward{}, right{}, up{};
    /// Screen centre of the frame.
    ImVec2 center{};
    /// Focal length in pixels, depth range in metres, and how far off screen (in pixels) a point may still project.
    float focal = 0, near_plane = 0, far_plane = 0, limit_x = 0, limit_y = 0;
    /// False when the camera or frame cannot be projected; every other member is then meaningless.
    bool valid = false;

    /// @brief Validates the frame and prepares the projection; `valid` stays false for an unusable camera or a frame
    /// smaller than 48 pixels.
    /// @param frame Camera and screen rectangle.
    explicit Projection(const Frame &frame) noexcept {
        const auto &camera = frame.camera;
        if(!finite(camera.position) || !finite(camera.target) || !finite(camera.up) ||
           !std::isfinite(frame.top.x) || !std::isfinite(frame.top.y) ||
           !std::isfinite(frame.size.x) || !std::isfinite(frame.size.y) ||
           frame.size.x < 48 || frame.size.y < 48 ||
           !std::isfinite(camera.fov_degrees) || camera.fov_degrees < 1 || camera.fov_degrees > 179 ||
           !std::isfinite(camera.near_plane) || !std::isfinite(camera.far_plane) ||
           camera.near_plane <= 0 || camera.far_plane <= camera.near_plane) return;
        const auto basis = camera_basis(camera);
        forward = basis.forward;
        right = basis.right;
        up = basis.up;
        if(dot(forward, forward) < .5f || dot(right, right) < .5f) return;
        position = camera.position;
        center = {frame.top.x + frame.size.x * .5f, frame.top.y + frame.size.y * .5f};
        focal = frame.size.y / (2 * std::tan(camera.fov_degrees * .008726646259971648f));
        near_plane = camera.near_plane;
        far_plane = camera.far_plane;
        // Near-plane fragments must never submit huge coordinates to ImGui.
        limit_x = std::max(4096.f, frame.size.x) * 4;
        limit_y = std::max(4096.f, frame.size.y) * 4;
        valid = std::isfinite(focal) && focal > 0 && std::isfinite(center.x) && std::isfinite(center.y);
    }

    /// @brief Projects a world point.
    /// @param point World position.
    /// @param pixel Receives the screen position.
    /// @return False when the point is outside the depth range or far off screen.
    bool project(Vec point, ImVec2 &pixel) const noexcept {
        const Vec relative = sub(point, position);
        const float depth = dot(relative, forward);
        if(!std::isfinite(depth) || depth < near_plane || depth > far_plane) return false;
        const float x = dot(relative, right) * focal / depth;
        const float y = -dot(relative, up) * focal / depth;
        if(!std::isfinite(x) || !std::isfinite(y) || std::fabs(x) > limit_x || std::fabs(y) > limit_y) return false;
        pixel = {center.x + x, center.y + y};
        return std::isfinite(pixel.x) && std::isfinite(pixel.y);
    }

    /// @brief The world direction through a pixel.
    /// @param pixel Screen position.
    /// @return A unit direction from the camera, or the zero vector for a non-finite pixel.
    Vec ray(ImVec2 pixel) const noexcept {
        if(!std::isfinite(pixel.x) || !std::isfinite(pixel.y)) return {};
        return unit(add(forward, add(mul(right, (pixel.x - center.x) / focal), mul(up, (center.y - pixel.y) / focal))));
    }
};
}
