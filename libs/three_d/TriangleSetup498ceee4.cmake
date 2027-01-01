# Pip3D 498ceee4 patch: upstream spends more on setting up a small triangle than on its pixels.
# When the Pip3D pin changes, re-derive every block below; each must match exactly once.
# Include last: these blocks edit the sources as every other overlay left them.
set(blit3d_textured_raster "${blit3d_patched_include}/Rendering/Pipeline/Rasterizer/Textured.hpp")
set(blit3d_lightmap_raster "${blit3d_patched_include}/Rendering/Pipeline/Rasterizer/Lightmap.hpp")

# Rows come from BlitRasterMath.hpp, which walks both edges in one NEON register.
file(READ "${blit3d_textured_raster}" content)
string(FIND "${content}" "            template <typename SpanFn>\n" rows_begin)
string(FIND "${content}" "        }\n\n        PIP3D_HOT inline bool IRAM_ATTR fillTriangleTextured(" rows_end)
if(rows_begin EQUAL -1 OR rows_end LESS rows_begin)
    message(FATAL_ERROR "Blit3D triangle setup: upstream row loop not found")
endif()
string(SUBSTRING "${content}" 0 ${rows_begin} before_rows)
string(SUBSTRING "${content}" ${rows_end} -1 after_rows)
set(content "${before_rows}${after_rows}")
blit3d_replace_once(content "detail::rasterizeTriangleRows(" "::sdk::raster_detail::rasterize_rows(" "textured rows")
file(WRITE "${blit3d_textured_raster}" "${content}")

file(READ "${blit3d_lightmap_raster}" content)
blit3d_replace_once(content "detail::rasterizeTriangleRows(" "::sdk::raster_detail::rasterize_rows(" "lightmap rows")
file(WRITE "${blit3d_lightmap_raster}" "${content}")
