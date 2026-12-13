# Pip3D 498ceee4 patch: upstream shadows assume lights[0], TRS poses and 16-bit caches, and reject casters outside the frustum.
# When the Pip3D pin changes, re-check the bug upstream, then re-derive the patch and its SHA256 pins (docs/3DPerformance.md).
# Ground-only SDK shadows reuse Pip3D's projection, clipping and planar blend.
# Explicit light/world/cache inputs avoid native lights[0], TRS-only assumptions,
# 16-bit full-mesh cache counts and source-frustum caster rejection.
function(blit3d_shadow_source relative expected_hash output_variable)
    set(source "${blit3d_pip_root}/${relative}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    file(READ "${source}" content)
    string(REPLACE "\r\n" "\n" content "${content}")
    string(SHA256 source_hash "${content}")
    if(NOT source_hash STREQUAL expected_hash)
        message(FATAL_ERROR "Blit3D ground shadows require pinned ${relative}; found normalized SHA256=${source_hash}")
    endif()
    set(${output_variable} "${content}" PARENT_SCOPE)
endfunction()
function(blit3d_write_shadow relative content)
    set(output "${blit3d_patched_include}/${relative}")
    get_filename_component(directory "${output}" DIRECTORY)
    file(MAKE_DIRECTORY "${directory}")
    if(EXISTS "${output}")
        file(READ "${output}" existing)
        if(existing STREQUAL content)
            return()
        endif()
    endif()
    file(WRITE "${output}" "${content}")
endfunction()
blit3d_shadow_source("Rendering/Lighting/Shadow.hpp"
    0434477886bbdc80c6ff37f82992adde526da4d422c014a71f94c42526399085 blit3d_shadow)
string(REPLACE "#include \"Lighting.hpp\"" "#include \"Rendering/Lighting/Lighting.hpp\""
    blit3d_shadow "${blit3d_shadow}")
set(blit3d_ground_entry [=[
        struct GroundShadowVertex
        {
            Vector3 screen;
            float nearDistance;
        };
        struct GroundShadowTriangle
        {
            Vector3 vertices[3];
            uint32_t bands;
        };

        // Transform and light projection belong to the instance/settings, not
        // the screen band. The caller owns both full-mesh cache buffers.
        static Mesh *prepareGroundMeshShadow(MeshInstance &instance, const Light &light,
                                             const ShadowSettings &settings,
                                             Vector3 *world, Vector3 *projected,
                                             uint32_t &worldVersion, uint64_t &projectionVersion,
                                             uint64_t settingsVersion)
        {
            Mesh *mesh = instance.getMesh();
            const Vector3 &direction = light.direction;
            if (!mesh || !settings.enabled || light.type != LIGHT_DIRECTIONAL ||
                light.intensity <= 0 || direction.y >= -0.000001f || settings.shadowOpacity <= 0)
                return nullptr;
            const float planeY = -settings.plane.d;
            const bool changedWorld = worldVersion != instance.version();
            if (changedWorld)
            {
                const Matrix4x4 &transform = instance.transform();
                uint32_t index = 0;
                mesh->forEachPosition([&](const Vector3 &local) { world[index++] = transform.transformNoDiv(local); });
                worldVersion = instance.version();
            }
            if (changedWorld || projectionVersion != settingsVersion)
            {
                const float inverseY = 1.0f / direction.y;
                for (uint32_t index = 0; index < mesh->numVertices(); ++index)
                {
                    const Vector3 &v = world[index];
                    const float t = (planeY - v.y) * inverseY;
                    projected[index] = Vector3(v.x + t * direction.x, planeY, v.z + t * direction.z);
                }
                projectionVersion = settingsVersion;
            }
            return mesh;
        }

        // Rebuilt for every view: no camera/depth-scale state survives a frame.
        // A receiver-clipped face has at most two triangles, each near-clipped
        // into at most two. The caller reserves four output triangles per face.
        static uint32_t groundMeshShadowBands(MeshInstance &instance, const Light &light,
                                               const ShadowSettings &settings,
                                               const Camera &camera, const Matrix4x4 &viewProjection,
                                               const Viewport &viewport, Vector3 *world, Vector3 *projected,
                                               uint32_t &worldVersion, uint64_t &projectionVersion,
                                               uint64_t settingsVersion, GroundShadowVertex *screen,
                                               GroundShadowTriangle *triangles, uint32_t &triangleCount)
        {
            triangleCount = 0;
            Mesh *mesh = prepareGroundMeshShadow(instance, light, settings, world, projected,
                                                 worldVersion, projectionVersion, settingsVersion);
            if (!mesh) return 0;
            const Vector3 forward = camera.forward();
            for (uint32_t index = 0; index < mesh->numVertices(); ++index)
            {
                const Vector3 &v = projected[index];
                screen[index].nearDistance = (v - camera.position).dot(forward);
                screen[index].screen = CameraController::project(v, viewProjection, viewport);
            }
            uint32_t bands = 0;
            const auto emitScreen = [&](const Vector3 &a, const Vector3 &b, const Vector3 &c) {
                if (!isFiniteProjectedPoint(a) || !isFiniteProjectedPoint(b) || !isFiniteProjectedPoint(c)) return;
                const float minX = std::min(a.x, std::min(b.x, c.x)), maxX = std::max(a.x, std::max(b.x, c.x));
                const float minY = std::min(a.y, std::min(b.y, c.y)), maxY = std::max(a.y, std::max(b.y, c.y));
                if (maxX < float(viewport.x) || minX > float(viewport.x + viewport.width)) return;
                uint32_t triangleBands = 0;
                for (int band = 0; band < SCREEN_BAND_COUNT; ++band)
                    if (maxY >= float(band * SCREEN_BAND_HEIGHT) && minY <= float((band + 1) * SCREEN_BAND_HEIGHT))
                        triangleBands |= uint32_t(1) << band;
                if (!triangleBands) return;
                triangles[triangleCount++] = GroundShadowTriangle{{a, b, c}, triangleBands};
                bands |= triangleBands;
            };
            const auto emitWorld = [&](const Vector3 &a, const Vector3 &b, const Vector3 &c) {
                emitScreen(CameraController::project(a, viewProjection, viewport),
                           CameraController::project(b, viewProjection, viewport),
                           CameraController::project(c, viewProjection, viewport));
            };
            const float planeY = -settings.plane.d;
            mesh->forEachFace([&](uint32_t, uint32_t a, uint32_t b, uint32_t c,
                                  uint32_t, uint32_t, uint32_t) {
                if (world[a].y >= planeY && world[b].y >= planeY && world[c].y >= planeY)
                {
                    if (screen[a].nearDistance >= camera.nearPlane && screen[b].nearDistance >= camera.nearPlane &&
                        screen[c].nearDistance >= camera.nearPlane)
                        // Native near clipping rotates an entirely inside triangle.
                        // Retain that order, including raster rounding and flags.
                        emitScreen(screen[b].screen, screen[c].screen, screen[a].screen);
                    else
                        clipShadowTriangleNear(projected[a], projected[b], projected[c],
                                               camera.position, forward, camera.nearPlane, emitWorld);
                    return;
                }
                const uint32_t indices[3] = {a, b, c};
                Vector3 clipped[4];
                int count = 0;
                // Below-ground vertices must not extend the silhouette.
                for (int i = 0; i < 3; ++i)
                {
                    const uint32_t first = indices[i], second = indices[(i + 1) % 3];
                    const float d0 = world[first].y - planeY, d1 = world[second].y - planeY;
                    if (d0 >= 0) clipped[count++] = projected[first];
                    if ((d0 >= 0) != (d1 >= 0))
                    {
                        const float t = d0 / (d0 - d1);
                        clipped[count++] = projected[first] + (projected[second] - projected[first]) * t;
                    }
                }
                for (int i = 1; i + 1 < count; ++i)
                    clipShadowTriangleNear(clipped[0], clipped[i], clipped[i + 1],
                                           camera.position, forward, camera.nearPlane, emitWorld);
            });
            return bands;
        }

        // Geometry remains two-sided and in source-face/fan order. Screen/band
        // clipping stays here: changing its triangulation can change edge pixels.
        static void drawGroundMeshShadow(const GroundShadowTriangle *triangles, uint32_t triangleCount,
                                         const ShadowSettings &settings, const Viewport &viewport,
                                         uint16_t *frameBuffer, ZBuffer &depth, const DisplayConfig &config)
        {
            const uint16_t shadowColor = settings.shadowColor.rgb565;
            const uint8_t alpha = uint8_t(settings.shadowOpacity * COLOR_BYTE_MAX_F);
            const int16_t top = g_bandOffsetY, bottom = int16_t(top + g_bandHeight);
            const uint32_t bandMask = uint32_t(1) << (top / SCREEN_BAND_HEIGHT);
            for (uint32_t i = 0; i < triangleCount; ++i)
            {
                const GroundShadowTriangle &triangle = triangles[i];
                if (!(triangle.bands & bandMask)) continue;
                renderProjectedShadowTriangleInternal(triangle.vertices[0], triangle.vertices[1], triangle.vertices[2],
                    viewport, top, bottom, shadowColor, alpha, frameBuffer, &depth, config, 0.0f);
            }
        }

]=])
string(REPLACE "    private:\n        PIP3D_ALWAYS_INLINE static inline bool isFiniteProjectedPoint"
    "${blit3d_ground_entry}    private:\n        PIP3D_ALWAYS_INLINE static inline bool isFiniteProjectedPoint"
    blit3d_shadow "${blit3d_shadow}")
# Clip projected triangles before scan conversion, retaining float coordinates
# and reciprocal depth. Very large/offscreen casters may still reach the image.
set(blit3d_screen_clip [=[
            Vector3 polygon[8], scratch[8];
            polygon[0] = v0;
            polygon[1] = v1;
            polygon[2] = v2;
            for (int i = 0; i < 3; ++i)
                if (!isFiniteProjectedPoint(polygon[i])) return;
            const float minX = std::min(polygon[0].x, std::min(polygon[1].x, polygon[2].x));
            const float maxX = std::max(polygon[0].x, std::max(polygon[1].x, polygon[2].x));
            const float minY = std::min(polygon[0].y, std::min(polygon[1].y, polygon[2].y));
            const float maxY = std::max(polygon[0].y, std::max(polygon[1].y, polygon[2].y));
            const float left = float(viewport.x), right = float(viewport.x + viewport.width);
            // Geometric clip planes are inclusive; scan conversion still owns
            // the half-open right/bottom pixel bounds. Retain touching geometry.
            if (maxX < left || minX > right || maxY < bandTop || minY > bandBottom)
                return;
            if (minX >= left && maxX <= right && minY >= bandTop && maxY <= bandBottom)
            {
                Rasterizer::fillPlanarShadowTriangle(
                    polygon[0].x, polygon[0].y - bandTop, polygon[0].z + depthBias,
                    polygon[1].x, polygon[1].y - bandTop, polygon[1].z + depthBias,
                    polygon[2].x, polygon[2].y - bandTop, polygon[2].z + depthBias,
                    shadowColor, baseAlpha, frameBuffer, zBuffer, framebufferConfig, false);
                return;
            }
            int count = 3;
            for (int edge = 0; edge < 4 && count; ++edge)
            {
                int nextCount = 0;
                const auto distance = [&](const Vector3 &v) {
                    switch (edge) {
                    case 0: return v.x - viewport.x;
                    case 1: return float(viewport.x + viewport.width) - v.x;
                    case 2: return v.y - bandTop;
                    default: return float(bandBottom) - v.y;
                    }
                };
                for (int i = 0; i < count; ++i)
                {
                    const Vector3 &a = polygon[i], &b = polygon[(i + 1) % count];
                    const float da = distance(a), db = distance(b);
                    if (da >= 0) scratch[nextCount++] = a;
                    if ((da >= 0) != (db >= 0))
                        scratch[nextCount++] = a + (b - a) * (da / (da - db));
                }
                count = nextCount;
                for (int i = 0; i < count; ++i) polygon[i] = scratch[i];
            }
            for (int i = 1; i + 1 < count; ++i)
                Rasterizer::fillPlanarShadowTriangle(
                    polygon[0].x, polygon[0].y - bandTop, polygon[0].z + depthBias,
                    polygon[i].x, polygon[i].y - bandTop, polygon[i].z + depthBias,
                    polygon[i + 1].x, polygon[i + 1].y - bandTop, polygon[i + 1].z + depthBias,
                    shadowColor, baseAlpha, frameBuffer, zBuffer, framebufferConfig, false);
]=])
string(FIND "${blit3d_shadow}" "            Vector3 p0 = CameraController::project(v0" blit3d_clip_start)
string(FIND "${blit3d_shadow}" "        static void clipAndRenderShadowTriangle(" blit3d_clip_end)
string(SUBSTRING "${blit3d_shadow}" 0 ${blit3d_clip_start} blit3d_shadow_prefix)
string(SUBSTRING "${blit3d_shadow}" ${blit3d_clip_end} -1 blit3d_shadow_suffix)
set(blit3d_shadow "${blit3d_shadow_prefix}            renderProjectedShadowTriangleInternal(\n                CameraController::project(v0, viewProjMatrix, viewportHalfWidth, viewportHalfHeight, viewport.x, viewport.y),\n                CameraController::project(v1, viewProjMatrix, viewportHalfWidth, viewportHalfHeight, viewport.x, viewport.y),\n                CameraController::project(v2, viewProjMatrix, viewportHalfWidth, viewportHalfHeight, viewport.x, viewport.y),\n                viewport, bandTop, bandBottom, shadowColor, baseAlpha, frameBuffer, zBuffer, framebufferConfig, depthBias);\n        }\n\n${blit3d_shadow_suffix}")
set(blit3d_projected_entry [=[
        static void renderProjectedShadowTriangleInternal(
            const Vector3 &v0, const Vector3 &v1, const Vector3 &v2,
            const Viewport &viewport, int16_t bandTop, int16_t bandBottom,
            uint16_t shadowColor, uint8_t baseAlpha, uint16_t *frameBuffer,
            ZBuffer *zBuffer, const DisplayConfig &framebufferConfig, float depthBias)
        {
]=])
string(REPLACE "    private:\n        PIP3D_ALWAYS_INLINE static inline bool isFiniteProjectedPoint"
    "    private:\n${blit3d_projected_entry}${blit3d_screen_clip}        }\n\n        PIP3D_ALWAYS_INLINE static inline bool isFiniteProjectedPoint"
    blit3d_shadow "${blit3d_shadow}")

# Reuse the pinned native near clipper for both cached SDK geometry and native
# callers. Only its emission is factored out; intersections and fan order stay.
string(FIND "${blit3d_shadow}" "        static void clipAndRenderShadowTriangle(" blit3d_near_start)
string(FIND "${blit3d_shadow}" "        PIP3D_ALWAYS_INLINE static inline Vector3 computeDirNorm" blit3d_near_end)
math(EXPR blit3d_near_length "${blit3d_near_end} - ${blit3d_near_start}")
string(SUBSTRING "${blit3d_shadow}" ${blit3d_near_start} ${blit3d_near_length} blit3d_near_original)
string(FIND "${blit3d_near_original}" "            Vector3 inVerts[3]" blit3d_near_body_start)
string(FIND "${blit3d_near_original}" "            if (outCount < 3)" blit3d_near_body_end)
math(EXPR blit3d_near_body_length "${blit3d_near_body_end} - ${blit3d_near_body_start}")
string(SUBSTRING "${blit3d_near_original}" ${blit3d_near_body_start} ${blit3d_near_body_length} blit3d_near_body)
set(blit3d_near_entry [=[
        template<class Emit>
        static void clipShadowTriangleNear(const Vector3 &sv0, const Vector3 &sv1, const Vector3 &sv2,
                                           const Vector3 &camPos, const Vector3 &camFwd, float nearD, Emit &&emit)
        {
]=])
set(blit3d_near_wrapper [=[
            for (int i = 1; i + 1 < outCount; ++i)
                emit(clipped[0], clipped[i], clipped[i + 1]);
        }

        static void clipAndRenderShadowTriangle(
            const Vector3 &sv0, const Vector3 &sv1, const Vector3 &sv2,
            const Camera &camera, const Viewport &viewport, const Matrix4x4 &viewProjMatrix,
            float viewportHalfWidth, float viewportHalfHeight, int16_t bandTop, int16_t bandBottom,
            uint16_t shadowColor, uint8_t baseAlpha, uint16_t *frameBuffer, ZBuffer *zBuffer,
            const DisplayConfig &framebufferConfig, float depthBias)
        {
            clipShadowTriangleNear(sv0, sv1, sv2, camera.position, camera.forward(), camera.nearPlane,
                [&](const Vector3 &a, const Vector3 &b, const Vector3 &c) {
                    renderShadowTriangleInternal(a, b, c, viewProjMatrix, viewport, viewportHalfWidth, viewportHalfHeight,
                        bandTop, bandBottom, shadowColor, baseAlpha, frameBuffer, zBuffer, framebufferConfig, depthBias);
                });
        }

]=])
string(REPLACE "${blit3d_near_original}" "${blit3d_near_entry}${blit3d_near_body}${blit3d_near_wrapper}"
    blit3d_shadow "${blit3d_shadow}")
blit3d_write_shadow("Rendering/Lighting/Shadow.hpp" "${blit3d_shadow}")

blit3d_shadow_source("Rendering/Pipeline/Rasterizer/Planar.hpp"
    3cd035097e509708014ee5eee7fed1e8c0238d88a098b7e5b80d34c8d9f38e4d blit3d_planar)
string(REPLACE "#include <cstdint>" "#include <cstdint>\n#include \"BlitRasterMath.hpp\""
    blit3d_planar "${blit3d_planar}")
# Reject clear/flagged lanes before depth conversion, including mixed pairs.
# Keep the native pair advance and blend/write ordering unchanged.
set(blit3d_pair_original [=[                        const uint32_t z_pack = row32[0];

                        if ((z_pack & kFlagMaskPack) == kFlagMaskPack || z_pack == kClearPack)
                        {
                            depth_fixed += dz_dx2;
                            ++row32;
                            ++fb32;
                            --count32;
                            continue;
                        }

                        uint16_t stored0 = static_cast<uint16_t>(z_pack & 0xFFFF);
                        uint16_t stored1 = static_cast<uint16_t>(z_pack >> 16);

                        const uint16_t shadowDepth0 = static_cast<uint16_t>(depth_fixed >> 12);
                        const uint16_t shadowDepth1 = static_cast<uint16_t>((depth_fixed + dz_dx) >> 12);]=])
set(blit3d_pair_eligible [=[                        const uint32_t z_pack = row32[0];
                        uint16_t stored0 = static_cast<uint16_t>(z_pack & 0xFFFF);
                        uint16_t stored1 = static_cast<uint16_t>(z_pack >> 16);
                        const bool eligible0 = stored0 != kPlanarClearDepth && stored0 < kPlanarShadowFlag;
                        const bool eligible1 = stored1 != kPlanarClearDepth && stored1 < kPlanarShadowFlag;
                        if (!eligible0 && !eligible1)
                        {
                            depth_fixed += dz_dx2;
                            ++row32;
                            ++fb32;
                            --count32;
                            continue;
                        }]=])
string(REPLACE "${blit3d_pair_original}" "${blit3d_pair_eligible}" blit3d_planar "${blit3d_planar}")
string(REPLACE "        static constexpr uint32_t kClearPack = 0x00000000u;\n" "" blit3d_planar "${blit3d_planar}")
string(REPLACE "        static constexpr uint32_t kFlagMaskPack = 0x80008000u;\n" "" blit3d_planar "${blit3d_planar}")
foreach(index IN ITEMS 0 1)
    if(index EQUAL 0)
        set(depth_expression "depth_fixed")
    else()
        set(depth_expression "(depth_fixed + dz_dx)")
    endif()
    string(REPLACE "                        if (stored${index} != kPlanarClearDepth && stored${index} < kPlanarShadowFlag)\n                        {"
        "                        if (eligible${index})\n                        {\n                            const uint16_t shadowDepth${index} = static_cast<uint16_t>(${depth_expression} >> 12);"
        blit3d_planar "${blit3d_planar}")
endforeach()
# Receiver depth must match the ground plane, not merely lie behind it.
string(REPLACE "static_cast<int>(stored) <= static_cast<int>(shadowDepth) + tol"
    "std::abs(static_cast<int>(stored) - static_cast<int>(shadowDepth)) <= tol" blit3d_planar "${blit3d_planar}")
foreach(index IN ITEMS 0 1)
    string(REPLACE "static_cast<int>(stored${index}) <= static_cast<int>(shadowDepth${index}) + tol${index}"
        "std::abs(static_cast<int>(stored${index}) - static_cast<int>(shadowDepth${index})) <= tol${index}" blit3d_planar "${blit3d_planar}")
endforeach()
string(REPLACE "uint16_t stored = row[x];" "uint16_t &stored = row[x];" blit3d_planar "${blit3d_planar}")
# Thin edges/depth gradients must not overflow 16.16/20.12 signed arithmetic.
foreach(variable IN ITEMS leftX rightX dx_dy_A dx_dy_B)
    string(REPLACE "int32_t ${variable}_fixed = static_cast<int32_t>(${variable} * 65536.0f);"
        "float ${variable}_fixed = ${variable};" blit3d_planar "${blit3d_planar}")
endforeach()
string(REPLACE "static_cast<int16_t>((leftX_fixed + 65535) >> 16)"
    "static_cast<int16_t>(::sdk::raster_detail::clipped_ceil(leftX_fixed - 0.5f, width))" blit3d_planar "${blit3d_planar}")
string(REPLACE "static_cast<int16_t>((rightX_fixed + 65535) >> 16)"
    "static_cast<int16_t>(::sdk::raster_detail::clipped_ceil(rightX_fixed - 0.5f, width))" blit3d_planar "${blit3d_planar}")
string(REGEX REPLACE "([ \n(<])int32_t" "\\1float" blit3d_planar "${blit3d_planar}")
string(REPLACE "dz_dx << 1" "dz_dx * 2" blit3d_planar "${blit3d_planar}")
string(REPLACE "static_cast<uint16_t>(depth_fixed >> 12)"
    "static_cast<uint16_t>(std::clamp(depth_fixed / 4096.0f, 0.0f, float(Z_DEPTH_MAX)))" blit3d_planar "${blit3d_planar}")
string(REPLACE "static_cast<uint16_t>((depth_fixed + dz_dx) >> 12)"
    "static_cast<uint16_t>(std::clamp((depth_fixed + dz_dx) / 4096.0f, 0.0f, float(Z_DEPTH_MAX)))" blit3d_planar "${blit3d_planar}")
blit3d_write_shadow("Rendering/Pipeline/Rasterizer/Planar.hpp" "${blit3d_planar}")
