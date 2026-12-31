#pragma once

#include "native_wav.hpp"
#include "three_d_components.hpp"
#include <atomic>

namespace sdk::detail {
BLIT3D_VARIANT_BEGIN
  class SpatialAudio3D {
  public:
    ~SpatialAudio3D();
    void prepare(std::vector<const NativeCueClip *> clips);
    void activate() noexcept;
    void gain(size_t voice, const AudioEmitter3D &, float occlusion, Vec3D delta, Vec3D right) noexcept;
    void play(size_t voice) noexcept;
    void stop(size_t voice) noexcept;

  private:
    struct Voice {
      std::atomic<uint32_t> command{0};
      std::atomic<uint32_t> gains{0};
      uint32_t last_command = 0;
      size_t cursor = 0;
    };
    std::vector<const NativeCueClip *> clips_;
    std::unique_ptr<Voice[]> voices_;
    static void mix(bool stereo, int32_t &left, int32_t &right) noexcept;
    static bool playing() noexcept;
    static SpatialAudio3D *active_;
    static std::atomic_flag access_;
  };
BLIT3D_VARIANT_END
}
