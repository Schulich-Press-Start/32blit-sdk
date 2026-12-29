# Pip3D 498ceee4 patch: upstream projection ignores the fixed render buffer and aspect overrides.
# When the Pip3D pin changes, re-check the bug upstream, then re-derive the patch and its SHA256 pins (docs/3DPerformance.md).
# Private fixed-buffer projection adaptation for Pip3D 498ceee4b8a5f0384d6d6cf3e2508d288dc47393.
# Source identity and patched outputs are pinned as normalized LF text. Reject
# dependency drift rather than applying a plausible patch to a different revision.
# Renderer.cpp and the unchanged Effects.cpp must live beside the adapted header:
# both use a local quoted Renderer.hpp include that include-directory order cannot override.
function(blit3d_adapt_projection_source relative upstream_hash output_hash)
    set(source "${blit3d_pip_root}/${relative}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    file(READ "${source}" content)
    string(REPLACE "\r\n" "\n" content "${content}")
    string(SHA256 source_hash "${content}")
    if(NOT source_hash STREQUAL upstream_hash)
        message(FATAL_ERROR "Blit3D projection adaptation requires pinned Pip3D ${relative}; found normalized SHA256=${source_hash}")
    endif()
    if(relative STREQUAL "Rendering/Renderer.hpp")
        string(REPLACE
            [=[        bool viewProjMatrixDirty;]=]
            [=[        bool viewProjMatrixDirty;

        // Projection aspect is independent of fixed raster dimensions; zero uses the profile.
        float projectionAspectRatio_ = 0.0f;]=]
            content "${content}")
        string(REPLACE
            [=[            const float aspect = static_cast<float>(viewport.width) /
                                 static_cast<float>(viewport.height);]=]
            [=[            const float aspect = projectionAspectRatio_ > 0.0f
                                     ? projectionAspectRatio_
                                     : static_cast<float>(viewport.width) /
                                           static_cast<float>(viewport.height);]=]
            content "${content}")
        string(REPLACE
            [=[        Camera &getCamera();]=]
            [=[        Camera &getCamera();

        // The SDK validates the aspect before committing camera state. No buffers change.
        void setProjectionAspectRatio(float aspect) noexcept
        {
            if (projectionAspectRatio_ == aspect)
                return;
            projectionAspectRatio_ = aspect;
            viewProjMatrixDirty = true;
            hfovCacheValid_ = false;
        }]=]
            content "${content}")
        string(REPLACE
            [=[        size_t buildBandCullList(const MeshInstance *const *instances, size_t count,
                                 BandCullItem *outItems);]=]
            [=[        size_t buildBandCullList(const MeshInstance *const *instances, size_t count,
                                 BandCullItem *outItems);

        // Requires beginFrameBand(0) or prepareFrameState with unchanged camera state.
        // Preserves input order and writes at most count items without allocation.
        size_t buildPreparedBandCullList(const MeshInstance *const *instances, size_t count,
                                         BandCullItem *outItems);]=]
            content "${content}")
    elseif(relative STREQUAL "Rendering/Renderer.cpp")
        string(REPLACE
            [=[        const bool vpWasDirty = viewProjMatrixDirty;]=]
            [=[        const bool vpWasDirty = viewProjMatrixDirty ||
                                cameras[activeCameraIndex].isViewDirty() ||
                                cameras[activeCameraIndex].isProjDirty();]=]
            content "${content}")
        string(REPLACE
            [=[                                                       viewProjMatrixDirty);]=]
            [=[                                                       viewProjMatrixDirty,
                                                       projectionAspectRatio_);]=]
            content "${content}")
        string(REPLACE
            [=[    size_t Renderer::buildBandCullList(const MeshInstance *const *instances, size_t count,
                                       BandCullItem *outItems)
    {
        if (!isInitialized() || !instances || !outItems || count == 0)
            return 0;

        prepareFrameState(false);

        const Camera &cam = cameras[activeCameraIndex];]=]
            [=[    size_t Renderer::buildBandCullList(const MeshInstance *const *instances, size_t count,
                                       BandCullItem *outItems)
    {
        if (!isInitialized() || !instances || !outItems || count == 0)
            return 0;

        prepareFrameState(false);
        return buildPreparedBandCullList(instances, count, outItems);
    }

    size_t Renderer::buildPreparedBandCullList(const MeshInstance *const *instances, size_t count,
                                               BandCullItem *outItems)
    {
        if (!isInitialized() || !instances || !outItems || count == 0)
            return 0;

        const Camera &cam = cameras[activeCameraIndex];]=]
            content "${content}")
        string(REPLACE
            [=[            lights.push_back(pointLights[i]);]=]
            [=[            // Keep SDK-indexed storage intact; only omit inactive forward entries.
            if (pointLights[i].intensity == 0.0f)
                continue;
            lights.push_back(pointLights[i]);]=]
            content "${content}")
    elseif(relative STREQUAL "Camera/Camera.hpp")
        string(REPLACE
            [=[#include "Animation.hpp"]=]
            [=[#include "Camera/Animation.hpp"]=]
            content "${content}")
        string(REPLACE
            [=[#include "Frustum.hpp"]=]
            [=[#include "Camera/Frustum.hpp"]=]
            content "${content}")
        string(REPLACE
            [=[#include "Shake.hpp"]=]
            [=[#include "Camera/Shake.hpp"]=]
            content "${content}")
        string(REPLACE
            [=[    static constexpr float kAspectEps = 1e-6f;
]=]
            [=[]=]
            content "${content}")
        string(REPLACE
            [=[fabsf(aspect - cache.lastAspect) > kAspectEps]=]
            [=[aspect != cache.lastAspect]=]
            content "${content}")
        string(REPLACE
            [=[      if (f & CameraDirty::VP)]=]
            [=[      if ((f & CameraDirty::VP) || aspect != cache.lastAspect)]=]
            content "${content}")
        string(REPLACE
            [=[                                             bool &viewProjMatrixDirty)]=]
            [=[                                             bool &viewProjMatrixDirty,
                                             float projectionAspectRatio = 0.0f)]=]
            content "${content}")
        string(REPLACE
            [=[      if (!viewProjMatrixDirty && !camera.isViewDirty() && !camera.isProjDirty())
        return;

      const float aspect = static_cast<float>(viewport.width) *
                           FastMath::fastReciprocal(static_cast<float>(viewport.height));]=]
            [=[      const float aspect = projectionAspectRatio > 0.0f
                               ? projectionAspectRatio
                               : static_cast<float>(viewport.width) *
                                     FastMath::fastReciprocal(static_cast<float>(viewport.height));
      if (!viewProjMatrixDirty && !camera.isViewDirty() && !camera.isProjDirty() &&
          aspect == camera.cache.lastAspect)
        return;]=]
            content "${content}")
    endif()
    string(SHA256 patched_hash "${content}")
    if(NOT patched_hash STREQUAL output_hash)
        message(FATAL_ERROR "Blit3D versioned projection patch failed for ${relative}; found normalized SHA256=${patched_hash}")
    endif()
    set(output "${blit3d_patched_include}/${relative}")
    get_filename_component(output_directory "${output}" DIRECTORY)
    file(MAKE_DIRECTORY "${output_directory}")
    if(EXISTS "${output}")
        file(SHA256 "${output}" existing_hash)
        if(existing_hash STREQUAL output_hash)
            return()
        endif()
    endif()
    file(WRITE "${output}" "${content}")
endfunction()

blit3d_adapt_projection_source("Rendering/Renderer.hpp"
    73e8b920f86bd788a5ab636df491c4d9264064e677c4d4555945ee7b9e702247
    d76c1dc4a4dadc2471c219bd1f619e7b40ba6e744123088eed3724b4bfe9711d)
blit3d_adapt_projection_source("Rendering/Renderer.cpp"
    df64cf6288f6a6973cbf979f82dd4a36cd143f54af0f44be33f8d4776fe2b87c
    a6710d0e40f6698374137a1836e6878b7c70fa6e3a754478a8500c4a5b39db8e)
blit3d_adapt_projection_source("Camera/Camera.hpp"
    aea45095ddc5d8ac2a24c5c8329f279952fc1ffd221b40c32d44d3d5a81bb74c
    3a9161439346eabb12b5d61e3f602682c96e73e7eef8f130c9336c832fb37aa0)
blit3d_adapt_projection_source("Rendering/Effects.cpp"
    e3f87ce20c32fc33a1848663db9175a955fc4e1934cc05bc4a0cfbdd82ffcc60
    e3f87ce20c32fc33a1848663db9175a955fc4e1934cc05bc4a0cfbdd82ffcc60)
