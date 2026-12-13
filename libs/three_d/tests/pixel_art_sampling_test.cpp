#include "pixel_art_sampling.hpp"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>

namespace {
using sdk::pixel_art_detail::Sample;
using sdk::pixel_art_detail::sample;
[[noreturn]] void fail(const char* expression,int line) {
  std::fprintf(stderr,"pixel_art_sampling_test.cpp:%d: %s\n",line,expression);
  std::exit(1);
}
#define CHECK(x) do { if(!(x)) fail(#x,__LINE__); } while(false)
constexpr uint16_t red=0xf800,green=0x07e0,blue=0x001f,white=0xffff;
void check_sample(Sample result,uint16_t color,uint8_t alpha) {
  CHECK(result.color==color);
  CHECK(result.alpha==alpha);
}

void pixel_perfect_two_times_alignment() {
  uint16_t pixels[16*16];
  uint8_t alpha[16*16];
  for(int v=0;v<16;++v) for(int u=0;u<16;++u) {
    const int index=v*16+u;
    pixels[index]=uint16_t(((u*2)<<11)|((v*4)<<5)|((u+v)&31));
    alpha[index]=uint8_t(1+(index%255));
  }
  // Aligned destination centres map to n+.25 and n+.75; both half-texel
  // footprints stay wholly inside n, including every source feature/edge.
  for(int v=0;v<32;++v) for(int u=0;u<32;++u) {
    const int index=(v/2)*16+u/2;
    const float source_u=(float(u)+.5f)*.5f;
    const float source_v=(float(v)+.5f)*.5f;
    check_sample(sample(pixels,nullptr,16,0,0,15,15,source_u,source_v,.5f,.5f),pixels[index],255);
    check_sample(sample(pixels,alpha,16,0,0,15,15,source_u,source_v,.5f,.5f),pixels[index],alpha[index]);
  }
}

void fractional_boundaries_and_feature_preservation() {
  const uint16_t pixels[]={red,blue};
  int previous_red=31,previous_blue=0;
  // Only the half-texel transition zone blends; colour progresses monotonically
  // with subpixel motion rather than flipping the entire texel at its boundary.
  for(int step=0;step<=16;++step) {
    const float u=.75f+float(step)/32.0f;
    const Sample result=sample(pixels,nullptr,2,0,0,1,0,u,.5f,.5f,.5f);
    const int expected_red=(31*(16-step)+8)/16;
    const int expected_blue=(31*step+8)/16;
    check_sample(result,uint16_t((expected_red<<11)|expected_blue),255);
    const int actual_red=result.color>>11,actual_blue=result.color&31;
    CHECK(actual_red<=previous_red&&actual_blue>=previous_blue);
    previous_red=actual_red; previous_blue=actual_blue;
  }
  const uint16_t feature[]={white,0,white};
  for(float u:{1.25f,1.5f,1.75f})
    check_sample(sample(feature,nullptr,3,0,0,2,0,u,.5f,.5f,.5f),0,255);
  check_sample(sample(feature,nullptr,3,0,0,2,0,1.0f,.5f,.5f,.5f),0x8410,255);
  check_sample(sample(feature,nullptr,3,0,0,2,0,2.0f,.5f,.5f,.5f),0x8410,255);

  const uint16_t square[]={red,green,blue,white};
  check_sample(sample(square,nullptr,2,0,0,1,1,1,1,.5f,.5f),0x8410,255);
  check_sample(sample(square,nullptr,2,0,0,1,1,.75f,1,.25f,.5f),uint16_t((16<<11)|16),255);
  // An arbitrarily small positive box must still straddle an exact edge.
  const float tiny=std::numeric_limits<float>::denorm_min();
  check_sample(sample(pixels,nullptr,2,0,0,1,0,1,.5f,tiny,.5f),uint16_t((16<<11)|16),255);
}

void premultiplied_alpha_and_opaque_black() {
  const uint16_t pixels[]={red,blue};
  const uint8_t alpha[]={255,0};
  check_sample(sample(pixels,alpha,2,0,0,1,0,1,.5f,.5f,.5f),red,128);
  check_sample(sample(pixels,alpha,2,0,0,1,0,1.125f,.5f,.5f,.5f),red,64);
  check_sample(sample(pixels,alpha,2,0,0,1,0,1.5f,.5f,.5f,.5f),0,0);
  const uint8_t partial[]={255,85};
  check_sample(sample(pixels,partial,2,0,0,1,0,1,.5f,.5f,.5f),uint16_t((23<<11)|8),170);

  const uint16_t square[]={red,green,blue,white};
  const uint8_t one_visible[]={255,0,0,0};
  check_sample(sample(square,one_visible,2,0,0,1,1,1,1,.5f,.5f),red,64);
  const uint8_t invisible[]={0,0,0,0};
  check_sample(sample(square,invisible,2,0,0,1,1,1,1,.5f,.5f),0,0);

  const uint16_t black[]={0,white};
  check_sample(sample(black,nullptr,2,0,0,1,0,.5f,.5f,.5f,.5f),0,255);
  check_sample(sample(black,alpha,2,0,0,1,0,1,.5f,.5f,.5f),0,128);
  const uint8_t black_alpha[]={73,0};
  check_sample(sample(black,black_alpha,2,0,0,1,0,.5f,.5f,.5f,.5f),0,73);
}

void atlas_edges_and_bounded_footprints() {
  uint16_t pixels[25];
  uint8_t alpha[25];
  for(int v=0;v<5;++v) for(int u=0;u<5;++u) {
    const bool inside=u>=1&&u<=3&&v>=1&&v<=3;
    pixels[v*5+u]=inside?red:blue;
    alpha[v*5+u]=inside?uint8_t(73):uint8_t(255);
  }
  const float positions[]={-100,1,1.125f,1.5f,2,3.5f,3.875f,4,100};
  for(float u:positions) for(float v:positions) {
    check_sample(sample(pixels,nullptr,5,1,1,3,3,u,v,.5f,.5f),red,255);
    check_sample(sample(pixels,alpha,5,1,1,3,3,u,v,.5f,.5f),red,73);
    check_sample(sample(pixels,alpha,5,1,1,3,3,u,v,32,64),red,73);
  }
  // A one-cell atlas rectangle must clamp both axes independently, even far
  // outside the texture. The differently coloured adjacent cells stay unused.
  for(float u:positions) for(float v:positions)
    check_sample(sample(pixels,alpha,5,2,2,2,2,u,v,8,.25f),red,73);
  check_sample(sample(pixels,alpha,5,2,2,2,2,std::numeric_limits<float>::max(),
                      -std::numeric_limits<float>::max(),1,1),red,73);

  const uint16_t square[]={red,green,blue,white};
  const float footprints[]={1,2,16,std::numeric_limits<float>::max()};
  for(float footprint:footprints) {
    const Sample expected=sample(square,nullptr,2,0,0,1,1,.75f,1.125f,1,1);
    check_sample(sample(square,nullptr,2,0,0,1,1,.75f,1.125f,footprint,footprint),expected.color,expected.alpha);
    const Sample mixed=sample(square,nullptr,2,0,0,1,1,.75f,1.125f,.25f,1);
    check_sample(sample(square,nullptr,2,0,0,1,1,.75f,1.125f,.25f,footprint),mixed.color,mixed.alpha);
  }
}
void wrapped_mesh_edges_and_repetition() {
  using sdk::pixel_art_detail::sample_wrapped;
  const uint16_t square[]={red,green,blue,white};
  // Both axes cross texel zero, including negative and multiply-repeated UVs.
  // Compare to an explicitly repeated image through the existing box sampler,
  // rather than duplicating its channel/weight arithmetic.
  uint16_t repeated[8*8];
  for(int y=0;y<8;++y) for(int x=0;x<8;++x) repeated[y*8+x]=square[(y&1)*2+(x&1)];
  for(float u:{-.25f,0.f,.125f,.5f,1.f,1.875f,2.f,8.f})
    for(float v:{-.125f,0.f,.5f,1.f,2.f,8.125f})
      for(float footprint:{.25f,.5f,1.f,8.f}) {
        float ru=std::fmod(u,2.f),rv=std::fmod(v,2.f);
        if(ru<0) ru+=2.f;
        if(rv<0) rv+=2.f;
        const auto expected=sample(repeated,nullptr,8,0,0,7,7,ru+2.f,rv+2.f,footprint,footprint);
        check_sample(sample_wrapped(square,1,1,u,v,footprint,footprint),expected.color,255);
      }
  const uint16_t single[]={green};
  check_sample(sample_wrapped(single,0,0,-12.125f,8.f,1.f,.5f),green,255);
}

void opaque_weights_and_large_repeated_coordinates() {
  using namespace sdk::pixel_art_detail;
  const uint16_t square[]={red,green,blue,white};
  // Exact binary weights exercise opaque two/four-tap blends without allowing
  // wrapping optimizations to change filter rounding or lose black texels.
  for(int y=0;y<=16;++y) for(int x=0;x<=16;++x) {
    const float wx=float(x)/16.0f,wy=float(y)/16.0f;
    const auto result=sample_axes(square,nullptr,2,{0,1,wx},{0,1,wy});
    const auto r=uint16_t(31.0f*((1.0f-wx)*(1.0f-wy)+wx*wy)+.5f);
    const auto g=uint16_t(63.0f*wx+.5f);
    const auto b=uint16_t(31.0f*wy+.5f);
    check_sample(result,uint16_t((r<<11)|(g<<5)|b),255);
  }
  // Large UVs and the signed-int conversion boundaries must retain the same
  // fractional footprint and wrap safely, including the fmod fallback.
  const float coordinates[]={-std::numeric_limits<float>::max(),-2147483648.0f,
    -2147483520.0f,-1024.125f,-64.0f,-.125f,0.0f,63.875f,64.0f,
    1024.125f,2147483520.0f,2147483648.0f,std::numeric_limits<float>::max()};
  for(uint32_t mask:{0u,1u,7u,63u}) for(float coordinate:coordinates)
    for(float footprint:{.125f,.5f,1.0f}) {
      const float size=float(mask+1u);
      float wrapped=std::fmod(coordinate,size);
      if(wrapped<0) wrapped+=size;
      auto expected=sample_axis(wrapped+1.0f,footprint,0,int(mask)+2);
      expected.first=int(uint32_t(expected.first-1)&mask);
      expected.second=int(uint32_t(expected.second-1)&mask);
      const auto actual=sample_axis_wrapped(coordinate,footprint,mask);
      CHECK(actual.first==expected.first&&actual.second==expected.second);
      CHECK(actual.second_weight==expected.second_weight);
    }
}

}

int main() {
  pixel_perfect_two_times_alignment();
  fractional_boundaries_and_feature_preservation();
  premultiplied_alpha_and_opaque_black();
  atlas_edges_and_bounded_footprints();
  wrapped_mesh_edges_and_repetition();
  opaque_weights_and_large_repeated_coordinates();
  std::puts("pixel_art_sampling_test passed");
}
