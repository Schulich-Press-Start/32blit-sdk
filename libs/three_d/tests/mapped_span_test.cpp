#include "detail/textured_span.hpp"
#include "detail/perspective_span.hpp"
#include "detail/occlusion.hpp"
#include <array>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
using namespace sdk::textured_span_detail;
constexpr size_t capacity=80;
static std::array<uint16_t,4096> texels;
static uint32_t seed=0x49172385;
uint32_t random_value() { seed=seed*1664525u+1013904223u;return seed; }
void require(bool ok) { if(!ok) {std::fputs("FAIL mapped span differential\n",stderr);std::exit(1);} }
struct ListedAddresses {
  static constexpr bool fixed=false;
  const uint32_t *values;
  unsigned offset=0;
  unsigned calls=0;
  uint32_t one() {++calls;return values[offset];}
  void advance(unsigned count) {offset+=count;}
#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
  uint32x4_t four() {++calls;return vld1q_u32(values+offset);}
#endif
};
template<bool Flat> void check() {
  for(int count=0;count<=65;++count) for(int pattern=0;pattern<5;++pattern) for(int alignment=0;alignment<4;++alignment) {
    std::array<uint16_t,capacity> original_depth,original_color;
    std::array<uint32_t,capacity> addresses;
    for(size_t i=0;i<capacity;++i) {
      original_color[i]=uint16_t(random_value());
      original_depth[i]=pattern==0?0:pattern==1?32767:pattern==2?0x8000:uint16_t(random_value());
      addresses[i]=random_value()&4095;
    }
    auto reference_depth=original_depth,reference_color=original_color;
    auto actual_depth=original_depth,actual_color=original_color;
    const State initial{16384*12000,-1000000,2000000,20*65536,40*65536,15*65536};
    const Steps steps{16384,8257,-13009,4096,-8192,2057};
    const Weights weights{27,58,31};
    const Texture texture{texels.data(),6,63,63};
    State a=initial,b=initial;
    auto *ad=reference_depth.data()+alignment,*ap=reference_color.data()+alignment;
    auto *bd=actual_depth.data()+alignment,*bp=actual_color.data()+alignment;
    draw_reference<Flat>(ad,ap,count,a,steps,texture,weights);
    sdk::mapped_span_detail::FixedAddresses fixed{b,steps,texture};
    sdk::mapped_span_detail::draw_with_addresses<Flat>(bd,bp,count,b,steps,texture,weights,fixed);
    require(reference_depth==actual_depth && reference_color==actual_color);
    require(std::memcmp(&a,&b,sizeof(a))==0 && ad-reference_depth.data()==bd-actual_depth.data() && ap-reference_color.data()==bp-actual_color.data());
    reference_depth=actual_depth=original_depth;
    reference_color=actual_color=original_color;
    a=b=initial;
    for(int i=0;i<count;++i) {
      const unsigned at=unsigned(alignment+i);
      const uint16_t value=depth_value(a.z);
      if(depth_pass(value,reference_depth[at])) {
        reference_depth[at]=value;
        const uint16_t color=texels[addresses[i]];
        reference_color[at]=Flat?light_flat(color,weights):light_gradient(color,a);
      }
      advance<Flat>(a,steps);
    }
    bd=actual_depth.data()+alignment;bp=actual_color.data()+alignment;
    ListedAddresses listed{addresses.data()};
    sdk::mapped_span_detail::draw_with_addresses<Flat>(bd,bp,count,b,steps,texture,weights,listed);
    require(reference_depth==actual_depth && reference_color==actual_color);
    require(std::memcmp(&a,&b,sizeof(a))==0 && listed.offset==unsigned(count));
    if(pattern==1) require(listed.calls==0);
    actual_depth=original_depth;actual_color=original_color;b=initial;
    bd=actual_depth.data()+alignment;bp=actual_color.data()+alignment;
    ListedAddresses scalar{addresses.data()};
    sdk::mapped_span_detail::draw_scalar_with_addresses<Flat>(bd,bp,count,b,steps,texture,weights,scalar);
    require(reference_depth==actual_depth && reference_color==actual_color);
    require(std::memcmp(&a,&b,sizeof(a))==0 && scalar.offset==unsigned(count));
    if(pattern==1) require(scalar.calls==0);
  }
}
void perspective_edges() {
  using namespace sdk::perspective_span_detail;
  for (uint32_t size : {1u, 2u, 64u, 2048u}) {
    for (float value : {-2048000000.0f, -65536.75f, -8192.25f,
         -std::numeric_limits<float>::denorm_min(), -1e-8f, -1e-6f,
         0.0f, .125f, 65536.75f, 2048000000.0f}) {
      double wrapped = std::fmod(std::floor(static_cast<double>(value)), static_cast<double>(size));
      if (wrapped < 0) wrapped += size;
      const auto expected = static_cast<uint32_t>(wrapped);
      require(nearest_texel(value, size - 1) == expected);
      require((static_cast<uint32_t>(fixed_coordinate(value, static_cast<float>(size)) >> 16) & (size - 1)) == expected);
      // Once masked to the period, the fixed value must equal a library wrap bit for bit.
      if(!(value >= 0.0f && value < static_cast<float>(size))) {
        const float integral = std::trunc(value);
        float wrapped = std::fmod(integral, static_cast<float>(size));
        if(wrapped < 0.0f) wrapped += static_cast<float>(size);
        const int32_t library = static_cast<int32_t>(wrapped * 65536.0f) +
          static_cast<int32_t>(std::floor((value - integral) * 65536.0f));
        const uint32_t period = (size << 16) - 1u;
        require((static_cast<uint32_t>(fixed_coordinate(value, static_cast<float>(size))) & period) ==
                (static_cast<uint32_t>(library) & period));
      }
      require(std::abs(static_cast<double>(fixed_step(value, static_cast<float>(size)))) <= size * 32768.0);
    }
  }
  // Constant attributes must not pass through q, even when the unused planes
  // have cancellation/underflow. The other axis still uses its actual plane.
  for (float constant : {-std::numeric_limits<float>::denorm_min(), -1e-8f, -.125f, .125f, 64.0f}) {
    sdk::mapped_span_detail::ExactPerspective mapping{
        .13f, 0, 0, -.0003f, 0, .125f, 0, 0, 6, 63, 63,
        true, false, constant, 0};
    for (int x = 0; x < 65; ++x) {
      const double px = x + .5;
      const float inv = 1.0f / (mapping.q_row + static_cast<float>(px) * mapping.dq_dx);
      const float v = static_cast<float>(px) * mapping.dvq_dx * inv;
      require(mapping.one() == (nearest_texel(v, 63) << 6 | nearest_texel(constant, 63)));
      mapping.advance(1);
    }
  }
}
// "Hidden" must never be claimed for a rectangle holding a pixel that could still pass, whatever
// was drawn since the map last read the depth buffer.
void occlusion_is_conservative() {
  constexpr int width=64,height=60;
  static std::array<uint16_t,size_t(width)*height> depth;
  static sdk::occlusion_detail::CoarseDepth<width,height> map;
  unsigned claimed=0;
  for(int round=0;round<200;++round) {
    depth.fill(0);map.reset();
    for(int step=0;step<60;++step) {
      const int x0=int(random_value()%80)-8,y0=int(random_value()%76)-8;
      const int x1=x0+int(random_value()%48),y1=y0+int(random_value()%40);
      const uint16_t near_depth=uint16_t(random_value()%32768);
      bool visible=false;
      for(int y=std::max(y0,0);y<=std::min(y1,height-1);++y)
        for(int x=std::max(x0,0);x<=std::min(x1,width-1);++x)
          visible|=near_depth>(depth[size_t(y)*width+x]&0x7fff);
      const bool hidden=map.hidden(x0,y0,x1,y1,near_depth,depth.data());
      require(!(hidden&&visible));
      claimed+=hidden;
      if(hidden) continue;
      map.drew(x0,y0,x1,y1);
      for(int y=std::max(y0,0);y<=std::min(y1,height-1);++y)
        for(int x=std::max(x0,0);x<=std::min(x1,width-1);++x) {
          auto &stored=depth[size_t(y)*width+x];
          // The shadow flag shares the word and must not read as depth.
          if(near_depth>(stored&0x7fff)) stored=uint16_t(near_depth|(random_value()&0x8000));
        }
    }
  }
  require(claimed>500);
  require(!map.hidden(0,0,15,7,sdk::occlusion_detail::unbounded,depth.data()));
}
int main() {
  for(auto &value:texels)value=uint16_t(random_value());
  check<true>();check<false>();
  perspective_edges();
  occlusion_is_conservative();
  std::printf("PASS mapped_kernel_cases=2640 fixed_and_listed=1 state_and_full_buffers=1 rejected_mapping_not_evaluated=1 neon=%d\n",int(selected_neon));
}
