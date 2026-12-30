# Pip3D 498ceee4 patch: upstream lighting, mapping and culling modes are global, not per instance.
# When the Pip3D pin changes, re-check the bug upstream, then re-derive the patch and its SHA256 pins (docs/3DPerformance.md).
# Per-instance render modes for pinned Pip3D 498ceee4, composed after ThreadState.
# All source/output identities use normalized LF; never mutate vendor checkouts.
function(blit3d_adapt_render_modes relative expected_hash output_hash)
    set(source "${blit3d_patched_include}/${relative}")
    file(READ "${source}" content)
    string(REPLACE "\r\n" "\n" content "${content}")
    string(SHA256 source_hash "${content}")
    if(NOT source_hash STREQUAL expected_hash)
        message(FATAL_ERROR "Blit3D render modes require pinned ${relative}; normalized SHA256=${source_hash}")
    endif()
    if(relative STREQUAL "Geometry/Instance.hpp")
        string(REPLACE [=[        PIP3D_FORCE_INLINE void setShadingOverride(ShadingMode mode)]=]
            [=[        PIP3D_FORCE_INLINE void setDoubleSided(bool enabled) noexcept
        {
            doubleSidedOverride_ = enabled ? 1 : 0;
            chunkBandCache_.frameStamp = 0;
        }
        [[nodiscard]] PIP3D_FORCE_INLINE bool backfaceCullEnabled(bool globalEnabled) const noexcept
        {
            return doubleSidedOverride_ < 0 ? globalEnabled : doubleSidedOverride_ == 0;
        }
        PIP3D_FORCE_INLINE void setAffineTextureMapping(bool enabled) noexcept
        {
            affineTextureMapping_ = enabled;
        }
        [[nodiscard]] PIP3D_FORCE_INLINE bool affineTextureMapping() const noexcept
        {
            return affineTextureMapping_;
        }

        PIP3D_FORCE_INLINE void setShadingOverride(ShadingMode mode)]=]
            content "${content}")
        string(REPLACE [=[        const Texture *textureOverride_ = nullptr;]=]
            [=[        const Texture *textureOverride_ = nullptr;
        int8_t doubleSidedOverride_ = -1;
        bool affineTextureMapping_ = false;]=]
            content "${content}")
    elseif(relative STREQUAL "Rendering/Pipeline/Shading.hpp")
        string(REPLACE [=[        SHADING_PHONG = 2]=]
            [=[        SHADING_PHONG = 2,
        SHADING_UNLIT = 3]=]
            content "${content}")
        # Flat shading had no LIGHT_POINT case in calculateLambert, so point
        # lights silently did nothing to any Flat or Unlit-with-lights surface.
        # The face/instance sample position is Flat's own per-face constant
        # semantics; attenuation mirrors the Gouraud path exactly
        # (quadratic 1/(1+d^2/r^2), skipped beyond range).
        string(REPLACE [=[        calculateLambert(const Vector3 &normal,
                         const Light *lights, int lightCount,
                         float baseR, float baseG, float baseB,
                         float &outR, float &outG, float &outB) noexcept]=]
            [=[        calculateLambert(const Vector3 &normal,
                         const Light *lights, int lightCount,
                         float baseR, float baseG, float baseB,
                         float &outR, float &outG, float &outB,
                         const Vector3 *facePos = nullptr) noexcept]=]
            content "${content}")
        string(REPLACE [=[                    diffB += diff * atten * light.cachedB;
                }
            }

            outR = baseR * diffR;]=]
            [=[                    diffB += diff * atten * light.cachedB;
                }
                else if (light.type == LIGHT_POINT && facePos != nullptr)
                {
                    const float ldx = light.position.x - facePos->x;
                    const float ldy = light.position.y - facePos->y;
                    const float ldz = light.position.z - facePos->z;
                    const float distSq = ldx * ldx + ldy * ldy + ldz * ldz;
                    if (light.range > 0.0f && distSq > light.rangeSq)
                        continue;
                    const float invDist = (distSq > 1e-8f)
                                              ? FastMath::fastInvSqrt(distSq)
                                              : 0.0f;
                    const float NdotL = (ldx * nx + ldy * ny + ldz * nz) * invDist;
                    const float diff = smoothPositive(NdotL + p.diffuseWrap,
                                                      DIFFUSE_SMOOTH_EPS) *
                                       diffScale;
                    const float atten = light.intensity *
                        ((light.range > 0.0f && distSq > 1e-8f)
                             ? FastMath::fastReciprocal(1.0f + distSq * light.invRangeSq)
                             : 1.0f);
                    diffR += diff * atten * light.cachedR;
                    diffG += diff * atten * light.cachedG;
                    diffB += diff * atten * light.cachedB;
                }
            }

            outR = baseR * diffR;]=]
            content "${content}")
        # Only LIGHT_POINT needs a sample position, and a directional-only scene is the
        # common case, so the centroid is built only when the light list actually holds a
        # point light. The scan exits on the first hit, and the light list is at most five
        # entries, so the guard is cheaper than the centroid it skips. Pixels cannot change:
        # facePos stays null exactly when the shading loop would never have read it.
        string(REPLACE [=[            calculateLambert(normal, lights, lightCount,
                             baseR, baseG, baseB,
                             outR, outG, outB);]=]
            [=[            const Vector3 *facePos = nullptr;
            Vector3 faceCenter;
            for (int lightIndex = 0; lightIndex < lightCount; ++lightIndex)
            {
                if (lights[lightIndex].type != LIGHT_POINT)
                    continue;
                faceCenter = Vector3((v0.x + v1.x + v2.x) * (1.0f / 3.0f),
                                     (v0.y + v1.y + v2.y) * (1.0f / 3.0f),
                                     (v0.z + v1.z + v2.z) * (1.0f / 3.0f));
                facePos = &faceCenter;
                break;
            }
            calculateLambert(normal, lights, lightCount,
                             baseR, baseG, baseB,
                             outR, outG, outB, facePos);]=]
            content "${content}")
    elseif(relative STREQUAL "Rendering/Pipeline/Pipeline.cpp")
        # The single-colour Flat path shades once per instance; give the point
        # lights the instance centre so they reach this path too.
        string(REPLACE [=[                Shading::calculateLambert(worldNormal, localLights, localLightCount,
                                          instR, instG, instB,
                                          litR, litG, litB);]=]
            [=[                Shading::calculateLambert(worldNormal, localLights, localLightCount,
                                          instR, instG, instB,
                                          litR, litG, litB, &center);]=]
            content "${content}")
        string(REPLACE [=[            if (chunk.coneSin > 0)]=]
            [=[            if (instance->backfaceCullEnabled(r.getBackfaceCullingEnabled()) && chunk.coneSin > 0)]=]
            content "${content}")
        string(REPLACE [=[        const bool doBackfaceCull = backfaceCullingEnabled;]=]
            [=[        const bool doBackfaceCull = instance->backfaceCullEnabled(backfaceCullingEnabled);]=]
            content "${content}")
        string(REPLACE [=[        const bool lmActiveEarly = instance->hasActiveLightmap(bakedLightMode_);]=]
            [=[        const bool lmActiveEarly = effectiveMode != SHADING_UNLIT && instance->hasActiveLightmap(bakedLightMode_);]=]
            content "${content}")
        string(REPLACE [=[        const int localLightCount = lmActiveEarly]=]
            [=[        const int localLightCount = (lmActiveEarly || effectiveMode == SHADING_UNLIT)]=]
            content "${content}")
        string(REPLACE [=[        const bool needsWorldNormals = (effectiveMode != SHADING_FLAT);]=]
            [=[        const bool needsWorldNormals = (effectiveMode != SHADING_FLAT && effectiveMode != SHADING_UNLIT);]=]
            content "${content}")
        string(REPLACE [=[        const bool useProbes = usesProbes(instance);]=]
            [=[        const bool useProbes = effectiveMode != SHADING_UNLIT && usesProbes(instance);]=]
            content "${content}")
        string(REPLACE [=[                if (ctx.effectiveMode == SHADING_GOURAUD)]=]
            [=[                if (ctx.effectiveMode == SHADING_UNLIT)
                {
                    lr0 = lr1 = lr2 = faceR;
                    lg0 = lg1 = lg2 = faceG;
                    lb0 = lb1 = lb2 = faceB;
                }
                else if (ctx.effectiveMode == SHADING_GOURAUD)]=]
            content "${content}")
        string(REPLACE [=[                        ctx.fbConfig);]=]
            [=[                        ctx.fbConfig, ctx.instance->affineTextureMapping());]=]
            content "${content}")
        string(REPLACE [=[                                                                 *ctx.meshTexture, ctx.frameBuffer, ctx.zBuffer, ctx.fbConfig);]=]
            [=[                                                                 *ctx.meshTexture, ctx.frameBuffer, ctx.zBuffer, ctx.fbConfig,
                                                                 ctx.instance->affineTextureMapping());]=]
            content "${content}")
        string(REPLACE [=[            case SHADING_FLAT:
            {]=]
            [=[            case SHADING_UNLIT:
            case SHADING_FLAT:
            {]=]
            content "${content}")
        string(REPLACE [=[                if (unlikely(!MeshRenderer::drawTriangle3D_Preprojected(]=]
            [=[                bool uniform = ctx.useUniformColor;
                uint16_t uniformColor = ctx.uniformColor;
                if (ctx.effectiveMode == SHADING_UNLIT)
                {
                    // Unlit bypasses light selection, normals and all shading, but retains fog.
                    if (Rasterizer::g_fogState.enabled)
                    {
                        const Vector3 toCamera = camPos - v0;
                        const float distanceSq = toCamera.lengthSquared();
                        const float distance = distanceSq > 1e-8f ? distanceSq * FastMath::fastInvSqrt(distanceSq) : 0.0f;
                        Shading::applyFog(distance, prFaceR, prFaceG, prFaceB, prFaceR, prFaceG, prFaceB);
                    }
                    uniform = true;
                    uniformColor = Color::fromFloat(prFaceR, prFaceG, prFaceB).rgb565;
                }
                if (unlikely(!MeshRenderer::drawTriangle3D_Preprojected(]=]
            content "${content}")
        string(REPLACE [=[                        ctx.useUniformColor, ctx.uniformColor)))]=]
            [=[                        uniform, uniformColor)))]=]
            content "${content}")
        string(REPLACE [=[            if (partiallyClipped || ctx.effectiveTextured || ctx.lmActive ||]=]
            [=[            if (partiallyClipped || (ctx.effectiveTextured && !ctx.instance->affineTextureMapping()) || ctx.lmActive ||]=]
            content "${content}")
    elseif(relative STREQUAL "Rendering/Pipeline/Rasterizer/Textured.hpp")
        string(REPLACE [=[                                                             const DisplayConfig &config)
        {]=]
            [=[                                                             const DisplayConfig &config,
                                                             bool affine = false)
        {
            auto drawMapped = [&]<bool Affine>() -> bool
            {]=]
            content "${content}")
        string(REPLACE [=[const float q0 = FastMath::fastReciprocal(w0);]=]
            [=[const float q0 = Affine ? 1.0f : FastMath::fastReciprocal(w0);]=]
            content "${content}")
        string(REPLACE [=[const float q1 = FastMath::fastReciprocal(w1);]=]
            [=[const float q1 = Affine ? 1.0f : FastMath::fastReciprocal(w1);]=]
            content "${content}")
        string(REPLACE [=[const float q2 = FastMath::fastReciprocal(w2);]=]
            [=[const float q2 = Affine ? 1.0f : FastMath::fastReciprocal(w2);]=]
            content "${content}")
        string(REPLACE [=[float w_start = FastMath::fastReciprocal(q);]=]
            [=[float w_start = Affine ? 1.0f : FastMath::fastReciprocal(q);]=]
            content "${content}")
        string(REPLACE [=[const float next_w = FastMath::fastReciprocal(next_q);]=]
            [=[const float next_w = Affine ? 1.0f : FastMath::fastReciprocal(next_q);]=]
            content "${content}")
        string(REPLACE [=[const float inv_step = likely(step == 16) ? 0.0625f : FastMath::fastReciprocal(static_cast<float>(step));]=]
            [=[const float inv_step = Affine ? 0.0f : (likely(step == 16) ? 0.0625f : FastMath::fastReciprocal(static_cast<float>(step)));]=]
            content "${content}")
        string(REPLACE [=[const float du = (next_u - u) * inv_step;]=]
            [=[const float du = Affine ? du_over_z_dx : (next_u - u) * inv_step;]=]
            content "${content}")
        string(REPLACE [=[const float dv = (next_v - v) * inv_step;]=]
            [=[const float dv = Affine ? dv_over_z_dx : (next_v - v) * inv_step;]=]
            content "${content}")
        string(REPLACE [=[const float inv_q = FastMath::fastReciprocal(q);]=]
            [=[const float inv_q = Affine ? 1.0f : FastMath::fastReciprocal(q);]=]
            content "${content}")
        string(REPLACE [=[            return true;
        }

    }
}]=]
            [=[            return true;
            };
            // Select once per triangle. The affine specialization eliminates q
            // reciprocals and perspective correction while sharing coverage/depth.
            return affine ? drawMapped.template operator()<true>() : drawMapped.template operator()<false>();
        }

    }
}]=]
            content "${content}")
    endif()
    string(SHA256 patched_hash "${content}")
    if(NOT patched_hash STREQUAL output_hash)
        message(FATAL_ERROR "Blit3D versioned render mode patch failed for ${relative}; normalized SHA256=${patched_hash}")
    endif()
    # Dependencies.cmake copies only changed final bytes to compiler inputs.
    file(WRITE "${source}" "${content}")
endfunction()

blit3d_adapt_render_modes("Geometry/Instance.hpp"
    e74e9f946d63a68a135a73cd03b2ea5e57aa4557176bff32c528bdbc690b1acc
    0d7ed9020eff3f047c78c57c9c5e714b0e3d45900a705cd62166cc1bbb4b6df4)
blit3d_adapt_render_modes("Rendering/Pipeline/Shading.hpp"
    4044dd5653dd0a7f68ea9717fe3d7adf00ba228afc09345369810606401f5002
    e8b3a98e64a522b2b9fd8237602ffbdb542da1e0906eb0c03fa57032b3b9eb0f)
blit3d_adapt_render_modes("Rendering/Pipeline/Pipeline.cpp"
    9bf09c3670b60598fbef6b9106df0ea147efa49152d1cde2fa345dc358dca564
    86e7d8ce0b1a44cbc29b669ccec41bd49f153a7713444d97280c4a8f05070cea)
blit3d_adapt_render_modes("Rendering/Pipeline/Rasterizer/Textured.hpp"
    8f8e4831e83a7731cf9c9c4aaf5e44306fb6309c298232af66cda0ddde2a4496
    901c24620af3c361c8372fe0bbb4d5384deeca96ffb70358e79a93cfd3481574)
