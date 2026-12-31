#include "spatial_audio_3d.hpp"
#include "vec3d_math.hpp"
#include <algorithm>
#include <cmath>

namespace sdk::detail {
BLIT3D_VARIANT_BEGIN
  SpatialAudio3D *SpatialAudio3D::active_ = nullptr;
  std::atomic_flag SpatialAudio3D::access_ = ATOMIC_FLAG_INIT;
  namespace {
    // Only the simulation thread takes a blocking guard, and only at publication or destruction.
    // Audio skips this bus during publication instead of holding up the device callback.
    struct Access {
      std::atomic_flag &flag;
      bool held;
      Access(std::atomic_flag &value, bool wait) noexcept : flag(value), held(!flag.test_and_set(std::memory_order_acquire)) {
        if(wait) while(!held) held=!flag.test_and_set(std::memory_order_acquire);
      }
      ~Access() { if(held) flag.clear(std::memory_order_release); }
    };
    constexpr uint32_t loop_bit=1u<<30;
    constexpr unsigned scale=256;
    constexpr unsigned mask=511;
  }

  SpatialAudio3D::~SpatialAudio3D() {
    if(!voices_) return;
    Access lock(access_,true);
    if(active_==this) {
      active_=nullptr;
      blit::set_spatial_pcm_source(nullptr);
    }
  }

  void SpatialAudio3D::prepare(std::vector<const NativeCueClip *> clips) {
    clips_=std::move(clips);
    if(!clips_.empty()) voices_=std::make_unique<Voice[]>(clips_.size());
  }

  void SpatialAudio3D::activate() noexcept {
    if(!voices_) return;
    Access lock(access_,true);
    active_=this;
    static constexpr blit::SpatialPcmSource source{mix,playing};
    blit::set_spatial_pcm_source(&source);
  }

  void SpatialAudio3D::gain(size_t voice, const AudioEmitter3D &emitter, float occlusion, Vec3D delta, Vec3D right) noexcept {
    float level=emitter.volume, pan=0;
    if(emitter.spatial) {
      const float distance=std::sqrt(vec3d_dot(delta,delta));
      const float range=emitter.max_distance-emitter.min_distance;
      level*=occlusion*std::clamp((emitter.max_distance-distance)/range,0.f,1.f);
      if(distance>0 && level>0) pan=float(std::clamp(vec3d_dot(delta,right)/distance,-1.0,1.0));
    }
    const auto fixed=[](float gain) { return uint32_t(std::lround(gain*scale)); };
    const auto l=fixed(level*(1-std::max(0.f,pan))), r=fixed(level*(1+std::min(0.f,pan)));
    voices_[voice].gains.store(l | (r<<10) | (fixed(level)<<20) | (emitter.loop?loop_bit:0),std::memory_order_relaxed);
  }

  void SpatialAudio3D::play(size_t voice) noexcept {
    auto &request=voices_[voice].command;
    request.store((request.load(std::memory_order_relaxed)+2)|1,std::memory_order_release);
  }

  void SpatialAudio3D::stop(size_t voice) noexcept {
    voices_[voice].command.fetch_and(~1u,std::memory_order_relaxed);
  }

  bool SpatialAudio3D::playing() noexcept {
    Access lock(access_,false);
    if(!lock.held || !active_) return false;
    for(size_t i=0;i<active_->clips_.size();++i)
      if(active_->voices_[i].command.load(std::memory_order_relaxed)&1) return true;
    return false;
  }

  void SpatialAudio3D::mix(bool stereo, int32_t &left, int32_t &right) noexcept {
    Access lock(access_,false);
    if(!lock.held || !active_) return;
    for(size_t i=0;i<active_->clips_.size();++i) {
      auto &voice=active_->voices_[i];
      auto command=voice.command.load(std::memory_order_acquire);
      if(!(command&1)) continue;
      if(command!=voice.last_command) { voice.last_command=command;voice.cursor=0; }
      const auto &samples=active_->clips_[i]->samples;
      const auto gain=voice.gains.load(std::memory_order_relaxed);
      const int sample=samples[voice.cursor++];
      if(stereo) {
        left+=sample*int(gain&mask)/int(scale);
        right+=sample*int((gain>>10)&mask)/int(scale);
      } else left+=sample*int((gain>>20)&mask)/int(scale);
      if(voice.cursor==samples.size()) {
        if(gain&loop_bit) voice.cursor=0;
        else voice.command.compare_exchange_strong(command,command&~1u,std::memory_order_relaxed);
      }
    }
  }
BLIT3D_VARIANT_END
}
