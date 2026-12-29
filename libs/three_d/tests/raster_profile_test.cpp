#include "detail/raster_profile.hpp"
#include "detail/shadow_span.hpp"
#include "detail/textured_span.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>

namespace {
using sdk::raster_profile_detail::Counters;
namespace texture=sdk::textured_span_detail;
namespace shadow=sdk::shadow_span_detail;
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
  const float steps[]={0,1.375f,-17.25f,4096.25f};
  for(unsigned count=1;count<=33;++count) for(unsigned x=0;x<2;++x) for(float step:steps) {
    std::array<uint16_t,40> original,depth,pixels;
    for(unsigned i=0;i<original.size();++i) {
      if(i%5==0) original[i]=0;
      else if(i%5==1) original[i]=0x8000u|1000u;
      else original[i]=uint16_t(992+i%18);
    }
    depth=original;pixels.fill(0xfde7);
    const float base=1000*4096.f+4095.5f;
    Counters observed;
    observed.shadow_span(original.data()+x,count,x,base,step,shadow::depth_matches);
    check(original==depth);
    shadow::shade_span(depth.data()+x,pixels.data()+x,int(count),int(x),base,step,{32,0,0});
    unsigned clear=0,flagged=0,eligible=0,written=0;
    for(unsigned i=0;i<count;++i) {
      const uint16_t before=original[x+i],after=depth[x+i];
      if(!before) ++clear;
      else if(before&0x8000) ++flagged;
      else {++eligible;written+=(after&0x8000)!=0;}
    }
    check(observed.shadow_tested==count && observed.shadow_clear==clear);
    check(observed.shadow_flagged==flagged && observed.shadow_passed==written);
    check(observed.shadow_rejected==eligible-written);
    check(observed.shadow_empty_rows==unsigned(written==0));
  }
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
