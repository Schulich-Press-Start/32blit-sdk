# Pip3D 498ceee4 patch: upstream only has a perspective camera.
# When the Pip3D pin changes, re-derive every block below; each must match exactly once.
# Include last. flat_camera.cpp fills the chunk and vertex caches for a flat camera before the loop over a
# mesh's chunks reads them, so that loop and the rasterizer stay as they are. What is left for this patch is
# the camera's own state, and triangles that reach through the near or far plane.
configure_file("${CMAKE_CURRENT_LIST_DIR}/detail/flat_camera.hpp"
    "${blit3d_patched_include}/BlitFlatCamera.hpp" COPYONLY)
configure_file("${CMAKE_CURRENT_LIST_DIR}/detail/flat_triangle.hpp"
    "${blit3d_patched_include}/BlitFlatTriangle.hpp" COPYONLY)

function(blit3d_stage_flat_camera)
    set(camera "${blit3d_patched_include}/Camera/Camera.hpp")
    file(READ "${camera}" content)
    blit3d_replace_once(content "#include \"Camera/Shake.hpp\"\n" "#include \"Camera/Shake.hpp\"\n#include \"BlitFlatCamera.hpp\"\n" "flat include")
    blit3d_replace_once(content [=[  struct Camera
  {
]=] [=[  // The current view's depth for what projects single points; off for a perspective camera.
  inline BLIT3D_RENDER_LOCAL ::sdk::flat_detail::Depth g_flatDepth;

  struct Camera
  {
]=] "flat depth")
    blit3d_replace_once(content [=[    PIP3D_FORCE_INLINE void animateTo(const Vector3 &newPos, const Vector3 &newTgt,
]=] [=[    // Seen from `view`, whose far eye becomes this camera's position. setPerspective() ends it.
    void setFlat(const ::sdk::flat_detail::View &view, const Vector3 &eye, const Vector3 &newUp)
    {
      const Vector3 ahead(view.forward[0], view.forward[1], view.forward[2]);
      position = eye - ahead * view.eye_distance;
      target = position + ahead * view.eye_distance;
      up = newUp;
      nearPlane = view.near_plane + view.eye_distance;
      farPlane = view.far_plane + view.eye_distance;
      std::copy_n(view.matrix, 16, flatMatrix.m);
      flatDepth = view.depth;
      // Divided by the distance of even the farthest sphere, this is not below the true scale.
      flatScale = view.pixels_per_metre * farPlane;
      cache.flags = CameraDirty::ALL;
    }

    PIP3D_FORCE_INLINE void animateTo(const Vector3 &newPos, const Vector3 &newTgt,
]=] "flat setter")
    blit3d_replace_once(content [=[      fov = fmaxf(1.0f, fminf(179.0f, fovDegrees));
]=] [=[      flatDepth.on = false;
      fov = fmaxf(1.0f, fminf(179.0f, fovDegrees));
]=] "perspective setter")
    # Last, so that no other member moves.
    blit3d_replace_once(content [=[      cache.flags &= ~CameraDirty::VECTORS;
    }
  };
]=] [=[      cache.flags &= ~CameraDirty::VECTORS;
    }

  public:
    Matrix4x4 flatMatrix;
    ::sdk::flat_detail::Depth flatDepth;
    float flatScale = 0.0f;
  };
]=] "flat members")
    blit3d_replace_once(content [=[      viewProjMatrix = projMatrix * viewMatrix;
]=] [=[      viewProjMatrix = projMatrix * viewMatrix;
      if (camera.flatDepth.on)
        viewProjMatrix = camera.flatMatrix;
]=] "flat matrix")
    blit3d_replace_once(content [=[    static void updateViewProjectionIfNeeded(Camera &camera,
]=] [=[    // For cut triangles: either camera, and out of the way of the code around it.
    PIP3D_NOINLINE static Vector3 projectCut(const Vector3 &v, const Matrix4x4 &vp, float halfWidth, float halfHeight,
                                             int16_t viewportX, int16_t viewportY)
    {
      Vector3 result = project(v, vp, halfWidth, halfHeight, viewportX, viewportY);
      if (g_flatDepth.on)
        result.z = std::clamp(g_flatDepth.at(v), ::sdk::flat_detail::farthest, ::sdk::flat_detail::nearest);
      return result;
    }

    static void updateViewProjectionIfNeeded(Camera &camera,
]=] "cut projection")
    file(WRITE "${camera}" "${content}")

    set(renderer "${blit3d_patched_include}/Rendering/Renderer.hpp")
    file(READ "${renderer}" content)
    blit3d_replace_once(content [=[        // Forget the previous band's coarse depth.]=]
        [=[        // One instance of the cull list, seen by a flat camera. Defined in flat_camera.cpp.
        void drawFlatInstance(int bandIndex, const BandCullItem &item) noexcept;
        void drawThroughFlat(int bandIndex, const BandCullItem &item, const ChunkBandRecord &record, Vector3 *screen) noexcept;
        // Forget the previous band's coarse depth.]=] "flat instance")
    file(WRITE "${renderer}" "${content}")

    set(renderer "${blit3d_patched_include}/Rendering/Renderer.cpp")
    file(READ "${renderer}" content)
    blit3d_replace_once(content [=[            g_wBufferScale = wScale;
]=] [=[            g_wBufferScale = wScale;
            g_flatDepth = cam.flatDepth;
]=] "flat frame state")
    blit3d_replace_once(content [=[        const float projScale = Culling::ensureProjScale(cam, viewport);
]=] [=[        const float projScale = cam.flatDepth.on ? cam.flatScale : Culling::ensureProjScale(cam, viewport);
]=] "flat sphere size")
    file(WRITE "${renderer}" "${content}")

    set(draw "${blit3d_patched_include}/Rendering/Pipeline/MeshDraw.hpp")
    file(READ "${draw}" content)
    blit3d_replace_once(content "#include \"Rendering/Pipeline/Rasterizer/Textured.hpp\"\n"
        "#include \"Rendering/Pipeline/Rasterizer/Textured.hpp\"\n#include \"BlitFlatTriangle.hpp\"\n" "flat triangle include")
    blit3d_replace_once(content [=[            return Rasterizer::fillTriangle(p0.x, p0.y - bandTopF, p0.z,]=]
        [=[            if (unlikely(g_flatDepth.on))
                return Rasterizer::fillTriangleFlat(p0, p1, p2, bandTopF, shadedColor, framebuffer.getBuffer(), zBuffer->data(),
                                                    framebuffer.getConfig().width, framebuffer.getConfig().height);
            return Rasterizer::fillTriangle(p0.x, p0.y - bandTopF, p0.z,]=] "flat triangle")
    blit3d_replace_once(content [=[        template <typename Pos, typename Lerp>
        PIP3D_HOT static int clipTriangleNear(]=] [=[        PIP3D_FORCE_INLINE static const Vector3 &clipPosition(const Vector3 &v) noexcept { return v; }
        template <typename Vertex>
        PIP3D_FORCE_INLINE static const Vector3 &clipPosition(const Vertex &v) noexcept { return v.pos; }

        // A flat camera's depth is linear beyond both planes as well, and would leave the range that can be
        // stored, so its triangles are cut at the far plane too. That leaves up to five corners.
        template <typename Pos, typename Lerp>
        PIP3D_NOINLINE static int clipTriangleFlat(const Pos &v0, const Pos &v1, const Pos &v2, Pos *PIP3D_RESTRICT out, Lerp lerpFn) noexcept
        {
            Pos from[4];
            int count = 3;
            out[0] = v0;
            out[1] = v1;
            out[2] = v2;
            for (int plane = 0; plane < 2; ++plane)
            {
                const int corners = count;
                std::copy_n(out, corners, from);
                count = 0;
                const auto inside = [plane](const Pos &v)
                {
                    const float depth = g_flatDepth.at(clipPosition(v));
                    return plane ? depth - ::sdk::flat_detail::farthest : ::sdk::flat_detail::nearest - depth;
                };
                for (int i = 0; i < corners; ++i)
                {
                    const Pos &a = from[i], &b = from[(i + 1) % corners];
                    const float da = inside(a), db = inside(b);
                    if ((da >= 0.0f) != (db >= 0.0f))
                        out[count++] = lerpFn(a, b, da / (da - db));
                    if (db >= 0.0f)
                        out[count++] = b;
                }
            }
            return count;
        }

        template <typename Pos, typename Lerp>
        PIP3D_HOT static int clipTriangleNear(]=] "flat clipper")
    blit3d_replace_once(content [=[            int outCount = 0;

            const float edges[3][2]]=] [=[            if (g_flatDepth.on)
                return clipTriangleFlat(v0, v1, v2, out, lerpFn);
            int outCount = 0;

            const float edges[3][2]]=] "flat near clip")
    blit3d_replace_once(content [=[            int outCount = 0;

            for (int edge = 0; edge < 3; ++edge)]=] [=[            int outCount = 0;

            if (g_flatDepth.on)
                outCount = clipTriangleFlat(inVerts[0], inVerts[1], inVerts[2], clipped, lerpClipVertLM);
            else for (int edge = 0; edge < 3; ++edge)]=] "flat lit clip")
    blit3d_replace_once(content [=[            if (outCount == 4 && passesBand(0, 2, 3))
                drew |= emitTriangle(proj, clipped, 0, 2, 3);
]=] [=[            if (outCount >= 4 && passesBand(0, 2, 3))
                drew |= emitTriangle(proj, clipped, 0, 2, 3);
            if (outCount == 5 && passesBand(0, 3, 4))
                drew |= emitTriangle(proj, clipped, 0, 3, 4);
]=] "flat lit fan")
    string(REPLACE "            if (outCount == 4)\n                drew |= drawTri(0, 2, 3);\n"
        "            if (outCount >= 4)\n                drew |= drawTri(0, 2, 3);\n            if (outCount == 5)\n                drew |= drawTri(0, 3, 4);\n"
        content "${content}")
    blit3d_replace_once(content [=[            if (outCount == 4)
            {
                drew |= drawTriangle3D_Color_Preprojected(clipped[0], clipped[2], clipped[3],
                                                          proj[0], proj[2], proj[3],
]=] [=[            for (int i = 3; i < outCount; ++i)
            {
                drew |= drawTriangle3D_Color_Preprojected(clipped[0], clipped[i - 1], clipped[i],
                                                          proj[0], proj[i - 1], proj[i],
]=] "flat colour fan")
    string(REGEX REPLACE "(Clip[A-Za-z]+|Vector3) clipped\\[4\\];" "\\1 clipped[5];" content "${content}")
    string(REPLACE "Vector3 proj[4];" "Vector3 proj[5];" content "${content}")
    string(REPLACE "proj[i] = CameraController::project(" "proj[i] = CameraController::projectCut(" content "${content}")
    file(WRITE "${draw}" "${content}")
endfunction()
blit3d_stage_flat_camera()
