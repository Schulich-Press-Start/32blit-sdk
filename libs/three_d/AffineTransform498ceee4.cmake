# Pip3D 498ceee4 patch: upstream bounds sheared hierarchies with a TRS-only sphere and can cull visible meshes.
# When the Pip3D pin changes, re-check the bug upstream, then re-derive the patch and its SHA256 pins (docs/3DPerformance.md).
# MeshInstance's TRS sphere bound uses the largest column norm. A sheared
# hierarchy needs a conservative operator-norm bound; the Frobenius norm is safe.
set(blit3d_instance_source "${blit3d_pip_root}/Geometry/Instance.hpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${blit3d_instance_source}")
file(READ "${blit3d_instance_source}" blit3d_instance)
string(REPLACE "\r\n" "\n" blit3d_instance "${blit3d_instance}")
string(SHA256 blit3d_instance_hash "${blit3d_instance}")
if(NOT blit3d_instance_hash STREQUAL "c45bd8ffa9d0e575c60480c39bb368d8d77d82cd08a5f883648ed13b1e16cc08")
    message(FATAL_ERROR "Blit3D affine bounds require pinned Pip3D Instance.hpp; found ${blit3d_instance_hash}")
endif()
string(REPLACE "cachedMaxAbsScale = fmaxf(fmaxf(sx, sy), sz);"
    "cachedMaxAbsScale = sqrtf(sx * sx + sy * sy + sz * sz);"
    blit3d_instance "${blit3d_instance}")
file(MAKE_DIRECTORY "${blit3d_patched_include}/Geometry")
set(blit3d_instance_output "${blit3d_patched_include}/Geometry/Instance.hpp")
set(blit3d_instance_write TRUE)
if(EXISTS "${blit3d_instance_output}")
    file(READ "${blit3d_instance_output}" blit3d_existing_instance)
    if(blit3d_existing_instance STREQUAL blit3d_instance)
        set(blit3d_instance_write FALSE)
    endif()
endif()
if(blit3d_instance_write)
    file(WRITE "${blit3d_instance_output}" "${blit3d_instance}")
endif()
