# Pip3D 498ceee4 patch: upstream renderer state is shared between render threads.
# When the Pip3D pin changes, re-check the bug upstream, then re-derive the patch and its SHA256 pins (docs/3DPerformance.md).
# Private render-state isolation for Pip3D 498ceee4. Include after the
# shader, projection, affine, physics and shadow adaptations. Every input and
# output is pinned as normalized LF text; vendor checkouts remain untouched.
configure_file("${CMAKE_CURRENT_LIST_DIR}/render_thread_state.hpp"
    "${blit3d_patched_include}/BlitRenderThreadState.hpp" COPYONLY)

function(blit3d_adapt_render_threads relative expected_hash output_hash)
    set(source "${blit3d_pip_root}/${relative}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    if(relative STREQUAL "Geometry/Instance.hpp" OR
       relative STREQUAL "Rendering/Pipeline/Pipeline.cpp" OR
       relative STREQUAL "Rendering/Pipeline/Rasterizer/Textured.hpp" OR
       relative STREQUAL "Rendering/Renderer.cpp")
        set(source "${blit3d_patched_include}/${relative}")
    endif()
    file(READ "${source}" content)
    string(REPLACE "\r\n" "\n" content "${content}")
    string(SHA256 source_hash "${content}")
    if(NOT source_hash STREQUAL expected_hash)
        message(FATAL_ERROR "Blit3D render threads require pinned ${relative}; normalized SHA256=${source_hash}")
    endif()

    if(relative STREQUAL "Core/Platform.hpp")
        string(REPLACE "#include \"Config.hpp\""
            "#include \"Core/Config.hpp\"\n#include \"BlitRenderThreadState.hpp\""
            content "${content}")
        foreach(declaration IN ITEMS "int16_t g_bandOffsetY" "int16_t g_bandHeight"
                "uint32_t g_frameStamp" "float g_wBufferScale" "float g_wBufferInvScale")
            string(REPLACE "inline ${declaration}" "inline BLIT3D_RENDER_LOCAL ${declaration}"
                content "${content}")
        endforeach()
    elseif(relative STREQUAL "Rendering/Lighting/Fog.hpp")
        foreach(declaration IN ITEMS "FogState g_fogState" "bool g_mipmapsEnabled"
                "float g_mipmapBias" "float g_ambientScale" "float g_exposureScale" "FogLut g_fogLut")
            string(REPLACE "inline ${declaration}" "inline BLIT3D_RENDER_LOCAL ${declaration}"
                content "${content}")
        endforeach()
    elseif(relative STREQUAL "Rendering/Lighting/Baked.hpp")
        foreach(declaration IN ITEMS "BakedLightState g_bakedState"
                "uint32_t g_bakedStateVersion" "uint32_t g_bakedStateKey")
            string(REPLACE "inline ${declaration}" "inline BLIT3D_RENDER_LOCAL ${declaration}"
                content "${content}")
        endforeach()
    elseif(relative STREQUAL "Rendering/Pipeline/Culling.hpp")
        foreach(declaration IN ITEMS "float g_projScale" "float g_lastFov" "uint16_t g_lastVpH")
            string(REPLACE "inline ${declaration}" "inline BLIT3D_RENDER_LOCAL ${declaration}"
                content "${content}")
        endforeach()
    elseif(relative STREQUAL "Rendering/Pipeline/Shading.hpp")
        foreach(declaration IN ITEMS "float specLUT" "ShadingParams g_params" "bool g_lutReady")
            string(REPLACE "inline static ${declaration}" "inline static BLIT3D_RENDER_LOCAL ${declaration}"
                content "${content}")
        endforeach()
    elseif(relative STREQUAL "Rendering/Pipeline/Telemetry.hpp")
        string(REPLACE "inline DrawTelemetry g_drawTelemetry"
            "inline BLIT3D_RENDER_LOCAL DrawTelemetry g_drawTelemetry" content "${content}")
    elseif(relative STREQUAL "Rendering/Buffers/FrameBuffer.hpp")
        foreach(declaration IN ITEMS "uint32_t s_dr32" "uint32_t s_dg32" "bool s_ditherInit")
            string(REPLACE "static ${declaration}" "static BLIT3D_RENDER_LOCAL ${declaration}"
                content "${content}")
        endforeach()
    elseif(relative STREQUAL "Rendering/UI/HUD.hpp")
        string(REPLACE "#include \"Font.hpp\"" "#include \"Rendering/UI/Font.hpp\""
            content "${content}")
        string(REPLACE "static AutoColorState slots"
            "static BLIT3D_RENDER_LOCAL AutoColorState slots" content "${content}")
    elseif(relative STREQUAL "Rendering/Pipeline/Rasterizer/Textured.hpp")
        string(REPLACE "inline MipTable g_mipTableCache"
            "inline BLIT3D_RENDER_LOCAL MipTable g_mipTableCache" content "${content}")
    elseif(relative STREQUAL "Rendering/Renderer.cpp")
        string(REPLACE "static uint32_t diagnosticFrameCount"
            "static BLIT3D_RENDER_LOCAL uint32_t diagnosticFrameCount" content "${content}")
    elseif(relative STREQUAL "Geometry/Instance.hpp")
        string(REPLACE "        PIP3D_FORCE_INLINE Mesh *getMesh() const { return sourceMesh; }"
            [=[        PIP3D_FORCE_INLINE Mesh *getMesh() const { return sourceMesh; }
        PIP3D_FORCE_INLINE void setTextureOverride(const Texture *texture) noexcept
        {
            textureOverride_ = texture;
            stateFlags |= kFlagTextureOverride;
        }
        [[nodiscard]] PIP3D_FORCE_INLINE bool hasTextureOverride() const noexcept
        {
            return (stateFlags & kFlagTextureOverride) != 0;
        }
        [[nodiscard]] PIP3D_FORCE_INLINE const Texture *getTexture() const noexcept
        {
            return hasTextureOverride() ? textureOverride_ : (sourceMesh ? sourceMesh->getTexture() : nullptr);
        }]=] content "${content}")
        string(REPLACE "        static constexpr uint8_t kFlagVisible = 0x10;"
            "        static constexpr uint8_t kFlagTextureOverride = 0x01;\n        static constexpr uint8_t kFlagVisible = 0x10;"
            content "${content}")
        string(REPLACE "        Mesh *sourceMesh;"
            "        Mesh *sourceMesh;\n        const Texture *textureOverride_ = nullptr;" content "${content}")
    elseif(relative STREQUAL "Rendering/Pipeline/Pipeline.cpp")
        string(REPLACE "        const bool isTextured = mesh->isTextured();\n" "" content "${content}")
        string(REPLACE "const Texture *meshTexture = isTextured ? mesh->getTexture() : nullptr;"
            "const Texture *meshTexture = instance->getTexture();" content "${content}")
        string(REPLACE "if (!meshTexture && mesh->wantsTexture())"
            "if (!meshTexture && !instance->hasTextureOverride() && mesh->wantsTexture())" content "${content}")
    endif()

    string(SHA256 patched_hash "${content}")
    if(NOT patched_hash STREQUAL output_hash)
        message(FATAL_ERROR "Blit3D versioned render thread patch failed for ${relative}; normalized SHA256=${patched_hash}")
    endif()
    set(output "${blit3d_patched_include}/${relative}")
    get_filename_component(output_directory "${output}" DIRECTORY)
    file(MAKE_DIRECTORY "${output_directory}")
    if(EXISTS "${output}")
        file(READ "${output}" existing)
        if(existing STREQUAL content)
            return()
        endif()
    endif()
    file(WRITE "${output}" "${content}")
endfunction()

blit3d_adapt_render_threads("Core/Platform.hpp"
    d5fb734a5c23f9afe9d2f00b400e5541b8a79c7b040d7445b55f724190b23645
    bdf498fbc93a5b48369687dcece867a3bd8af081a59e37908a553cbfcc9c5160)
blit3d_adapt_render_threads("Rendering/Lighting/Fog.hpp"
    6cda21b00464898efe267d9290c885a809b370b2a5511a8a80ca759c1564c852
    6f35c1944fc7c6cb1959415f65eecad400e85bbfb17dc1e3dea3853e5ecb2cd0)
blit3d_adapt_render_threads("Rendering/Lighting/Baked.hpp"
    0cd4e1248ec4eb0e1b5b66c8dbca9f0d3c7414572847f15f258d4215679246e6
    acc43652988b63a1aa3e6a515c367ab830a02ea8d802ca29f323ae9ff59ea58c)
blit3d_adapt_render_threads("Rendering/Pipeline/Culling.hpp"
    7a04de83da5e894455d844089c965aa257bbb1764fe1221b4e6c866b39ca0b4b
    326c118ca0accd585353ab77793d2f59cf57d91771c768955d6017130db26205)
blit3d_adapt_render_threads("Rendering/Pipeline/Shading.hpp"
    9cbb21e4146566f1b3da38453304aa1536603b5ef9105bade432405f77925d31
    4044dd5653dd0a7f68ea9717fe3d7adf00ba228afc09345369810606401f5002)
blit3d_adapt_render_threads("Rendering/Pipeline/Telemetry.hpp"
    ee9142313122ea555a7751f60178282cf913672f3c2a1cd8bdd5363096e3a7e5
    fb8f4efe102b6939d36ba3b87ca06fca0372b52105bf574a0c65cd17d37eb67e)
blit3d_adapt_render_threads("Rendering/Buffers/FrameBuffer.hpp"
    8b2f2ce76af0c931d733e1e3939d43e7d415b58b234a499c8bfeef40503e8fea
    d5e196de93b42427e39fa63372b02bbd734293167656de6f1782be2b15559c99)
blit3d_adapt_render_threads("Rendering/UI/HUD.hpp"
    7ce611f52bf6dc5f8fc6976978a7d02a6557f22dd7e1b596551e55700a45f57f
    edd8e9b502fd7ed3cecee13951aa3a82ca4dbbdc3e107e80239b51f76f20f817)
# MeshDraw.hpp's local quoted Shading.hpp must resolve to the same private copy
# used by Renderer.cpp and Pipeline.cpp, rather than reintroducing shared state.
blit3d_adapt_render_threads("Rendering/Pipeline/MeshDraw.hpp"
    9c45b47358cf4eb19f13c947aef9eeb2fc25dc7dc6ad59a49f8098660aeb6ff6
    9c45b47358cf4eb19f13c947aef9eeb2fc25dc7dc6ad59a49f8098660aeb6ff6)
blit3d_adapt_render_threads("Rendering/Pipeline/Rasterizer/Textured.hpp"
    aa4d4255eb998986895552bfa7c37916a2b3ae084f84e21a33661fbedacf3bfb
    8f8e4831e83a7731cf9c9c4aaf5e44306fb6309c298232af66cda0ddde2a4496)
blit3d_adapt_render_threads("Rendering/Renderer.cpp"
    a6710d0e40f6698374137a1836e6878b7c70fa6e3a754478a8500c4a5b39db8e
    ee7c80ce751c994a5351a218aecb2d3d2d0cb40fc7426b669e7e790f68857558)
blit3d_adapt_render_threads("Geometry/Instance.hpp"
    0f8e1c8b0e4f6c2d9430f0dd0714d579195170c082fc9397a2d95daa283ad95b
    e74e9f946d63a68a135a73cd03b2ea5e57aa4557176bff32c528bdbc690b1acc)
blit3d_adapt_render_threads("Rendering/Pipeline/Pipeline.cpp"
    520ef0d5862d566d8891a14beaba9351817d1a6ef674c877cd3f8c4edc291baf
    9bf09c3670b60598fbef6b9106df0ea147efa49152d1cde2fa345dc358dca564)
