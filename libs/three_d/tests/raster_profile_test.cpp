#include "detail/raster_profile.hpp"
#include "detail/shadow_mask.hpp"
#include "detail/textured_span.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>

namespace {
using sdk::raster_profile_detail::Counters;
namespace texture=sdk::textured_span_detail;
void check(bool good) {
  if(!good) {std::fputs("raster work counter mismatch\n",stderr);std::exit(1);}
}
void textured_observations_match_actual_depth_writes() {
  const uint16_t texel=0x7bee;
  for(unsigned count=1;count<=16;++count) for(unsigned pattern=0;pattern<12;++pattern) {
    std::array<uint16_t,40> original,depth,pixels;
    for(unsigned i=0;i<original.size();++i) {
      unsigned kind=(i*17+pattern*13)%5;
      if(pattern==0) kind=0;
      if(pattern==1) kind=1;
      if(kind==0) original[i]=3000;
      else if(kind==1) original[i]=0x8000;
      else original[i]=uint16_t(999+(i+pattern)%5);
    }
    depth=original;pixels.fill(0xa55a);
    const unsigned offset=pattern&1;
    texture::State state{1000*16384+1337,0,0,0,0,0};
    const texture::Steps steps{933,0,0,0,0,0};
    Counters observed;
    observed.textured_chunk(original.data()+offset,count,state.z,steps.z,texture::selected_neon);
    check(original==depth);
    auto *d=depth.data()+offset,*p=pixels.data()+offset;
    texture::draw_selected<true>(d,p,int(count),state,steps,{&texel,0,0,0},{32,64,32});
    unsigned accepted=0,vector_pixels=0,full_pass=0,full_reject=0,mixed=0;
    for(unsigned i=0;i<count;++i) accepted+=depth[offset+i]!=original[offset+i];
    if(texture::selected_neon) {
      for(unsigned i=0;i+4<=count;i+=4) {
        unsigned writes=0;
        for(unsigned j=0;j<4;++j) writes+=depth[offset+i+j]!=original[offset+i+j];
        if(writes==4) ++full_pass;
        else if(writes==0) ++full_reject;
        else {++mixed;break;}
        vector_pixels+=4;
      }
    }
    check(observed.texture_tested==count && observed.texture_passed==accepted);
    check(observed.texture_rejected==count-accepted);
    check(observed.single_rejected==unsigned(count==1 && accepted==0));
    check(observed.vector_pass==full_pass && observed.vector_reject==full_reject);
    check(observed.vector_mixed==mixed && observed.scalar_pixels==count-vector_pixels);
  }
}
void shadow_observations_match_actual_receiver_writes() {
  using namespace sdk::shadow_detail;
  Mask<32,2> mask;
  const auto vertex=[](int x,int y) { return ScreenVertex{x*screen_one,y*screen_one,0}; };
  const ScreenVertex a=vertex(1,0),b=vertex(31,0),c=vertex(31,2);
  mask.fill(&a,&b,&c,0);
  const GroundDepth plane{1000u<<15,0,0};
  std::array<uint16_t,64> depth,pixels;
  for(unsigned i=0;i<depth.size();++i) depth[i]=i%5?uint16_t(992+i%18):uint16_t(0);
  pixels.fill(0xfde7);
  Counters observed;
  unsigned covered=0,clear=0,written=0;
  for(int y=0;y<2;++y) for(int x=0;x<32;++x) if(mask.covers(x,y)) {++covered;clear+=!depth[size_t(y)*32+x];}
  mask.observe(depth.data(),0,plane,[&](uint16_t stored,bool on_ground) { observed.shadow_pixel(stored,on_ground); });
  mask.shade(depth.data(),pixels.data(),0,plane,{0,32});
  for(uint16_t pixel:pixels) written+=pixel!=0xfde7;
  check(covered>20 && clear>0 && written>0 && written+clear<covered);
  check(observed.shadow_tested==covered && observed.shadow_clear==clear);
  check(observed.shadow_passed==written && observed.shadow_rejected==covered-clear-written);
}
void row_histograms_separate_rows_from_subdivision_tails() {
  Counters observed;
  for(unsigned length=1;length<=64;++length) observed.textured_row(length,true,false,false,false);
  const uint64_t expected[]={1,1,1,4,8,16,33};
  for(unsigned bin=0;bin<7;++bin) check(observed.texture_bins[bin]==expected[bin]);
  check(observed.texture_rows==64 && observed.fast_rows==64 && observed.fallback_rows==0);
  Counters tail;
  std::array<uint16_t,33> depth{};
  tail.textured_row(33,true,true,false,false);
  tail.textured_chunk(depth.data(),16,1000*16384,0,texture::selected_neon);
  tail.textured_chunk(depth.data()+16,16,1000*16384,0,texture::selected_neon);
  tail.textured_chunk(depth.data()+32,1,1000*16384,0,texture::selected_neon);
  check(tail.texture_rows==1 && tail.texture_bins[0]==0 && tail.texture_bins[6]==1);
  check(tail.chunks[1]==1 && tail.chunks[16]==2 && tail.texture_passed==33);
}
}
int main() {
  textured_observations_match_actual_depth_writes();
  shadow_observations_match_actual_receiver_writes();
  row_histograms_separate_rows_from_subdivision_tails();
  std::puts("PASS: read-only raster observations match real texture/shadow writes and vector fallback");
}
