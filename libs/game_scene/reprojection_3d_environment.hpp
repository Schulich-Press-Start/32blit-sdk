#pragma once

#include "reprojection_3d.hpp"

namespace sdk {
  BLIT3D_VARIANT_BEGIN
  /// @brief Override fields of `settings` from the SPS_REPROJ* environment variables, for device
  /// ports tuned from launch scripts. Games normally set ReprojectionSettings3D in code instead.
  ///
  /// SPS_REPROJ (off, adaptive, always, overlap; or 0, 1), SPS_REPROJ_ON_MS, SPS_REPROJ_OFF_MS,
  /// SPS_REPROJ_DWELL_MS, SPS_REPROJ_EST_SCALE, SPS_REPROJ_LEAD_MS, SPS_REPROJ_OVERLAY,
  /// SPS_REPROJ_FILL, SPS_REPROJ_BLOCK, SPS_REPROJ_VERBOSE (0 or 1), SPS_REPROJ_MAIN_CPU,
  /// SPS_REPROJ_RENDER_CPU, SPS_REPROJ_MAIN_FIFO, SPS_REPROJ_RENDER_NICE, and SPS_REPROJ_TRACE (a
  /// CSV path; it also turns on a 65536-frame trace when trace_frames is 0). Unset or empty
  /// variables leave their field unchanged.
  /// @param settings The settings to update.
  /// @param trace_path Receives SPS_REPROJ_TRACE, or null when unset; may be null.
  /// @return false when a variable is invalid; it is logged and its field left unchanged.
  bool reprojection_settings_from_environment(ReprojectionSettings3D &settings, const char **trace_path = nullptr);
  BLIT3D_VARIANT_END
}
