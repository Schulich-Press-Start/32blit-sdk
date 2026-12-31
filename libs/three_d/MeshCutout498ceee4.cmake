# SDK cutout coverage for Pip3D 498ceee4. Keep the opaque fast span unchanged.
function(blit3d_stage_cutout)
    set(texture "${blit3d_patched_include}/Rendering/Resources/Texture.hpp")
    file(READ "${texture}" content)
    blit3d_require_perspective_hash("${content}" 3b14a7426d9cb9f0b05b9d20ff5eb97445f7001f7c293c4ec0e1242af1f6275c "mesh cutout Texture.hpp input")
    string(REPLACE "        bool explicitHeight = false;" "        bool explicitHeight = false;\n        const uint8_t *coverage = nullptr;" content "${content}")
    file(WRITE "${texture}" "${content}")

    set(shader "${blit3d_patched_include}/Rendering/Pipeline/Rasterizer/Textured.hpp")
    file(READ "${shader}" content)
    blit3d_require_perspective_hash("${content}" 845f42f3ce2eca2823b9402a185de10be1fca2b809bc2b6d2a4aceca6f6baf67 "mesh cutout Textured.hpp input")
    string(REPLACE "<bool Simple, bool Flat>" "<bool Simple, bool Flat, bool Cutout = false>" content "${content}")
    string(REPLACE "operator()<Simple, Flat>" "operator()<Simple, Flat, Cutout>" content "${content}")
    string(REPLACE [=[                    p->textured_row(unsigned(count),Simple && !PixelArt,Flat,Affine,PixelArt);]=]
        [=[                {
                    p->textured_row(unsigned(count),Simple && !PixelArt,Flat,Affine,PixelArt);
                    if constexpr (Cutout) p->cutout_row(unsigned(count),Simple);
                }]=] content "${content}")
    # The cutout fallback evaluates Perspective exactly even at constant q.
    # Only Affine cutouts can switch to fixed addresses without changing texels.
    string(REPLACE "if (Simple && !Affine && dq_dx != 0.0f)"
        "if (Simple && !Affine && (Cutout || dq_dx != 0.0f))" content "${content}")
    string(REPLACE [=[                                p->textured_chunk(depth,unsigned(step),z_val,z_step,!Flat && sdk::textured_span_detail::selected_neon);
#endif
                            sdk::mapped_span_detail::draw_with_addresses<Flat>]=]
        [=[                                p->textured_chunk(depth,unsigned(step),z_val,z_step,!Cutout && sdk::textured_span_detail::selected_neon);
#endif
                            if constexpr (Cutout)
                                sdk::mapped_span_detail::draw_cutout<Flat>(depth,pixels,step,state,steps,
                                    {texData,texShiftU,texMaskU,texMaskV},{flatRw,flatGw,flatBw},mapping,tex.coverage);
                            else
                                sdk::mapped_span_detail::draw_with_addresses<Flat>]=] content "${content}")
    string(REPLACE "p->textured_chunk(zb,unsigned(step),z_val,z_step,sdk::textured_span_detail::selected_neon);"
        "p->textured_chunk(zb,unsigned(step),z_val,z_step,!Cutout && sdk::textured_span_detail::selected_neon);" content "${content}")
    string(REPLACE [=[                        sdk::textured_span_detail::draw_selected<Flat>(depth, pixels, step, state, steps,
                            {texData, texShiftU, texMaskU, texMaskV}, {flatRw, flatGw, flatBw});]=]
        [=[                        if constexpr (Cutout)
                        {
                            const sdk::textured_span_detail::Texture texture{texData, texShiftU, texMaskU, texMaskV};
                            sdk::mapped_span_detail::FixedAddresses mapping{state,steps,texture};
                            sdk::mapped_span_detail::draw_cutout<Flat>(depth,pixels,step,state,steps,
                                texture,{flatRw,flatGw,flatBw},mapping,tex.coverage);
                        }
                        else
                            sdk::textured_span_detail::draw_selected<Flat>(depth, pixels, step, state, steps,
                                {texData, texShiftU, texMaskU, texMaskV}, {flatRw, flatGw, flatBw});]=] content "${content}")
    string(REPLACE "auto fetchTexel = [&](int16_t px_x) -> uint16_t" "auto fetchTexel = [&](int16_t px_x) -> sdk::pixel_art_detail::Sample" content "${content}")
    string(REPLACE "td, tmu, tmv, sampleU * mipScale, sampleV * mipScale, footprintU, footprintV).color;"
        "td, tmu, tmv, sampleU * mipScale, sampleV * mipScale, footprintU, footprintV, Cutout ? tex.coverage : nullptr);" content "${content}")
    string(REPLACE "                                return td[(tv << tsh) | tu];" [=[                                const uint32_t index = (tv << tsh) | tu;
                                return {td[index], Cutout ? tex.coverage[index] : uint8_t(255)};]=] content "${content}")
    string(REPLACE "const uint16_t d = static_cast<uint16_t>(z_val >> 14);"
        "const uint16_t d = sdk::textured_span_detail::depth_value(z_val);" content "${content}")
    string(REPLACE [=[                                *zb = d;
                                const uint16_t texColor = fetchTexel(cur_x + i);]=]
        [=[                                const auto texel = fetchTexel(cur_x + i);
                                if (!Cutout || texel.alpha >= 128)
                                {
                                    *zb = d;
                                    const uint16_t texColor = texel.color;]=] content "${content}")
    # Wrap the original lighting body. Leave the loop increments outside the check.
    string(FIND "${content}" "                                uint16_t litColor;" first)
    string(FIND "${content}" "\n                            }\n                            z_val += z_step;" last)
    math(EXPR block_size "${last} - ${first}")
    string(SUBSTRING "${content}" ${first} ${block_size} shade)
    string(REPLACE "\n" "\n    " indented "${shade}")
    string(REPLACE "${shade}" "    ${indented}\n                                }" content "${content}")
    string(REPLACE [=[            if (!hasMipmaps && !fogEnabled)
            {
                if (flatLight) drawRows.template operator()<true, true>();]=]
        [=[            if (tex.coverage)
            {
                // SDK coverage has only a base level. Leave fog and PixelArt on their general path.
                if (!PixelArt && !hasMipmaps && !fogEnabled)
                {
                    if (flatLight) drawRows.template operator()<true, true, true>();
                    else drawRows.template operator()<true, false, true>();
                }
                else if (flatLight) drawRows.template operator()<false, true, true>();
                else drawRows.template operator()<false, false, true>();
            }
            else if (!hasMipmaps && !fogEnabled)
            {
                if (flatLight) drawRows.template operator()<true, true>();]=] content "${content}")
    file(WRITE "${shader}" "${content}")
endfunction()
blit3d_stage_cutout()
