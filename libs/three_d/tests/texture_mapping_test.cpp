#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <random>
#include <utility>
#include <vector>

#include "Core/Color.hpp"
#include "Camera/Camera.hpp"
#include "Rendering/Pipeline/Rasterizer/Textured.hpp"
#include "Rendering/Pipeline/Rasterizer/Lightmap.hpp"

namespace {
#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); return false; \
} } while (false)

constexpr int width = pip3D::SCREEN_WIDTH, height = pip3D::SCREEN_HEIGHT;
constexpr int band_height = pip3D::SCREEN_BAND_HEIGHT;
constexpr double focal_length = height * .75;
constexpr uint16_t untouched_color = 0xb5adu;
// Classify float-vs-double threshold crossings; never bias sampled coordinates.
// Geometric tolerance is in plane/world units (under .02 screen pixel here).
constexpr double texel_tolerance = .001, geometric_tolerance = .0001;
constexpr int triangles[2][6] = {{0,1,2,0,2,3}, {0,1,3,1,2,3}};
constexpr double corners[4][2] = {{-3,-2},{3,-2},{3,2},{-3,2}};
constexpr float atlas_u[4] = {.05f,.95f,.95f,.05f};
constexpr float atlas_v[4] = {.05f,.05f,.95f,.95f};

struct Vertex { float x,y,z,u,v,w; };
struct Pose { double x,z,yaw; };
struct Image {
    std::vector<uint16_t> color = std::vector<uint16_t>(width*height);
    std::vector<uint16_t> depth = std::vector<uint16_t>(width*height);
};
enum class Mapping { Base, General, Affine, LightmapBase, Atlas, Combined, SolidAtlas };

uint16_t initial_depth(int x, int y) {
    // Include rejected foreground and empty shadow-marked pixels. Accepted
    // writes must clear the old mark; rejection must preserve both planes.
    return uint16_t(0x8000u | ((x%19 == 0 && y%13 == 0) ? 0x7ffeu : 0u));
}
uint16_t grid(int x, int y) {
    if ((x&7) == 0 || (y&7) == 0) return 0xffff;
    if (((x-y)&31) == 0) return 0xf800;
    return ((x>>3)^(y>>3))&1 ? 0x2145 : 0x0619;
}
uint16_t atlas_color(int x, int y) { return (((x>>3)^(y>>3))&1) ? 0xffff : 0x39e7; }
uint16_t modulate(uint16_t base, uint16_t light) {
    const unsigned r = (light>>11) + (light>>15);
    const unsigned g = ((light>>5)&63) + ((light>>10)&1);
    const unsigned b = (light&31) + ((light>>4)&1);
    const unsigned red = (((base>>11)*r+16)>>5)<<11;
    const unsigned green = (((((base>>5)&63)*g+32)>>6)<<5);
    const unsigned blue = ((base&31)*b+16)>>5;
    return uint16_t(red | green | blue);
}
Pose pose(int frame) { return {-.21+frame*.017, .07+frame*.006, .025+frame*.0015}; }
std::array<Vertex,4> project(Pose camera, bool constant_row_q=false) {
    pip3D::Matrix4x4 vp;
    std::fill(vp.m, vp.m+16, 0.0f);
    const float c = float(std::cos(camera.yaw)), s = float(std::sin(camera.yaw));
    vp.m[0] = c*float(focal_length)/(width*.5f); vp.m[8] = -s*float(focal_length)/(width*.5f);
    vp.m[12] = float(-c*camera.x+s*camera.z)*float(focal_length)/(width*.5f);
    vp.m[5] = float(focal_length)/(height*.5f);
    vp.m[3] = s; vp.m[11] = c; vp.m[15] = float(-s*camera.x-c*camera.z);
    pip3D::g_wBufferScale = 10000;
    std::array<Vertex,4> out;
    for (int i=0; i<4; ++i) {
        const double x=corners[i][0], y=corners[i][1], z=6+(constant_row_q ? 0 : .95)*x+.6*y;
        const auto p=pip3D::CameraController::project({float(x),float(y),float(z)},vp,width*.5f,height*.5f,0,0);
        out[i]={p.x,p.y,p.z,float(((x+3)*48+3.173)/64),float(((y+2)*48+2.391)/64),
            float((x-camera.x)*std::sin(camera.yaw)+(z-camera.z)*std::cos(camera.yaw))};
    }
    return out;
}

struct Hit { double x,y,t; };
Hit intersect(Pose camera, int x, int y, bool constant_row_q) {
    // Independent camera ray / z=6+slope*x+.6*y intersection: no rasterizer
    // planes, projected-vertex interpolation, reciprocal helper or UV stepping.
    const double slope=constant_row_q ? 0 : .95;
    const double c=std::cos(camera.yaw), s=std::sin(camera.yaw);
    const double rx=(x+.5-width*.5)/focal_length, ry=-(y+.5-height*.5)/focal_length;
    const double dx=s+c*rx, dy=ry, dz=c-s*rx;
    const double t=(6+slope*camera.x-camera.z)/(dz-slope*dx-.6*dy);
    return {camera.x+t*dx,t*dy,t};
}
double edge_distance(double coordinate) { return std::abs(coordinate-std::round(coordinate)); }

void render(const std::array<Vertex,4>& vertices, int diagonal, Mapping mapping,
            const pip3D::Texture& texture, const pip3D::LMPaletteAtlas& atlas,
            Image& out, bool gradient=false, bool constant_atlas=false,
            pip3D::LMSampling sampling=pip3D::LMSampling::Nearest,
            int mip_bias=0, bool pixel_art=false) {
    using namespace pip3D;
    const float constant_u[4] = {.25f,.25f,.25f,.25f};
    const float constant_v[4] = {.75f,.75f,.75f,.75f};
    const float *au=constant_atlas ? constant_u : atlas_u;
    const float *av=constant_atlas ? constant_v : atlas_v;
    // Zero-density fog forces the general path without changing sampled colour.
    Rasterizer::g_fogState = {};
    Rasterizer::g_fogState.enabled = mapping == Mapping::General;
    Rasterizer::g_fogState.wScale = 10000;
    Rasterizer::rebuildFogLut();
    Rasterizer::g_mipmapsEnabled = true;
    Rasterizer::g_mipmapBias = mip_bias;
    Rasterizer::g_bakedState.lmSampling = uint8_t(sampling);
    std::fill(out.color.begin(),out.color.end(),untouched_color);
    DisplayConfig config(width,band_height);
    ZBuffer depth;
    for (int band=0; band<pip3D::SCREEN_BAND_COUNT; ++band) {
        for (int y=0; y<band_height; ++y) for (int x=0; x<width; ++x)
            depth.data()[y*width+x] = initial_depth(x,y+band*band_height);
        for (int tri=0; tri<2; ++tri) {
            const int ai=triangles[diagonal][tri*3], bi=triangles[diagonal][tri*3+1], ci=triangles[diagonal][tri*3+2];
            const auto &a=vertices[ai], &b=vertices[bi], &c=vertices[ci];
            auto* pixels=out.color.data()+band*width*band_height;
            if (mapping == Mapping::SolidAtlas)
                Rasterizer::fillTriangleSolidLM(a.x,a.y-band*band_height,a.z,b.x,b.y-band*band_height,b.z,c.x,c.y-band*band_height,c.z,
                    au[ai],av[ai],au[bi],av[bi],au[ci],av[ci],a.w,b.w,c.w,0xffff,atlas,pixels,&depth,config);
            else if (mapping >= Mapping::LightmapBase)
                Rasterizer::fillTriangleTexturedLM(a.x,a.y-band*band_height,a.z,b.x,b.y-band*band_height,b.z,c.x,c.y-band*band_height,c.z,
                    a.u,a.v,b.u,b.v,c.u,c.v,au[ai],av[ai],au[bi],av[bi],au[ci],av[ci],
                    a.w,b.w,c.w,texture,atlas,pixels,&depth,config);
            else {
                const float ar=gradient ? .3f : 1, br=gradient ? .7f : 1;
                Rasterizer::fillTriangleTextured(a.x,a.y-band*band_height,a.z,b.x,b.y-band*band_height,b.z,c.x,c.y-band*band_height,c.z,
                    a.u,a.v,b.u,b.v,c.u,c.v,a.w,b.w,c.w,ar,ar,ar,br,br,br,1,1,1,
                    texture,pixels,&depth,config,mapping==Mapping::Affine,pixel_art);
            }
        }
        std::copy(depth.data(),depth.data()+width*band_height,out.depth.data()+band*width*band_height);
    }
}

bool check_plane(const Image& image, Pose camera, int diagonal, Mapping mapping, int frame, bool constant_row_q) {
    const bool lightmap=mapping>=Mapping::LightmapBase;
    const bool base=mapping!=Mapping::Atlas && mapping!=Mapping::SolidAtlas;
    const bool atlas=lightmap && mapping!=Mapping::LightmapBase;
    for (int y=0; y<height; ++y) for (int x=0; x<width; ++x) {
        const int index=y*width+x;
        if ((initial_depth(x,y)&0x7fff) != 0) {
            CHECK(image.depth[index]==initial_depth(x,y));
            CHECK(image.color[index]==untouched_color);
            continue;
        }
        const auto hit=intersect(camera,x,y,constant_row_q);
        const double margin=std::min(3-std::abs(hit.x),2-std::abs(hit.y));
        if (hit.t<=0 || margin < -geometric_tolerance) {
            CHECK(image.depth[index]==initial_depth(x,y));
            CHECK(image.color[index]==untouched_color);
            continue;
        }
        // Exclude only the projected outer edge and shared triangle edge.
        const double diagonal_y=(diagonal==0 ? 2.0/3 : -2.0/3)*hit.x;
        if (margin<=geometric_tolerance || std::abs(hit.y-diagonal_y)<=geometric_tolerance) continue;
        CHECK(image.depth[index] != 0 && (image.depth[index]&0x8000u)==0);
        const double u=(hit.x+3)*48+3.173, v=(hit.y+2)*48+2.391;
        const double au=(.05+(hit.x+3)*.9/6)*256, av=(.05+(hit.y+2)*.9/4)*256;
        if ((base && std::min(edge_distance(u),edge_distance(v))<=texel_tolerance) ||
            (atlas && std::min(edge_distance(au),edge_distance(av))<=texel_tolerance)) continue;
        uint16_t expected=base ? grid(int(std::floor(u))&63,int(std::floor(v))&63) : 0xffff;
        if (atlas) expected=modulate(expected,atlas_color(int(std::floor(au)),int(std::floor(av))));
        if (image.color[index] != expected) {
            std::fprintf(stderr,"Mapping error mode=%d frame=%d diagonal=%d pixel=(%d,%d) actual=%04x expected=%04x UV=(%.9f,%.9f) atlas=(%.9f,%.9f)\n",
                int(mapping),frame,diagonal,x,y,unsigned(image.color[index]),unsigned(expected),u,v,au,av);
            return false;
        }
    }
    return true;
}

bool moving_plane() {
    std::array<uint16_t,4096> pixels;
    std::array<uint32_t,1024> meta;
    pip3D::Texture texture; texture.data=pixels.data(); texture.shiftU=6; texture.shiftV=6;
    pip3D::LMPaletteAtlas atlas; atlas.meta=meta.data(); atlas.width=256; atlas.height=256; atlas.wBlocks=32;
    Image fast,general,depth_control,lightmapped;
    for (bool constant_row_q : {false,true})
    for (int frame : {0,3,7,12,18,23}) for (int diagonal : {0,1}) {
        auto camera=pose(frame);
        // The camera is axis aligned; q is constant across each row.
        if (constant_row_q) camera.yaw=0;
        const auto vertices=project(camera,constant_row_q);
        for (int y=0; y<64; ++y) for (int x=0; x<64; ++x) pixels[y*64+x]=grid(x,y);
        render(vertices,diagonal,Mapping::Base,texture,atlas,fast);
        render(vertices,diagonal,Mapping::General,texture,atlas,general);
        render(vertices,diagonal,Mapping::Affine,texture,atlas,depth_control);
        CHECK(check_plane(fast,camera,diagonal,Mapping::Base,frame,constant_row_q));
        CHECK(check_plane(general,camera,diagonal,Mapping::General,frame,constant_row_q));
        // Linear-row fixed16.16 sampling may differ only at the separately
        // classified texel thresholds, so do not pin those pixels byte-for-byte.
        if (!constant_row_q) CHECK(fast.color==general.color);
        CHECK(fast.depth==general.depth && fast.depth==depth_control.depth);
        // Gradient lighting uses the same fast/general sampling and depth states.
        if (frame==0) {
            render(vertices,diagonal,Mapping::Base,texture,atlas,fast,true);
            render(vertices,diagonal,Mapping::General,texture,atlas,general,true);
            if (!constant_row_q) CHECK(fast.color==general.color);
            CHECK(fast.depth==general.depth);
            CHECK(fast.depth==depth_control.depth);
        }
        if (frame!=0 && frame!=12 && frame!=23) continue;
        for (Mapping mapping : {Mapping::LightmapBase,Mapping::Atlas,Mapping::Combined,Mapping::SolidAtlas}) {
            for (int y=0; y<64; ++y) for (int x=0; x<64; ++x)
                pixels[y*64+x]=(mapping==Mapping::Atlas) ? 0xffff : grid(x,y);
            for (int y=0; y<32; ++y) for (int x=0; x<32; ++x)
                meta[y*32+x]=0x80000000u | (mapping==Mapping::LightmapBase ? 0xffff : atlas_color(x*8,y*8));
            render(vertices,diagonal,mapping,texture,atlas,lightmapped);
            CHECK(check_plane(lightmapped,camera,diagonal,mapping,frame,constant_row_q));
            CHECK(lightmapped.depth==depth_control.depth);
        }
    }
    return true;
}

int wrap_floor(double value, int size) {
    double wrapped=std::fmod(std::floor(value),double(size));
    if (wrapped<0) wrapped+=size;
    return int(wrapped);
}
bool repeated_uvs() {
    constexpr int size=2048;
    std::vector<uint16_t> pixels(size*size);
    for (int y=0; y<size; ++y) for (int x=0; x<size; ++x)
        pixels[y*size+x]=uint16_t((((x*13+y*3)&31)<<11)|(((x*7+y*11)&63)<<5)|((x^y)&31));
    pip3D::Texture texture; texture.data=pixels.data(); texture.shiftU=11; texture.shiftV=11;
    std::array<uint32_t,1024> white_meta;
    white_meta.fill(0x8000ffffu);
    pip3D::LMPaletteAtlas atlas;
    atlas.meta=white_meta.data(); atlas.width=256; atlas.height=256; atlas.wBlocks=32;
    Image fast,general,control,lightmapped;
    const float negative_tiny=-std::numeric_limits<float>::denorm_min();
    for (const auto& uv : std::array<std::array<float,2>,8>{{
            {{32.126f,-32.126f}},{{-320.126f,320.126f}},{{1000000,-1000000}},
            {{-1000000,1000000}},{{-1e-8f,.126f}},{{.126f,-1e-8f}},
            {{negative_tiny,.126f}},{{.126f,negative_tiny}}}}) {
        auto vertices=project(pose(7));
        for (auto& vertex:vertices) { vertex.u=uv[0]; vertex.v=uv[1]; }
        const uint16_t expected=pixels[wrap_floor(double(uv[1])*size,size)*size+wrap_floor(double(uv[0])*size,size)];
        render(vertices,0,Mapping::Base,texture,atlas,fast);
        render(vertices,0,Mapping::General,texture,atlas,general);
        render(vertices,0,Mapping::Affine,texture,atlas,control);
        render(vertices,0,Mapping::LightmapBase,texture,atlas,lightmapped);
        CHECK(fast.color==general.color && fast.depth==general.depth && fast.depth==control.depth);
        CHECK(fast.depth==lightmapped.depth);
        for (int i=0; i<width*height; ++i) if ((fast.depth[i]&0x8000u)==0) {
            if (fast.color[i]!=expected) {
                std::fprintf(stderr,"Repeated UV error UV=(%.9g,%.9g) pixel=%d actual=%04x expected=%04x\n",
                    double(uv[0]),double(uv[1]),i,unsigned(fast.color[i]),unsigned(expected));
                return false;
            }
            CHECK(control.color[i]==expected);
            CHECK(lightmapped.color[i]==expected);
        }
    }
    return true;
}
bool sampling_modes() {
    // Distinct mip colours catch accidental base-level addressing. The final
    // level still varies spatially, so nonlinear projective UVs remain tested.
    std::array<uint16_t,4096> pixels;
    pixels.fill(0xf81f);
    std::vector<uint16_t> mip_pixels(32*32+16*16+8*8);
    const uint16_t colors[4] = {0x2145,0x0619,0xc9fd,0x32c2};
    size_t offset = 0;
    for (int size : {32,16,8}) {
        for (int y=0; y<size; ++y) for (int x=0; x<size; ++x)
            mip_pixels[offset+y*size+x]=colors[(y>=size/2 ? 2 : 0)+(x>=size/2 ? 1 : 0)];
        offset += size*size;
    }
    pip3D::Texture texture;
    texture.data=pixels.data(); texture.shiftU=6; texture.shiftV=6;
    texture.mipData=mip_pixels.data(); texture.mipCount=3;
    std::array<uint32_t,1024> meta;
    for (int y=0; y<32; ++y) for (int x=0; x<32; ++x)
        meta[y*32+x]=0x80000000u | uint32_t(atlas_color(x*8,y*8));
    pip3D::LMPaletteAtlas atlas;
    atlas.meta=meta.data(); atlas.width=256; atlas.height=256; atlas.wBlocks=32;
    Image mip, filtered, lm, solid;
    const auto camera=pose(7);
    auto vertices=project(camera);
    // LOD bias applies only after minification is detected. Keep this fixture
    // minifying even in the largest supported framebuffer profile.
    for (auto& vertex:vertices) {vertex.u*=16;vertex.v*=16;}
    render(vertices,0,Mapping::General,texture,atlas,mip,false,false,pip3D::LMSampling::Nearest,3);
    render(vertices,0,Mapping::General,texture,atlas,filtered,false,false,pip3D::LMSampling::Nearest,3,true);
    for (int y=0; y<height; ++y) for (int x=0; x<width; ++x) {
        const int at=y*width+x;
        CHECK(mip.depth[at]==filtered.depth[at]);
        if ((mip.depth[at]&0x8000u)!=0) continue;
        const auto hit=intersect(camera,x,y,false);
        const double u=((hit.x+3)*48+3.173)*2, v=((hit.y+2)*48+2.391)*2;
        // Check the analytically solid texel interiors of the footprint filter;
        // boundary-band blending has its own independent sampler regression.
        if (std::abs(std::remainder(u,4.0)) < 1 || std::abs(std::remainder(v,4.0)) < 1) continue;
        const auto expected=colors[((int(std::floor(v))&7)>=4 ? 2 : 0)+((int(std::floor(u))&7)>=4 ? 1 : 0)];
        CHECK(mip.color[at]==expected);
        CHECK(filtered.color[at]==expected);
    }
    // Exact constant base AND atlas attributes, with q varying in both axes.
    // Integer atlas coordinates also exercise Dithered without a sample bias.
    texture.mipData=nullptr; texture.mipCount=0;
    pixels.fill(0xffff);
    for (auto& vertex:vertices) {vertex.u=.126f;vertex.v=-.126f;}
    for (auto sampling : {pip3D::LMSampling::Nearest,pip3D::LMSampling::Dithered}) {
        render(vertices,0,Mapping::Combined,texture,atlas,lm,false,true,sampling);
        render(vertices,1,Mapping::SolidAtlas,texture,atlas,solid,false,true,sampling);
        const auto expected=atlas_color(64,192);
        for (int at=0; at<width*height; ++at) {
            if ((lm.depth[at]&0x8000u)==0) CHECK(lm.color[at]==expected);
            if ((solid.depth[at]&0x8000u)==0) CHECK(solid.color[at]==expected);
        }
    }
    return true;
}
// Triangle setup compares float bits and works in NEON; the plain float expressions are the contract.
bool setup_helpers_match_plain_floats() {
    namespace setup=sdk::triangle_setup_detail;
    std::mt19937 random(11);
    const float special[]={0.0f,-0.0f,.5f,-.5f,1.0f,-1.0f,.25f,.251f,.2505f,8388607.5f,-8388609.0f,4e9f,1e-30f,59.5f,60.0f,60.5f};
    const auto value=[&](float low,float high) {
        return random()%4==0 ? special[random()%std::size(special)] : std::uniform_real_distribution<float>(low,high)(random);
    };
    size_t flat=0, empty=0;
    for (int i=0; i<200000; ++i) {
        std::array<setup::Corner,3> c;
        for (auto &corner : c) {
            const float light=value(-.2f,1.2f);
            corner={value(-9,330),value(-9,70),value(1,9),value(1,9),light,light,light,value(-40,40),value(-40,40)};
        }
        // Half the cases keep light within the flat limit of the first corner, or close to it.
        if (i&1) for (int k=1; k<3; ++k) {
            c[k].r=c[0].r+std::uniform_real_distribution<float>(-7e-4f,7e-4f)(random);
            c[k].g=c[0].g; c[k].b=c[0].b;
        }
        const setup::Corner *a=&c[0], *b=&c[1], *d=&c[2], *ra=a, *rb=b, *rd=d;
        setup::sort_by_y(a,b,d);
        if (ra->y>rb->y) std::swap(ra,rb);
        if (rb->y>rd->y) std::swap(rb,rd);
        if (ra->y>rb->y) std::swap(ra,rb);
        CHECK(a==ra && b==rb && d==rd);
        const auto row=[](float y) { return int(std::ceil(std::clamp(y-.5f,0.0f,60.0f))); };
        const auto rows=setup::covered_rows(*a,*b,*d,60);
        CHECK(rows.top==row(a->y) && rows.middle==row(b->y) && rows.bottom==row(d->y));
        empty+=rows.top==rows.bottom;
        CHECK(setup::whole(a->u)==std::trunc(a->u));
        const auto near=[](float p,float q) { return std::fabs(p-q)<1e-3f; };
        const bool same=near(a->r,b->r)&&near(b->r,d->r)&&near(a->g,b->g)&&near(b->g,d->g)&&near(a->b,b->b)&&near(b->b,d->b);
        CHECK(setup::same_light(*a,*b,*d)==same);
        flat+=same;
        const auto level=[](float light,float maximum) { return unsigned(std::clamp(light,0.0f,1.0f)*maximum+.5f); };
        const unsigned r=level(a->r,31), g=level(a->g,63), blue=level(a->b,31);
        const auto weights=setup::light_weights(*a);
        CHECK(weights.r==r+(r>>4) && weights.g==g+(g>>5) && weights.b==blue+(blue>>4));
    }
    CHECK(flat>1000 && flat<190000 && empty>1000);
    return true;
}
}

int main() {
    if (!setup_helpers_match_plain_floats() || !moving_plane() || !repeated_uvs() || !sampling_modes()) return 1;
    std::puts("Texture mapping: moving plane, both diagonals, fast/general, depth, repeated UVs, mip/filter and Lightmap passed");
    return 0;
}
