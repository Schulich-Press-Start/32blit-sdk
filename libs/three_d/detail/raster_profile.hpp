#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace sdk::raster_profile_detail {
// Work counts, not timings. The diagnostic deliberately reads depth again;
// never interpret an enabled counter run as representative render throughput.
struct Counters {
  uint64_t frames=0, triangles=0, no_y_rows=0;
  uint64_t texture_rows=0, fast_rows=0, fallback_rows=0, flat_rows=0, gradient_rows=0;
  uint64_t pixel_art_rows=0, affine_rows=0, texture_bins[7]={}, chunks[17]={};
  uint64_t cutout_rows=0, cutout_pixels=0, cutout_fast_rows=0, cutout_fast_pixels=0;
  uint64_t texture_tested=0, texture_passed=0, texture_rejected=0, single_rejected=0;
  uint64_t vector_pass=0, vector_reject=0, vector_mixed=0, scalar_pixels=0;
  uint64_t shadow_rows=0, shadow_bins[7]={}, shadow_tested=0, shadow_clear=0;
  uint64_t shadow_flagged=0, shadow_rejected=0, shadow_passed=0, shadow_empty_rows=0;

  static unsigned bucket(unsigned count) noexcept {
    if(count<=3) return count-1;
    if(count<8) return 3;
    if(count<16) return 4;
    if(count<32) return 5;
    return 6;
  }
  void textured_row(unsigned count,bool fast,bool flat,bool affine,bool pixel_art) noexcept {
    ++texture_rows;
    ++texture_bins[bucket(count)];
    if(fast) ++fast_rows; else ++fallback_rows;
    if(flat) ++flat_rows; else ++gradient_rows;
    if(affine) ++affine_rows;
    if(pixel_art) ++pixel_art_rows;
  }
  void cutout_row(unsigned count,bool fast) noexcept {
    ++cutout_rows;
    cutout_pixels+=count;
    if(fast) { ++cutout_fast_rows; cutout_fast_pixels+=count; }
  }
  // The actual nearest/base-texture kernel receives chunks of 1..16 pixels.
  // No depth/frame writes or texture reads are performed by this observation.
  void textured_chunk(const uint16_t *depth,unsigned count,int32_t z,int32_t dz,bool neon) noexcept {
    ++chunks[count];
    texture_tested+=count;
    uint32_t passes=0;
    unsigned accepted=0;
    for(unsigned i=0;i<count;++i) {
      if(uint16_t(z>>14)>(depth[i]&0x7fffu)) {
        passes|=uint32_t(1)<<i;
        ++accepted;
      }
      z=static_cast<int32_t>(uint32_t(z)+uint32_t(dz));
    }
    texture_passed+=accepted;
    texture_rejected+=count-accepted;
    if(count==1 && !accepted) ++single_rejected;
    unsigned vector_pixels=0;
    if(neon) {
      for(unsigned i=0;i+4<=count;i+=4) {
        const auto mask=(passes>>i)&15u;
        if(mask==15) ++vector_pass;
        else if(mask==0) ++vector_reject;
        else {++vector_mixed;break;}
        vector_pixels+=4;
      }
    }
    scalar_pixels+=count-vector_pixels;
  }

  using DepthMatch=bool (*)(uint16_t,float) noexcept;
  void shadow_pixel(uint16_t stored,float projected,DepthMatch matches) noexcept {
    ++shadow_tested;
    if(!stored) ++shadow_clear;
    else if(stored&0x8000u) ++shadow_flagged;
    else if(matches(stored,projected)) ++shadow_passed;
    else ++shadow_rejected;
  }
  // Preserve the production single/pair/tail float schedule, including odd X.
  void shadow_span(const uint16_t *depth,unsigned count,unsigned x,float projected,float step,DepthMatch matches) noexcept {
    ++shadow_rows;
    ++shadow_bins[bucket(count)];
    const uint64_t before=shadow_passed;
    unsigned i=0;
    if(x&1) {
      shadow_pixel(depth[i++],projected,matches);
      projected+=step;
    }
    const float pair_step=step*2;
    for(;i+1<count;i+=2) {
      shadow_pixel(depth[i],projected,matches);
      shadow_pixel(depth[i+1],projected+step,matches);
      projected+=pair_step;
    }
    if(i<count) shadow_pixel(depth[i],projected,matches);
    if(shadow_passed==before) ++shadow_empty_rows;
  }

  static void value(unsigned lane,const char *metric,uint64_t count) noexcept {
    std::fprintf(stderr,"blit3d-raster: lane=%u metric=%s value=%llu\n",lane,metric,static_cast<unsigned long long>(count));
  }
  void report(unsigned lane) const noexcept {
    if(!frames) return;
    value(lane,"frames",frames);
    value(lane,"textured_triangles_row_tested",triangles);
    value(lane,"textured_triangles_no_y_rows",no_y_rows);
    value(lane,"texture_rows",texture_rows);
    value(lane,"fast_rows",fast_rows);value(lane,"fallback_rows",fallback_rows);
    value(lane,"flat_rows",flat_rows);value(lane,"gradient_rows",gradient_rows);
    value(lane,"pixel_art_rows",pixel_art_rows);value(lane,"affine_rows",affine_rows);
    value(lane,"cutout_rows",cutout_rows);value(lane,"cutout_pixels",cutout_pixels);
    value(lane,"cutout_fast_rows",cutout_fast_rows);value(lane,"cutout_fast_pixels",cutout_fast_pixels);
    value(lane,"texture_tested",texture_tested);value(lane,"texture_passed",texture_passed);
    value(lane,"texture_rejected",texture_rejected);value(lane,"single_rejected",single_rejected);
    value(lane,"vector_pass_groups",vector_pass);value(lane,"vector_reject_groups",vector_reject);
    value(lane,"vector_mixed_stops",vector_mixed);value(lane,"scalar_pixels",scalar_pixels);
    value(lane,"shadow_rows",shadow_rows);value(lane,"shadow_tested",shadow_tested);
    value(lane,"shadow_clear",shadow_clear);value(lane,"shadow_flagged",shadow_flagged);
    value(lane,"shadow_rejected",shadow_rejected);value(lane,"shadow_passed",shadow_passed);
    value(lane,"shadow_empty_rows",shadow_empty_rows);
    const char *names[]={"1","2","3","4_7","8_15","16_31","32_plus"};
    for(unsigned i=0;i<7;++i) {
      std::fprintf(stderr,"blit3d-raster: lane=%u histogram=texture_rows bin=%s value=%llu\n",lane,names[i],static_cast<unsigned long long>(texture_bins[i]));
      std::fprintf(stderr,"blit3d-raster: lane=%u histogram=shadow_rows bin=%s value=%llu\n",lane,names[i],static_cast<unsigned long long>(shadow_bins[i]));
    }
    for(unsigned i=1;i<=16;++i)
      std::fprintf(stderr,"blit3d-raster: lane=%u histogram=texture_chunks bin=%u value=%llu\n",lane,i,static_cast<unsigned long long>(chunks[i]));
  }
};

#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
inline bool read_enabled() noexcept {
  const char *value=std::getenv("BLIT3D_RASTER_PROFILE");
  return value && value[0]=='1' && value[1]=='\0';
}
inline bool enabled() noexcept {
  static const bool active=read_enabled();
  return active;
}
inline thread_local Counters *current=nullptr;
class Scope {
public:
  explicit Scope(Counters *counts) noexcept : previous_(current) {
    current=counts;
    if(counts) ++counts->frames;
  }
  ~Scope() {current=previous_;}
  Scope(const Scope &)=delete;
  Scope &operator=(const Scope &)=delete;
private:
  Counters *previous_;
};
#endif
}
