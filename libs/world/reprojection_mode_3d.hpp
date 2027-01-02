#pragma once

#include <cstdint>

namespace sdk {
  /// @brief How Reprojection3D produces frames.
  enum class ReprojectionMode3D : uint8_t {
    /// Every frame is rendered on the calling thread, exactly as Scene3D::render().
    Off,
    /// Native rendering while it keeps up; warped frames while the native render time is too long.
    Adaptive,
    /// Warp whenever usable; refresh natively when the quality gate rejects a warped frame.
    Always,
    /// Never warp: one frame is rendered while the game prepares the next, and shown one frame later.
    Overlap
  };

  /// @brief The mode's lower-case name, for logs, HUDs and frame_mode in blit-project.json.
  /// @param mode A mode.
  /// @return "off", "adaptive", "always" or "overlap".
  inline const char *reprojection_mode_name(ReprojectionMode3D mode) noexcept {
    switch(mode) {
      case ReprojectionMode3D::Adaptive: return "adaptive";
      case ReprojectionMode3D::Always: return "always";
      case ReprojectionMode3D::Overlap: return "overlap";
      default: return "off";
    }
  }
}
