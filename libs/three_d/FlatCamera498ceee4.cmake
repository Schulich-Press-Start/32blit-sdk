# Pip3D 498ceee4 patch: upstream only has a perspective camera.
# When the Pip3D pin changes, re-derive every block below; each must match exactly once.
# Include last. flat_camera.cpp fills the chunk and vertex caches for a flat camera before the loop over a
# mesh's chunks reads them, so that loop and the rasterizer stay as they are. What is left for this patch is
# the view itself, and triangles that reach through the near or far plane. Camera and its size stay as they
# are, and new code lives behind the other code: moving the mesh loop alone costs perspective measurable time.
configure_file("${CMAKE_CURRENT_LIST_DIR}/detail/flat_camera.hpp"
    "${blit3d_patched_include}/BlitFlatCamera.hpp" COPYONLY)
configure_file("${CMAKE_CURRENT_LIST_DIR}/detail/flat_triangle.hpp"
    "${blit3d_patched_include}/BlitFlatTriangle.hpp" COPYONLY)

function(blit3d_stage_flat_camera)
    set(renderer "${blit3d_patched_include}/Rendering/Renderer.hpp")
    file(READ "${renderer}" content)
    blit3d_replace_once(content [=[        // Forget the previous band's coarse depth.]=]
        [=[        // One instance of the cull list, seen by a flat camera. Defined in flat_camera.cpp.
        void drawFlatInstance(int bandIndex, const BandCullItem &item) noexcept;
        void drawThroughFlat(int bandIndex, const BandCullItem &item, const ChunkBandRecord &record, Vector3 *screen) noexcept;
        // Forget the previous band's coarse depth.]=] "flat instance")
    blit3d_replace_once(content [=[        Camera &getCamera();
]=] [=[        Camera &getCamera();
        // What a flat camera sees, or null for a perspective one. Borrowed. The camera then stands at the view's
        // far eye. Any change also has to mark the camera as changed.
        void setFlatView(const ::sdk::flat_detail::View *view) noexcept { flatView_ = view; }
]=] "flat view setter")
    # Last, so that no other member moves.
    string(FIND "${content}" "\n    };\n" class_end REVERSE)
    string(SUBSTRING "${content}" 0 ${class_end} before)
    string(SUBSTRING "${content}" ${class_end} -1 after)
    set(content "${before}\n        const ::sdk::flat_detail::View *flatView_ = nullptr;${after}")
    file(WRITE "${renderer}" "${content}")

    set(renderer "${blit3d_patched_include}/Rendering/Renderer.cpp")
    file(READ "${renderer}" content)
    blit3d_replace_once(content [=[            g_wBufferScale = wScale;
]=] [=[            g_wBufferScale = wScale;
            g_flatDepth = flatView_ ? flatView_->depth : ::sdk::flat_detail::Depth{};
]=] "flat frame state")
    blit3d_replace_once(content [=[        if (vpWasDirty)
        {
]=] [=[        if (vpWasDirty)
        {
            if (flatView_)
            {
                std::copy_n(flatView_->matrix, 16, viewProjMatrix.m);
                frustum.extractFromViewProjection(viewProjMatrix);
            }
]=] "flat matrix")
    blit3d_replace_once(content [=[        const float projScale = Culling::ensureProjScale(cam, viewport);
]=] [=[        // Divided by the distance of even the farthest sphere, the flat one is not below the true scale.
        const float projScale = flatView_ ? flatView_->pixels_per_metre * cam.farPlane : Culling::ensureProjScale(cam, viewport);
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
        PIP3D_HOT static int clipTriangleNear(]=] [=[        // The place of a cut triangle's corner, for either camera.
        BLIT3D_FLAT_CODE static Vector3 projectCut(const Vector3 &v, const Matrix4x4 &vp, float halfWidth, float halfHeight,
                                                   int16_t viewportX, int16_t viewportY)
        {
            Vector3 result = CameraController::project(v, vp, halfWidth, halfHeight, viewportX, viewportY);
            if (g_flatDepth.on)
                result.z = std::clamp(g_flatDepth.at(v), ::sdk::flat_detail::farthest, ::sdk::flat_detail::nearest);
            return result;
        }

        PIP3D_FORCE_INLINE static const Vector3 &clipPosition(const Vector3 &v) noexcept { return v; }
        template <typename Vertex>
        PIP3D_FORCE_INLINE static const Vector3 &clipPosition(const Vertex &v) noexcept { return v.pos; }

        // A flat camera's depth is linear beyond both planes as well, and would leave the range that can be
        // stored, so its triangles are cut at the far plane too. That leaves up to five corners.
        template <typename Pos, typename Lerp>
        BLIT3D_FLAT_CODE static int clipTriangleFlat(const Pos &v0, const Pos &v1, const Pos &v2, Pos *PIP3D_RESTRICT out, Lerp lerpFn) noexcept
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
    string(REPLACE "proj[i] = CameraController::project(" "proj[i] = projectCut(" content "${content}")
    file(WRITE "${draw}" "${content}")
endfunction()
blit3d_stage_flat_camera()
