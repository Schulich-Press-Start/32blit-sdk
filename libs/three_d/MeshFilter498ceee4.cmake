# Pip3D 498ceee4 patch: upstream has no per-instance texture filter.
# When the Pip3D pin changes, re-check the bug upstream, then re-derive the patch and its SHA256 pins (docs/3DPerformance.md).
# Optional per-instance mesh sampling, composed after RenderModes498ceee4.
# Normalize and pin both sides; only private staging is changed.
function(blit3d_adapt_mesh_filter relative expected_hash output_hash)
    set(source "${blit3d_patched_include}/${relative}")
    if(relative STREQUAL "Rendering/Resources/Texture.hpp")
        set(source "${blit3d_pip_root}/${relative}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    endif()
    file(READ "${source}" content)
    string(REPLACE "\r\n" "\n" content "${content}")
    string(SHA256 source_hash "${content}")
    if(NOT source_hash STREQUAL expected_hash)
        message(FATAL_ERROR "Blit3D mesh filter requires pinned ${relative}; normalized SHA256=${source_hash}")
    endif()
    if(relative STREQUAL "Geometry/Instance.hpp")
        string(REPLACE [=[        PIP3D_FORCE_INLINE void setAffineTextureMapping(bool enabled)]=]
            [=[        PIP3D_FORCE_INLINE void setPixelArtSampling(bool enabled) noexcept
        {
            pixelArtSampling_ = enabled;
        }
        [[nodiscard]] PIP3D_FORCE_INLINE bool pixelArtSampling() const noexcept
        {
            return pixelArtSampling_;
        }
        PIP3D_FORCE_INLINE void setAffineTextureMapping(bool enabled)]=]
            content "${content}")
        string(REPLACE [=[        bool affineTextureMapping_ = false;]=]
            [=[        bool affineTextureMapping_ = false;
        bool pixelArtSampling_ = false;]=]
            content "${content}")
    elseif(relative STREQUAL "Rendering/Pipeline/Pipeline.cpp")
        string(REPLACE [=[ctx.instance->affineTextureMapping());]=]
            [=[ctx.instance->affineTextureMapping(), ctx.instance->pixelArtSampling());]=]
            content "${content}")
    elseif(relative STREQUAL "Rendering/Pipeline/Rasterizer/Textured.hpp")
        # Filtered UVs use float throughout; do not evaluate unused 16.16 casts
        # that could overflow for otherwise valid repeated mesh coordinates.
        string(REPLACE [=[static_cast<int32_t>(u * 65536.0f)]=]
            [=[(PixelArt ? 0 : static_cast<int32_t>(u * 65536.0f))]=]
            content "${content}")
        string(REPLACE [=[static_cast<int32_t>(v * 65536.0f)]=]
            [=[(PixelArt ? 0 : static_cast<int32_t>(v * 65536.0f))]=]
            content "${content}")
        string(REPLACE [=[static_cast<int32_t>(du * 65536.0f)]=]
            [=[(PixelArt ? 0 : static_cast<int32_t>(du * 65536.0f))]=]
            content "${content}")
        string(REPLACE [=[static_cast<int32_t>(dv * 65536.0f)]=]
            [=[(PixelArt ? 0 : static_cast<int32_t>(dv * 65536.0f))]=]
            content "${content}")
        string(REPLACE [=[#include "BlitRasterMath.hpp"]=]
            [=[#include "BlitRasterMath.hpp"
#include "BlitPixelArtSampling.hpp"]=]
            content "${content}")
        string(REPLACE [=[bool affine = false)]=]
            [=[bool affine = false, bool pixelArtSampling = false)]=]
            content "${content}")
        string(REPLACE [=[auto drawMapped = [&]<bool Affine>() -> bool]=]
            [=[auto drawMapped = [&]<bool Affine, bool PixelArt>() -> bool]=]
            content "${content}")
        # GCC can retain captured row products inside the pixel loop after depth
        # stores. Keep explicit row values and the original left grouping when
        # re-porting; perspective division and footprint evaluation stay per pixel.
        string(REPLACE [=[                const float dy_factor = (static_cast<float>(y) + 0.5f - y2);]=]
            [=[                const float dy_factor = (static_cast<float>(y) + 0.5f - y2);
                const float pixelArtRowQ = PixelArt ? q2 + dy_factor * dq_dy : 0.0f;
                const float pixelArtRowU = PixelArt ? u_over_z2 + dy_factor * du_over_z_dy : 0.0f;
                const float pixelArtRowV = PixelArt ? v_over_z2 + dy_factor * dv_over_z_dy : 0.0f;]=]
            content "${content}")
        string(REPLACE [=[                        const uint32_t tu = (static_cast<uint32_t>(u_fixed >> (16 + ush))) & tmu;
                        const uint32_t tv = (static_cast<uint32_t>(v_fixed >> (16 + ush))) & tmv;
                        return td[(tv << tsh) | tu];]=]
            [=[                        if constexpr (PixelArt)
                        {
                            // Evaluate UV/w at this pixel, not a 16-pixel chunk's linear
                            // approximation: subpixel edge bands must not jump at chunk resets.
                            const float px = static_cast<float>(px_x) + 0.5f - x2;
                            const float sampleQ = pixelArtRowQ + px * dq_dx;
                            const float invQ = Affine ? 1.0f : 1.0f / sampleQ;
                            const float sampleU = (pixelArtRowU + px * du_over_z_dx) * invQ;
                            const float sampleV = (pixelArtRowV + px * dv_over_z_dx) * invQ;
                            const float mipScale = 1.0f / static_cast<float>(1u << ush);
                            const float footprintU = std::clamp(
                                (fabsf((du_over_z_dx - sampleU * dq_dx) * invQ) +
                                 fabsf((du_over_z_dy - sampleU * dq_dy) * invQ)) * mipScale, 1e-6f, 1.0f);
                            const float footprintV = std::clamp(
                                (fabsf((dv_over_z_dx - sampleV * dq_dx) * invQ) +
                                 fabsf((dv_over_z_dy - sampleV * dq_dy) * invQ)) * mipScale, 1e-6f, 1.0f);
                            return sdk::pixel_art_detail::sample_wrapped(
                                td, tmu, tmv, sampleU * mipScale, sampleV * mipScale, footprintU, footprintV).color;
                        }
                        else
                        {
                            const uint32_t tu = (static_cast<uint32_t>(u_fixed >> (16 + ush))) & tmu;
                            const uint32_t tv = (static_cast<uint32_t>(v_fixed >> (16 + ush))) & tmv;
                            return td[(tv << tsh) | tu];
                        }]=]
            content "${content}")
        string(REPLACE [=[            return affine ? drawMapped.template operator()<true>() : drawMapped.template operator()<false>();]=]
            [=[            if (pixelArtSampling)
                return affine ? drawMapped.template operator()<true, true>() : drawMapped.template operator()<false, true>();
            return affine ? drawMapped.template operator()<true, false>() : drawMapped.template operator()<false, false>();]=]
            content "${content}")
    elseif(relative STREQUAL "Rendering/Resources/Texture.hpp")
        # Native assets use shiftV=0 to mean square. SDK texture uploads carry
        # actual dimensions and must distinguish a one-row texture from square.
        string(REPLACE [=[        uint8_t mipCount = 0;]=]
            [=[        uint8_t mipCount = 0;
        bool explicitHeight = false;]=]
            content "${content}")
        string(REPLACE [=[return (shiftV == 0) ? shiftU : shiftV;]=]
            [=[return explicitHeight ? shiftV : ((shiftV == 0) ? shiftU : shiftV);]=]
            content "${content}")
        string(REPLACE [=[const uint8_t sv = (shiftV == 0) ? shiftU : shiftV;]=]
            [=[const uint8_t sv = vShift();]=]
            content "${content}")
    endif()
    string(SHA256 patched_hash "${content}")
    if(NOT patched_hash STREQUAL output_hash)
        message(FATAL_ERROR "Blit3D versioned mesh filter patch failed for ${relative}; normalized SHA256=${patched_hash}")
    endif()
    # Dependencies.cmake preserves copy-if-different for final compiler inputs.
    set(output "${blit3d_patched_include}/${relative}")
    get_filename_component(output_directory "${output}" DIRECTORY)
    file(MAKE_DIRECTORY "${output_directory}")
    file(WRITE "${output}" "${content}")
endfunction()

blit3d_adapt_mesh_filter("Geometry/Instance.hpp"
    0d7ed9020eff3f047c78c57c9c5e714b0e3d45900a705cd62166cc1bbb4b6df4
    260f40d4cffa0d05ed65222382f4649ccee07167abdc8507346101110edb5ff4)
blit3d_adapt_mesh_filter("Rendering/Pipeline/Pipeline.cpp"
    3222b38f0d2cbd91869bfb44b98044691d421fcf077f543da5c202a0bb58ed3e
    76f0e88e8e5616d8d3c961562bc3f425fae810a68683b02f3f52884038a6cf2b)
blit3d_adapt_mesh_filter("Rendering/Pipeline/Rasterizer/Textured.hpp"
    901c24620af3c361c8372fe0bbb4d5384deeca96ffb70358e79a93cfd3481574
    cb3e7fc268c5f923e506a9e779b0235621f1a9b9e4e40499ff204a4942684701)
blit3d_adapt_mesh_filter("Rendering/Resources/Texture.hpp"
    03573ed7cf68febdcc617a6f4d8d06ae3356f55a3b64b69118575b1d6f7f8c04
    3b14a7426d9cb9f0b05b9d20ff5eb97445f7001f7c293c4ec0e1242af1f6275c)
