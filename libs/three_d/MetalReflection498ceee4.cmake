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
blit3d_replace_once(content "        const uint8_t *cornerColors_ = nullptr;\n"
    "        const uint8_t *cornerColors_ = nullptr;\n        const SurfaceReflection *reflection_ = nullptr;\n" "reflection member")
file(WRITE "${blit3d_mesh_instance}" "${content}")

# A second layer compares each row's depth before and after the first one. It is a template argument,
# so triangles without it keep their code.
set(blit3d_textured_raster "${blit3d_patched_include}/Rendering/Pipeline/Rasterizer/Textured.hpp")
file(READ "${blit3d_textured_raster}" content)
blit3d_replace_once(content "#include \"BlitPixelArtSampling.hpp\"\n"
    "#include \"BlitPixelArtSampling.hpp\"\n#include \"BlitReflection.hpp\"\n" "reflection include")
blit3d_replace_once(content "        template <bool Affine, bool PixelArt>\n" "        template <bool Affine, bool PixelArt, bool Layered = false>\n" "layered triangle")
blit3d_replace_once(content "            const ::sdk::texture_level_detail::Part *part = nullptr) noexcept\n"
    "            const ::sdk::texture_level_detail::Part *part = nullptr,
            [[maybe_unused]] const ::sdk::reflection_detail::Layer *layer = nullptr) noexcept\n" "layer argument")
blit3d_replace_once(content "fillTexturedCorners<Affine, PixelArt>(c0, c1, c2, tex, frameBuffer, zBuffer, config, &piece);"
    "fillTexturedCorners<Affine, PixelArt, Layered>(c0, c1, c2, tex, frameBuffer, zBuffer, config, &piece, layer);" "layered levels")
blit3d_replace_once(content "            auto drawRows = [&]<bool Simple, bool Flat, bool Cutout = false>() BLIT3D_INLINE_LAMBDA\n" [=[            const auto layerSpans = [&]
            {
                if constexpr (Layered)
                    return ::sdk::reflection_detail::LayerSpans<Affine>(*layer,
                        {{static_cast<int>(c0 - layer->first), static_cast<int>(c1 - layer->first), static_cast<int>(c2 - layer->first)},
                         x2, dx02, dy02, dx12, dy12, invDet, q0, q1, q2});
                else
                    return 0;
            }();
            auto drawRows = [&]<bool Simple, bool Flat, bool Cutout = false>() BLIT3D_INLINE_LAMBDA
]=] "layer planes")
blit3d_replace_once(content "                                                      part->clip(y, y + g_bandOffsetY, x_start, x_end);\n" [=[                                                      part->clip(y, y + g_bandOffsetY, x_start, x_end);
                                                  if constexpr (Layered)
                                                  {
                                                      const int count = x_end - x_start + 1;
                                                      if (count <= 0)
                                                          return;
                                                      const size_t first = static_cast<size_t>(y) * width + x_start;
                                                      uint16_t before[SCREEN_WIDTH];
                                                      std::memcpy(before, zbBase + first, static_cast<size_t>(count) * sizeof(uint16_t));
                                                      drawSpanSubdivided.template operator()<Simple, Flat, Cutout>(y, x_start, x_end);
                                                      layerSpans.row(before, zbBase + first, frameBuffer + first, x_start,
                                                                     static_cast<float>(y) + 0.5f - y2, count);
                                                      return;
                                                  }
]=] "layer rows")
file(WRITE "${blit3d_textured_raster}" "${content}")

file(READ "${blit3d_mesh_pipeline_source}" content)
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

        // Draws a face that mirrors its surroundings. What a corner mirrors follows from the normal that
        // also lights it: the face's own with Flat, the vertex's otherwise.
        PIP3D_NOINLINE_HOT static bool drawMirroringFace(const FaceDrawCtx &ctx, const MirroringFace &face) noexcept
        {
            namespace mirror = ::sdk::reflection_detail;
            const SurfaceReflection &surface = *ctx.instance->reflection();
            struct Corner
            {
                float x, y, z, depth;
                float r, g, b;
                float u, v;
                mirror::Direction to;
            };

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

            Corner corner[3];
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

            // A fully shiny surface needs its texture only for the holes in it.
            const bool hasTexture = ctx.effectiveTextured && (surface.own > 0.0f || ctx.meshTexture->coverage);
            // Where the eye distance varies this little, straight steps stay within about half a texel.
            constexpr float level = 1.05f;
            const float nearest = std::min(std::min(face.depth[0], face.depth[1]), face.depth[2]);
            const float farthest = std::max(std::max(face.depth[0], face.depth[1]), face.depth[2]);
            const bool straight = !face.clipped && farthest <= nearest * level;
            const float ownR = surface.own * ctx.instR, ownG = surface.own * ctx.instG, ownB = surface.own * ctx.instB;

            const auto fill = [&](const Corner &a, const Corner &b, const Corner &c) -> bool
            {
                const Corner *const source[3] = {&a, &b, &c};
                mirror::Layer layer;
                const mirror::Direction to[3] = {a.to, b.to, c.to};
                mirror::Place place[3] = {mirror::place_of(a.to), mirror::place_of(b.to), mirror::place_of(c.to)};
                mirror::approach(place[1], place[0]);
                mirror::approach(place[2], place[0]);
                const float across = std::max(std::max(a.x, b.x), c.x) - std::min(std::min(a.x, b.x), c.x);
                const float down = std::max(std::max(a.y, b.y), c.y) - std::min(std::min(a.y, b.y), c.y);
                layer.follow = std::max(across, down) > mirror::wide_pixels && mirror::wide(to);
                // Only the second layer can follow, so a wide untextured face gets a white texture below it.
                const bool textured = hasTexture || layer.follow;
                const Texture &texture = hasTexture ? *ctx.meshTexture : kWhiteTexture;
                Rasterizer::TexturedCorner first[3];
                layer.first = first;
                for (int i = 0; i < 3; ++i)
                {
                    const Corner &s = *source[i];
                    const float own[3] = {s.r * ownR, s.g * ownG, s.b * ownB};
                    const float shine[3] = {s.r * surface.r, s.g * surface.g, s.b * surface.b};
                    const float *const below = textured ? own : shine, *const above = textured ? shine : own;
                    first[i] = {s.x, s.y, s.z, s.depth, below[0], below[1], below[2],
                                textured ? s.u : place[i].u, textured ? s.v : place[i].v};
                    layer.corner[i] = {above[0], above[1], above[2], place[i], to[i]};
                }
                using Rasterizer::fillTexturedCorners;
                if (textured)
                {
                    layer.picture = surface.picture->data;
                    const auto draw = ctx.instance->pixelArtSampling()
                                          ? (ctx.instance->affineTextureMapping() ? &fillTexturedCorners<true, true, true> : &fillTexturedCorners<false, true, true>)
                                          : (ctx.instance->affineTextureMapping() ? &fillTexturedCorners<true, false, true> : &fillTexturedCorners<false, false, true>);
                    return draw(&first[0], &first[1], &first[2], texture, ctx.frameBuffer, ctx.zBuffer, ctx.fbConfig, nullptr, &layer);
                }
                if (surface.own > 0.0f)
                {
                    const auto draw = straight ? &fillTexturedCorners<true, false, true> : &fillTexturedCorners<false, false, true>;
                    return draw(&first[0], &first[1], &first[2], *surface.picture, ctx.frameBuffer, ctx.zBuffer, ctx.fbConfig, nullptr, &layer);
                }
                return Rasterizer::fillTriangleTextured(first[0], first[1], first[2], *surface.picture,
                                                        ctx.frameBuffer, ctx.zBuffer, ctx.fbConfig, straight, false);
            };
            if (likely(!face.clipped))
                return fill(corner[0], corner[1], corner[2]);

            MeshRenderer::ClipVertLM clip[3];
            for (int i = 0; i < 3; ++i)
            {
                const Corner &c = corner[i];
                // The last two hold the corner's share in a cut one, so directions stay linear as well.
                clip[i] = {*face.world[i], c.u, c.v, c.depth, c.r, c.g, c.b, i == 1 ? 1.0f : 0.0f, i == 2 ? 1.0f : 0.0f};
            }
            return MeshRenderer::clipAndDrawNear(clip, ctx.nearClip, ctx.viewport, ctx.viewProjMatrix, ctx.framebuffer,
                                                 [&](const Vector3 *proj, const MeshRenderer::ClipVertLM *cut, int a, int b, int c) -> bool
                                                 {
                                                     const auto at = [&](int i) -> Corner
                                                     {
                                                         const float share1 = cut[i].mu, share2 = cut[i].mv, share0 = 1.0f - share1 - share2;
                                                         const auto mix = [&](float mirror::Direction::*part)
                                                         { return corner[0].to.*part * share0 + corner[1].to.*part * share1 + corner[2].to.*part * share2; };
                                                         return {proj[i].x, proj[i].y - ctx.bandTopF, proj[i].z, cut[i].d, cut[i].lr, cut[i].lg, cut[i].lb,
                                                                 cut[i].u, cut[i].v,
                                                                 {mix(&mirror::Direction::x), mix(&mirror::Direction::y), mix(&mirror::Direction::z)}};
                                                     };
                                                     return fill(at(a), at(b), at(c));
                                                 });
        }

        template <bool VertexColors, bool Mirroring = false>
        PIP3D_HOT PIP3D_FORCE_INLINE static void drawMeshFace(]=] "reflecting face")
blit3d_replace_once(content "            if (partiallyClipped || (ctx.effectiveTextured && !ctx.instance->affineTextureMapping()) || ctx.lmActive ||\n"
    "            if (Mirroring || partiallyClipped || (ctx.effectiveTextured && !ctx.instance->affineTextureMapping()) || ctx.lmActive ||\n" "reflecting depth")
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
blit3d_replace_once(content "    IRAM_ATTR void Renderer::drawMeshInstanceBanded(MeshInstance *instance,\n" [=[    // Out of line, so the ordinary loops keep their registers and their place in the cache.
    PIP3D_NOINLINE static void drawMirroringFaces(FaceDrawCtx &ctx, const ProbeCache *probes, uint32_t first, uint32_t count) noexcept
    {
        if (ctx.instance->cornerColors())
            for (uint32_t i = 0; i < count; ++i)
                drawMeshFace<true, true>(ctx, probes, first + i);
        else
            for (uint32_t i = 0; i < count; ++i)
                drawMeshFace<false, true>(ctx, probes, first + i);
    }

    IRAM_ATTR void Renderer::drawMeshInstanceBanded(MeshInstance *instance,
]=] "reflecting faces")
blit3d_replace_once(content "        const bool needsWorldNormals = (effectiveMode != SHADING_FLAT && effectiveMode != SHADING_UNLIT);\n"
    "        const bool needsWorldNormals = effectiveMode != SHADING_FLAT && (effectiveMode != SHADING_UNLIT || instance->reflection());\n" "reflecting normals")
blit3d_replace_once(content "                if (instance->cornerColors())
                {
                    for (uint16_t fi = 0;" "                if (instance->reflection())
                    drawMirroringFaces(ctx, probes, chunkFOffset, chunkFCount);
                else if (instance->cornerColors())
                {
                    for (uint16_t fi = 0;" "reflecting chunk")
file(WRITE "${blit3d_mesh_pipeline_source}" "${content}")
