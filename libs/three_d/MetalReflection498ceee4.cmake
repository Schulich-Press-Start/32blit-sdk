# Pip3D 498ceee4 patch: upstream has no reflections at this pin. Its later version samples a cube map
# per pixel on large triangles; this one is our own and draws through the textured spans instead.
# When the Pip3D pin changes, re-derive every block below; each must match exactly once.
# Include after TextureLevels. Instances without a reflection run the code they ran before.
configure_file("${CMAKE_CURRENT_LIST_DIR}/detail/reflection.hpp"
    "${blit3d_patched_include}/BlitReflection.hpp" COPYONLY)

set(blit3d_mesh_instance "${blit3d_patched_include}/Geometry/Instance.hpp")
file(READ "${blit3d_mesh_instance}" content)
blit3d_replace_once(content "    class MeshInstance\n    {\n" [=[    // How much of its surroundings a surface mirrors. The two shares add up to at most one.
    struct SurfaceReflection
    {
        const Texture *picture = nullptr;
        // Share of the instance's own colour and texture.
        float own = 1.0f;
        // Share and tint of the mirrored picture.
        float r = 0.0f, g = 0.0f, b = 0.0f;
        // Room for one band's LayerPass; each render lane needs its own.
        uint16_t *keptDepth = nullptr;
    };

    class MeshInstance
    {
]=] "reflection settings")
blit3d_replace_once(content "        PIP3D_FORCE_INLINE void setPixelArtSampling(bool enabled) noexcept" [=[        PIP3D_FORCE_INLINE void setReflection(const SurfaceReflection *reflection) noexcept
        {
            reflection_ = reflection;
        }
        [[nodiscard]] PIP3D_FORCE_INLINE const SurfaceReflection *reflection() const noexcept
        {
            return reflection_;
        }
        PIP3D_FORCE_INLINE void setPixelArtSampling(bool enabled) noexcept]=] "reflection accessors")
# Last, so that no other member moves.
blit3d_replace_once(content "        float lmVScale_ = 1.0f, lmVOff_ = 0.0f;\n"
    "        float lmVScale_ = 1.0f, lmVOff_ = 0.0f;\n        const SurfaceReflection *reflection_ = nullptr;\n" "reflection member")
file(WRITE "${blit3d_mesh_instance}" "${content}")

# Meshes without a reflection must not get slower, and GCC compiles a large function differently after any
# change to it. So the rasterizer and the loop over a mesh's chunks stay as they are, to the last
# instruction: a second part is added by a pass of its own, and mirroring meshes have a copy of the loop.
# All of that lives in its own section behind the other code.
file(READ "${blit3d_mesh_pipeline_source}" content)
blit3d_replace_once(content "#include \"BlitOcclusion.hpp\"\n" "#include \"BlitOcclusion.hpp\"\n#include \"BlitReflection.hpp\"
#if defined(__ELF__)
#define BLIT3D_REFLECTION_CODE __attribute__((noinline, section(\".text_reflection\")))
#else
#define BLIT3D_REFLECTION_CODE PIP3D_NOINLINE
#endif\n" "reflection include")
blit3d_replace_once(content "        template <bool VertexColors>
        PIP3D_HOT PIP3D_FORCE_INLINE static void drawMeshFace(" [=[        // A face that survived every test, and the colour of its corners before lighting.
        struct MirroringFace
        {
            const uint8_t *record;
            const Vector3 *world[3], *screen[3];
            float depth[3];
            float base[3][3];
            bool clipped;
        };

        // Stands in for the texture of an untextured surface.
        constexpr uint16_t kWhiteTexel = 0xffff;
        constexpr Texture makeWhiteTexture() noexcept
        {
            Texture texture;
            texture.data = &kWhiteTexel;
            texture.explicitHeight = true;
            return texture;
        }
        constexpr Texture kWhiteTexture = makeWhiteTexture();

        struct MirroringCorner
        {
            float x, y, z, depth;
            float r, g, b;
            float u, v;
            ::sdk::reflection_detail::Direction to;
        };

        BLIT3D_REFLECTION_CODE static bool drawMirroringTriangle(const FaceDrawCtx &ctx, bool straight, const MirroringCorner &a,
                                                                 const MirroringCorner &b, const MirroringCorner &c) noexcept
        {
            namespace mirror = ::sdk::reflection_detail;
            const SurfaceReflection &surface = *ctx.instance->reflection();
            // A fully shiny surface needs its texture only for the holes in it.
            const bool hasTexture = ctx.effectiveTextured && (surface.own > 0.0f || ctx.meshTexture->coverage);
            const float ownR = surface.own * ctx.instR, ownG = surface.own * ctx.instG, ownB = surface.own * ctx.instB;
            const MirroringCorner *const source[3] = {&a, &b, &c};
            mirror::Layer layer;
            const mirror::Direction to[3] = {a.to, b.to, c.to};
            mirror::Place place[3] = {mirror::place_of(a.to), mirror::place_of(b.to), mirror::place_of(c.to)};
            mirror::approach(place[1], place[0]);
            mirror::approach(place[2], place[0]);
            const float across = std::max(std::max(a.x, b.x), c.x) - std::min(std::min(a.x, b.x), c.x);
            const float down = std::max(std::max(a.y, b.y), c.y) - std::min(std::min(a.y, b.y), c.y);
            layer.follow = std::max(across, down) > mirror::wide_pixels && mirror::wide(to);
            // Only the second part can follow, so a wide untextured face gets a white texture below it.
            const bool textured = hasTexture || layer.follow;
            const Texture &texture = hasTexture ? *ctx.meshTexture : kWhiteTexture;
            Rasterizer::TexturedCorner first[3];
            for (int i = 0; i < 3; ++i)
            {
                const MirroringCorner &s = *source[i];
                const float own[3] = {s.r * ownR, s.g * ownG, s.b * ownB};
                const float shine[3] = {s.r * surface.r, s.g * surface.g, s.b * surface.b};
                const float *const below = textured ? own : shine, *const above = textured ? shine : own;
                first[i] = {s.x, s.y, s.z, s.depth, below[0], below[1], below[2],
                            textured ? s.u : place[i].u, textured ? s.v : place[i].v};
                layer.corner[i] = {above[0], above[1], above[2], place[i], to[i]};
            }
            const bool affine = textured ? ctx.instance->affineTextureMapping() : straight;
            const bool layered = textured || surface.own > 0.0f;
            mirror::LayerPass pass;
            if (layered)
            {
                if (!pass.keep(first, ctx.zBuffer->data(), ctx.fbConfig.width, ctx.fbConfig.height, surface.keptDepth))
                    return false;
                if (pass.empty())
                    return true;
            }
            if (!Rasterizer::fillTriangleTextured(first[0], first[1], first[2], textured ? texture : *surface.picture,
                                                  ctx.frameBuffer, ctx.zBuffer, ctx.fbConfig, affine,
                                                  textured && ctx.instance->pixelArtSampling()))
                return false;
            if (layered)
            {
                layer.picture = textured ? surface.picture->data : nullptr;
                pass.add(layer, affine, ctx.zBuffer->data(), ctx.frameBuffer);
            }
            return true;
        }

        // Draws a face that mirrors its surroundings. What a corner mirrors follows from the normal that
        // also lights it: the face's own with Flat, the vertex's otherwise.
        BLIT3D_REFLECTION_CODE static bool drawMirroringFace(const FaceDrawCtx &ctx, const MirroringFace &face) noexcept
        {
            namespace mirror = ::sdk::reflection_detail;
            const Vector3 &v0 = *face.world[0], &v1 = *face.world[1], &v2 = *face.world[2];
            Vector3 normal[3];
            if (ctx.effectiveMode == SHADING_FLAT || !ctx.mesh->hasNormals())
            {
                Vector3 facing = (v1 - v0).cross(v2 - v0);
                const float size = facing.lengthSquared();
                facing = facing * (size > 1e-16f ? FastMath::fastInvSqrt(size) : 0.0f);
                normal[0] = normal[1] = normal[2] = facing;
            }
            else
                for (int i = 0; i < 3; ++i)
                    normal[i] = ctx.worldNormals ? ctx.worldNormals[ctx.winNormBase + face.record[3 + i]]
                                                 : ctx.mesh->attrNormal(ctx.attrBase + face.record[3 + i] * ctx.attrRecSize);

            MirroringCorner corner[3];
            for (int i = 0; i < 3; ++i)
            {
                const Vector3 &world = *face.world[i];
                auto &c = corner[i];
                c.x = face.screen[i]->x;
                c.y = face.screen[i]->y - ctx.bandTopF;
                c.z = face.screen[i]->z;
                c.depth = face.depth[i];
                c.u = c.v = 0.0f;
                if (ctx.effectiveTextured && ctx.mesh->hasUV())
                    ctx.mesh->attrUV(ctx.attrBase + face.record[3 + i] * ctx.attrRecSize, c.u, c.v);
                c.to = mirror::mirrored(world.x - ctx.camPos.x, world.y - ctx.camPos.y, world.z - ctx.camPos.z,
                                        normal[i].x, normal[i].y, normal[i].z);
                c.r = face.base[i][0];
                c.g = face.base[i][1];
                c.b = face.base[i][2];
                if (ctx.effectiveMode == SHADING_GOURAUD)
                    Shading::calculateVertexLightingGouraud(world, normal[i], ctx.camPos, ctx.localLights, ctx.localLightCount,
                                                            c.r, c.g, c.b, c.r, c.g, c.b);
            }
            if (ctx.effectiveMode == SHADING_FLAT)
            {
                float r, g, b;
                Shading::calculateFaceLighting(v0, v1, v2, ctx.camPos, ctx.localLights, ctx.localLightCount,
                                               face.base[0][0], face.base[0][1], face.base[0][2], r, g, b);
                for (auto &c : corner)
                {
                    c.r = r;
                    c.g = g;
                    c.b = b;
                }
            }

            // Where the eye distance varies this little, straight steps stay within about half a texel.
            constexpr float level = 1.05f;
            const float nearest = std::min(std::min(face.depth[0], face.depth[1]), face.depth[2]);
            const float farthest = std::max(std::max(face.depth[0], face.depth[1]), face.depth[2]);
            const bool straight = !face.clipped && farthest <= nearest * level;
            if (likely(!face.clipped))
                return drawMirroringTriangle(ctx, straight, corner[0], corner[1], corner[2]);

            MeshRenderer::ClipVertLM clip[3];
            for (int i = 0; i < 3; ++i)
            {
                const MirroringCorner &c = corner[i];
                // The last two hold the corner's share in a cut one, so directions stay linear as well.
                clip[i] = {*face.world[i], c.u, c.v, c.depth, c.r, c.g, c.b, i == 1 ? 1.0f : 0.0f, i == 2 ? 1.0f : 0.0f};
            }
            return MeshRenderer::clipAndDrawNear(clip, ctx.nearClip, ctx.viewport, ctx.viewProjMatrix, ctx.framebuffer,
                                                 [&](const Vector3 *proj, const MeshRenderer::ClipVertLM *cut, int a, int b, int c) -> bool
                                                 {
                                                     const auto at = [&](int i) -> MirroringCorner
                                                     {
                                                         const float share1 = cut[i].mu, share2 = cut[i].mv, share0 = 1.0f - share1 - share2;
                                                         const auto mix = [&](float mirror::Direction::*part)
                                                         { return corner[0].to.*part * share0 + corner[1].to.*part * share1 + corner[2].to.*part * share2; };
                                                         return {proj[i].x, proj[i].y - ctx.bandTopF, proj[i].z, cut[i].d, cut[i].lr, cut[i].lg, cut[i].lb,
                                                                 cut[i].u, cut[i].v,
                                                                 {mix(&mirror::Direction::x), mix(&mirror::Direction::y), mix(&mirror::Direction::z)}};
                                                     };
                                                     return drawMirroringTriangle(ctx, straight, at(a), at(b), at(c));
                                                 });
        }

        template <bool VertexColors, bool Mirroring = false>
        PIP3D_HOT PIP3D_FORCE_INLINE static void drawMeshFace(]=] "reflecting face")
blit3d_replace_once(content "            if (partiallyClipped || (ctx.effectiveTextured && !ctx.instance->affineTextureMapping()) || ctx.lmActive ||\n"
    "            if (Mirroring || partiallyClipped || (ctx.effectiveTextured && !ctx.instance->affineTextureMapping()) || ctx.lmActive ||\n" "reflecting depth")
# One copy serves mirroring faces with and without vertex colours.
blit3d_replace_once(content "            if constexpr (VertexColors)
            {
                const uint8_t *corner = ctx.instance->cornerColors() + static_cast<size_t>(faceIdx) * 9u;
" "            if (VertexColors && (!Mirroring || ctx.instance->cornerColors()))
            {
                const uint8_t *corner = ctx.instance->cornerColors() + static_cast<size_t>(faceIdx) * 9u;
" "reflecting vertex colours")
# The light on a white surface serves both the surface's own colour and the picture.
blit3d_replace_once(content "            float faceR = ctx.instR, faceG = ctx.instG, faceB = ctx.instB;\n"
    "            float faceR = Mirroring ? 1.0f : ctx.instR, faceG = Mirroring ? 1.0f : ctx.instG, faceB = Mirroring ? 1.0f : ctx.instB;\n" "reflecting colour")
blit3d_replace_once(content "            if (ctx.effectiveTextured)
            {
                float tu0, tv0, tu1, tv1, tu2, tv2;
" [=[            if constexpr (Mirroring)
            {
                MirroringFace face{frec, {&v0, &v1, &v2}, {&p0, &p1, &p2}, {d0, d1, d2},
                                   {{baseR0, baseG0, baseB0}, {baseR1, baseG1, baseB1}, {baseR2, baseG2, baseB2}}, partiallyClipped};
                if (ctx.effectiveMode != SHADING_GOURAUD)
                    for (auto &base : face.base)
                    {
                        base[0] = faceR;
                        base[1] = faceG;
                        base[2] = faceB;
                    }
                if (unlikely(!drawMirroringFace(ctx, face)))
                    ++ctx.statsCulled;
                return;
            }

            if (ctx.effectiveTextured)
            {
                float tu0, tv0, tu1, tv1, tu2, tv2;
]=] "reflecting draw")
# With one caller each, both copies stay inlined.
blit3d_replace_once(content "    PIP3D_HOT IRAM_ATTR static int collectActiveLightsForBounds(\n"
    "    template <int Caller = 0>\n    PIP3D_HOT IRAM_ATTR static int collectActiveLightsForBounds(\n" "light selection")

set(loop_start "    IRAM_ATTR void Renderer::drawMeshInstanceBanded(")
set(loop_end "    void Renderer::drawTriangle3D(")
string(FIND "${content}" "${loop_start}" first)
string(FIND "${content}" "${loop_end}" last)
if(first EQUAL -1 OR NOT last GREATER first)
    message(FATAL_ERROR "Blit3D overlay patch: mesh loop not found")
endif()
math(EXPR length "${last} - ${first}")
string(SUBSTRING "${content}" ${first} ${length} mirroring)
blit3d_replace_once(mirroring "${loop_start}" "    BLIT3D_REFLECTION_CODE void Renderer::drawMirroringInstanceBanded(" "mirroring loop")
blit3d_replace_once(mirroring "collectActiveLightsForBounds(" "collectActiveLightsForBounds<1>(" "mirroring lights")
# Blit3D uses neither lightmaps, light probes nor one light for a whole mesh, and mirroring faces ignore them.
blit3d_replace_once(mirroring "bool useUniformColor = !lmActiveEarly && (mesh->getSingleColorLighting() || isEmissiveInst) && effectiveMode == SHADING_FLAT;"
    "constexpr bool useUniformColor = false;" "mirroring uniform light")
blit3d_replace_once(mirroring "const bool lmActiveEarly = effectiveMode != SHADING_UNLIT && instance->hasActiveLightmap(bakedLightMode_);"
    "constexpr bool lmActiveEarly = false;" "mirroring lightmaps")
blit3d_replace_once(mirroring "const bool useProbes = effectiveMode != SHADING_UNLIT && usesProbes(instance);"
    "constexpr bool useProbes = false;" "mirroring probes")
# Unlit metal needs its normals as well.
blit3d_replace_once(mirroring "effectiveMode != SHADING_FLAT && effectiveMode != SHADING_UNLIT" "effectiveMode != SHADING_FLAT" "mirroring normals")
blit3d_replace_once(mirroring "                if (instance->cornerColors())
                {
                    for (uint16_t fi = 0; fi < chunkFCount; ++fi)
                        drawMeshFace<true>(ctx, probes, chunkFOffset + fi);
                }
                else
                {
                    for (uint16_t fi = 0; fi < chunkFCount; ++fi)
                        drawMeshFace<false>(ctx, probes, chunkFOffset + fi);
                }
" "                for (uint16_t fi = 0; fi < chunkFCount; ++fi)
                    drawMeshFace<true, true>(ctx, probes, chunkFOffset + fi);
" "mirroring faces")
blit3d_replace_once(content "${loop_end}" "${mirroring}${loop_end}" "mirroring copy")
file(WRITE "${blit3d_mesh_pipeline_source}" "${content}")

set(blit3d_renderer_header "${blit3d_patched_include}/Rendering/Renderer.hpp")
file(READ "${blit3d_renderer_header}" content)
blit3d_replace_once(content "        void drawMeshInstanceBanded(MeshInstance *instance, float zEye, float radiusPixels);\n"
    "        void drawMeshInstanceBanded(MeshInstance *instance, float zEye, float radiusPixels);
        // The same for an instance with a reflection.
        void drawMirroringInstanceBanded(MeshInstance *instance, float zEye, float radiusPixels);\n" "mirroring declaration")
file(WRITE "${blit3d_renderer_header}" "${content}")

set(blit3d_renderer_file "${blit3d_patched_include}/Rendering/Renderer.cpp")
file(READ "${blit3d_renderer_file}" content)
blit3d_replace_once(content "            drawMeshInstanceBanded(item.inst, item.zEye, item.radiusPixels);\n"
    "            if (unlikely(item.inst && item.inst->reflection()))
                drawMirroringInstanceBanded(item.inst, item.zEye, item.radiusPixels);
            else
                drawMeshInstanceBanded(item.inst, item.zEye, item.radiusPixels);\n" "mirroring call")
file(WRITE "${blit3d_renderer_file}" "${content}")
