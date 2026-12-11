#pragma once
#include <cstddef>
#include <cstdint>
#include <cmath>

namespace sdk {
namespace pixel_art_detail {
struct Sample { uint16_t color; uint8_t alpha; };

struct AxisSample {
  int first,second;
  float second_weight;
};

// Integrate a box of width min(footprint,1) over piecewise-constant texels.
// Work in distances from an integer edge rather than subtracting the footprint
// from the coordinate: very small positive footprints still split 50/50 at an
// exact edge, even when their endpoints would round to the same float.
inline AxisSample sample_axis(float coordinate,float footprint,int minimum,int maximum) noexcept {
  if(coordinate<=float(minimum)+.5f) return {minimum,minimum,0};
  if(coordinate>=float(maximum)+.5f) return {maximum,maximum,0};
  const float width=footprint<1.0f?footprint:1.0f;
  const float half=width*.5f;
  // The valid atlas rectangle and edge clamps make this coordinate positive.
  const int texel=int(coordinate);
  const float fraction=coordinate-float(texel);
  if(fraction==0.0f||fraction<half) {
    const int previous=texel>minimum?texel-1:minimum;
    return {previous,texel,.5f+fraction/width};
  }
  const float distance=1.0f-fraction;
  if(distance<half) {
    const int next=texel<maximum?texel+1:maximum;
    return {texel,next,.5f-distance/width};
  }
  return {texel,texel,0};
}

// pixels is native RGB565 (R high 5 bits, G middle 6, B low 5). A null
// alpha plane means every texel is opaque, including RGB565 black. Otherwise
// alpha has the same row stride (texture_width) as pixels and is independent
// of colour. Rectangle bounds are inclusive texel indices, not UV edges.
// Caller supplies a valid nonempty rectangle with nonnegative indices in the
// texture, finite u/v, and finite positive footprints. Texel n occupies [n,n+1],
// centred at n+.5. Coordinate precision is that of float; no subtexel detail
// can be recovered once its spacing is below the input coordinate's ULP.
// Each axis clamps its footprint to one texel, so minification deliberately
// uses a bounded one-texel box (linear at width 1), not a many-tap area filter.
// Atlas edges extend their last texel; no tap can escape the rectangle.
// All weights and premultiplied channel sums use float. Output is straight
// RGB565 and alpha, each rounded to the nearest integer (half upward).
// Entirely transparent samples have canonical colour zero.
inline Sample sample_axes(const uint16_t* pixels,const uint8_t* alpha,uint16_t texture_width,
                          AxisSample x,AxisSample y) noexcept {
  if(x.first==x.second&&y.first==y.second) {
    const std::size_t index=std::size_t(y.first)*texture_width+std::size_t(x.first);
    const uint8_t a=alpha?alpha[index]:uint8_t(255);
    return {a?pixels[index]:uint16_t(0),a};
  }
  float coverage=0,red=0,green=0,blue=0;
  const int columns=x.first==x.second?1:2;
  const int rows=y.first==y.second?1:2;
  for(int row=0;row<rows;++row) {
    const int source_v=row?y.second:y.first;
    const float weight_v=rows==1?1.0f:(row?y.second_weight:1.0f-y.second_weight);
    for(int column=0;column<columns;++column) {
      const int source_u=column?x.second:x.first;
      const float weight_u=columns==1?1.0f:(column?x.second_weight:1.0f-x.second_weight);
      const std::size_t index=std::size_t(source_v)*texture_width+std::size_t(source_u);
      const uint16_t color=pixels[index];
      const float weight=weight_u*weight_v*float(alpha?alpha[index]:255);
      coverage+=weight;
      red+=weight*float((color>>11)&31);
      green+=weight*float((color>>5)&63);
      blue+=weight*float(color&31);
    }
  }
  if(coverage==0.0f) return {0,0};
  const float inverse=1.0f/coverage;
  const uint16_t r=uint16_t(red*inverse+.5f);
  const uint16_t g=uint16_t(green*inverse+.5f);
  const uint16_t b=uint16_t(blue*inverse+.5f);
  return {uint16_t((r<<11)|(g<<5)|b),uint8_t(coverage+.5f)};
}

inline Sample sample(const uint16_t* pixels,const uint8_t* alpha,uint16_t texture_width,
                     int min_u,int min_v,int max_u,int max_v,float u,float v,
                     float footprint_u,float footprint_v) noexcept {
  return sample_axes(pixels,alpha,texture_width,
                     sample_axis(u,footprint_u,min_u,max_u),sample_axis(v,footprint_v,min_v,max_v));
}

// Whole power-of-two mesh textures repeat, including the box's neighbouring
// taps at texel zero. Translate by one texel to reuse the unclamped interior
// axis rule, then wrap indices; do not infer atlas rectangles from mesh UVs.
inline AxisSample sample_axis_wrapped(float coordinate,float footprint,uint32_t mask) noexcept {
  const float size=float(mask+1u);
  float wrapped=coordinate;
  if(wrapped<0||wrapped>=size) {
    // Keep the fractional texel and mask only its integer part. Conversion is
    // bounded before narrowing; extreme finite inputs retain the fmod path.
    if(wrapped>-2147483648.0f&&wrapped<2147483648.0f) {
      const int whole=int(wrapped);
      wrapped=float(uint32_t(whole)&mask)+(wrapped-float(whole));
    } else {
      wrapped=std::fmod(wrapped,size);
    }
    if(wrapped<0) wrapped+=size;
  }
  AxisSample axis=sample_axis(wrapped+1.0f,footprint,0,int(mask)+2);
  axis.first=int(uint32_t(axis.first-1)&mask);
  axis.second=int(uint32_t(axis.second-1)&mask);
  return axis;
}

inline Sample sample_wrapped(const uint16_t* pixels,uint32_t mask_u,uint32_t mask_v,
                             float u,float v,float footprint_u,float footprint_v) noexcept {
  return sample_axes(pixels,nullptr,uint16_t(mask_u+1u),
                     sample_axis_wrapped(u,footprint_u,mask_u),sample_axis_wrapped(v,footprint_v,mask_v));
}
}
}
