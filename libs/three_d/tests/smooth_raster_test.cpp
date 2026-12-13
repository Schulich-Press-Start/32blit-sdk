#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>

#include "Rendering/Pipeline/Rasterizer/Smooth.hpp"

namespace {
#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); return false; \
} } while (false)

constexpr int width = pip3D::SCREEN_WIDTH;
constexpr int height = pip3D::SCREEN_BAND_HEIGHT;
constexpr uint16_t untouched = 0x39e7;
constexpr int bayer[4][4] = {
    {0,512,128,640}, {768,256,896,384},
    {192,704,64,576}, {960,448,832,320}};
using Fixed = sdk::raster_detail::interpolated_fixed;

// Mathematical floor and channel clamping, independent of signed shifts and
// production interpolation. All fixture integers are exactly representable.
uint16_t reference_color(const std::array<long double,4>& attrs, int x, int y) {
    const auto channel = [&](int i, int maximum) {
        return int(std::clamp(std::floor((attrs[i]+bayer[y&3][x&3])/1024),
                              0.0L, static_cast<long double>(maximum)));
    };
    return uint16_t((channel(0,31)<<11) | (channel(1,63)<<5) | channel(2,31));
}
uint16_t reference_depth(long double depth) {
    long double value = std::fmod(std::floor(depth/16384), 65536);
    if (value < 0) value += 65536;
    return uint16_t(value);
}
uint16_t initial_depth(int x, int y) {
    // Rejection preserves both the foreground and its shadow flag. An accepted
    // sample must clear the flag, including a previously empty marked sample.
    return uint16_t(0x8000u | ((x+y)%3 == 0 ? 30000u : 0u));
}

bool spans() {
    std::array<uint16_t,width*height> pixels;
    pip3D::ZBuffer depth;
    pip3D::Rasterizer::InterpolatedParamsN<pip3D::Rasterizer::SmoothShader,4> params{};
    params.frameBuffer = pixels.data(); params.zbBase = depth.data();
    params.width = width; params.height = height;
    // Short and long rows cover every four-pixel packet and scalar-tail length.
    // Both gradient signs exercise cancellation at large positive x offsets;
    // origins and row increments also exceed the old 32-bit representation.
    for (int count=1; count<=11; ++count) for (int sign : {-1,1}) {
        const int start = std::min(133,width-12), first_y = 2, rows = 3;
        const Fixed dx = sign*Fixed(18187308), dy = -sign*Fixed(2500000000LL);
        params.dz_dx_fixed=dx; params.dz_dy_fixed=dy;
        params.dz_dx2_fixed=dx*2; params.dz_dx3_fixed=dx*3; params.dz_dx4_fixed=dx*4;
        const std::array<Fixed,4> color_dx = {sign*Fixed(800000000), -sign*Fixed(900000000), dx, 0};
        const std::array<Fixed,4> color_dy = {dy, -dy, dy, 0};
        std::array<Fixed,4> origin;
        for (int i=0; i<4; ++i) {
            params.da_dx_fixed[i]=color_dx[i]; params.da_dy_fixed[i]=color_dy[i];
            params.da_dx2_fixed[i]=color_dx[i]*2;
            params.da_dx3_fixed[i]=color_dx[i]*3;
            params.da_dx4_fixed[i]=color_dx[i]*4;
            origin[i]=(i==1 ? 32768 : 16384)-color_dx[i]*start;
        }
        const Fixed z_origin=Fixed(14000)*16384-dx*start;
        pixels.fill(untouched);
        for (int y=0; y<height; ++y) for (int x=0; x<width; ++x)
            depth.data()[y*width+x]=initial_depth(x,y);
        pip3D::Rasterizer::fillInterpolatedHalfN<pip3D::Rasterizer::SmoothShader,4>(
            float(start),0, float(start),height,
            float(start+count),0, float(start+count),height,
            first_y+rows, z_origin,origin.data(),first_y,params);
        for (int y=0; y<height; ++y) for (int x=0; x<width; ++x) {
            uint16_t expected_depth=initial_depth(x,y), expected_color=untouched;
            if (y>=first_y && y<first_y+rows && x>=start && x<start+count) {
                const uint16_t candidate=reference_depth(static_cast<long double>(z_origin)+
                    static_cast<long double>(dx)*x+static_cast<long double>(dy)*(y-first_y));
                if (candidate>(expected_depth&0x7fff)) {
                    std::array<long double,4> attrs;
                    for (int i=0; i<4; ++i) attrs[i]=static_cast<long double>(origin[i])+
                        static_cast<long double>(color_dx[i])*x+static_cast<long double>(color_dy[i])*(y-first_y);
                    expected_depth=candidate; expected_color=reference_color(attrs,x,y);
                }
            }
            CHECK(depth.data()[y*width+x]==expected_depth);
            CHECK(pixels[y*width+x]==expected_color);
        }
    }
    return true;
}

bool triangles() {
    std::array<uint16_t,width*height> pixels;
    pip3D::ZBuffer depth;
    pip3D::DisplayConfig config(width,height);
    pip3D::Rasterizer::g_fogState={};
    // Constant color/depth makes the independently known pixel contract exact
    // while large/negative coordinates exercise clipped row and edge setup.
    for (float offset : {-1000000.0f, -1.0f, 0.0f}) {
        pixels.fill(untouched); depth.clear();
        CHECK(pip3D::Rasterizer::fillTriangleSmooth(
            offset,offset,12345, float(width+32)-3*offset,offset,12345,
            offset,float(height+32)-3*offset,12345,
            1,0,0, 1,0,0, 1,0,0, pixels.data(),&depth,config));
        for (int y=0; y<height; ++y) for (int x=0; x<width; ++x) {
            const double diagonal=(double(x)+.5-offset)/(width+32.0-4*offset)+
                                  (double(y)+.5-offset)/(height+32.0-4*offset);
            // Only inspect interiors, independently away from raster edges.
            if (diagonal<.98) {
                CHECK(pixels[y*width+x]==0xf800);
                CHECK(depth.data()[y*width+x]==12345);
            } else if (diagonal>1.02) {
                CHECK(pixels[y*width+x]==untouched);
                CHECK(depth.data()[y*width+x]==0);
            }
        }
    }
    // The existing Smooth ceil convention covers x on this subpixel strip.
    // Its centre extrapolates beyond the bounded vertex colors: the shader's
    // existing channel clamping must occur after the large affine cancellation.
    const float centre=float(std::min(133,width-2));
    for (int sign : {-1,1}) {
        pixels.fill(untouched); depth.clear();
        const float side=centre+1.0f/1024;
        const float red=sign>0 ? 1.0f : 0.0f, green=1-red;
        CHECK(pip3D::Rasterizer::fillTriangleSmooth(
            centre,0,12345, side,float(height)/2,12345, centre,float(height),12345,
            red,green,0, green,red,0, red,green,0, pixels.data(),&depth,config));
        const int x=int(centre);
        for (int y=height/4; y<3*height/4; ++y) {
            CHECK(depth.data()[y*width+x]==12345);
            CHECK(pixels[y*width+x]==(sign>0 ? 0x07e0 : 0xf800));
        }
    }
    return true;
}

bool range_edges() {
    std::array<uint16_t,width*height> pixels;
    pip3D::ZBuffer depth;
    pip3D::Rasterizer::InterpolatedParamsN<pip3D::Rasterizer::SmoothShader,4> params{};
    params.frameBuffer=pixels.data(); params.zbBase=depth.data();
    params.width=width; params.height=height;
    params.dz_dx_fixed=128; params.dz_dx2_fixed=256; params.dz_dx3_fixed=384; params.dz_dx4_fixed=512;
    params.dz_dy_fixed=512;
    const Fixed low=std::numeric_limits<int32_t>::min(), high=std::numeric_limits<int32_t>::max();
    for (Fixed value : {low-1,low,low+1,Fixed(13000),high-960,high-959,high}) for (int sign : {-1,1}) {
        const Fixed dx=sign*11, dy=-sign*7;
        std::array<Fixed,4> origin;
        origin.fill(value);
        for (int i=0; i<4; ++i) {
            params.da_dx_fixed[i]=dx; params.da_dx2_fixed[i]=dx*2;
            params.da_dx3_fixed[i]=dx*3; params.da_dx4_fixed[i]=dx*4; params.da_dy_fixed[i]=dy;
        }
        pixels.fill(untouched);
        for (int y=0; y<height; ++y) for (int x=0; x<width; ++x)
            depth.data()[y*width+x]=initial_depth(x,y);
        pip3D::Rasterizer::fillInterpolatedHalfN<pip3D::Rasterizer::SmoothShader,4>(
            8,0,8,4,15,0,15,4,2,Fixed(14567)*16384,origin.data(),0,params);
        for (int y=0; y<height; ++y) for (int x=0; x<width; ++x) {
            uint16_t expected_depth=initial_depth(x,y), expected_color=untouched;
            if (y<2 && x>=8 && x<15 && 14567>(expected_depth&0x7fff)) {
                std::array<long double,4> attrs;
                attrs.fill(static_cast<long double>(value)+dx*x+dy*y);
                expected_depth=14567; expected_color=reference_color(attrs,x,y);
            }
            CHECK(depth.data()[y*width+x]==expected_depth);
            CHECK(pixels[y*width+x]==expected_color);
        }
    }
    return true;
}

bool phong_attributes() {
    std::array<std::array<uint16_t,width*height>,2> pixels;
    std::array<std::array<uint16_t,width*height>,2> stored_depth;
    pip3D::ZBuffer depth;
    pip3D::Rasterizer::InterpolatedParamsN<pip3D::Rasterizer::PhongShader,8> params{};
    params.width=width; params.height=height; params.zbBase=depth.data();
    params.shader.camPos={0,0,-4};
    params.shader.baseR=.8f; params.shader.baseG=.4f; params.shader.baseB=.2f;
    // Homogeneous attributes represent the same position and unit normal.
    // The second representation exceeds 32 bits, but division by q must keep
    // the same actual lit RGB565 samples, not wrap or saturate the attributes.
    for (int representation=0; representation<2; ++representation) {
        const Fixed scale=representation==0 ? 65536 : Fixed(65536)*65536;
        const std::array<Fixed,8> attrs={2*scale,scale,3*scale,0,scale,0,scale,14000};
        pixels[representation].fill(untouched); depth.clear();
        params.frameBuffer=pixels[representation].data();
        pip3D::Rasterizer::fillInterpolatedHalfN<pip3D::Rasterizer::PhongShader,8>(
            8,0,8,4,15,0,15,4,2,Fixed(14000)*16384,attrs.data(),0,params);
        std::copy(depth.data(),depth.data()+width*height,stored_depth[representation].begin());
    }
    CHECK(pixels[0]==pixels[1]); CHECK(stored_depth[0]==stored_depth[1]);
    for (int y=0; y<2; ++y) for (int x=8; x<15; ++x) {
        CHECK(stored_depth[1][y*width+x]==14000);
        CHECK(pixels[1][y*width+x]!=0 && pixels[1][y*width+x]!=untouched);
    }
    return true;
}
}

int main() {
    if (!spans() || !triangles() || !range_edges() || !phong_attributes()) return 1;
    std::puts("Smooth raster: wide affine cancellation, row/span tails, clipping, RGB565, strict depth and Phong attributes passed");
}
