#ifndef BLIT3D_RENDER_THREADS
#define BLIT3D_RENDER_THREADS 1
#endif
#if BLIT3D_RENDER_THREADS != 1 && BLIT3D_RENDER_THREADS != 2
#error BLIT3D_RENDER_THREADS must be 1 or 2
#endif
#ifndef BLIT3D_RENDER_WORKER_CPU
#define BLIT3D_RENDER_WORKER_CPU -1
#endif
#include "three_d.hpp"
#include "affine_3d.hpp"
#include "billboard_math.hpp"
#include <graphics/surface.hpp>
#include <engine/engine.hpp>
#include "Rendering/Renderer.hpp"
#include "Geometry/Mesh.hpp"
#include "Math/Quant.hpp"
#include <Platform.hpp>
#include "detail/ground_shadow.hpp"
#include "detail/round_shadow.hpp"
#include "detail/spot_light.hpp"
#include "BlitTextureLevels.hpp"
#include "detail/fog.hpp"
#include "detail/held_depth.hpp"
#include "detail/lens_flare.hpp"
#include "detail/particle_draw.hpp"
#include "detail/reflection_picture.hpp"
#include "detail/water.hpp"
#include "detail/weather.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#if BLIT3D_RENDER_THREADS == 2
#include "detail/render_worker.hpp"
#endif
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
#include "detail/cpu_profile.hpp"
#ifdef __linux__
#include <sched.h>
#endif
#endif
#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
#include "BlitRasterProfile.hpp"
#endif

namespace {
// Native buffers/counts are 32-bit, but raster spans/display coordinates are
// signed 16-bit and SDK Surface row_stride is unsigned 16-bit. Width multiples
// of 32 also satisfy solid/sky/cloud unrolling and all 32 exposure columns.
static_assert(pip3D::SCREEN_WIDTH > 0 && pip3D::SCREEN_WIDTH % 32 == 0 &&
              pip3D::SCREEN_WIDTH <= std::numeric_limits<int16_t>::max() &&
              size_t(pip3D::SCREEN_WIDTH) * 2 <= std::numeric_limits<uint16_t>::max());
static_assert(pip3D::SCREEN_HEIGHT > 0 && pip3D::SCREEN_HEIGHT <= std::numeric_limits<int16_t>::max());
static_assert(pip3D::SCREEN_BAND_COUNT > 0 && pip3D::SCREEN_BAND_COUNT <= 32 &&
              pip3D::SCREEN_HEIGHT % pip3D::SCREEN_BAND_COUNT == 0 && pip3D::SCREEN_BAND_HEIGHT >= 9);
std::atomic<bool> session_active{false};
// Accessed only while session_active holds exclusive creation rights.
uint64_t next_owner=1;
std::atomic<size_t> aligned_live{0};
BLIT3D_RENDER_LOCAL blit::Surface* output=nullptr;
BLIT3D_RENDER_LOCAL bool output_error=false, display_configured=false;
struct AlignmentHeader { void* raw; size_t bytes; };
uint16_t swap_channels(uint16_t p) { return uint16_t(((p&31u)<<11)|(p&0x7e0u)|((p>>11)&31u)); }
class SurfaceDisplay final : public pipcore::Display {
public:
 bool begin(uint8_t rotation) noexcept override { return display_configured && rotation==1; }
 bool setRotation(uint8_t rotation) noexcept override { return rotation==1; }
 uint16_t width() const noexcept override { return pip3D::SCREEN_WIDTH; }
 uint16_t height() const noexcept override { return pip3D::SCREEN_HEIGHT; }
 void fillScreen565(uint16_t color) noexcept override {
  if(!output) { output_error=true; return; }
  for(int y=0;y<height();++y) std::fill_n(reinterpret_cast<uint16_t*>(output->data+size_t(y)*output->row_stride),width(),swap_channels(color));
 }
 void writeRect565(int16_t x,int16_t y,int16_t w,int16_t h,const uint16_t* pixels,int32_t stride) noexcept override {
  if(!output || !pixels || x<0 || y<0 || w<=0 || h<=0 || stride<w || x+w>width() || y+h>height()) { output_error=true; return; }
  for(int row=0;row<h;++row) {
   auto* dst=reinterpret_cast<uint16_t*>(output->data+size_t(y+row)*output->row_stride)+x;
   const auto* src=pixels+size_t(row)*stride;
   for(int col=0;col<w;++col) dst[col]=swap_channels(src[col]);
  }
 }
};
SurfaceDisplay surface_display;
class SurfacePlatform final : public pipcore::Platform {
public:
 uint32_t nowMs() noexcept override { return blit::now(); }
 uint64_t nowUs() noexcept override { return blit::now_us(); }
 void* alloc(size_t bytes,pipcore::AllocCaps) noexcept override { return allocAligned(bytes,__STDCPP_DEFAULT_NEW_ALIGNMENT__); }
 void free(void* pointer) noexcept override { freeAligned(pointer); }
 void* allocAligned(size_t bytes,size_t align,pipcore::AllocCaps=pipcore::AllocCaps::Default) noexcept override {
  align=std::max(align,alignof(AlignmentHeader));
  if(!bytes || (align&(align-1)) || bytes>std::numeric_limits<size_t>::max()-align-sizeof(AlignmentHeader)) return nullptr;
  auto* raw=std::malloc(bytes+align-1+sizeof(AlignmentHeader)); if(!raw) return nullptr;
  auto address=(reinterpret_cast<uintptr_t>(raw)+sizeof(AlignmentHeader)+align-1)&~uintptr_t(align-1);
  auto* header=reinterpret_cast<AlignmentHeader*>(address)-1;*header={raw,bytes};aligned_live.fetch_add(bytes,std::memory_order_relaxed);
  return reinterpret_cast<void*>(address);
 }
 void freeAligned(void* pointer) noexcept override {
  if(!pointer) return;
  auto header=*(reinterpret_cast<AlignmentHeader*>(pointer)-1);aligned_live.fetch_sub(header.bytes,std::memory_order_relaxed);std::free(header.raw);
 }
 bool configDisplay(const pipcore::DisplayConfig& cfg) noexcept override {
  display_configured=cfg.width==pip3D::SCREEN_HEIGHT && cfg.height==pip3D::SCREEN_WIDTH && !cfg.swap;return display_configured;
 }
 bool beginDisplay(uint8_t rotation) noexcept override { return surface_display.begin(rotation); }
 pipcore::Display* display() noexcept override { return &surface_display; }
};
SurfacePlatform platform;
bool bounded(sdk::Vec3D v) { return sdk::vec3d_finite(v)&&std::fabs(v.x)<=1000000&&std::fabs(v.y)<=1000000&&std::fabs(v.z)<=1000000; }
pip3D::Vector3 vector(sdk::Vec3D v) { return {v.x,v.y,v.z}; }
pip3D::Color color(sdk::Color3D c) { return pip3D::Color::rgb(c.r,c.g,c.b); }
bool fail(sdk::Error3D& error,sdk::Error3D code) { error=code;return false; }
bool same(sdk::Vec3D a,sdk::Vec3D b) { return a.x==b.x&&a.y==b.y&&a.z==b.z; }
bool same(sdk::Color3D a,sdk::Color3D b) { return a.r==b.r&&a.g==b.g&&a.b==b.b; }
bool same(sdk::Texture3D a,sdk::Texture3D b) { return a.value.owner==b.value.owner&&a.value.generation==b.value.generation&&a.value.slot==b.value.slot; }
bool same(const sdk::Reflection3DValue& a,const sdk::Reflection3DValue& b) { return same(a.picture,b.picture)&&a.strength==b.strength&&same(a.tint,b.tint); }
bool same(const sdk::MeshRenderOptions3D& a,const sdk::MeshRenderOptions3D& b) {
 return a.lighting==b.lighting&&a.texture_mapping==b.texture_mapping&&a.double_sided==b.double_sided&&a.filter==b.filter&&a.vertex_colors==b.vertex_colors&&a.mipmaps==b.mipmaps&&a.held_in_front==b.held_in_front&&
  same(a.reflection,b.reflection);
}
bool same(const sdk::Billboard3DValue& a,const sdk::Billboard3DValue& b) {
 return a.mode==b.mode&&a.width==b.width&&a.height==b.height&&a.pivot_x==b.pivot_x&&a.pivot_y==b.pivot_y&&
  a.source_x==b.source_x&&a.source_y==b.source_y&&a.source_width==b.source_width&&a.source_height==b.source_height&&
  same(a.color,b.color)&&a.opacity==b.opacity&&a.alpha_cutoff==b.alpha_cutoff&&a.blend==b.blend&&a.lit==b.lit&&
  a.visible==b.visible&&a.flip_x==b.flip_x&&a.filter==b.filter&&a.clip_bottom==b.clip_bottom&&a.held_in_front==b.held_in_front;
}
// Order-sensitive 64-bit mixing step: submission order decides equal-depth pixels and alpha blending.
// Start from signature_seed, never from a revision: two small revisions would only be XORed together.
constexpr uint64_t signature_seed=1;
uint64_t mix(uint64_t signature,uint64_t value) {
 signature=(signature^value)*UINT64_C(0x9e3779b97f4a7c15);
 return signature^(signature>>32);
}
bool same(const sdk::Transform3DValue& a,const sdk::Transform3DValue& b) {
 return same(a.position,b.position)&&same(a.scale,b.scale)&&a.rotation_x==b.rotation_x&&a.rotation_y==b.rotation_y&&a.rotation_z==b.rotation_z&&a.rotation_w==b.rotation_w;
}
bool same(const sdk::Camera3DValue& a,const sdk::Camera3DValue& b) {
 return same(a.position,b.position)&&same(a.target,b.target)&&same(a.up,b.up)&&a.fov_degrees==b.fov_degrees&&a.near_plane==b.near_plane&&a.far_plane==b.far_plane&&a.aspect_ratio==b.aspect_ratio&&
  a.projection==b.projection&&a.view_height==b.view_height;
}
bool same(const sdk::Sky3DValue& a,const sdk::Sky3DValue& b) {
 return a.enabled==b.enabled&&same(a.top,b.top)&&same(a.middle,b.middle)&&same(a.horizon,b.horizon)&&same(a.ground,b.ground)&&
  same(a.sun,b.sun)&&same(a.sun_color,b.sun_color)&&a.sun_strength==b.sun_strength&&a.halo_degrees==b.halo_degrees&&
  same(a.moon,b.moon)&&a.moon_strength==b.moon_strength&&a.stars==b.stars&&same(a.cloud_light,b.cloud_light)&&
  same(a.cloud_shadow,b.cloud_shadow)&&a.clouds==b.clouds&&a.cloud_phase==b.cloud_phase&&
  a.cloud_softness==b.cloud_softness&&a.cloud_detail==b.cloud_detail&&a.cloud_size==b.cloud_size&&same(a.cloud_shape,b.cloud_shape)&&
  same(a.picture,b.picture)&&a.picture_turn==b.picture_turn&&a.picture_smooth==b.picture_smooth;
}
bool same(const sdk::Fog3DValue& a,const sdk::Fog3DValue& b) {
 return a.enabled==b.enabled&&a.start==b.start&&a.end==b.end&&same(a.color,b.color)&&a.skip_hidden==b.skip_hidden;
}
bool same(const sdk::Weather3DValue& a,const sdk::Weather3DValue& b) {
 return a.enabled==b.enabled&&a.kind==b.kind&&a.amount==b.amount&&a.wind_x==b.wind_x&&a.wind_z==b.wind_z&&a.time==b.time&&same(a.color,b.color);
}
bool same(const sdk::Water3DValue& a,const sdk::Water3DValue& b) {
 return same(a.position,b.position)&&a.yaw==b.yaw&&a.size_x==b.size_x&&a.size_z==b.size_z&&a.round==b.round&&same(a.color,b.color)&&
  a.clarity==b.clarity&&a.reflection==b.reflection&&a.ripples==b.ripples&&a.phase==b.phase;
}
bool same(const sdk::Environment3DValue& a,const sdk::Environment3DValue& b) {
 if(a.water_count!=b.water_count) return false;
 for(unsigned i=0;i<a.water_count;++i) if(!same(a.water[i],b.water[i])) return false;
 return same(a.sky,b.sky)&&same(a.fog,b.fog)&&same(a.weather,b.weather);
}
bool used(const sdk::Environment3DValue& value) { return value.sky.enabled||value.fog.enabled||value.weather.enabled||value.water_count; }
bool valid(const sdk::Environment3DValue& value) {
 const auto share=[](float v) { return v>=0&&v<=1; };
 const auto& sky=value.sky;
 if(sky.enabled&&!(bounded(sky.sun)&&bounded(sky.moon)&&share(sky.sun_strength)&&share(sky.moon_strength)&&share(sky.stars)&&
   share(sky.clouds)&&share(sky.cloud_phase)&&share(sky.picture_turn)&&share(sky.cloud_softness)&&share(sky.cloud_detail)&&
   sky.cloud_size>=.1f&&sky.cloud_size<=4&&sky.halo_degrees>=0&&sky.halo_degrees<=90)) return false;
 const auto& fog=value.fog;
 if(fog.enabled&&!(fog.start>=0&&fog.end>=fog.start&&fog.end<=1000000)) return false;
 const auto& weather=value.weather;
 if(weather.enabled&&!(weather.kind<=sdk::WeatherKind3D::Snow&&share(weather.amount)&&std::fabs(weather.wind_x)<=1000&&
   std::fabs(weather.wind_z)<=1000&&std::isfinite(weather.time))) return false;
 if(value.water_count>sdk::max_water3d) return false;
 for(unsigned i=0;i<value.water_count;++i) {
  const auto& water=value.water[i];
  if(!(bounded(water.position)&&std::fabs(water.yaw)<=1000&&water.size_x>0&&water.size_x<=1000000&&water.size_z>0&&water.size_z<=1000000&&
    share(water.clarity)&&share(water.reflection)&&share(water.ripples)&&share(water.phase))) return false;
 }
 return true;
}
using flat_view=sdk::flat_detail::View;
// Sky, fog, weather and water of one view. The owner thread prepares it before the bands are drawn;
// both lanes then only read it.
struct Atmosphere {
 sdk::Environment3DValue value{};
 // The view revision everything below belongs to.
 uint64_t revision=0;
 uint16_t background=0;
 uint8_t water_count=0;
 sdk::effects::NoiseTile clouds,ripples;
 sdk::effects::PreparedSky sky;
 // Drawn instead of `sky` while it has pixels; the renderer fills in which.
 sdk::effects::SkyPicture picture;
 sdk::effects::SkyRow rows[pip3D::SCREEN_HEIGHT];
 sdk::effects::Fog fog;
 sdk::effects::PreparedWeather weather;
 sdk::effects::PreparedWater water[sdk::max_water3d];
 sdk::effects::WaterSpan spans[sdk::max_water3d][pip3D::SCREEN_HEIGHT];
 static constexpr int guard_x=(pip3D::SCREEN_WIDTH-BLIT3D_SCREEN_WIDTH/BLIT3D_OUTPUT_SCALE)/2;
 static constexpr int guard_y=(pip3D::SCREEN_HEIGHT-BLIT3D_SCREEN_HEIGHT/BLIT3D_OUTPUT_SCALE)/2;
 sdk::effects::ShownSun sun;
 // Free points of the sun per band. A lane writes only the bands it draws; a reused band keeps its count.
 uint8_t sun_points[pip3D::SCREEN_BAND_COUNT]={};
 Atmosphere() {
  static_assert(float(pip3D::Z_DEPTH_MAX)==sdk::effects::depth_numerator);
  sdk::effects::build_noise_tile(clouds,4);sdk::effects::build_noise_tile(ripples,2);
 }
 // The sky and the weather of a flat camera are seen through a lens of its field of view: along parallel rays the
 // sky would be one colour. Its water is not drawn yet.
 void prepare(const sdk::Camera3DValue& camera,const flat_view* flat,uint64_t view_revision) {
  using namespace sdk::effects;
  if(revision==view_revision) return;
  revision=view_revision;water_count=0;
  View view;
  // set_camera() accepted this camera, so its view exists.
  view.set(camera,pip3D::SCREEN_WIDTH,pip3D::SCREEN_HEIGHT);
  if(value.sky.enabled) {
   if(picture.pixels) {
    picture.set(view,value.sky.picture_turn,value.sky.picture_smooth);
    prepare_clouds(value.sky,view,RedBits::High,sky);
   }
   else prepare_sky(value.sky,view,RedBits::High,rows,sky);
   sun=shown_sun(view,value.sky.sun,sun_radius(view),guard_x,guard_y);
  }
  if(value.fog.enabled) {
   fog=flat?make_fog_between(value.fog.color,int(flat->stored(double(value.fog.start))),int(std::max(flat->stored_beyond(double(value.fog.end)),double(-1e9f))),RedBits::High):
    make_fog(value.fog,camera.near_plane,RedBits::High);
   background=uint16_t(fog.high<<11|fog.middle<<5|fog.low);
  }
  if(value.weather.enabled) {
   prepare_weather(value.weather,view,RedBits::High,weather);
   if(flat) bring_to_front(weather);
  }
  if(!flat) for(unsigned i=0;i<value.water_count;++i)
   if(prepare_water(value.water[i],value.sky,view,RedBits::High,spans[water_count],water[water_count])) ++water_count;
 }
};
// A round shadow as given, and as the current camera sees it. Both lanes only read them while drawing.
struct RoundShadowResource {
 sdk::RoundShadow3DValue value{};
 // 0 until the first value is set.
 uint64_t revision=0;
 sdk::shadow_detail::RoundShadow seen;
};
bool same(const sdk::RoundShadow3DValue& a,const sdk::RoundShadow3DValue& b) {
 return same(a.position,b.position)&&same(a.normal,b.normal)&&a.radius==b.radius&&a.opacity==b.opacity&&same(a.color,b.color);
}
bool same(const sdk::SpotLight3DValue& a,const sdk::SpotLight3DValue& b) {
 return same(a.position,b.position)&&same(a.direction,b.direction)&&same(a.color,b.color)&&a.range==b.range&&a.intensity==b.intensity&&
  a.angle==b.angle&&a.softness==b.softness;
}
// The spot light slots as the game set them; an intensity of 0 marks a free one.
struct SpotSlots {
 sdk::SpotLight3DValue value[sdk::max_spot_lights3d];
 uint64_t revision[sdk::max_spot_lights3d]={};
 // The latest of the revisions above, and how many slots shine.
 uint64_t latest=0;
 uint8_t active=0;
 SpotSlots() { for(auto& light:value) light.intensity=0; }
};
using ShadowCaster=sdk::shadow_detail::Caster<pip3D::SCREEN_WIDTH,pip3D::SCREEN_HEIGHT,pip3D::SCREEN_BAND_COUNT>;
class OwnedMesh final : public pip3D::Mesh {
public:
 struct DynamicTag {};
 OwnedMesh(const pip3D::Vertex* v,uint32_t vc,const pip3D::Face16* f,uint32_t fc,float extent)
  :Mesh(FromInterleavedTag{},v,vc,f,fc,false,true,true) { autoScale(extent*2);pip3D::Vector3 half_extents;getLocalExtents(half_extents);(void)maxChunkPosCount();(void)maxChunkAttrCount();setCastShadows(false); }
 OwnedMesh(DynamicTag,std::unique_ptr<pip3D::MeshChunk[]> chunks,uint32_t chunk_count,
           std::unique_ptr<uint8_t[]> stream,std::unique_ptr<pip3D::Face[]> faces,uint32_t face_count,
           std::unique_ptr<uint16_t[]> slots,std::unique_ptr<int16_t[]> quantised,uint32_t vertex_count)
  :Mesh(chunks.get(),chunk_count,stream.get(),faces.get(),face_count,true,true,true),
   dynamic_chunks(std::move(chunks)),dynamic_stream(std::move(stream)),dynamic_faces(std::move(faces)),
   dynamic_slots(std::move(slots)),dynamic_quantised(std::move(quantised)),
   dynamic_chunk_count(chunk_count),dynamic_vertex_count(vertex_count) {
  (void)maxChunkPosCount();(void)maxChunkAttrCount();setCastShadows(false);
 }
 ~OwnedMesh()=default;
 void remember_uv(float min_u,float span_u,float min_v,float span_v) noexcept {
  uv_origin={min_u,span_u,min_v,span_v};
 }
 bool shift_uv(float u,float v) noexcept {
  if(uv_origin[1]==0) return false;
  if(u!=uv_u || v!=uv_v) {
   finalizeUVRange(uv_origin[0]+u,uv_origin[1],uv_origin[2]+v,uv_origin[3]);
   uv_u=u;uv_v=v;
  }
  return true;
 }
 std::array<float,4> uv_origin{};
 float uv_u=0,uv_v=0;
 uint64_t revision=0;
 bool rewrite_dynamic(const sdk::Vec3D* positions,const sdk::Vec3D* normals) noexcept {
  if(!dynamic_vertex_count||!positions||!normals) return false;
  // The vertex pass already knows the axis-aligned box the new pose occupies, so the bounding
  // sphere is finished here rather than re-derived by walking the quantised stream twice. That
  // walk was the single largest term in the rewrite; skipping it changes no pixel, because
  // autoScale only clears the bounds flag and finalizeBounds refills it from the same box.
  float extent=0;
  float min_x=1e30f,min_y=1e30f,min_z=1e30f,max_x=-1e30f,max_y=-1e30f,max_z=-1e30f;
  for(uint32_t i=0;i<dynamic_vertex_count;++i) {
   const auto& p=positions[i];const auto& n=normals[i];
   const float ns=n.x*n.x+n.y*n.y+n.z*n.z;
   if(!bounded(p)||!sdk::vec3d_finite(n)||!std::isfinite(ns)||ns<1e-12f) return false;
   if(p.x<min_x) min_x=p.x; if(p.x>max_x) max_x=p.x;
   if(p.y<min_y) min_y=p.y; if(p.y>max_y) max_y=p.y;
   if(p.z<min_z) min_z=p.z; if(p.z>max_z) max_z=p.z;
   extent=std::max({extent,std::fabs(p.x),std::fabs(p.y),std::fabs(p.z)});
  }
  if(extent==0) return false;
  const float inv=32767.0f/extent;
  for(uint32_t i=0;i<dynamic_vertex_count;++i) {
   dynamic_quantised[i*3+0]=int16_t(std::lround(positions[i].x*inv));
   dynamic_quantised[i*3+1]=int16_t(std::lround(positions[i].y*inv));
   dynamic_quantised[i*3+2]=int16_t(std::lround(positions[i].z*inv));
  }
  size_t slot_offset=0;
  for(uint32_t ci=0;ci<dynamic_chunk_count;++ci) {
   auto& ch=dynamic_chunks[ci];
   const uint16_t* chunk_slots=dynamic_slots.get()+slot_offset;
   int16_t min_x=32767,min_y=32767,min_z=32767,max_x=-32767,max_y=-32767,max_z=-32767;
   for(uint32_t s=0;s<ch.posCount;++s) {
    const uint32_t src=chunk_slots[s];
    const int16_t qx=dynamic_quantised[src*3+0],qy=dynamic_quantised[src*3+1],qz=dynamic_quantised[src*3+2];
    if(qx<min_x) min_x=qx; if(qx>max_x) max_x=qx;
    if(qy<min_y) min_y=qy; if(qy>max_y) max_y=qy;
    if(qz<min_z) min_z=qz; if(qz>max_z) max_z=qz;
   }
   ch.minX=min_x;ch.minY=min_y;ch.minZ=min_z;ch.maxX=max_x;ch.maxY=max_y;ch.maxZ=max_z;
   uint8_t* pos_rec=dynamic_stream.get()+ch.dataOffset;
   uint8_t* attr_rec=pos_rec+size_t(ch.posCount)*6;
   for(uint32_t s=0;s<ch.posCount;++s,pos_rec+=6,attr_rec+=6) {
    const uint32_t src=chunk_slots[s];
    const uint16_t rx=uint16_t(int32_t(dynamic_quantised[src*3+0])-int32_t(min_x));
    const uint16_t ry=uint16_t(int32_t(dynamic_quantised[src*3+1])-int32_t(min_y));
    const uint16_t rz=uint16_t(int32_t(dynamic_quantised[src*3+2])-int32_t(min_z));
    std::memcpy(pos_rec,&rx,2);std::memcpy(pos_rec+2,&ry,2);std::memcpy(pos_rec+4,&rz,2);
    const auto& n=normals[src];
    const uint16_t oct=pip3D::packNormalRaw(n.x,n.y,n.z);
    std::memcpy(attr_rec+4,&oct,2);
   }
   slot_offset+=ch.posCount;
  }
  shadow.repose(dynamic_quantised.get());
  autoScale(extent*2);
  const pip3D::Vector3 center((min_x+max_x)*.5f,(min_y+max_y)*.5f,(min_z+max_z)*.5f);
  const float half_x=(max_x-min_x)*.5f,half_y=(max_y-min_y)*.5f,half_z=(max_z-min_z)*.5f;
  finalizeBounds(center,std::sqrt(half_x*half_x+half_y*half_y+half_z*half_z));
  return true;
 }
 // Kept with every mesh, because any instance can start casting shadows at runtime. Like the
 // instance caches, it is not part of the geometry and texture budget.
 sdk::shadow_detail::Geometry shadow;
 // Optional RGB8 per face corner in source face order (Pip3D keeps that order), so colours need no
 // change to its chunked UV/normal attribute dedup. Null for uncoloured meshes, which pay nothing.
 std::unique_ptr<uint8_t[]> corner_colors;
 // Owned buffers for dynamic meshes (staticStorage=true on Mesh so Mesh::cleanup() leaves them alone).
 std::unique_ptr<pip3D::MeshChunk[]> dynamic_chunks;
 std::unique_ptr<uint8_t[]> dynamic_stream;
 std::unique_ptr<pip3D::Face[]> dynamic_faces;
 std::unique_ptr<uint16_t[]> dynamic_slots;
 std::unique_ptr<int16_t[]> dynamic_quantised;
 uint32_t dynamic_chunk_count=0;
 uint32_t dynamic_vertex_count=0;
};
template<class T> struct Slot {
 std::unique_ptr<T> object;
 uint32_t generation=1;
 uint32_t references=0;
 size_t bytes=0;
};
struct TextureResource {
 std::unique_ptr<uint16_t[]> pixels;
 std::unique_ptr<uint8_t[]> alpha;
 // Meshes that want the raw look, and billboards, sample `texture`; other meshes `levelled`, which
 // equals it while the texture has no smaller copies.
 pip3D::Texture texture,levelled;
 std::unique_ptr<uint16_t[]> level_pixels;
 std::unique_ptr<uint8_t[]> level_alpha;
 sdk::texture_level_detail::Level levels[sdk::texture_level_detail::max_levels];
 // Part of the slot's bytes that can be given back.
 size_t level_bytes=0;
 // Allocates the smaller copies; false leaves the texture as it was. Fill them with build_levels().
 bool reserve_levels(int count) {
  const size_t texels=sdk::texture_level_detail::extra_texels(width,height,count);
  std::unique_ptr<uint16_t[]> colors(new(std::nothrow) uint16_t[texels]);
  std::unique_ptr<uint8_t[]> coverage(alpha?new(std::nothrow) uint8_t[texels]:nullptr);
  if(!colors||(alpha&&!coverage)) return false;
  level_pixels=std::move(colors);level_alpha=std::move(coverage);
  sdk::texture_level_detail::describe(levels,count,pixels.get(),alpha.get(),level_pixels.get(),level_alpha.get(),width,height);
  levelled.levelCount=uint8_t(count);
  return true;
 }
 void build_levels() noexcept { sdk::texture_level_detail::Builder(levels,levelled.levelCount).build(); }
 void drop_levels() noexcept { levelled.levelCount=1;level_pixels.reset();level_alpha.reset();level_bytes=0; }
 uint16_t width=0,height=0;
 uint64_t revision=0;
 // A picture for Reflection3DValue, in its own layout. `sky` is what it shows once it shows a sky.
 bool reflection=false,shows_sky=false;
 sdk::Sky3DValue sky{};
 // While a painted sky turns, rows from here on still show `sky` and those above its turn in `next_turn`.
 int next_row=0;
 float next_turn=0;
 // A painted sky has this many rows, which can be more than `height`; 0 for every other texture.
 int sky_rows=0;
 // A cloud shape, next to the same image as an ordinary texture.
 std::unique_ptr<sdk::effects::NoiseTile> cloud_shape;
};
struct BillboardResource {
 sdk::Texture3D texture;
 sdk::Affine3D affine{};
 sdk::Billboard3DValue value{};
 uint64_t revision=0;
};
// `camera` is one that set_camera() accepted.
flat_view make_flat_view(const sdk::Camera3DValue& camera) noexcept {
 using namespace sdk::flat_detail;
 flat_view view;
 sdk::Vec3D forward,right,up;
 sdk::camera_basis3d(camera,forward,right,up);
 view.forward[0]=forward.x;view.forward[1]=forward.y;view.forward[2]=forward.z;
 view.near_plane=camera.near_plane;view.far_plane=camera.far_plane;
 view.eye_distance=std::max(4096.0f,camera.view_height*410);
 view.pixels_per_metre=float(pip3D::SCREEN_HEIGHT)/camera.view_height;
 const double aspect=camera.aspect_ratio>0?double(camera.aspect_ratio):double(pip3D::SCREEN_WIDTH)/pip3D::SCREEN_HEIGHT;
 const double tall=2/double(camera.view_height),near_plane=double(camera.near_plane),range=double(camera.far_plane)-near_plane;
 const auto row=[&](int index,sdk::Vec3D axis,double scale,double constant) {
  view.matrix[index]=float(double(axis.x)*scale);view.matrix[4+index]=float(double(axis.y)*scale);
  view.matrix[8+index]=float(double(axis.z)*scale);
  view.matrix[12+index]=float(constant-sdk::vec3d_dot(axis,camera.position)*scale);
 };
 row(0,right,tall/aspect,0);row(1,up,tall,0);row(2,forward,2/range,-1-2*near_plane/range);row(3,{0,0,0},0,1);
 const double scale=(double(farthest)-double(nearest))/range;
 view.depth={float(double(forward.x)*scale),float(double(forward.y)*scale),float(double(forward.z)*scale),
  float(double(nearest)-(sdk::vec3d_dot(forward,camera.position)+near_plane)*scale),true};
 return view;
}
struct BillboardVertex { double x=0,y=0,w=0,u=0,v=0; };
struct PreparedBillboard {
 BillboardVertex vertices[10];
 BillboardResource* resource=nullptr;
 TextureResource* texture=nullptr;
 float light_r=1,light_g=1,light_b=1;
 double center_depth=0;
 uint8_t count=0;
 uint8_t opacity=255;
 bool held=false;
};
bool valid_rect(const sdk::Billboard3DValue& v,const TextureResource& t) {
 const unsigned w=v.source_width?v.source_width:t.width,h=v.source_height?v.source_height:t.height;
 return v.source_x<t.width&&v.source_y<t.height&&unsigned(v.source_x)+w<=t.width&&unsigned(v.source_y)+h<=t.height;
}
// Convex homogeneous clipping, w being the distance along the view: a quad clipped by six planes has at most ten
// vertices. Preparation and alpha ordering reuse session-owned bounded storage.
bool prepare_billboard(BillboardResource& resource,TextureResource& texture,
                       const sdk::Camera3DValue& camera,pip3D::Renderer& renderer,const SpotSlots& spots,const flat_view* flat,PreparedBillboard& result) {
 result.count=0;result.resource=&resource;result.texture=&texture;
 const auto& value=resource.value;result.opacity=value.opacity;result.held=value.held_in_front&&!flat;
 if(!value.visible||!value.opacity||value.clip_bottom==1) return true;
 sdk::Vec3D corners[4];if(!sdk::billboard_corners3d(resource.affine,value,camera,corners)) return false;
 const float* m=renderer.getViewProjMatrix().m;
 const double tw=texture.width,th=texture.height;
 const double left=value.source_x/tw,right=(value.source_x+(value.source_width?value.source_width:texture.width))/tw;
 const double top=value.source_y/th;
 double bottom=(value.source_y+(value.source_height?value.source_height:texture.height))/th;
 if(value.clip_bottom>0) bottom+=(top-bottom)*double(value.clip_bottom);
 const double uv_u[4]={value.flip_x?right:left,value.flip_x?left:right,value.flip_x?left:right,value.flip_x?right:left};
 const double uv_v[4]={bottom,bottom,top,top};
 BillboardVertex polygon[10],next[10];unsigned count=4;result.center_depth=0;
 for(unsigned i=0;i<4;++i) {
  const double px=corners[i].x,py=corners[i].y,pz=corners[i].z;
  const auto row=[&](unsigned a,unsigned b,unsigned c,unsigned d) {
   return double(m[a])*px+double(m[b])*py+double(m[c])*pz+double(m[d]);
  };
  auto& v=polygon[i];
  v={row(0,4,8,12),row(1,5,9,13),row(3,7,11,15),uv_u[i],uv_v[i]};
  if(flat) v.w=sdk::vec3d_dot(sdk::vec3d_subtract(corners[i],camera.position),{flat->forward[0],flat->forward[1],flat->forward[2]});
  if(!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.w)) return false;
  result.center_depth+=v.w/4;
 }
 for(unsigned plane=0;plane<6&&count;++plane) {
  const auto distance=[&](const BillboardVertex& v) {
   const double edge=flat?1:v.w;
   switch(plane) {
    case 0:return v.w-double(camera.near_plane);case 1:return double(camera.far_plane)-v.w;
    case 2:return v.x+edge;case 3:return edge-v.x;case 4:return v.y+edge;default:return edge-v.y;
   }
  };
  unsigned n=0;auto previous=polygon[count-1];double previous_distance=distance(previous);
  for(unsigned i=0;i<count;++i) {
   const auto current=polygon[i];const double current_distance=distance(current);
   if((previous_distance<0&&current_distance>0)||(previous_distance>0&&current_distance<0)) {
    if(n>=10) return false;
    const double t=previous_distance/(previous_distance-current_distance);
    next[n++]={previous.x+(current.x-previous.x)*t,previous.y+(current.y-previous.y)*t,
      previous.w+(current.w-previous.w)*t,previous.u+(current.u-previous.u)*t,previous.v+(current.v-previous.v)*t};
   }
   if(current_distance>=0) {if(n>=10) return false;next[n++]=current;}
   previous=current;previous_distance=current_distance;
  }
  count=n;std::copy_n(next,count,polygon);
 }
 if(count<3) return true;
 // A named double keeps its precision where 32blit's -fsingle-precision-constant makes literals float.
 constexpr double near_slack=0.999999;
 for(unsigned i=0;i<count;++i) {
  auto v=polygon[i];
  if(v.w<double(camera.near_plane)*near_slack||!std::isfinite(v.w)) return false;
  const double divisor=flat?1:v.w;
  v.x=std::clamp((v.x/divisor+1)*pip3D::SCREEN_WIDTH/2,double(0),double(pip3D::SCREEN_WIDTH));
  v.y=std::clamp((1-v.y/divisor)*pip3D::SCREEN_HEIGHT/2,double(0),double(pip3D::SCREEN_HEIGHT));
  result.vertices[i]=v;
 }
 result.count=uint8_t(count);
 result.light_r=value.color.r/255.0f;result.light_g=value.color.g/255.0f;result.light_b=value.color.b/255.0f;
 if(value.lit) {
  // Cropping must not move the original surface's lighting sample or normal.
  sdk::Vec3D original_corners[4];const sdk::Vec3D* lighting_corners=corners;
  if(value.clip_bottom>0) {
   auto original=value;original.clip_bottom=0;
   if(!sdk::billboard_corners3d(resource.affine,original,camera,original_corners)) return false;
   lighting_corners=original_corners;
  }
  auto normal=sdk::vec3d_cross(sdk::vec3d_subtract(lighting_corners[1],lighting_corners[0]),sdk::vec3d_subtract(lighting_corners[3],lighting_corners[0]));
  if(!sdk::vec3d_normalize(normal)) return false;
  const auto mid=[](float a,float b) { return float((double(a)+double(b))/2); };
  const sdk::Vec3D center{mid(lighting_corners[0].x,lighting_corners[2].x),mid(lighting_corners[0].y,lighting_corners[2].y),mid(lighting_corners[0].z,lighting_corners[2].z)};
  auto view=sdk::vec3d_subtract(camera.position,flat?camera.target:center);
  if(!sdk::vec3d_normalize(view)) {
   view=sdk::vec3d_subtract(camera.position,camera.target);
   if(!sdk::vec3d_normalize(view)) return false;
  }
  if(sdk::vec3d_dot(normal,view)<0) normal={-normal.x,-normal.y,-normal.z};
  pip3D::Shading::calculateLighting(vector(center),vector(normal),vector(view),renderer.getLights(),renderer.getActiveLightCount(),
    result.light_r,result.light_g,result.light_b,result.light_r,result.light_g,result.light_b);
  // See-through billboards are drawn after the spot lights, so they take the light at their centre.
  if(spots.active&&value.blend==sdk::BillboardBlend3D::Alpha) for(const auto& light:spots.value) {
   const float level=light.intensity>0?light.intensity*sdk::spot_detail::brightness_at(light,center):0;
   if(!(level>0)) continue;
   const auto add=[&](float& channel,uint8_t tint,uint8_t shade) {
    channel=std::min(channel+level*(float(tint)/255.0f)*(float(shade)/255.0f),1.0f);
   };
   add(result.light_r,value.color.r,light.color.r);add(result.light_g,value.color.g,light.color.g);add(result.light_b,value.color.b,light.color.b);
  }
 }
 return true;
}
void draw_billboard(const PreparedBillboard& prepared,pip3D::Renderer& renderer,int band,float near_plane,const flat_view* flat) {
 const auto& value=prepared.resource->value;const auto& texture=*prepared.texture;
 const pip3D::DisplayConfig config(pip3D::SCREEN_WIDTH,pip3D::SCREEN_BAND_HEIGHT);
 const float band_top=float(band*pip3D::SCREEN_BAND_HEIGHT),depth_scale=float(pip3D::Z_DEPTH_MAX)*near_plane;
 const auto mode=value.blend==sdk::BillboardBlend3D::Alpha?pip3D::BB_BLEND_ALPHA:pip3D::BB_BLEND_CUTOUT;
 const auto stored=[&](const BillboardVertex& v) { return flat?flat->stored(v.w):depth_scale/float(v.w); };
 const auto distance=[&](const BillboardVertex& v) { return flat?1.0f:float(v.w); };
 for(unsigned i=1;i+1<prepared.count;++i) {
  const auto& a=prepared.vertices[0];const auto& b=prepared.vertices[i];const auto& c=prepared.vertices[i+1];
  if(std::max({a.y,b.y,c.y})<double(band_top)||std::min({a.y,b.y,c.y})>=double(band_top)+pip3D::SCREEN_BAND_HEIGHT) continue;
  pip3D::Rasterizer::fillTriangleBillboard(
   float(a.x),float(a.y)-band_top,stored(a),float(b.x),float(b.y)-band_top,stored(b),
   float(c.x),float(c.y)-band_top,stored(c),float(a.u),float(a.v),float(b.u),float(b.v),float(c.u),float(c.v),
   distance(a),distance(b),distance(c),prepared.light_r,prepared.light_g,prepared.light_b,
   prepared.light_r,prepared.light_g,prepared.light_b,prepared.light_r,prepared.light_g,prepared.light_b,
   texture.texture,mode,0,prepared.opacity,false,renderer.getFrameBuffer(),&renderer.getZBuffer(),config,
   texture.alpha.get(),value.alpha_cutoff,value.source_x,value.source_y,
   value.source_width?value.source_width:texture.width,value.source_height?value.source_height:texture.height,
   value.filter==sdk::TextureFilter3D::PixelArt);
 }
}
struct InstanceResource {
 pip3D::MeshInstance instance;sdk::Mesh3D mesh;sdk::Texture3D texture;
#if BLIT3D_RENDER_THREADS == 2
 pip3D::MeshInstance worker_instance;
#endif
 template<class F> void for_each_instance(F&& f) {
  f(instance);
#if BLIT3D_RENDER_THREADS == 2
  f(worker_instance);
#endif
 }
 sdk::Transform3DValue transform{};bool transform_set=false;
 sdk::Affine3D affine{};bool affine_set=false;
 // The defaults are what create_instance() applies to the native instances.
 sdk::MeshRenderOptions3D options{};
 bool cast_shadows=false;
 uint64_t revision=0;
 ShadowCaster shadow;
 uint32_t shadow_pose_version=0;
 uint64_t shadow_light_version=0;
 // What the native instance of each lane reads while it mirrors something.
 pip3D::SurfaceReflection reflection[BLIT3D_RENDER_THREADS];
};
template<class T> void retire(Slot<T>& slot) {
 slot.object.reset();slot.references=0;slot.bytes=0;
 if(slot.generation!=std::numeric_limits<uint32_t>::max()) ++slot.generation;
 else slot.generation=0;
}
}
namespace pipcore { Platform* GetPlatform() noexcept { return &platform; } }
namespace sdk {
BLIT3D_VARIANT_BEGIN
const char* error_text(Error3D e) noexcept {
 switch(e) {
  case Error3D::None:return "ok";case Error3D::SessionActive:return "a 3D session is already active";
  case Error3D::InvalidConfig:return "invalid 3D capacity/configuration";case Error3D::InvalidMesh:return "invalid triangle mesh";
  case Error3D::InvalidTexture:return "invalid RGB565 texture";case Error3D::InvalidHandle:return "stale or foreign 3D handle";
  case Error3D::ResourceInUse:return "resource is referenced by an instance or billboard";case Error3D::CapacityExceeded:return "3D resource capacity exhausted";
  case Error3D::ResourceBudgetExceeded:return "geometry/texture resource budget exceeded";case Error3D::InvalidTransform:return "invalid 3D transform";
  case Error3D::InvalidCamera:return "invalid camera";case Error3D::InvalidLight:return "invalid light";
  case Error3D::InvalidSurface:return "destination must be an aligned SDK RGB565 Surface matching the compiled profile";
  case Error3D::OutOfMemory:return "3D allocation failed";
  case Error3D::InvalidRenderOptions:return "invalid mesh render options";
  case Error3D::InvalidEnvironment:return "invalid sky, fog, weather or water";
 }
 return "unknown 3D error";
}
struct Renderer3D::Impl {
 pip3D::Renderer renderer;
#if BLIT3D_RENDER_THREADS == 2
 pip3D::Renderer worker_renderer;
 std::unique_ptr<pip3D::BandCullItem[]> worker_bands;
 render_detail::RenderWorker worker;
 bool worker_output_error=false;
 render_detail::BandWork remaining_bands;
#endif
 // Instances remember the frame their projection was made for. Pip3D counts frames per thread, so a
 // render from another thread could reach the same number and reuse a projection for the wrong camera.
 uint32_t frame_number=0;
 Config3D config;
 uint64_t owner;
 std::unique_ptr<Slot<OwnedMesh>[]> meshes;
 std::unique_ptr<Slot<TextureResource>[]> textures;
 std::unique_ptr<Slot<InstanceResource>[]> instances;
 std::unique_ptr<InstanceResource*[]> casters;
 std::unique_ptr<Slot<BillboardResource>[]> billboards;
 std::unique_ptr<RoundShadowResource[]> round_shadows;
 size_t round_shadow_count=0;
 // The visible ones, in the order they were given.
 std::unique_ptr<RoundShadowResource*[]> visible_round_shadows;
 std::unique_ptr<PreparedBillboard[]> prepared_billboards;
 std::unique_ptr<PreparedBillboard*[]> alpha_order;
 std::unique_ptr<pip3D::BandCullItem[]> bands;
 // Null until prepare_particles().
 struct Particles {
  particle_detail::Painter painter;
  std::unique_ptr<Particle3DValue[]> values;
  std::unique_ptr<ParticleImage3DValue[]> images;
  std::unique_ptr<ParticleMesh3DValue[]> meshes;
  // Points to the values above.
  ParticleList3D list;
  // What is reserved, and the pixel limit of the last call.
  ParticleLimits3D room;
 };
 std::unique_ptr<Particles> particles;
 // Visible instances nearest first, shared by both lanes; `item` indexes their band arrays.
 // near_z is 0 for every instance whose bounding sphere reaches the camera. A flat camera stands outside of what
 // it shows, and there only floors and backdrops reach its near plane: those count from their middle instead.
 // Held instances come before all others with a near_z below 0, which also rises with the distance.
 struct DrawOrder { float near_z,radius;uint16_t item; };
 std::unique_ptr<DrawOrder[]> draw_order;
 // Owners of the instances in `bands`, by the same index.
 std::unique_ptr<InstanceResource*[]> visible;
 std::unique_ptr<uint16_t[]> depth_capture;
 // One reflection_detail::LayerPass per lane; only there once a reflection was created.
 static constexpr size_t kept_depth_size=reflection_detail::LayerPass::kept_size(pip3D::SCREEN_WIDTH,pip3D::SCREEN_BAND_HEIGHT);
 std::unique_ptr<uint16_t[]> kept_depth;
 // One band per lane for held_detail::HeldPixels.
 std::unique_ptr<uint16_t[]> held_depth;
 // Null until prepare_environment(); `surrounded` is false while nothing in it is switched on.
 std::unique_ptr<Atmosphere> atmosphere;
 bool surrounded=false;
 // Every change that can alter a pixel takes the next number, so a number names one resource in one
 // state: a slot reused by another resource, or a value changed and restored, never looks unchanged.
 uint64_t last_revision=0;
 // Camera, lights, ambient, shadow settings and environment: these reach every band.
 uint64_t view_revision=next_revision();
 struct BandHistory { uint64_t signature=0;bool saved=false; } band_history[pip3D::SCREEN_BAND_COUNT];
 // View that band_history describes; zero forgets it.
 uint64_t history_view=0;
 // Finished SDK pixels of the bands marked saved. Null while reuse is off.
 std::unique_ptr<uint16_t[]> band_pixels;
 uint16_t last_reused_bands=0;
 size_t resource_bytes=0;
 Camera3DValue camera{};bool camera_set=false;
 // The camera once more while it is a flat one.
 flat_detail::View flat_view;
 const flat_detail::View* flat() const noexcept { return camera.projection==Projection3D::Flat?&flat_view:nullptr; }
 // Without perspective, affine mapping is exact.
 bool affine_mapping(const MeshRenderOptions3D& options) const noexcept { return flat()||options.texture_mapping==TextureMapping3D::Affine; }
 Vec3D directional{};Color3D directional_color{};float directional_intensity=0;bool directional_set=false;
 float ambient=default_ambient3d;
 DirectionalShadow3DValue shadows{};
 uint64_t shadow_generation=1;
 shadow_detail::Light shadow_light{};
 bool light_reaches_ground=false;
 shadow_detail::View shadow_view{};
 shadow_detail::Blend shadow_blend{};
 // One per lane, and empty between bands.
 ShadowCaster::BandMask shadow_mask;
#if BLIT3D_RENDER_THREADS == 2
 ShadowCaster::BandMask worker_shadow_mask;
#endif
 SpotSlots spots;
 // What each lane reads while drawing: the lights that reach this frame, and the slots they came from.
 spot_detail::Lights<pip3D::SCREEN_WIDTH,pip3D::SCREEN_HEIGHT> spot_lights;
 uint8_t spot_slots[max_spot_lights3d]={};
 struct PointCache { Vec3D position{};Color3D color{};float range=0,intensity=0;bool set=false; } points[4];
 // [first, end); empty at first.
 struct Rows {
  int first=0,end=0;
  void add(int top,int bottom) noexcept {
   top=std::max(top,0);bottom=std::min<int>(bottom,pip3D::SCREEN_HEIGHT);
   if(top>=bottom) return;
   first=first<end?std::min(first,top):top;end=std::max(end,bottom);
  }
  void add(const PreparedBillboard& billboard) noexcept {
   double top=billboard.vertices[0].y,bottom=top;
   for(unsigned i=1;i<billboard.count;++i) {top=std::min(top,billboard.vertices[i].y);bottom=std::max(bottom,billboard.vertices[i].y);}
   add(int(top)-1,int(bottom)+2);
  }
  // The pixels of one band that lie in these rows.
  bool in_band(int band,size_t& from,size_t& to) const noexcept {
   const int top=std::max(first-band*pip3D::SCREEN_BAND_HEIGHT,0),bottom=std::min(end-band*pip3D::SCREEN_BAND_HEIGHT,int(pip3D::SCREEN_BAND_HEIGHT));
   if(top>=bottom) return false;
   from=size_t(top)*pip3D::SCREEN_WIDTH;to=size_t(bottom)*pip3D::SCREEN_WIDTH;return true;
  }
 };
 struct Frame {
  blit::Surface* destination=nullptr;
  size_t visible_count=0,caster_count=0,billboard_count=0,alpha_count=0;
  size_t round_count=0;
  // One bit per band. Written before the worker starts, so both lanes only read them.
  uint32_t reused_bands=0,saved_bands=0;
  // Something visible reaches into the fog.
  bool foggy=false;
  // The first instances of draw_order are held, and the alpha billboards from first_held_alpha on.
  size_t held_count=0,first_held_alpha=0;
  // What writes depth, and what is blended over it.
  Rows held{},held_blended{};
 } frame;
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
 struct Profile {
  const bool active=profile_detail::enabled();
  profile_detail::Totals total,validation,setup,instance_cull_prepare,billboard_prepare;
  profile_detail::Totals owner_lane,worker_lane,worker_submit,worker_start_latency,owner_wait;
  profile_detail::Totals bands[pip3D::SCREEN_BAND_COUNT];
  profile_detail::Totals mesh_bands[pip3D::SCREEN_BAND_COUNT],shadow_bands[pip3D::SCREEN_BAND_COUNT];
  profile_detail::Totals spot_bands[pip3D::SCREEN_BAND_COUNT];
  profile_detail::Totals billboard_bands[pip3D::SCREEN_BAND_COUNT],flush_bands[pip3D::SCREEN_BAND_COUNT];
  uint64_t frames=0,visible_instances=0,shadow_casters=0,visible_billboards=0,submit_wall=0;
  struct Scope {
   profile_detail::Totals* totals;
   profile_detail::Stamp begin;
   Scope(bool active,profile_detail::Totals& target):totals(active?&target:nullptr),begin(active?profile_detail::mark():profile_detail::Stamp{}) {}
   ~Scope() { finish(); }
   void finish() {
    if(totals) { totals->add(begin,profile_detail::mark());totals=nullptr; }
   }
  };
  struct Placement {
   int first=-1,last=-1;
   uint64_t samples=0,changes=0,cpus=0;
   void sample() {
#ifdef __linux__
    const int cpu=sched_getcpu();
    if(cpu<0) return;
    if(!samples) first=cpu;
    else if(cpu!=last) ++changes;
    last=cpu;++samples;
    if(cpu<64) cpus|=uint64_t(1)<<cpu;
#endif
   }
   void report(const char* lane) const {
    std::fprintf(stderr,"blit3d-cpu: owner=renderer stage=placement lane=%s samples=%llu first_cpu=%d last_cpu=%d observed_cpu_mask=%llx sample_cpu_changes=%llu\n",
     lane,static_cast<unsigned long long>(samples),first,last,static_cast<unsigned long long>(cpus),static_cast<unsigned long long>(changes));
   }
  } owner_placement,worker_placement;
  void report() const {
   if(!active) return;
   std::fprintf(stderr,"blit3d-cpu: owner=renderer stage=config attempts=%llu frames=%llu lanes=%d bands=%d band_height=%d shared_band_queue=%d worker_cpu_policy=%d visible_instances=%llu shadow_casters=%llu visible_billboards=%llu wait_includes_worker_execution=1\n",
    static_cast<unsigned long long>(total.calls),static_cast<unsigned long long>(frames),BLIT3D_RENDER_THREADS,pip3D::SCREEN_BAND_COUNT,pip3D::SCREEN_BAND_HEIGHT,
    BLIT3D_RENDER_THREADS-1,BLIT3D_RENDER_WORKER_CPU,
    static_cast<unsigned long long>(visible_instances),static_cast<unsigned long long>(shadow_casters),static_cast<unsigned long long>(visible_billboards));
   total.report("renderer","total");validation.report("renderer","validation");setup.report("renderer","setup");
   instance_cull_prepare.report("renderer","instance_cull_prepare");billboard_prepare.report("renderer","billboard_prepare");
   owner_lane.report("renderer","owner_lane");worker_lane.report("renderer","worker_lane");
   worker_submit.report("renderer","worker_submit");worker_start_latency.report("renderer","worker_start_latency");
   owner_wait.report("renderer","owner_wait");owner_placement.report("owner");
   for(int band=0;band<pip3D::SCREEN_BAND_COUNT;++band) {
    char stage[32];std::snprintf(stage,sizeof(stage),"band_%d",band);
    bands[band].report("renderer",stage);
    std::snprintf(stage,sizeof(stage),"mesh_band_%d",band);mesh_bands[band].report("renderer",stage);
    std::snprintf(stage,sizeof(stage),"shadow_band_%d",band);shadow_bands[band].report("renderer",stage);
    std::snprintf(stage,sizeof(stage),"spot_band_%d",band);spot_bands[band].report("renderer",stage);
    std::snprintf(stage,sizeof(stage),"billboard_band_%d",band);billboard_bands[band].report("renderer",stage);
    std::snprintf(stage,sizeof(stage),"flush_band_%d",band);flush_bands[band].report("renderer",stage);
   }
#if BLIT3D_RENDER_THREADS == 2
   worker_placement.report("worker");
#endif
  }
 } profile;
#endif
#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
 const bool raster_active=raster_profile_detail::enabled();
 raster_profile_detail::Counters raster_counts[BLIT3D_RENDER_THREADS];
#endif
 Impl(const Config3D& c,uint64_t id):config(c),owner(id) {}
 ~Impl() {
#if BLIT3D_RENDER_THREADS == 2
  worker.stop();
#endif
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
  profile.report();
#endif
#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
  if(raster_active) for(unsigned lane=0;lane<BLIT3D_RENDER_THREADS;++lane) raster_counts[lane].report(lane);
#endif
 }
 uint64_t next_revision() noexcept { return ++last_revision; }
 // The native texture a mesh samples, with or without its smaller copies.
 const pip3D::Texture* material(Texture3D texture,const MeshRenderOptions3D& options) const {
  if(!texture) return nullptr;
  const auto& resource=*textures[texture.value.slot].object;
  return options.mipmaps?&resource.levelled:&resource.texture;
 }
 // A texture in the reflection layout with nothing painted on it yet.
 Texture3D blank_reflection(Error3D& error) {
  using namespace reflection_detail;
  error=Error3D::None;
  constexpr size_t pixels=size_t(picture_width)*picture_height,bytes=pixels*sizeof(uint16_t);
  if(!make_room(bytes)) {error=Error3D::ResourceBudgetExceeded;return {};}
  const int index=empty(textures.get(),config.max_textures);if(index<0) {error=Error3D::CapacityExceeded;return {};}
  std::unique_ptr<TextureResource> texture(new(std::nothrow) TextureResource);
  if(texture) texture->pixels.reset(new(std::nothrow) uint16_t[pixels]);
  if(!kept_depth) kept_depth.reset(new(std::nothrow) uint16_t[kept_depth_size*BLIT3D_RENDER_THREADS]);
  if(!texture||!texture->pixels||!kept_depth) {error=Error3D::OutOfMemory;return {};}
  texture->width=picture_width;texture->height=picture_height;texture->reflection=true;
  auto& native=texture->texture;
  native.explicitHeight=true;native.data=texture->pixels.get();native.shiftU=picture_shift;
  while((1<<native.shiftV)<picture_height) ++native.shiftV;
  texture->levelled=native;
  texture->revision=next_revision();
  auto& slot=textures[index];slot.bytes=bytes;slot.object=std::move(texture);resource_bytes+=bytes;
  return {handle(uint16_t(index),slot.generation)};
 }
 // A live painted sky, or null.
 const TextureResource* sky_picture(Texture3D handle) const {
  if(!valid(handle.value,textures.get(),config.max_textures)) return nullptr;
  const auto* texture=textures[handle.value.slot].object.get();
  return texture->sky_rows?texture:nullptr;
 }
 const effects::NoiseTile* cloud_shape(Texture3D handle) const {
  return valid(handle.value,textures.get(),config.max_textures)?textures[handle.value.slot].object->cloud_shape.get():nullptr;
 }
 static void point_at(const TextureResource& texture,effects::SkyPicture& picture) noexcept {
  picture.pixels=texture.pixels.get();picture.shift=texture.texture.shiftU;picture.rows=texture.sky_rows;
 }
 // The environment does not keep its picture and cloud shape alive. Without them it shows the picture's
 // colours and the built-in clouds.
 void forget_sky_picture() noexcept { atmosphere->value.sky.picture={};atmosphere->picture.pixels=nullptr;view_revision=next_revision(); }
 void forget_cloud_shape() noexcept { atmosphere->value.sky.cloud_shape={};atmosphere->sky.cloud_shape=nullptr;view_revision=next_revision(); }
 uint16_t* reflection_pixels(Texture3D texture) { return textures[texture.value.slot].object->pixels.get(); }
 // Smaller texture copies only use what the budget leaves over, so they never make a load fail that
 // fitted without them. They are given back here, largest first, and never while drawing.
 bool make_room(size_t bytes) {
  const auto available=[&] { return config.resource_budget_bytes-resource_bytes; };
  size_t spare=available();
  for(uint16_t i=0;i<config.max_textures;++i) if(textures[i].object) spare+=textures[i].object->level_bytes;
  if(bytes>spare) return false;
  while(bytes>available()) {
   Slot<TextureResource>* largest=nullptr;
   for(uint16_t i=0;i<config.max_textures;++i)
    if(textures[i].object&&textures[i].object->level_bytes>(largest?largest->object->level_bytes:0)) largest=&textures[i];
   resource_bytes-=largest->object->level_bytes;largest->bytes-=largest->object->level_bytes;
   largest->object->drop_levels();largest->object->revision=next_revision();
  }
  return true;
 }
 uint64_t texture_revision(Texture3D texture) const { return texture?textures[texture.value.slot].object->revision:0; }
 uint64_t signature(const InstanceResource& resource) const {
  const uint64_t result=mix(mix(mix(signature_seed,resource.revision),meshes[resource.mesh.value.slot].object->revision),
   texture_revision(resource.texture));
  return resource.options.reflection.picture?mix(result,texture_revision(resource.options.reflection.picture)):result;
 }
 void prepare_spot_lights() {
  spot_lights.count=0;
  if(!spots.active) return;
  const float gain=spot_detail::gain_for(ambient,directional_intensity);
  const auto* seen=flat();
  const spot_detail::View view=seen?
   spot_detail::View(seen->matrix,{seen->forward[0],seen->forward[1],seen->forward[2]},camera.position,seen->distance(0),seen->distance(1)-seen->distance(0),
    pip3D::SCREEN_WIDTH,pip3D::SCREEN_HEIGHT):
   spot_detail::View(renderer.getViewProjMatrix().m,camera.near_plane,pip3D::SCREEN_WIDTH,pip3D::SCREEN_HEIGHT);
  for(uint8_t slot=0;slot<max_spot_lights3d;++slot) {
   const uint8_t at=spot_lights.count;
   if(spot_detail::prepare(spots.value[slot],view,gain,spot_lights)) spot_slots[at]=slot;
  }
 }
 // Decides, per band, whether this frame copies, draws, or draws and keeps the pixels. Uses the same
 // overlap tests as draw_band(), in the same order, so a signature covers exactly what it would draw.
 // Shadow flags and the texture in use therefore need no revision of their own: they are signed here.
 void plan_bands() {
  last_reused_bands=0;
  if(!band_pixels) return;
  // A moved camera or changed light invalidates every band, so skip signing them: this is the whole
  // cost of the feature while the view keeps changing.
  if(history_view!=view_revision) {
   history_view=view_revision;
   for(auto& history:band_history) history={};
   return;
  }
  uint64_t signatures[pip3D::SCREEN_BAND_COUNT];
  std::fill_n(signatures,pip3D::SCREEN_BAND_COUNT,signature_seed);
  const auto sign=[&](int first,int last,uint64_t value) {
   last=std::min(last,pip3D::SCREEN_BAND_COUNT-1);
   for(int band=first;band<=last;++band) signatures[band]=mix(signatures[band],value);
  };
  for(size_t i=0;i<frame.visible_count;++i) {
   const auto index=draw_order[i].item;const auto& item=bands[index];
   sign(item.minY/pip3D::SCREEN_BAND_HEIGHT,item.maxY/pip3D::SCREEN_BAND_HEIGHT,signature(*visible[index]));
  }
  for(size_t i=0;i<frame.caster_count;++i) {
   // Zero is no revision, so the extra step separates a shadow from its caster's mesh.
   const uint64_t value=mix(signature(*casters[i]),0);
   for(int band=0;band<pip3D::SCREEN_BAND_COUNT;++band)
    if(casters[i]->shadow.bands()&(uint32_t(1)<<band)) signatures[band]=mix(signatures[band],value);
  }
  for(size_t i=0;i<frame.round_count;++i) {
   const auto& shadow=*visible_round_shadows[i];
   sign(shadow.seen.top()/pip3D::SCREEN_BAND_HEIGHT,(shadow.seen.bottom()-1)/pip3D::SCREEN_BAND_HEIGHT,shadow.revision);
  }
  const auto sign_billboard=[&](const PreparedBillboard& prepared) {
   double top=prepared.vertices[0].y,bottom=top;
   for(unsigned i=1;i<prepared.count;++i) {
    top=std::min(top,prepared.vertices[i].y);bottom=std::max(bottom,prepared.vertices[i].y);
   }
   const auto& value=prepared.resource->value;
   const bool spotlit=value.lit&&value.blend==BillboardBlend3D::Alpha;
   sign(int(top)/pip3D::SCREEN_BAND_HEIGHT,int(bottom)/pip3D::SCREEN_BAND_HEIGHT,
    mix(mix(mix(signature_seed,prepared.resource->revision),prepared.texture->revision),spotlit?spots.latest:0));
  };
  for(uint8_t i=0;i<spot_lights.count;++i)
   sign(spot_lights.lights[i].first_row/pip3D::SCREEN_BAND_HEIGHT,spot_lights.lights[i].last_row/pip3D::SCREEN_BAND_HEIGHT,
    mix(signature_seed,spots.revision[spot_slots[i]]));
  for(size_t i=0;i<frame.billboard_count;++i)
   if(prepared_billboards[i].resource->value.blend==BillboardBlend3D::Cutout) sign_billboard(prepared_billboards[i]);
  for(size_t i=0;i<frame.alpha_count;++i) sign_billboard(*alpha_order[i]);
  // Where they come between the alpha billboards follows from both signatures, which contain the distance.
  if(particles) particles->painter.sign([&](int top,int bottom,uint64_t value) {
   sign(top/pip3D::SCREEN_BAND_HEIGHT,bottom/pip3D::SCREEN_BAND_HEIGHT,value);
  });
  for(int band=0;band<pip3D::SCREEN_BAND_COUNT;++band) {
   auto& history=band_history[band];const uint32_t bit=uint32_t(1)<<band;
   if(history.signature!=signatures[band]) history={signatures[band],false};
   else if(history.saved) {frame.reused_bands|=bit;++last_reused_bands;}
   else {history.saved=true;frame.saved_bands|=bit;}
  }
 }
 // The caller's surface holds this band's finished pixels only until render() returns; afterwards a
 // HUD may draw over them, so they are kept here instead of being read back next frame.
 void copy_band(int band,bool save) {
  constexpr size_t row_bytes=size_t(pip3D::SCREEN_WIDTH)*sizeof(uint16_t);
  const size_t stride=frame.destination->row_stride;
  const int top=band*pip3D::SCREEN_BAND_HEIGHT;
  auto* surface=frame.destination->data+size_t(top)*stride;
  auto* saved=band_pixels.get()+size_t(top)*pip3D::SCREEN_WIDTH;
  for(int row=0;row<pip3D::SCREEN_BAND_HEIGHT;++row,surface+=stride,saved+=pip3D::SCREEN_WIDTH) {
   if(save) std::memcpy(saved,surface,row_bytes);
   else std::memcpy(surface,saved,row_bytes);
  }
 }
 template<class F> void for_each_renderer(F&& f) {
  f(renderer);
#if BLIT3D_RENDER_THREADS == 2
  f(worker_renderer);
#endif
 }
 bool initialize_renderer(pip3D::Renderer& target) {
  if(!target.init(pip3D::DisplayConfig(pip3D::SCREEN_WIDTH,pip3D::SCREEN_HEIGHT))) return false;
  target.setClearColor(color(config.clear_color));target.setShadowsEnabled(false);target.setCloudsEnabled(false);
  target.setSkyboxEnabled(false);target.setSunEnabled(false);target.setShadingMode(pip3D::SHADING_GOURAUD);
  target.setDeferredLightingEnabled(false);target.setBackfaceCullingEnabled(false);target.setAmbientScale(default_ambient3d);
  // Reserve 4 point-light slots once at init so subsequent clear+add syncs never allocate,
  // while leaving 0 active point lights when no slot has intensity > 0.
  target.clearPointLights();for(int i=0;i<4;++i) target.addPointLight({0,0,0},pip3D::Color::WHITE,1,0);
  target.clearPointLights();target.syncPointLightsForward();return true;
 }
 // Alpha billboards and particles, merged from the farthest to the nearest: those of the world, or the held ones.
 void draw_blended(pip3D::Renderer& target,int band,bool held) const {
  const size_t first_held=particles?particles->painter.first_held():0;
  const size_t particle_count=held&&particles?particles->painter.size():first_held,alpha_count=held?frame.alpha_count:frame.first_held_alpha;
  size_t particle=held?first_held:0;
  const particle_detail::Target rows{target.getFrameBuffer(),pip3D::SCREEN_WIDTH,reinterpret_cast<const uint16_t*>(target.getZBuffer().data()),
   pip3D::SCREEN_WIDTH,band*pip3D::SCREEN_BAND_HEIGHT,pip3D::SCREEN_BAND_HEIGHT};
  for(size_t i=held?frame.first_held_alpha:0;i<alpha_count;++i) {
   for(;particle<particle_count&&double(particles->painter.distance(particle))>=alpha_order[i]->center_depth;++particle)
    particles->painter.draw(particle,rows);
   draw_billboard(*alpha_order[i],target,band,camera.near_plane,flat());
  }
  for(;particle<particle_count;++particle) particles->painter.draw(particle,rows);
 }
 // Held effects are hidden by held models alone, so the depth of the world goes. Nothing reads it afterwards.
 void draw_held_effects(pip3D::Renderer& target,int band,const held_detail::HeldPixels& held,uint16_t* own,uint16_t* capture) const {
  size_t from,to;
  if(!frame.held_blended.in_band(band,from,to)) return;
  auto* depth=target.getZBuffer().data();auto* pixels=target.getFrameBuffer();
  if(held) held.isolate(from,to);
  else std::fill(depth+from,depth+to,uint16_t(0));
  // A captured picture must tell which pixels move with the camera, and these write no depth.
  if(capture) std::copy(pixels+from,pixels+to,own+from);
  draw_blended(target,band,true);
  if(capture) for(size_t i=from;i<to;++i) if(pixels[i]!=own[i]&&!(capture[i]&held_detail::held_bit)) capture[i]=held_detail::held_bit;
 }
 void draw_band(pip3D::Renderer& target,const pip3D::BandCullItem* items,int band,ShadowCaster::BandMask& mask,uint16_t* own_depth) {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
   Profile::Scope band_profile(profile.active,profile.bands[band]);
#endif
   const uint32_t band_bit=uint32_t(1)<<band;
   if(frame.reused_bands&band_bit) {
    // depth_capture already holds this band's depth: only drawing a band changes it.
    copy_band(band,false);
    return;
   }
   if(band) target.beginFrameBand(band);
   sdk::effects::Band pixels;
   if(surrounded) pixels={target.getFrameBuffer(),pip3D::SCREEN_WIDTH,reinterpret_cast<uint16_t*>(target.getZBuffer().data()),pip3D::SCREEN_WIDTH,
    pip3D::SCREEN_WIDTH,band*pip3D::SCREEN_BAND_HEIGHT,pip3D::SCREEN_BAND_HEIGHT};
   const bool sky=surrounded&&atmosphere->value.sky.enabled,painted=sky&&atmosphere->picture.pixels;
   // A picture fills what is left open once the meshes are drawn, so nothing needs a background before.
   if(sky&&!painted) sdk::effects::fill_sky(pixels,atmosphere->rows);
   else if(!painted&&surrounded&&atmosphere->value.fog.enabled) std::fill_n(pixels.pixels,size_t(pip3D::SCREEN_WIDTH)*pip3D::SCREEN_BAND_HEIGHT,atmosphere->background);
   else if(!painted) target.fillSkyGradient();
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
   Profile::Scope mesh_profile(profile.active,profile.mesh_bands[band]);
#endif
   target.beginBandOcclusion();
   const int band_top=band*pip3D::SCREEN_BAND_HEIGHT,band_bottom=band_top+pip3D::SCREEN_BAND_HEIGHT;
   const auto draw_instances=[&](size_t first,size_t end) {
    for(size_t i=first;i<end;++i) {
     const auto& item=items[draw_order[i].item];
     if(item.maxY<band_top||item.minY>=band_bottom) continue;
     if(flat()) target.drawFlatInstance(band,item);
     else target.drawBandInstances(band,&item,1);
    }
   };
   held_detail::HeldPixels held;
   size_t held_from,held_to;
   if(frame.held.in_band(band,held_from,held_to)) {
    draw_instances(0,frame.held_count);
    for(size_t i=0;i<frame.billboard_count;++i)
     if(prepared_billboards[i].held&&prepared_billboards[i].resource->value.blend==BillboardBlend3D::Cutout)
      draw_billboard(prepared_billboards[i],target,band,camera.near_plane,nullptr);
    held=held_detail::HeldPixels(target.getZBuffer().data(),own_depth,held_from,held_to);
    target.raisedBandDepth(int(held_from/pip3D::SCREEN_WIDTH),int(held_to/pip3D::SCREEN_WIDTH));
   }
   draw_instances(frame.held_count,frame.visible_count);
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
   mesh_profile.finish();
   Profile::Scope shadow_profile(profile.active,profile.shadow_bands[band]);
#endif
   bool shadowed=false;
   for(size_t i=0;i<frame.caster_count;++i) {
    const auto& caster=casters[i]->shadow;
    if(!(caster.bands()&(uint32_t(1)<<band))) continue;
    caster.draw(mask,band,shadow_view);
    shadowed=true;
   }
   if(shadowed&&flat()) mask.template shade<true>(target.getZBuffer().data(),target.getFrameBuffer(),band_top,shadow_view.depth,shadow_blend);
   else if(shadowed) {
#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
    if(auto* counts=raster_profile_detail::current)
     mask.observe(target.getZBuffer().data(),band_top,shadow_view.depth,[counts](uint16_t stored,bool on_ground) { counts->shadow_pixel(stored,on_ground); });
#endif
    mask.shade(target.getZBuffer().data(),target.getFrameBuffer(),band_top,shadow_view.depth,shadow_blend);
   }
   for(size_t i=0;i<frame.round_count;++i) {
    const auto& shadow=*visible_round_shadows[i];
    if(shadow.seen.top()<band_bottom&&shadow.seen.bottom()>band_top)
     shadow.seen.draw<pip3D::SCREEN_WIDTH>(target.getZBuffer().data(),target.getFrameBuffer(),band_top,pip3D::SCREEN_BAND_HEIGHT,
      color(shadow.value.color).rgb565,shadow.value.opacity);
   }
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
   shadow_profile.finish();
   Profile::Scope billboard_profile(profile.active,profile.billboard_bands[band]);
#endif
   for(size_t i=0;i<frame.billboard_count;++i)
    if(prepared_billboards[i].resource->value.blend==BillboardBlend3D::Cutout&&!prepared_billboards[i].held)
     draw_billboard(prepared_billboards[i],target,band,camera.near_plane,flat());
   if(spot_lights.count) {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
    Profile::Scope spot_profile(profile.active,profile.spot_bands[band]);
#endif
    held.uncover();
    // Everything that wrote depth is lit; see-through billboards come later and keep their own light.
    spot_detail::light_band(target.getFrameBuffer(),reinterpret_cast<const uint16_t*>(target.getZBuffer().data()),band_top,pip3D::SCREEN_BAND_HEIGHT,spot_lights);
   }
   if(surrounded) {
    if(atmosphere->water_count) held.cover();
    if(painted) sdk::effects::draw_sky_picture(pixels,atmosphere->picture);
    for(unsigned i=0;i<atmosphere->water_count;++i) sdk::effects::draw_water(pixels,atmosphere->water[i],atmosphere->spans[i],atmosphere->ripples);
    if(sky&&!painted) sdk::effects::draw_sky(pixels,atmosphere->sky,atmosphere->clouds);
    else if(painted&&atmosphere->sky.clouds) sdk::effects::draw_clouds(pixels,atmosphere->sky,atmosphere->clouds);
    if(frame.foggy) {held.uncover();sdk::effects::draw_fog(pixels,atmosphere->fog);}
   }
   held.cover();
   draw_blended(target,band,false);
   if(surrounded&&atmosphere->value.weather.enabled) sdk::effects::draw_weather(pixels,atmosphere->weather);
   if(sky) atmosphere->sun_points[band]=sdk::effects::free_sun_points(
    pixels.depth+Atmosphere::guard_x,pixels.depth_stride,pixels.first_row-Atmosphere::guard_y,pixels.rows,atmosphere->sun);
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
   billboard_profile.finish();
   Profile::Scope flush_profile(profile.active,profile.flush_bands[band]);
#endif
   // Bands share one ZBuffer per lane, and the next one overwrites it.
   uint16_t* const capture=depth_capture?depth_capture.get()+size_t(band)*pip3D::ZBuffer::kPixelCount:nullptr;
   if(capture) {std::memcpy(capture,target.getZBuffer().data(),pip3D::ZBuffer::kByteSize);held.capture(capture);}
   draw_held_effects(target,band,held,own_depth,capture);
   target.endFrameBand(band);
   if(frame.saved_bands&band_bit) copy_band(band,true);
 }
 bool draw_bands(pip3D::Renderer& target,const pip3D::BandCullItem* items,int first_band,ShadowCaster::BandMask& mask) {
  output=frame.destination;output_error=false;
#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
  raster_profile_detail::Counters *counts=nullptr;
  if(raster_active) counts=&raster_counts[first_band];
  raster_profile_detail::Scope raster_scope(counts);
#endif
  // The worker starts at band 1, so the first band also names the lane.
  uint16_t* const own_depth=held_depth.get()+size_t(first_band)*pip3D::ZBuffer::kPixelCount;
  if(first_band==0) draw_band(target,items,0,mask,own_depth);
#if BLIT3D_RENDER_THREADS == 2
  using Clock=std::chrono::steady_clock;
  for(int band=remaining_bands.take();band>0;band=remaining_bands.take()) {
   const auto begin=Clock::now();
   draw_band(target,items,band,mask,own_depth);
   remaining_bands.record(band,uint32_t(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-begin).count()));
  }
#else
  for(int band=1;band<pip3D::SCREEN_BAND_COUNT;++band)
   draw_band(target,items,band,mask,own_depth);
#endif
  output=nullptr;return !output_error;
 }
#if BLIT3D_RENDER_THREADS == 2
 static void draw_worker(void* context) noexcept {
  auto& self=*static_cast<Impl*>(context);
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
  Profile::Scope lane(self.profile.active,self.profile.worker_lane);
  if(self.profile.active) {
   self.profile.worker_start_latency.add_wall(self.profile.submit_wall,lane.begin.wall);
   self.profile.worker_placement.sample();
  }
#endif
  display_configured=true;
  pip3D::g_frameStamp=self.frame_number;
  self.worker_renderer.beginFrameBand(0);
  self.worker_output_error=!self.draw_bands(self.worker_renderer,self.worker_bands.get(),1,self.worker_shadow_mask);
 }
#endif
 template<class T> bool valid(const Handle3D& h,const Slot<T>* slots,uint16_t count) const {
  return h.owner==owner && h.generation && h.slot<count && slots[h.slot].object && slots[h.slot].generation==h.generation;
 }
 template<class T> int empty(const Slot<T>* slots,uint16_t count) const {
  for(uint16_t i=0;i<count;++i) if(!slots[i].object && slots[i].generation) return i;
  return -1;
 }
 Handle3D handle(uint16_t slot,uint32_t generation) const { return {owner,generation,slot}; }
 bool initialize(Error3D& error) {
  error=Error3D::OutOfMemory;
  meshes.reset(new(std::nothrow) Slot<OwnedMesh>[config.max_meshes]);textures.reset(new(std::nothrow) Slot<TextureResource>[config.max_textures]);
  instances.reset(new(std::nothrow) Slot<InstanceResource>[config.max_instances]);
  bands.reset(new(std::nothrow) pip3D::BandCullItem[config.max_instances]);
  draw_order.reset(new(std::nothrow) DrawOrder[config.max_instances]);
  visible.reset(new(std::nothrow) InstanceResource*[config.max_instances]);
  billboards.reset(new(std::nothrow) Slot<BillboardResource>[config.max_billboards]);
  prepared_billboards.reset(new(std::nothrow) PreparedBillboard[config.max_billboards]);
  alpha_order.reset(new(std::nothrow) PreparedBillboard*[config.max_billboards]);
  casters.reset(new(std::nothrow) InstanceResource*[config.max_instances]);
  round_shadows.reset(new(std::nothrow) RoundShadowResource[config.max_round_shadows]);
  visible_round_shadows.reset(new(std::nothrow) RoundShadowResource*[config.max_round_shadows]);
  held_depth.reset(new(std::nothrow) uint16_t[size_t(pip3D::ZBuffer::kPixelCount)*BLIT3D_RENDER_THREADS]);
  if(!held_depth||!meshes||!textures||!instances||!bands||!draw_order||!visible||!billboards||!prepared_billboards||!alpha_order||!casters||!round_shadows||!visible_round_shadows) return false;
  if(!initialize_renderer(renderer)) return false;
#if BLIT3D_RENDER_THREADS == 2
  worker_bands.reset(new(std::nothrow) pip3D::BandCullItem[config.max_instances]);
  if(!worker_bands||!initialize_renderer(worker_renderer)) return false;
  if(!worker.start(BLIT3D_RENDER_WORKER_CPU))
   return fail(error,BLIT3D_RENDER_WORKER_CPU<0?Error3D::OutOfMemory:Error3D::InvalidConfig);
#endif
  return true;
 }
};
Renderer3D::Renderer3D()=default;
uint16_t Renderer3D::render_width() noexcept { return pip3D::SCREEN_WIDTH; }
uint16_t Renderer3D::render_height() noexcept { return pip3D::SCREEN_HEIGHT; }
uint16_t Renderer3D::screen_width() noexcept { return BLIT3D_SCREEN_WIDTH; }
uint16_t Renderer3D::screen_height() noexcept { return BLIT3D_SCREEN_HEIGHT; }
uint16_t Renderer3D::output_scale() noexcept { return BLIT3D_OUTPUT_SCALE; }
bool set_screen_mode_3d() {
 const blit::Size size(Renderer3D::screen_width(),Renderer3D::screen_height());
 if(blit::set_screen_mode(blit::ScreenMode::hires,blit::PixelFormat::RGB565,size)) return true;
 blit::log(blit::LogLevel::Error,"3D screen: this port cannot show a %dx%d RGB565 screen.",int(size.w),int(size.h));
 return false;
}
std::unique_ptr<Renderer3D> Renderer3D::create(const Config3D& config,Error3D& error) {
 error=Error3D::None;
 if(!config.max_meshes||!config.max_textures||!config.max_instances||config.max_meshes>4096||config.max_textures>4096||config.max_instances>4096||config.max_billboards>4096||!config.resource_budget_bytes) {error=Error3D::InvalidConfig;return nullptr;}
 bool expected=false;if(!session_active.compare_exchange_strong(expected,true)) {error=Error3D::SessionActive;return nullptr;}
 struct Guard { bool held=true;~Guard(){if(held)session_active=false;} } guard;
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
 try {
#endif
  std::unique_ptr<Renderer3D> result(new(std::nothrow) Renderer3D);if(!result) {error=Error3D::OutOfMemory;return nullptr;}
  result->impl_.reset(new(std::nothrow) Impl(config,next_owner++));guard.held=false;
  if(!result->impl_) {error=Error3D::OutOfMemory;return nullptr;}
  if(!result->impl_->initialize(error)) return nullptr;
  error=Error3D::None;
  return result;
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
 } catch(const std::bad_alloc&) {error=Error3D::OutOfMemory;return nullptr;}
#endif
}
Renderer3D::~Renderer3D() { clear();impl_.reset();output=nullptr;display_configured=false;session_active=false; }
Mesh3D Renderer3D::create_mesh(const Mesh3DView& view,Error3D& error) {
 error=Error3D::None;
 if(!view.vertices||!view.indices||view.vertex_count<3||view.vertex_count>65535||!view.index_count||view.index_count%3||view.index_count>196605) {error=Error3D::InvalidMesh;return {};}
 float extent=0;
 for(size_t i=0;i<view.vertex_count;++i) {
  const auto& v=view.vertices[i];
  const float ns=v.normal.x*v.normal.x+v.normal.y*v.normal.y+v.normal.z*v.normal.z;
  if(!bounded(v.position)||!sdk::vec3d_finite(v.normal)||!std::isfinite(ns)||ns<1e-12f||!std::isfinite(v.u)||!std::isfinite(v.v)||std::fabs(v.u)>1000000||std::fabs(v.v)>1000000) {error=Error3D::InvalidMesh;return {};}
  extent=std::max({extent,std::fabs(v.position.x),std::fabs(v.position.y),std::fabs(v.position.z)});
 }
 if(extent==0) {error=Error3D::InvalidMesh;return {};}
 for(size_t i=0;i<view.index_count;++i) if(view.indices[i]>=view.vertex_count) {error=Error3D::InvalidMesh;return {};}
 const int index=impl_->empty(impl_->meshes.get(),impl_->config.max_meshes);if(index<0) {error=Error3D::CapacityExceeded;return {};}
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
 try {
#endif
  std::unique_ptr<pip3D::Vertex[]> vertices(new(std::nothrow) pip3D::Vertex[view.vertex_count]);
  std::unique_ptr<pip3D::Face16[]> faces(new(std::nothrow) pip3D::Face16[view.index_count/3]);
  if(!vertices||!faces) {error=Error3D::OutOfMemory;return {};}
  for(size_t i=0;i<view.vertex_count;++i) {
   const auto& v=view.vertices[i];
   vertices[i]=pip3D::Vertex(int16_t(std::lround(v.position.x/extent*32767)),int16_t(std::lround(v.position.y/extent*32767)),int16_t(std::lround(v.position.z/extent*32767)),pip3D::packNormalRaw(v.normal.x,v.normal.y,v.normal.z),v.u,v.v);
  }
  for(size_t i=0;i<view.index_count/3;++i) faces[i]=pip3D::Face16(uint16_t(view.indices[i*3]),uint16_t(view.indices[i*3+1]),uint16_t(view.indices[i*3+2]));
  const auto before=aligned_live.load(std::memory_order_relaxed);
  std::unique_ptr<OwnedMesh> mesh(new(std::nothrow) OwnedMesh(vertices.get(),uint32_t(view.vertex_count),faces.get(),uint32_t(view.index_count/3),extent));
  if(!mesh||!mesh->numChunks()||!mesh->numVertices()) {error=Error3D::OutOfMemory;return {};}
  const auto quantised=[&](uint32_t i) { return std::array<int16_t,3>{vertices[i].px,vertices[i].py,vertices[i].pz}; };
  if(!mesh->shadow.build(quantised,uint32_t(view.vertex_count),view.indices,uint32_t(view.index_count),false)) {error=Error3D::OutOfMemory;return {};}
  if(view.scrollable_uv) {
   // Match the static packer's range over referenced vertices, not all asset vertices.
   float min_u=view.vertices[view.indices[0]].u,max_u=min_u;
   float min_v=view.vertices[view.indices[0]].v,max_v=min_v;
   for(size_t i=1;i<view.index_count;++i) {
    const auto& vertex=view.vertices[view.indices[i]];
    min_u=std::min(min_u,vertex.u);max_u=std::max(max_u,vertex.u);
    min_v=std::min(min_v,vertex.v);max_v=std::max(max_v,vertex.v);
   }
   mesh->remember_uv(min_u,max_u-min_u>1e-9f?max_u-min_u:1.f,min_v,max_v-min_v>1e-9f?max_v-min_v:1.f);
  }
  const size_t corner_bytes=view.colors?view.index_count*3:0;
  const auto bytes=aligned_live.load(std::memory_order_relaxed)-before+corner_bytes;
  if(!impl_->make_room(bytes)) {error=Error3D::ResourceBudgetExceeded;return {};}
  if(view.colors) {
   mesh->corner_colors.reset(new(std::nothrow) uint8_t[corner_bytes]);
   if(!mesh->corner_colors) {error=Error3D::OutOfMemory;return {};}
   for(size_t i=0;i<view.index_count;++i) {
    const auto c=view.colors[view.indices[i]];
    mesh->corner_colors[i*3]=c.r;mesh->corner_colors[i*3+1]=c.g;mesh->corner_colors[i*3+2]=c.b;
   }
  }
  mesh->revision=impl_->next_revision();
  auto& slot=impl_->meshes[index];slot.bytes=bytes;slot.object=std::move(mesh);impl_->resource_bytes+=bytes;
  return {impl_->handle(uint16_t(index),slot.generation)};
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
 } catch(const std::bad_alloc&) {error=Error3D::OutOfMemory;return {};}
#endif
}
Mesh3D Renderer3D::create_dynamic_mesh(const Mesh3DView& view,Error3D& error) {
 error=Error3D::None;
 if(!view.vertices||!view.indices||view.vertex_count<3||view.vertex_count>65535||!view.index_count||view.index_count%3||view.index_count>196605) {error=Error3D::InvalidMesh;return {};}
 float extent=0,min_u=1e30f,max_u=-1e30f,min_v=1e30f,max_v=-1e30f;
 for(size_t i=0;i<view.vertex_count;++i) {
  const auto& v=view.vertices[i];
  const float ns=v.normal.x*v.normal.x+v.normal.y*v.normal.y+v.normal.z*v.normal.z;
  if(!bounded(v.position)||!sdk::vec3d_finite(v.normal)||!std::isfinite(ns)||ns<1e-12f||!std::isfinite(v.u)||!std::isfinite(v.v)||std::fabs(v.u)>1000000||std::fabs(v.v)>1000000) {error=Error3D::InvalidMesh;return {};}
  extent=std::max({extent,std::fabs(v.position.x),std::fabs(v.position.y),std::fabs(v.position.z)});
  if(v.u<min_u) min_u=v.u; if(v.u>max_u) max_u=v.u;
  if(v.v<min_v) min_v=v.v; if(v.v>max_v) max_v=v.v;
 }
 if(extent==0) {error=Error3D::InvalidMesh;return {};}
 for(size_t i=0;i<view.index_count;++i) if(view.indices[i]>=view.vertex_count) {error=Error3D::InvalidMesh;return {};}
 const int index=impl_->empty(impl_->meshes.get(),impl_->config.max_meshes);if(index<0) {error=Error3D::CapacityExceeded;return {};}
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
 try {
#endif
  const uint32_t face_count=uint32_t(view.index_count/3);
  constexpr uint32_t max_tris=64;
  const uint32_t chunk_count=(face_count+max_tris-1)/max_tris;
  // First pass: deduplicate by source vertex index within each 64-face chunk so every slot maps
  // 1-to-1 to a source vertex and never changes size when positions move.
  std::unique_ptr<pip3D::MeshChunk[]> chunks(new(std::nothrow) pip3D::MeshChunk[chunk_count]);
  std::unique_ptr<pip3D::Face[]> faces(new(std::nothrow) pip3D::Face[face_count]);
  std::unique_ptr<uint16_t[]> local_map(new(std::nothrow) uint16_t[view.vertex_count]);
  if(!chunks||!faces||!local_map) {error=Error3D::OutOfMemory;return {};}
  constexpr uint16_t unmapped=0xFFFFu;
  std::fill_n(local_map.get(),view.vertex_count,unmapped);
  uint32_t total_slots=0;
  for(uint32_t ci=0;ci<chunk_count;++ci) {
   const uint32_t first_face=ci*max_tris;
   const uint32_t count=std::min(max_tris,face_count-first_face);
   uint16_t local_count=0;
   uint16_t touched[max_tris*3];
   for(uint32_t f=0;f<count;++f) {
    const uint32_t base=(first_face+f)*3;
    uint8_t s[3];
    for(uint32_t k=0;k<3;++k) {
     const uint32_t v=view.indices[base+k];
     if(local_map[v]==unmapped) {local_map[v]=local_count;touched[local_count]=uint16_t(v);++local_count;}
     s[k]=uint8_t(local_map[v]);
    }
    faces[first_face+f]={s[0],s[1],s[2],s[0],s[1],s[2]};
   }
   for(uint16_t k=0;k<local_count;++k) local_map[touched[k]]=unmapped;
   chunks[ci]={0,0,0,0,0,0,total_slots*12u,first_face,uint8_t(local_count),uint8_t(local_count),uint8_t(count),0,0,0,0};
   total_slots+=local_count;
  }
  const size_t stream_bytes=size_t(total_slots)*12u;
  const size_t corner_bytes=view.colors?view.index_count*3:0;
  const size_t bytes=size_t(chunk_count)*sizeof(pip3D::MeshChunk)+stream_bytes+size_t(face_count)*sizeof(pip3D::Face)
                    +size_t(total_slots)*sizeof(uint16_t)+view.vertex_count*3*sizeof(int16_t)+corner_bytes;
  if(!impl_->make_room(bytes)) {error=Error3D::ResourceBudgetExceeded;return {};}
  std::unique_ptr<uint8_t[]> stream(new(std::nothrow) uint8_t[stream_bytes]);
  std::unique_ptr<uint16_t[]> slots(new(std::nothrow) uint16_t[total_slots]);
  std::unique_ptr<int16_t[]> quantised(new(std::nothrow) int16_t[view.vertex_count*3]);
  std::unique_ptr<Vec3D[]> init_pos(new(std::nothrow) Vec3D[view.vertex_count]);
  std::unique_ptr<Vec3D[]> init_nrm(new(std::nothrow) Vec3D[view.vertex_count]);
  if(!stream||!slots||!quantised||!init_pos||!init_nrm) {error=Error3D::OutOfMemory;return {};}
  // Fill slots[] and UV coordinates once; rewrite_dynamic() fills positions, normals and bounds.
  const float span_u=(max_u-min_u)<1e-6f?1.0f:(max_u-min_u);
  const float span_v=(max_v-min_v)<1e-6f?1.0f:(max_v-min_v);
  uint32_t slot_cursor=0;
  for(uint32_t ci=0;ci<chunk_count;++ci) {
   const uint32_t first_face=chunks[ci].faceOffset;
   const uint32_t count=chunks[ci].faceCount;
   uint16_t local_count=0;
   for(uint32_t f=0;f<count;++f) {
    const uint32_t base=(first_face+f)*3;
    for(uint32_t k=0;k<3;++k) {
     const uint32_t v=view.indices[base+k];
     if(local_map[v]==unmapped) {local_map[v]=local_count;slots[slot_cursor+local_count]=uint16_t(v);++local_count;}
    }
   }
   uint8_t* attr_rec=stream.get()+chunks[ci].dataOffset+size_t(local_count)*6;
   for(uint16_t k=0;k<local_count;++k,attr_rec+=6) {
    const uint32_t src=slots[slot_cursor+k];
    local_map[src]=unmapped;
    const auto& v=view.vertices[src];
    const float un=std::clamp((v.u-min_u)/span_u,0.0f,1.0f);
    const float vn=std::clamp((v.v-min_v)/span_v,0.0f,1.0f);
    const uint16_t qu=uint16_t(std::lround(un*65535.0f)),qv=uint16_t(std::lround(vn*65535.0f));
    std::memcpy(attr_rec,&qu,2);std::memcpy(attr_rec+2,&qv,2);
   }
   slot_cursor+=local_count;
  }
  for(size_t i=0;i<view.vertex_count;++i) {init_pos[i]=view.vertices[i].position;init_nrm[i]=view.vertices[i].normal;}
  std::unique_ptr<OwnedMesh> mesh(new(std::nothrow) OwnedMesh(
   OwnedMesh::DynamicTag{},std::move(chunks),chunk_count,std::move(stream),std::move(faces),face_count,
   std::move(slots),std::move(quantised),uint32_t(view.vertex_count)));
  if(!mesh) {error=Error3D::OutOfMemory;return {};}
  mesh->finalizeUVRange(min_u,span_u,min_v,span_v);
  if(view.scrollable_uv) mesh->remember_uv(min_u,span_u,min_v,span_v);
  if(!mesh->rewrite_dynamic(init_pos.get(),init_nrm.get())) {error=Error3D::InvalidMesh;return {};}
  const auto quantised_position=[&](uint32_t i) {
   const int16_t* p=mesh->dynamic_quantised.get()+size_t(i)*3;return std::array<int16_t,3>{p[0],p[1],p[2]};
  };
  if(!mesh->shadow.build(quantised_position,uint32_t(view.vertex_count),view.indices,uint32_t(view.index_count),true)) {error=Error3D::OutOfMemory;return {};}
  if(view.colors) {
   mesh->corner_colors.reset(new(std::nothrow) uint8_t[corner_bytes]);
   if(!mesh->corner_colors) {error=Error3D::OutOfMemory;return {};}
   for(size_t i=0;i<view.index_count;++i) {
    const auto c=view.colors[view.indices[i]];
    mesh->corner_colors[i*3]=c.r;mesh->corner_colors[i*3+1]=c.g;mesh->corner_colors[i*3+2]=c.b;
   }
  }
  mesh->revision=impl_->next_revision();
  auto& slot=impl_->meshes[index];slot.bytes=bytes;slot.object=std::move(mesh);impl_->resource_bytes+=bytes;
  return {impl_->handle(uint16_t(index),slot.generation)};
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
 } catch(const std::bad_alloc&) {error=Error3D::OutOfMemory;return {};}
#endif
}
bool Renderer3D::update_dynamic_mesh(Mesh3D mesh,const Vec3D* positions,const Vec3D* normals,size_t vertex_count,Error3D& error) noexcept {
 error=Error3D::None;
 if(!impl_->valid(mesh.value,impl_->meshes.get(),impl_->config.max_meshes)) return fail(error,Error3D::InvalidHandle);
 auto* owned=impl_->meshes[mesh.value.slot].object.get();
 if(!owned->dynamic_vertex_count||!positions||!normals||vertex_count!=owned->dynamic_vertex_count) return fail(error,Error3D::InvalidMesh);
 if(!owned->rewrite_dynamic(positions,normals)) return fail(error,Error3D::InvalidMesh);
 owned->revision=impl_->next_revision();
 for(uint16_t i=0;i<impl_->config.max_instances;++i) {
  auto& inst=impl_->instances[i];
  if(!inst.object||inst.object->mesh.value.slot!=mesh.value.slot||inst.object->mesh.value.generation!=mesh.value.generation) continue;
  inst.object->for_each_instance([owned](pip3D::MeshInstance& target) { target.setMesh(owned); });
  inst.object->shadow_light_version=0;
 }
 return true;
}
bool Renderer3D::set_mesh_uv_offset(Mesh3D mesh,float u,float v,Error3D& error) noexcept {
 error=Error3D::None;
 if(!impl_->valid(mesh.value,impl_->meshes.get(),impl_->config.max_meshes)) return fail(error,Error3D::InvalidHandle);
 if(!(u>=0 && u<=1 && v>=0 && v<=1)) return fail(error,Error3D::InvalidRenderOptions);
 auto& owned=*impl_->meshes[mesh.value.slot].object;
 const bool moved=owned.uv_u!=u||owned.uv_v!=v;
 if(!owned.shift_uv(u,v)) return fail(error,Error3D::InvalidMesh);
 if(moved) owned.revision=impl_->next_revision();
 return true;
}
Texture3D Renderer3D::create_texture(const Texture3DView& view,Error3D& error) {
 error=Error3D::None;
 if(!view.pixels||!view.width||!view.height||view.width>2048||view.height>2048||(view.width&(view.width-1))||(view.height&(view.height-1))) {error=Error3D::InvalidTexture;return {};}
 const auto pixels=size_t(view.width)*view.height;
 auto bytes=pixels*(view.alpha?3:2);
 if(!impl_->make_room(bytes)) {error=Error3D::ResourceBudgetExceeded;return {};}
 const int index=impl_->empty(impl_->textures.get(),impl_->config.max_textures);if(index<0) {error=Error3D::CapacityExceeded;return {};}
 std::unique_ptr<TextureResource> texture(new(std::nothrow) TextureResource);
 if(!texture) {error=Error3D::OutOfMemory;return {};}
 texture->pixels.reset(new(std::nothrow) uint16_t[pixels]);if(!texture->pixels) {error=Error3D::OutOfMemory;return {};}
 if(view.alpha) {
  texture->alpha.reset(new(std::nothrow) uint8_t[pixels]);if(!texture->alpha) {error=Error3D::OutOfMemory;return {};}
  std::copy_n(view.alpha,pixels,texture->alpha.get());
 }
 for(size_t i=0;i<pixels;++i) texture->pixels[i]=swap_channels(view.pixels[i]);
 texture->width=view.width;texture->height=view.height;
 texture->texture.explicitHeight=true;
 texture->texture.data=texture->pixels.get();
 texture->texture.coverage=texture->alpha.get();
 while((1u<<texture->texture.shiftU)<view.width) ++texture->texture.shiftU;
 while((1u<<texture->texture.shiftV)<view.height) ++texture->texture.shiftV;
 texture_level_detail::describe(texture->levels,1,texture->pixels.get(),texture->alpha.get(),nullptr,nullptr,view.width,view.height);
 texture->texture.levels=texture->levels;texture->texture.levelCount=1;
 texture->levelled=texture->texture;
 const int levels=impl_->config.mipmaps?texture_level_detail::level_count(view.width,view.height,view.alpha!=nullptr):1;
 const size_t level_bytes=texture_level_detail::extra_texels(view.width,view.height,levels)*(view.alpha?3:2);
 if(levels>1&&level_bytes<=impl_->config.resource_budget_bytes-impl_->resource_bytes-bytes&&texture->reserve_levels(levels)) {
  texture->level_bytes=level_bytes;bytes+=level_bytes;
  texture->build_levels();
 }
 texture->revision=impl_->next_revision();
 auto& slot=impl_->textures[index];slot.bytes=bytes;slot.object=std::move(texture);impl_->resource_bytes+=bytes;
 return {impl_->handle(uint16_t(index),slot.generation)};
}
Texture3D Renderer3D::create_reflection(ReflectionLook3D look,Error3D& error) {
 if(look<ReflectionLook3D::Chrome||look>ReflectionLook3D::DarkSteel) {error=Error3D::InvalidRenderOptions;return {};}
 const auto result=impl_->blank_reflection(error);
 if(result) reflection_detail::fill_look(look,impl_->reflection_pixels(result));
 return result;
}
Texture3D Renderer3D::create_reflection(const Texture3DView& view,Error3D& error) {
 if(!view.pixels||!view.width||!view.height||view.width>2048||view.height>2048) {error=Error3D::InvalidTexture;return {};}
 const auto result=impl_->blank_reflection(error);
 if(result) reflection_detail::fill_panorama(view,impl_->reflection_pixels(result));
 return result;
}
Texture3D Renderer3D::create_reflection(const Sky3DValue& sky,Error3D& error) {
 const auto result=impl_->blank_reflection(error);
 if(result) update_reflection(result,sky,error);
 return result;
}
Texture3D Renderer3D::create_sky_picture(const Texture3DView& view,Sky3DValue& sky,Error3D& error) {
 error=Error3D::None;
 if(!view.pixels||!effects::sky_picture_size(view.width,view.height)) {error=Error3D::InvalidTexture;return {};}
 const int rows=effects::sky_picture_rows(view.width,view.height);
 const size_t given=size_t(view.width)*view.height,pixels=size_t(view.width)*size_t(rows),bytes=pixels*sizeof(uint16_t);
 if(!impl_->make_room(bytes)) {error=Error3D::ResourceBudgetExceeded;return {};}
 const int index=impl_->empty(impl_->textures.get(),impl_->config.max_textures);if(index<0) {error=Error3D::CapacityExceeded;return {};}
 std::unique_ptr<TextureResource> texture(new(std::nothrow) TextureResource);
 if(texture) texture->pixels.reset(new(std::nothrow) uint16_t[pixels]);
 if(!texture||!texture->pixels) {error=Error3D::OutOfMemory;return {};}
 for(size_t i=0;i<given;++i) texture->pixels[i]=swap_channels(view.pixels[i]);
 effects::continue_sky_picture(texture->pixels.get(),view.width,view.height,rows);
 texture->width=view.width;texture->height=view.height;texture->sky_rows=rows;
 auto& native=texture->texture;
 native.explicitHeight=true;native.data=texture->pixels.get();
 while((1u<<native.shiftU)<view.width) ++native.shiftU;
 while((1u<<native.shiftV)<view.height) ++native.shiftV;
 texture->levelled=native;
 texture->revision=impl_->next_revision();
 effects::set_picture_colors(texture->pixels.get(),view.width,rows,sky);
 auto& slot=impl_->textures[index];slot.bytes=bytes;slot.object=std::move(texture);impl_->resource_bytes+=bytes;
 return sky.picture={impl_->handle(uint16_t(index),slot.generation)};
}
Texture3D Renderer3D::create_cloud_shape(const Texture3DView& view,Error3D& error) {
 error=Error3D::None;
 if(!view.pixels||!view.width||!view.height||view.width>2048||view.height>2048) {error=Error3D::InvalidTexture;return {};}
 constexpr int size=effects::NoiseTile::size;
 constexpr size_t pixels=size_t(size)*size,bytes=pixels*sizeof(uint16_t)+sizeof(effects::NoiseTile);
 if(!impl_->make_room(bytes)) {error=Error3D::ResourceBudgetExceeded;return {};}
 const int index=impl_->empty(impl_->textures.get(),impl_->config.max_textures);if(index<0) {error=Error3D::CapacityExceeded;return {};}
 std::unique_ptr<TextureResource> texture(new(std::nothrow) TextureResource);
 if(texture) {
  texture->pixels.reset(new(std::nothrow) uint16_t[pixels]);
  texture->cloud_shape.reset(new(std::nothrow) effects::NoiseTile);
 }
 if(!texture||!texture->pixels||!texture->cloud_shape) {error=Error3D::OutOfMemory;return {};}
 auto& tile=*texture->cloud_shape;
 effects::build_cloud_shape(tile,view.pixels,view.width,view.height);
 for(size_t i=0;i<pixels;++i) {
  const unsigned grey=tile.value[i/size*effects::NoiseTile::stride+i%size];
  texture->pixels[i]=uint16_t(grey>>3<<11|grey>>2<<5|grey>>3);
 }
 texture->width=texture->height=uint16_t(size);
 auto& native=texture->texture;
 native.explicitHeight=true;native.data=texture->pixels.get();
 while((1<<native.shiftU)<size) ++native.shiftU;
 native.shiftV=native.shiftU;
 texture->levelled=native;
 texture->revision=impl_->next_revision();
 auto& slot=impl_->textures[index];slot.bytes=bytes;slot.object=std::move(texture);impl_->resource_bytes+=bytes;
 return {impl_->handle(uint16_t(index),slot.generation)};
}
bool Renderer3D::view_sky_picture(const Sky3DValue& sky,const Camera3DValue& camera,int width,int height,effects::SkyPicture& picture) const noexcept {
 const auto* texture=impl_->sky_picture(sky.picture);
 effects::View view;
 if(!texture||!view.set(camera,width,height)) return false;
 Impl::point_at(*texture,picture);
 picture.set(view,sky.picture_turn,sky.picture_smooth);
 return true;
}
bool Renderer3D::update_reflection(Texture3D handle,const Sky3DValue& sky,Error3D& error) {
 error=Error3D::None;
 if(!impl_->valid(handle.value,impl_->textures.get(),impl_->config.max_textures)) return fail(error,Error3D::InvalidHandle);
 auto& texture=*impl_->textures[handle.value.slot].object;
 if(!texture.reflection) return fail(error,Error3D::InvalidHandle);
 const bool turning=texture.shows_sky&&texture.next_row;
 if(!turning&&texture.shows_sky&&reflection_detail::same_sky_picture(texture.sky,sky)) return true;
 if(sky.picture) {
  const auto* painted=impl_->sky_picture(sky.picture);
  if(!painted) return fail(error,Error3D::InvalidHandle);
  effects::SkyPicture picture;
  Impl::point_at(*painted,picture);
  if(texture.shows_sky&&reflection_detail::same_painting(texture.sky,sky)&&
     reflection_detail::turned_apart(turning?texture.next_turn:texture.sky.picture_turn,sky.picture_turn)<reflection_detail::jump) {
   const int first=texture.next_row,end=first+reflection_detail::rows_at_once;
   picture.turn=effects::turns(sky.picture_turn);
   reflection_detail::fill_painted_sky(picture,texture.pixels.get(),first,end);
   texture.next_turn=sky.picture_turn;texture.next_row=end<reflection_detail::picture_height?end:0;
   if(!texture.next_row) texture.sky=sky;
   texture.revision=impl_->next_revision();
   return true;
  }
  picture.turn=effects::turns(sky.picture_turn);
  reflection_detail::fill_painted_sky(picture,texture.pixels.get());
 } else reflection_detail::fill_sky_picture(sky,texture.pixels.get());
 texture.sky=sky;texture.shows_sky=true;texture.next_row=0;texture.revision=impl_->next_revision();
 return true;
}
bool Renderer3D::update_texture(Texture3D handle,const Texture3DView& view,Error3D& error) {
 error=Error3D::None;
 if(!impl_->valid(handle.value,impl_->textures.get(),impl_->config.max_textures)) return fail(error,Error3D::InvalidHandle);
 auto& texture=*impl_->textures[handle.value.slot].object;
 if(!view.pixels||view.width!=texture.width||view.height!=texture.height||bool(view.alpha)!=bool(texture.alpha)||texture.reflection||texture.sky_rows||texture.cloud_shape) return fail(error,Error3D::InvalidTexture);
 const size_t count=size_t(view.width)*view.height;
 for(size_t i=0;i<count;++i) texture.pixels[i]=swap_channels(view.pixels[i]);
 if(view.alpha) std::copy_n(view.alpha,count,texture.alpha.get());
 texture.build_levels();
 texture.revision=impl_->next_revision();
 return true;
}
Billboard3D Renderer3D::create_billboard(Texture3D texture,Error3D& error) {
 error=Error3D::None;
 if(!impl_->valid(texture.value,impl_->textures.get(),impl_->config.max_textures)) {error=Error3D::InvalidHandle;return {};}
 const int index=impl_->empty(impl_->billboards.get(),impl_->config.max_billboards);
 if(index<0) {error=Error3D::CapacityExceeded;return {};}
 std::unique_ptr<BillboardResource> resource(new(std::nothrow) BillboardResource);
 if(!resource) {error=Error3D::OutOfMemory;return {};}
 resource->texture=texture;resource->revision=impl_->next_revision();++impl_->textures[texture.value.slot].references;
 auto& slot=impl_->billboards[index];slot.object=std::move(resource);
 return {impl_->handle(uint16_t(index),slot.generation)};
}
bool Renderer3D::set_billboard(Billboard3D handle,const Affine3D& pose,const Billboard3DValue& value,Error3D& error) {
 error=Error3D::None;
 if(!impl_->valid(handle.value,impl_->billboards.get(),impl_->config.max_billboards)) return fail(error,Error3D::InvalidHandle);
 auto& resource=*impl_->billboards[handle.value.slot].object;
 Vec3D corners[4];
 if(!billboard_corners3d(pose,value,impl_->camera,corners)) return fail(error,Error3D::InvalidTransform);
 if(!valid_rect(value,*impl_->textures[resource.texture.value.slot].object)) return fail(error,Error3D::InvalidTexture);
 if(resource.affine.m!=pose.m||!same(resource.value,value)) resource.revision=impl_->next_revision();
 resource.affine=pose;resource.value=value;return true;
}
bool Renderer3D::set_billboard_texture(Billboard3D handle,Texture3D texture,Error3D& error) {
 error=Error3D::None;
 if(!impl_->valid(handle.value,impl_->billboards.get(),impl_->config.max_billboards)||
    !impl_->valid(texture.value,impl_->textures.get(),impl_->config.max_textures)) return fail(error,Error3D::InvalidHandle);
 auto& resource=*impl_->billboards[handle.value.slot].object;
 if(!valid_rect(resource.value,*impl_->textures[texture.value.slot].object)) return fail(error,Error3D::InvalidTexture);
 if(resource.texture.value.slot==texture.value.slot&&resource.texture.value.generation==texture.value.generation) return true;
 --impl_->textures[resource.texture.value.slot].references;++impl_->textures[texture.value.slot].references;
 resource.texture=texture;return true;
}
Instance3D Renderer3D::create_instance(Mesh3D mesh,Texture3D texture,Error3D& error) {
 error=Error3D::None;
 const bool empty_texture=texture.value.owner==0 && texture.value.generation==0 && texture.value.slot==0;
 if(!impl_->valid(mesh.value,impl_->meshes.get(),impl_->config.max_meshes)||(!empty_texture && !impl_->valid(texture.value,impl_->textures.get(),impl_->config.max_textures))) {error=Error3D::InvalidHandle;return {};}
 const int index=impl_->empty(impl_->instances.get(),impl_->config.max_instances);if(index<0) {error=Error3D::CapacityExceeded;return {};}
 std::unique_ptr<InstanceResource> instance(new(std::nothrow) InstanceResource);if(!instance) {error=Error3D::OutOfMemory;return {};}
 instance->mesh=mesh;instance->texture=texture;instance->revision=impl_->next_revision();auto* geometry=impl_->meshes[mesh.value.slot].object.get();
 const auto* material=impl_->material(texture,instance->options);
 const bool full_window=geometry->numVertices()>0 && geometry->numVertices()<=UINT16_MAX && geometry->numAttrs()<=UINT16_MAX;
 bool cache_ready=true;
 instance->for_each_instance([&](pip3D::MeshInstance& target) {
  target.setMesh(geometry);target.setTextureOverride(material);target.setCornerColors(geometry->corner_colors.get());
  target.setShadingOverride(pip3D::SHADING_GOURAUD);target.setDoubleSided(true);
  target.setAffineTextureMapping(impl_->affine_mapping(instance->options));
  if(!target.drawCache().ensureCapacity(uint16_t(full_window?geometry->numVertices():geometry->maxChunkPosCount()),uint16_t(full_window?geometry->numAttrs():geometry->maxChunkAttrCount()),true)||!target.chunkBandCache().ensure(uint16_t(geometry->numChunks()))) cache_ready=false;
  // Reserve the chunk-prefix layout with the vertex storage during creation.
  if(full_window && !target.drawCache().ensureMeshLayout(*geometry)) cache_ready=false;
 });
 if(!cache_ready) {error=Error3D::OutOfMemory;return {};}
 // Reserved once, outside the geometry/texture budget, and kept while casting is toggled at runtime.
 if(!instance->shadow.reserve(geometry->shadow)) {error=Error3D::OutOfMemory;return {};}
 ++impl_->meshes[mesh.value.slot].references;if(texture) ++impl_->textures[texture.value.slot].references;
 auto& slot=impl_->instances[index];slot.object=std::move(instance);return {impl_->handle(uint16_t(index),slot.generation)};
}
bool Renderer3D::set_material(Instance3D handle,Texture3D texture,Color3D tint,Error3D& error) {
 error=Error3D::None;
 const bool empty_texture=texture.value.owner==0 && texture.value.generation==0 && texture.value.slot==0;
 if(!impl_->valid(handle.value,impl_->instances.get(),impl_->config.max_instances)||(!empty_texture&&!impl_->valid(texture.value,impl_->textures.get(),impl_->config.max_textures))) return fail(error,Error3D::InvalidHandle);
 auto& instance=*impl_->instances[handle.value.slot].object;
 if(instance.texture.value.owner==texture.value.owner&&instance.texture.value.generation==texture.value.generation&&instance.texture.value.slot==texture.value.slot&&instance.instance.color().rgb565==color(tint).rgb565) return true;
 if(instance.texture) --impl_->textures[instance.texture.value.slot].references;
 if(texture) ++impl_->textures[texture.value.slot].references;
 instance.texture=texture;instance.revision=impl_->next_revision();
 const auto* material=impl_->material(texture,instance.options);
 instance.for_each_instance([&](pip3D::MeshInstance& target) { target.setColor(color(tint));target.setTextureOverride(material); });return true;
}
bool Renderer3D::set_render_options(Instance3D handle,const MeshRenderOptions3D& options,Error3D& error) {
 error=Error3D::None;
 if(!impl_->valid(handle.value,impl_->instances.get(),impl_->config.max_instances)) return fail(error,Error3D::InvalidHandle);
 if(uint32_t(options.lighting)>uint32_t(LightingMode3D::Gouraud)||uint32_t(options.texture_mapping)>uint32_t(TextureMapping3D::Affine)||
    uint32_t(options.filter)>uint32_t(TextureFilter3D::PixelArt))
  return fail(error,Error3D::InvalidRenderOptions);
 const auto& mirror=options.reflection;
 const bool no_picture=same(mirror.picture,Texture3D{});
 if(!(mirror.strength>=0&&mirror.strength<=1)) return fail(error,Error3D::InvalidRenderOptions);
 if(!no_picture&&(!impl_->valid(mirror.picture.value,impl_->textures.get(),impl_->config.max_textures)||
    !impl_->textures[mirror.picture.value.slot].object->reflection)) return fail(error,Error3D::InvalidHandle);
 const auto shading=options.lighting==LightingMode3D::Unlit?pip3D::SHADING_UNLIT:
                    options.lighting==LightingMode3D::Flat?pip3D::SHADING_FLAT:pip3D::SHADING_GOURAUD;
 auto& instance=*impl_->instances[handle.value.slot].object;
 if(same(instance.options,options)) return true;
 if(!no_picture) ++impl_->textures[mirror.picture.value.slot].references;
 if(instance.options.reflection.picture) --impl_->textures[instance.options.reflection.picture.value.slot].references;
 instance.options=options;instance.revision=impl_->next_revision();
 const bool shiny=!no_picture&&mirror.strength>0;
 if(shiny) {
  const float share=mirror.strength/255.0f;
  const auto* picture=&impl_->textures[mirror.picture.value.slot].object->texture;
  uint16_t* kept=impl_->kept_depth.get();
  for(auto& reflection:instance.reflection) {
   reflection={picture,1.0f-mirror.strength,mirror.tint.r*share,mirror.tint.g*share,mirror.tint.b*share,kept};
   kept+=Impl::kept_depth_size;
  }
 }
 const pip3D::SurfaceReflection* reflection=instance.reflection;
 // A null colour array selects Pip3D's uncoloured face path, which is exactly an all-white colour stream.
 const uint8_t* corners=options.vertex_colors?impl_->meshes[instance.mesh.value.slot].object->corner_colors.get():nullptr;
 const auto* material=impl_->material(instance.texture,options);
 instance.for_each_instance([&](pip3D::MeshInstance& target) {
  target.setShadingOverride(shading);target.setDoubleSided(options.double_sided);
  target.setAffineTextureMapping(impl_->affine_mapping(options));
  target.setTextureOverride(material);
  target.setPixelArtSampling(options.filter==TextureFilter3D::PixelArt);
  target.setCornerColors(corners);
  target.setReflection(shiny?reflection++:nullptr);
 });
 return true;
}
bool Renderer3D::set_transform(Instance3D handle,const Transform3DValue& t,Error3D& error) {
 error=Error3D::None;if(!impl_->valid(handle.value,impl_->instances.get(),impl_->config.max_instances)) return fail(error,Error3D::InvalidHandle);
 auto& instance=*impl_->instances[handle.value.slot].object;
 if(instance.transform_set&&same(instance.transform,t)) return true;
 if(!bounded(t.position)||!bounded(t.scale)||t.scale.x<=0||t.scale.y<=0||t.scale.z<=0||!std::isfinite(t.rotation_x)||!std::isfinite(t.rotation_y)||!std::isfinite(t.rotation_z)||!std::isfinite(t.rotation_w)) return fail(error,Error3D::InvalidTransform);
 const float magnitude=std::max({std::fabs(t.rotation_x),std::fabs(t.rotation_y),std::fabs(t.rotation_z),std::fabs(t.rotation_w)});
 if(magnitude==0) return fail(error,Error3D::InvalidTransform);
 const float x=t.rotation_x/magnitude,y=t.rotation_y/magnitude,z=t.rotation_z/magnitude,w=t.rotation_w/magnitude;
 const float inv=1.0f/std::sqrt(x*x+y*y+z*z+w*w);
 instance.for_each_instance([&](pip3D::MeshInstance& target) { target.setTransform(vector(t.position),{x*inv,y*inv,z*inv,w*inv},vector(t.scale)); });
 instance.transform=t;instance.transform_set=true;instance.affine_set=false;instance.revision=impl_->next_revision();return true;
}
bool Renderer3D::set_affine_transform(Instance3D handle,const Affine3D& transform,Error3D& error) {
 error=Error3D::None;
 if(!impl_->valid(handle.value,impl_->instances.get(),impl_->config.max_instances)) return fail(error,Error3D::InvalidHandle);
 auto& instance=*impl_->instances[handle.value.slot].object;
 if(instance.affine_set&&instance.affine.m==transform.m) return true;
 for(float value:transform.m) if(!std::isfinite(value)||std::fabs(value)>1000000) return fail(error,Error3D::InvalidTransform);
 const auto& m=transform.m;
 const auto w=[&](unsigned index) { return double(m[index]); };
 const double determinant=w(0)*(w(5)*w(10)-w(6)*w(9))-w(1)*(w(4)*w(10)-w(6)*w(8))+w(2)*(w(4)*w(9)-w(5)*w(8));
 Affine3D inverse;
 if(determinant<=0||!affine3d_inverse(transform,inverse)) return fail(error,Error3D::InvalidTransform);
 pip3D::Matrix4x4 matrix;
 for(unsigned row=0;row<3;++row) for(unsigned column=0;column<4;++column) matrix.m[column*4+row]=m[row*4+column];
 matrix.m[3]=matrix.m[7]=matrix.m[11]=0;matrix.m[15]=1;
 instance.for_each_instance([&](pip3D::MeshInstance& target) { target.setWorldMatrix(matrix); });
 instance.affine=transform;instance.affine_set=true;instance.transform_set=false;instance.revision=impl_->next_revision();
 return true;
}
bool Renderer3D::set_cast_shadows(Instance3D handle,bool enabled,Error3D& error) {
 error=Error3D::None;
 if(!impl_->valid(handle.value,impl_->instances.get(),impl_->config.max_instances)) return fail(error,Error3D::InvalidHandle);
 impl_->instances[handle.value.slot].object->cast_shadows=enabled;
 return true;
}
bool Renderer3D::set_camera(const Camera3DValue& c,Error3D& error) {
 error=Error3D::None;
 if(impl_->camera_set&&same(impl_->camera,c)) return true;
 auto direction=vector(c.target)-vector(c.position);auto up=vector(c.up);
 const Vec3D cross{direction.y*up.z-direction.z*up.y,direction.z*up.x-direction.x*up.z,direction.x*up.y-direction.y*up.x};
 if(!bounded(c.position)||!bounded(c.target)||!bounded(c.up)||direction.lengthSquared()<1e-12f||up.lengthSquared()<1e-12f||vector(cross).lengthSquared()<1e-12f||!std::isfinite(c.fov_degrees)||c.fov_degrees<1||c.fov_degrees>179||!std::isfinite(c.near_plane)||c.near_plane<0.001f||!std::isfinite(c.far_plane)||c.far_plane<c.near_plane+0.1f||c.far_plane>1000000||!std::isfinite(c.aspect_ratio)||c.aspect_ratio<0||
    c.projection>Projection3D::Flat||(c.projection==Projection3D::Flat&&!(c.view_height>=.001f&&c.view_height<=1000000))) return fail(error,Error3D::InvalidCamera);
 if(c.aspect_ratio>0) {
  // Match Pip3D's projection arithmetic and reject degenerate side-plane
  // normalization before changing any camera/cache state, including tiny aspects.
  float half_sin,half_cos;
  pip3D::FastMath::fastSinCos(c.fov_degrees*pip3D::kDegToRad*0.5f,half_sin,half_cos);
  const float inverse_aspect=1.0f/c.aspect_ratio;
  const float horizontal_scale=(half_cos*(1.0f/half_sin))*inverse_aspect;
  if(!std::isfinite(inverse_aspect)||!(horizontal_scale>0)||!std::isfinite(horizontal_scale*horizontal_scale+1.0f)) return fail(error,Error3D::InvalidCamera);
 }
 const bool was_flat=impl_->flat();
 impl_->camera=c;impl_->camera_set=true;impl_->view_revision=impl_->next_revision();
 const auto* flat=impl_->flat();
 if(flat) impl_->flat_view=make_flat_view(c);
 if(was_flat!=bool(flat)) for(uint16_t i=0;i<impl_->config.max_instances;++i) if(auto* instance=impl_->instances[i].object.get())
  instance->for_each_instance([&](pip3D::MeshInstance& target) { target.setAffineTextureMapping(impl_->affine_mapping(instance->options)); });
 impl_->for_each_renderer([&](pip3D::Renderer& target) {
  auto& camera=target.getCamera();
  const float back=flat?flat->eye_distance:0;
  target.setFlatView(flat);
  camera.position=vector(c.position);auto looked_at=vector(c.target);
  if(flat) {
   const pip3D::Vector3 behind(flat->forward[0]*back,flat->forward[1]*back,flat->forward[2]*back);
   looked_at=camera.position;camera.position=camera.position-behind;
  }
  camera.setPerspective(c.fov_degrees,c.near_plane+back,c.far_plane+back);camera.lookAt(looked_at,vector(c.up));
  target.setProjectionAspectRatio(c.aspect_ratio);
 });
 return true;
}
bool Renderer3D::set_directional_light(Vec3D dir,Color3D tint,float intensity,Error3D& error) {
 error=Error3D::None;if(!bounded(dir)||vector(dir).lengthSquared()<1e-12f||!std::isfinite(intensity)||intensity<0||intensity>1000) return fail(error,Error3D::InvalidLight);
 if(impl_->directional_set&&same(impl_->directional,dir)&&same(impl_->directional_color,tint)&&impl_->directional_intensity==intensity) return true;
 impl_->for_each_renderer([&](pip3D::Renderer& target) { target.setMainDirectionalLight(vector(dir),color(tint),intensity);target.syncPointLightsForward(); });
 auto shadow_direction=vector(dir);shadow_direction.normalize();
 impl_->light_reaches_ground=shadow_direction.y<-0.000001f;
 if(impl_->light_reaches_ground) {
  impl_->shadow_light.slope_x=shadow_direction.x/shadow_direction.y;impl_->shadow_light.slope_z=shadow_direction.z/shadow_direction.y;
 }
 if(!impl_->directional_set||!same(impl_->directional,dir)) ++impl_->shadow_generation;
 impl_->directional=dir;impl_->directional_color=tint;impl_->directional_intensity=intensity;impl_->directional_set=true;
 impl_->view_revision=impl_->next_revision();return true;
}
bool Renderer3D::set_directional_shadows(const DirectionalShadow3DValue& value,Error3D& error) {
 error=Error3D::None;
 if(!std::isfinite(value.plane_y)||std::fabs(value.plane_y)>1000000||!std::isfinite(value.opacity)||value.opacity<0||value.opacity>1)
  return fail(error,Error3D::InvalidLight);
 const auto& previous=impl_->shadows;
 if(previous.enabled==value.enabled&&previous.plane_y==value.plane_y&&previous.opacity==value.opacity&&same(previous.color,value.color)) return true;
 if(previous.plane_y!=value.plane_y) ++impl_->shadow_generation;
 impl_->shadows=value;impl_->view_revision=impl_->next_revision();
 impl_->shadow_light.plane_y=value.plane_y;
 impl_->shadow_blend={color(value.color).rgb565,uint16_t(uint8_t(value.opacity*255.0f)>>2)};
 return true;
}
bool Renderer3D::set_round_shadows(const RoundShadow3DValue* shadows,size_t count,Error3D& error) {
 error=Error3D::None;
 if(count>impl_->config.max_round_shadows) return fail(error,Error3D::CapacityExceeded);
 if(count&&!shadows) return fail(error,Error3D::InvalidLight);
 for(size_t i=0;i<count;++i) {
  const auto& value=shadows[i];
  if(!bounded(value.position)||!bounded(value.normal)||vector(value.normal).lengthSquared()<1e-12f||
     !(value.radius>0&&value.radius<=1000000)||!(value.opacity>=0&&value.opacity<=1)) return fail(error,Error3D::InvalidLight);
 }
 for(size_t i=0;i<count;++i) {
  auto& target=impl_->round_shadows[i];
  if(target.revision&&same(target.value,shadows[i])) continue;
  target.value=shadows[i];target.revision=impl_->next_revision();
 }
 impl_->round_shadow_count=count;
 return true;
}
bool Renderer3D::set_point_light(uint8_t index,Vec3D pos,Color3D tint,float range,float intensity,Error3D& error) {
 error=Error3D::None;if(index>=4||!bounded(pos)||!std::isfinite(range)||range<=0||range>1000000||!std::isfinite(intensity)||intensity<0||intensity>1000) return fail(error,Error3D::InvalidLight);
 auto& previous=impl_->points[index];
 if(previous.set&&same(previous.position,pos)&&same(previous.color,tint)&&previous.range==range&&previous.intensity==intensity) return true;
 const bool had_active=previous.set&&previous.intensity>0;
 previous={pos,tint,range,intensity,true};
 if(!had_active&&intensity<=0) return true;
 impl_->view_revision=impl_->next_revision();
 impl_->for_each_renderer([&](pip3D::Renderer& target) {
  target.clearPointLights();
  for(const auto& slot:impl_->points)
   if(slot.set&&slot.intensity>0) target.addPointLight(vector(slot.position),color(slot.color),slot.range,slot.intensity);
  target.syncPointLightsForward();
 });
 return true;
}
bool Renderer3D::set_spot_light(uint8_t slot,const SpotLight3DValue& light,Error3D& error) {
 error=Error3D::None;
 if(slot>=max_spot_lights3d) return fail(error,Error3D::InvalidLight);
 auto& previous=impl_->spots.value[slot];
 if(same(previous,light)) return true;
 Vec3D direction=light.direction;
 if(!bounded(light.position)||!vec3d_normalize(direction)||!std::isfinite(light.range)||light.range<=0||light.range>1000000||
    !std::isfinite(light.intensity)||light.intensity<0||light.intensity>1000||!(light.angle>=min_spot_angle3d&&light.angle<=max_spot_angle3d)||
    !(light.softness>=0&&light.softness<=1)) return fail(error,Error3D::InvalidLight);
 const bool lit=light.intensity>0,was_lit=previous.intensity>0;
 if(!lit&&!was_lit) return true;
 previous=light;
 // Only the bands a light reaches change, so this is not a new view.
 impl_->spots.revision[slot]=impl_->spots.latest=impl_->next_revision();
 impl_->spots.active=uint8_t(impl_->spots.active+lit-was_lit);
 return true;
}
bool Renderer3D::set_ambient(float level,Error3D& error) {
 error=Error3D::None;
 if(!std::isfinite(level)||level<0||level>2) return fail(error,Error3D::InvalidLight);
 if(impl_->ambient==level) return true;
 impl_->for_each_renderer([&](pip3D::Renderer& target) { target.setAmbientScale(level); });
 impl_->ambient=level;impl_->view_revision=impl_->next_revision();return true;
}
bool Renderer3D::prepare_environment(Error3D& error) {
 error=Error3D::None;
 if(!impl_->atmosphere) impl_->atmosphere.reset(new(std::nothrow) Atmosphere);
 return impl_->atmosphere||fail(error,Error3D::OutOfMemory);
}
bool Renderer3D::set_environment(const Environment3DValue& value,Error3D& error) {
 error=Error3D::None;
 const bool on=used(value);
 if(!on&&!impl_->surrounded) return true;
 if(!valid(value)) return fail(error,Error3D::InvalidEnvironment);
 if(!impl_->atmosphere) return fail(error,Error3D::InvalidConfig);
 const TextureResource* picture=nullptr;
 if(value.sky.enabled&&value.sky.picture&&!(picture=impl_->sky_picture(value.sky.picture))) return fail(error,Error3D::InvalidHandle);
 const effects::NoiseTile* shape=nullptr;
 if(value.sky.enabled&&value.sky.cloud_shape&&!(shape=impl_->cloud_shape(value.sky.cloud_shape))) return fail(error,Error3D::InvalidHandle);
 if(on==impl_->surrounded&&same(impl_->atmosphere->value,value)) return true;
 if(picture) Impl::point_at(*picture,impl_->atmosphere->picture);
 else impl_->atmosphere->picture.pixels=nullptr;
 impl_->atmosphere->sky.cloud_shape=shape;
 impl_->atmosphere->value=value;impl_->surrounded=on;
 impl_->view_revision=impl_->next_revision();return true;
}
float Renderer3D::sun_visibility() const noexcept {
 // The bands belong to an older view until the next render.
 if(!impl_->surrounded||!impl_->atmosphere->value.sky.enabled||impl_->atmosphere->revision!=impl_->view_revision) return 0;
 unsigned points=0;
 for(const uint8_t band:impl_->atmosphere->sun_points) points+=band;
 return float(points)/float(effects::flare_points);
}
bool Renderer3D::destroy(Instance3D h,Error3D& error) {
 error=Error3D::None;if(!impl_->valid(h.value,impl_->instances.get(),impl_->config.max_instances)) return fail(error,Error3D::InvalidHandle);
 auto& s=impl_->instances[h.value.slot];--impl_->meshes[s.object->mesh.value.slot].references;
 if(s.object->texture) --impl_->textures[s.object->texture.value.slot].references;
 if(s.object->options.reflection.picture) --impl_->textures[s.object->options.reflection.picture.value.slot].references;
 retire(s);return true;
}
bool Renderer3D::destroy(Billboard3D h,Error3D& error) {
 error=Error3D::None;
 if(!impl_->valid(h.value,impl_->billboards.get(),impl_->config.max_billboards)) return fail(error,Error3D::InvalidHandle);
 auto& slot=impl_->billboards[h.value.slot];--impl_->textures[slot.object->texture.value.slot].references;
 retire(slot);return true;
}
bool Renderer3D::destroy(Mesh3D h,Error3D& error) {
 error=Error3D::None;if(!impl_->valid(h.value,impl_->meshes.get(),impl_->config.max_meshes)) return fail(error,Error3D::InvalidHandle);
 auto& s=impl_->meshes[h.value.slot];if(s.references) return fail(error,Error3D::ResourceInUse);impl_->resource_bytes-=s.bytes;retire(s);return true;
}
bool Renderer3D::destroy(Texture3D h,Error3D& error) {
 error=Error3D::None;if(!impl_->valid(h.value,impl_->textures.get(),impl_->config.max_textures)) return fail(error,Error3D::InvalidHandle);
 auto& s=impl_->textures[h.value.slot];if(s.references) return fail(error,Error3D::ResourceInUse);
 if(impl_->atmosphere&&same(impl_->atmosphere->value.sky.picture,h)) impl_->forget_sky_picture();
 if(impl_->atmosphere&&same(impl_->atmosphere->value.sky.cloud_shape,h)) impl_->forget_cloud_shape();
 impl_->resource_bytes-=s.bytes;retire(s);return true;
}
void Renderer3D::clear() noexcept {
 if(!impl_) return;
#if BLIT3D_RENDER_THREADS == 2
 impl_->worker.wait();
#endif
 if(impl_->instances) for(uint16_t i=0;i<impl_->config.max_instances;++i) if(impl_->instances[i].object) retire(impl_->instances[i]);
 if(impl_->billboards) for(uint16_t i=0;i<impl_->config.max_billboards;++i) if(impl_->billboards[i].object) retire(impl_->billboards[i]);
 if(impl_->meshes) for(uint16_t i=0;i<impl_->config.max_meshes;++i) if(impl_->meshes[i].object) retire(impl_->meshes[i]);
 if(impl_->textures) for(uint16_t i=0;i<impl_->config.max_textures;++i) if(impl_->textures[i].object) retire(impl_->textures[i]);
 if(impl_->atmosphere) {impl_->forget_sky_picture();impl_->forget_cloud_shape();}
 if(auto* particles=impl_->particles.get()) particles->list.particle_count=particles->list.image_count=particles->list.mesh_count=0;
 impl_->resource_bytes=0;
}
bool Renderer3D::render(blit::Surface& destination,Error3D& error) {
 return render_view(destination,nullptr,0,nullptr,0,true,error);
}
bool Renderer3D::render_instances(blit::Surface& destination,const Instance3D* instances,size_t count,Error3D& error) {
 return render_view(destination,instances,count,nullptr,0,false,error);
}
bool Renderer3D::render_scene(blit::Surface& destination,const Instance3D* instances,size_t count,
                              const Billboard3D* billboards,size_t billboard_count,Error3D& error) {
 return render_view(destination,instances,count,billboards,billboard_count,false,error);
}
bool Renderer3D::render_view(blit::Surface& destination,const Instance3D* instances,size_t size,
                             const Billboard3D* billboards,size_t billboard_size,bool all,Error3D& error) {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
 auto& profile=impl_->profile;
 Impl::Profile::Scope total_profile(profile.active,profile.total),validation_profile(profile.active,profile.validation);
#endif
 error=Error3D::None;
 if(!all) {
  if(size>impl_->config.max_instances||(!instances&&size)) return fail(error,Error3D::InvalidHandle);
  for(size_t i=0;i<size;++i)
   if(!impl_->valid(instances[i].value,impl_->instances.get(),impl_->config.max_instances)) return fail(error,Error3D::InvalidHandle);
  if(billboard_size>impl_->config.max_billboards||(!billboards&&billboard_size)) return fail(error,Error3D::InvalidHandle);
  for(size_t i=0;i<billboard_size;++i)
   if(!impl_->valid(billboards[i].value,impl_->billboards.get(),impl_->config.max_billboards)) return fail(error,Error3D::InvalidHandle);
 }
 if(!destination.data||destination.format!=blit::PixelFormat::RGB565||destination.pixel_stride!=2||destination.bounds.w!=render_width()||destination.bounds.h!=render_height()||destination.row_stride<size_t(render_width())*2||(reinterpret_cast<uintptr_t>(destination.data)&1)||(destination.row_stride&1)) return fail(error,Error3D::InvalidSurface);
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
 validation_profile.finish();
 Impl::Profile::Scope setup_profile(profile.active,profile.setup);
#endif
 pip3D::g_frameStamp=++impl_->frame_number;
 size_t count=0,caster_count=0;impl_->renderer.beginFrameBand(0);
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
 setup_profile.finish();
 Impl::Profile::Scope instances_profile(profile.active,profile.instance_cull_prepare);
#endif
 const auto& shadows=impl_->shadows;
 const auto* flat=impl_->flat();
 shadow_detail::FlatDepth flat_depth{};
 const shadow_detail::FlatDepth* shadow_depth=nullptr;
 Vec3D shadow_eye=impl_->camera.position;
 if(flat) {
  flat_depth={flat->depth.x,flat->depth.y,flat->depth.z,flat->depth.constant};shadow_depth=&flat_depth;
  shadow_eye={shadow_eye.x-flat->forward[0]*flat->eye_distance,shadow_eye.y-flat->forward[1]*flat->eye_distance,shadow_eye.z-flat->forward[2]*flat->eye_distance};
 }
 const bool casting=shadows.enabled&&shadows.opacity>0&&impl_->directional_intensity>0&&impl_->light_reaches_ground&&
  impl_->shadow_view.set(impl_->renderer.getViewProjMatrix().m,shadows.plane_y,render_width(),render_height(),
   impl_->camera.near_plane,float(pip3D::Z_DEPTH_MAX)*impl_->camera.near_plane,shadow_depth);
 if(impl_->surrounded) impl_->atmosphere->prepare(impl_->camera,flat,impl_->view_revision);
 const Fog3DValue* fog=impl_->surrounded&&impl_->atmosphere->value.fog.enabled?&impl_->atmosphere->value.fog:nullptr;
 bool foggy=fog&&impl_->atmosphere->water_count;
 size_t held_count=0;
 Impl::Rows held_rows,held_blended;
 const auto prepare_instance=[&](InstanceResource* resource) {
  auto* instance=&resource->instance;
  // Source culling cannot reject a caster whose ground projection is visible.
  if(casting&&resource->cast_shadows) {
   if(resource->shadow_pose_version!=instance->version()||resource->shadow_light_version!=impl_->shadow_generation) {
    const auto& mesh=*impl_->meshes[resource->mesh.value.slot].object;
    resource->shadow.project(mesh.shadow.surface(),instance->transform().m,mesh.getQScale(),impl_->shadow_light);
    resource->shadow_pose_version=instance->version();resource->shadow_light_version=impl_->shadow_generation;
   }
   if(resource->shadow.prepare(impl_->shadow_view)) impl_->casters[caster_count++]=resource;
  }
  if(impl_->renderer.buildPreparedBandCullList(&instance,1,impl_->bands.get()+count)) {
   // A flat view's bands count from its far eye.
   const float eye=impl_->bands[count].zEye-(flat?flat->eye_distance:0),radius=instance->radius();
   if(fog) {
    if(fog->skip_hidden&&eye-radius>=fog->end) return;
    foggy|=eye+radius>fog->start;
   }
   const float front=eye-radius;
   impl_->draw_order[count]={flat?(front>flat->near_plane?front:eye):std::max(front,0.0f),radius,uint16_t(count)};
   if(resource->options.held_in_front&&!flat) {
    auto& order=impl_->draw_order[count].near_z;
    order=-1/(1+order);++held_count;
    held_rows.add(impl_->bands[count].minY,impl_->bands[count].maxY+1);
   }
   impl_->visible[count]=resource;
#if BLIT3D_RENDER_THREADS == 2
   const auto& item=impl_->bands[count];
   impl_->worker_bands[count]={&resource->worker_instance,item.minY,item.maxY,item.zEye,item.radiusPixels};
#endif
   ++count;
  }
 };
 if(all) {
  for(uint16_t i=0;i<impl_->config.max_instances;++i)
   if(impl_->instances[i].object) prepare_instance(impl_->instances[i].object.get());
 } else {
  for(size_t i=0;i<size;++i) prepare_instance(impl_->instances[instances[i].value.slot].object.get());
 }
 // Nearest first, so later instances meet a filled depth buffer. Around the camera the smaller one goes first:
 // a sky or a whole room reaches the camera too, but most of it lies behind everything else.
 std::sort(impl_->draw_order.get(),impl_->draw_order.get()+count,[](const Impl::DrawOrder& a,const Impl::DrawOrder& b) {
  if(a.near_z!=b.near_z) return a.near_z<b.near_z;
  return a.radius!=b.radius?a.radius<b.radius:a.item<b.item;
 });
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
 instances_profile.finish();
 Impl::Profile::Scope billboards_profile(profile.active,profile.billboard_prepare);
#endif
 size_t round_count=0;
 for(size_t i=0;i<impl_->round_shadow_count;++i) {
  auto& shadow=impl_->round_shadows[i];
  if(shadow.value.opacity>0&&shadow.seen.set(impl_->renderer.getViewProjMatrix().m,shadow_eye,shadow.value,render_width(),render_height(),
     impl_->camera.near_plane,float(pip3D::Z_DEPTH_MAX)*impl_->camera.near_plane,shadow_depth)) impl_->visible_round_shadows[round_count++]=&shadow;
 }
 size_t billboard_count=0,alpha_count=0;
 const auto prepare_sprite=[&](BillboardResource* resource) {
  auto& prepared=impl_->prepared_billboards[billboard_count];
  if(!prepare_billboard(*resource,*impl_->textures[resource->texture.value.slot].object,impl_->camera,impl_->renderer,impl_->spots,flat,prepared)) return false;
  if(!prepared.count) return true;
  const bool alpha=resource->value.blend==BillboardBlend3D::Alpha;
  if(fog) {
   // What lies behind a see-through billboard is at least as foggy, so fading it is enough.
   if(alpha) prepared.opacity=uint8_t(prepared.opacity*(256-(flat?effects::fog_amount(impl_->atmosphere->fog,uint16_t(flat->stored(prepared.center_depth))):
    effects::fog_amount_at(impl_->atmosphere->fog,impl_->camera.near_plane,float(prepared.center_depth))))>>8);
   else for(unsigned i=0;i<prepared.count;++i) foggy|=prepared.vertices[i].w>double(fog->start);
   if(!prepared.opacity) return true;
  }
  ++billboard_count;
  if(prepared.held) (alpha?held_blended:held_rows).add(prepared);
  if(alpha) impl_->alpha_order[alpha_count++]=&prepared;
  return true;
 };
 if(all) {
  for(uint16_t i=0;i<impl_->config.max_billboards;++i)
   if(impl_->billboards[i].object&&!prepare_sprite(impl_->billboards[i].object.get())) return fail(error,Error3D::InvalidTransform);
 } else {
  for(size_t i=0;i<billboard_size;++i)
   if(!prepare_sprite(impl_->billboards[billboards[i].value.slot].object.get())) return fail(error,Error3D::InvalidTransform);
 }
 std::sort(impl_->alpha_order.get(),impl_->alpha_order.get()+alpha_count,[](const PreparedBillboard* a,const PreparedBillboard* b) {
  if(a->held!=b->held) return b->held;
  if(a->center_depth!=b->center_depth) return a->center_depth>b->center_depth;
  return a->resource->texture.value.slot<b->resource->texture.value.slot;
 });
 if(auto* particles=impl_->particles.get()) {
  const int scale=output_scale();
  particle_detail::FlatDepths flat_depths{};
  if(flat) {
   const double at_eye=flat->stored_beyond(double(0));
   flat_depths={float(at_eye),float(flat->stored_beyond(double(1))-at_eye)};
  }
  // set_camera() accepted this camera, so it can be used.
  particles->painter.prepare(particles->list,impl_->camera,
   {render_width(),render_height(),screen_width()/scale,screen_height()/scale},particle_detail::RedEnd::High,particles->room.pixels,
   fog?&impl_->atmosphere->fog:nullptr,flat?&flat_depths:nullptr);
  held_blended.add(particles->painter.held_top(),particles->painter.held_bottom());
 }
 size_t first_held_alpha=alpha_count;
 while(first_held_alpha&&impl_->alpha_order[first_held_alpha-1]->held) --first_held_alpha;
 impl_->frame={&destination,count,caster_count,billboard_count,alpha_count};
 impl_->frame.foggy=foggy;
 impl_->frame.round_count=round_count;
 impl_->frame.held_count=held_count;impl_->frame.first_held_alpha=first_held_alpha;
 impl_->frame.held=held_rows;impl_->frame.held_blended=held_blended;
 impl_->prepare_spot_lights();
 impl_->plan_bands();
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
 billboards_profile.finish();
 if(profile.active) {
  profile.visible_instances+=count;profile.shadow_casters+=caster_count;profile.visible_billboards+=billboard_count;
 }
#endif
#if BLIT3D_RENDER_THREADS == 2
 impl_->remaining_bands.reset(pip3D::SCREEN_BAND_COUNT);
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
 Impl::Profile::Scope submit_profile(profile.active,profile.worker_submit);
 if(profile.active) profile.submit_wall=submit_profile.begin.wall;
#endif
 impl_->worker.submit(&Impl::draw_worker,impl_.get());
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
 submit_profile.finish();
#endif
#endif
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
 Impl::Profile::Scope owner_profile(profile.active,profile.owner_lane);
 if(profile.active) profile.owner_placement.sample();
#endif
 bool rendered=impl_->draw_bands(impl_->renderer,impl_->bands.get(),0,impl_->shadow_mask);
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
 owner_profile.finish();
#endif
#if BLIT3D_RENDER_THREADS == 2
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
 Impl::Profile::Scope wait_profile(profile.active,profile.owner_wait);
#endif
 impl_->worker.wait();
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
 wait_profile.finish();
#endif
 rendered=rendered&&!impl_->worker_output_error;
#endif
 if(!rendered) {
  // Some bands never reached the surface, so nothing kept from this frame can be trusted.
  impl_->history_view=0;
  return fail(error,Error3D::InvalidSurface);
 }
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
 if(profile.active) ++profile.frames;
#endif
 return true;
}
bool Renderer3D::prepare_particles(const ParticleLimits3D& limits,Error3D& error) {
 error=Error3D::None;
 if(limits.particles>particle_detail::most_particles||limits.images>1024||limits.meshes>1024||limits.mesh_triangles>4096) return fail(error,Error3D::InvalidConfig);
 if(!impl_->particles) {
  impl_->particles.reset(new(std::nothrow) Impl::Particles);
  if(!impl_->particles) return fail(error,Error3D::OutOfMemory);
  impl_->particles->room.particles=0;
 }
 auto& particles=*impl_->particles;
 const auto grow=[](auto& values,auto& room,auto wanted,size_t used) {
  if(wanted<=room) return true;
  using Value=std::remove_reference_t<decltype(values[0])>;
  std::unique_ptr<Value[]> larger(new(std::nothrow) Value[wanted]);
  if(!larger) return false;
  if(used) std::copy_n(values.get(),used,larger.get());
  values=std::move(larger);room=wanted;return true;
 };
 auto& list=particles.list;auto& room=particles.room;
 if(!particles.painter.reserve(limits.particles,limits.images,limits.meshes,limits.mesh_triangles)||
    !grow(particles.values,room.particles,limits.particles,list.particle_count)||!grow(particles.images,room.images,limits.images,list.image_count)||
    !grow(particles.meshes,room.meshes,limits.meshes,list.mesh_count)) return fail(error,Error3D::OutOfMemory);
 room.mesh_triangles=std::max(room.mesh_triangles,limits.mesh_triangles);
 list.particles=particles.values.get();list.images=particles.images.get();list.meshes=particles.meshes.get();
 room.pixels=limits.pixels;
 return true;
}
bool Renderer3D::set_particles(const Particle3DValue* values,size_t count,Error3D& error) {
 ParticleList3D list;list.particles=values;list.particle_count=count;
 return set_particles(list,error);
}
bool Renderer3D::set_particles(const ParticleList3D& list,Error3D& error) {
 error=Error3D::None;
 if(list.empty()) {
  if(auto* particles=impl_->particles.get()) particles->list.particle_count=particles->list.image_count=particles->list.mesh_count=0;
  return true;
 }
 if((list.particle_count&&!list.particles)||(list.image_count&&!list.images)||(list.mesh_count&&!list.meshes)) return fail(error,Error3D::InvalidHandle);
 auto* particles=impl_->particles.get();
 if(!particles||list.particle_count>particles->room.particles||list.image_count>particles->room.images||list.mesh_count>particles->room.meshes)
  return fail(error,Error3D::CapacityExceeded);
 for(size_t i=0;i<list.particle_count;++i) {
  const auto& value=list.particles[i];
  if(!bounded(value.position)||!vec3d_finite(value.streak)||!(value.radius>=0&&value.radius<=1000000)||!(value.closer>=1&&value.closer<=1000)||value.shape>ParticleShape3D::Spark)
   return fail(error,Error3D::InvalidTransform);
 }
 const auto side=[](unsigned size) { return size&&size<=2048&&!(size&(size-1)); };
 const auto scrolls=[](float u,float v) { return std::fabs(u)<=1000000&&std::fabs(v)<=1000000; };
 for(size_t i=0;i<list.image_count;++i) {
  const auto& value=list.images[i];const auto& picture=value.picture;
  if(!bounded(value.position)||!bounded(value.axis)||!bounded(value.right)||!(value.half_width>=0&&value.half_width<=1000000)||
     !(value.half_height>=0&&value.half_height<=1000000)||!(value.closer>=1&&value.closer<=1000)||!std::isfinite(value.turn)||!scrolls(value.scroll_u,value.scroll_v)||
     value.facing>ParticleFacing3D::Stretch) return fail(error,Error3D::InvalidTransform);
  if(!picture.pixels||!side(picture.width)||!side(picture.height)||value.source_x+(value.source_width?value.source_width:picture.width)>picture.width||
     value.source_y+(value.source_height?value.source_height:picture.height)>picture.height||
     ((value.scroll_u!=0||value.scroll_v!=0)&&(value.source_width||value.source_height))) return fail(error,Error3D::InvalidTexture);
 }
 size_t triangles=0;
 for(size_t i=0;i<list.mesh_count;++i) {
  const auto& value=list.meshes[i];const auto& picture=value.picture;
  if(!affine3d_finite(value.pose)||!(value.closer>=1&&value.closer<=1000)||!scrolls(value.scroll_u,value.scroll_v)) return fail(error,Error3D::InvalidTransform);
  if(!value.vertices||!value.indices||!value.index_count||value.index_count%3) return fail(error,Error3D::InvalidMesh);
  if(picture.pixels&&(!side(picture.width)||!side(picture.height))) return fail(error,Error3D::InvalidTexture);
  triangles+=value.index_count/3;
 }
 if(triangles>particles->room.mesh_triangles) return fail(error,Error3D::CapacityExceeded);
 // Checked last: it reads every index.
 for(size_t i=0;i<list.mesh_count;++i) {
  const auto& value=list.meshes[i];
  for(size_t n=0;n<value.index_count;++n) if(value.indices[n]>=value.vertex_count) return fail(error,Error3D::InvalidMesh);
 }
 auto& kept=particles->list;
 kept.particle_count=list.particle_count;kept.image_count=list.image_count;kept.mesh_count=list.mesh_count;
 if(list.particle_count) std::copy_n(list.particles,list.particle_count,particles->values.get());
 if(list.image_count) std::copy_n(list.images,list.image_count,particles->images.get());
 if(list.mesh_count) std::copy_n(list.meshes,list.mesh_count,particles->meshes.get());
 return true;
}
int Renderer3D::lanes() noexcept { return BLIT3D_RENDER_THREADS; }
void Renderer3D::run_on_lanes(void (*task)(void* context,int lane),void* context) noexcept {
#if BLIT3D_RENDER_THREADS == 2
 struct Call {void (*task)(void*,int);void* context;} call{task,context};
 impl_->worker.submit([](void* data) {
  const auto& other=*static_cast<const Call*>(data);
  other.task(other.context,1);
 },&call);
 task(context,0);
 impl_->worker.wait();
#else
 task(context,0);
 task(context,1);
#endif
}
bool Renderer3D::set_depth_capture(bool enabled,Error3D& error) {
 error=Error3D::None;
 if(!enabled) {impl_->depth_capture.reset();return true;}
 if(impl_->depth_capture) return true;
 impl_->depth_capture.reset(new(std::nothrow) uint16_t[size_t(pip3D::SCREEN_WIDTH)*pip3D::SCREEN_HEIGHT]());
 // The new buffer has no depth for bands that were drawn before it existed.
 impl_->history_view=0;
 return impl_->depth_capture||fail(error,Error3D::OutOfMemory);
}
bool Renderer3D::set_band_reuse(bool enabled,Error3D& error) {
 error=Error3D::None;
 if(enabled==bool(impl_->band_pixels)) return true;
 impl_->history_view=0;
 if(!enabled) {impl_->band_pixels.reset();return true;}
 impl_->band_pixels.reset(new(std::nothrow) uint16_t[size_t(pip3D::SCREEN_WIDTH)*pip3D::SCREEN_HEIGHT]);
 return impl_->band_pixels||fail(error,Error3D::OutOfMemory);
}
const uint16_t* Renderer3D::depth_capture() const noexcept { return impl_->depth_capture.get(); }
void Renderer3D::held_rows(int& first,int& end) const noexcept {
 auto rows=impl_->frame.held;const auto& blended=impl_->frame.held_blended;
 rows.add(blended.first,blended.end);
 first=rows.first;end=rows.end;
}
Stats3D Renderer3D::stats() const noexcept {
 Stats3D result;result.resource_bytes=impl_->resource_bytes;result.reused_bands=impl_->last_reused_bands;
 if(impl_->particles) {
  const auto& drawn=impl_->particles->painter.summary();
  result.particles=drawn.drawn;result.shrunk_particles=drawn.shrunk;result.particle_pixels=drawn.pixels;result.particle_images=drawn.groups;result.particle_image_pixels=drawn.image_pixels;
 }
 for(uint16_t i=0;i<impl_->config.max_meshes;++i) if(impl_->meshes[i].object) ++result.meshes;
 for(uint16_t i=0;i<impl_->config.max_textures;++i) if(impl_->textures[i].object) ++result.textures;
 for(uint16_t i=0;i<impl_->config.max_instances;++i) if(impl_->instances[i].object) {++result.instances;result.submitted_triangles+=impl_->meshes[impl_->instances[i].object->mesh.value.slot].object->numFaces();}
 for(uint16_t i=0;i<impl_->config.max_billboards;++i) if(impl_->billboards[i].object) {++result.billboards;result.submitted_triangles+=2;}
 return result;
}
BLIT3D_VARIANT_END
}
