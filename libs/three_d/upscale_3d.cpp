#include "upscale_3d.hpp"
#include "detail/upscale_kernels.hpp"

namespace sdk {
  BLIT3D_VARIANT_BEGIN
  void upscale3d(const uint16_t *source, size_t source_stride, int width, int height, uint16_t *target,
                 size_t target_stride, UpscaleFilter3D filter) noexcept {
    if(filter == UpscaleFilter3D::Edges) upscale_detail::edges<true>(source, source_stride, width, height, target, target_stride);
    else upscale_detail::nearest<true>(source, source_stride, width, height, target, target_stride);
  }
  BLIT3D_VARIANT_END
}
