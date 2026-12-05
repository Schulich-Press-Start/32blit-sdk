#include "three_d.hpp"
#include "affine_3d.hpp"
#include "billboard_math.hpp"
#include <graphics/surface.hpp>
#include <engine/engine.hpp>
#include "Rendering/Renderer.hpp"
#include "Geometry/Mesh.hpp"
#include "Math/Quant.hpp"
#include <Platform.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>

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
uint64_t next_owner=1; // Accessed only while session_active holds exclusive creation rights.
size_t aligned_live=0;
blit::Surface* output=nullptr;
bool output_error=false, display_configured=false;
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
  auto* header=reinterpret_cast<AlignmentHeader*>(address)-1;*header={raw,bytes};aligned_live+=bytes;
  return reinterpret_cast<void*>(address);
 }
 void freeAligned(void* pointer) noexcept override {
  if(!pointer) return;
  auto header=*(reinterpret_cast<AlignmentHeader*>(pointer)-1);aligned_live-=header.bytes;std::free(header.raw);
 }
 bool configDisplay(const pipcore::DisplayConfig& cfg) noexcept override {
  display_configured=cfg.width==pip3D::SCREEN_HEIGHT && cfg.height==pip3D::SCREEN_WIDTH && !cfg.swap;return display_configured;
 }
 bool beginDisplay(uint8_t rotation) noexcept override { return surface_display.begin(rotation); }
 pipcore::Display* display() noexcept override { return &surface_display; }
};
SurfacePlatform platform;
bool finite(sdk::Vec3D v) { return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z); }
bool bounded(sdk::Vec3D v) { return finite(v)&&std::fabs(v.x)<=1000000&&std::fabs(v.y)<=1000000&&std::fabs(v.z)<=1000000; }
pip3D::Vector3 vector(sdk::Vec3D v) { return {v.x,v.y,v.z}; }
pip3D::Color color(sdk::Color3D c) { return pip3D::Color::rgb(c.r,c.g,c.b); }
bool fail(sdk::Error3D& error,sdk::Error3D code) { error=code;return false; }
bool same(sdk::Vec3D a,sdk::Vec3D b) { return a.x==b.x&&a.y==b.y&&a.z==b.z; }
bool same(sdk::Color3D a,sdk::Color3D b) { return a.r==b.r&&a.g==b.g&&a.b==b.b; }
bool same(const sdk::Transform3DValue& a,const sdk::Transform3DValue& b) {
 return same(a.position,b.position)&&same(a.scale,b.scale)&&a.rotation_x==b.rotation_x&&a.rotation_y==b.rotation_y&&a.rotation_z==b.rotation_z&&a.rotation_w==b.rotation_w;
}
bool same(const sdk::Camera3DValue& a,const sdk::Camera3DValue& b) {
 return same(a.position,b.position)&&same(a.target,b.target)&&same(a.up,b.up)&&a.fov_degrees==b.fov_degrees&&a.near_plane==b.near_plane&&a.far_plane==b.far_plane&&a.aspect_ratio==b.aspect_ratio;
}
class OwnedMesh final : public pip3D::Mesh {
public:
 OwnedMesh(const pip3D::Vertex* v,uint32_t vc,const pip3D::Face16* f,uint32_t fc,float extent)
  :Mesh(FromInterleavedTag{},v,vc,f,fc,false,true,true) { autoScale(extent*2);ensureBounds();setCastShadows(false); }
 ~OwnedMesh()=default;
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
 pip3D::Texture texture;
 uint16_t width=0,height=0;
};
struct BillboardResource {
 sdk::Texture3D texture;
 sdk::Affine3D affine{};
 sdk::Billboard3DValue value{};
};
struct BillboardVertex { double x=0,y=0,w=0,u=0,v=0; };
struct PreparedBillboard {
 BillboardVertex vertices[10];
 BillboardResource* resource=nullptr;
 TextureResource* texture=nullptr;
 float light_r=1,light_g=1,light_b=1;
 double center_depth=0;
 uint8_t count=0;
};
bool valid_rect(const sdk::Billboard3DValue& v,const TextureResource& t) {
 const unsigned w=v.source_width?v.source_width:t.width,h=v.source_height?v.source_height:t.height;
 return v.source_x<t.width&&v.source_y<t.height&&unsigned(v.source_x)+w<=t.width&&unsigned(v.source_y)+h<=t.height;
}
// Convex homogeneous clipping: a quad clipped by six planes has at most ten
// vertices. Preparation and alpha ordering reuse session-owned bounded storage.
bool prepare_billboard(BillboardResource& resource,TextureResource& texture,
                       const sdk::Camera3DValue& camera,pip3D::Renderer& renderer,PreparedBillboard& result) {
 result.count=0;result.resource=&resource;result.texture=&texture;
 const auto& value=resource.value;
 if(!value.visible||!value.opacity) return true;
 sdk::Vec3D corners[4];if(!sdk::billboard_corners3d(resource.affine,value,camera,corners)) return false;
 const float* m=renderer.getViewProjMatrix().m;
 const double tw=texture.width,th=texture.height;
 const double left=value.source_x/tw,right=(value.source_x+(value.source_width?value.source_width:texture.width))/tw;
 const double top=value.source_y/th,bottom=(value.source_y+(value.source_height?value.source_height:texture.height))/th;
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
  if(!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.w)) return false;
  result.center_depth+=v.w/4;
 }
 for(unsigned plane=0;plane<6&&count;++plane) {
  const auto distance=[&](const BillboardVertex& v) {
   switch(plane) {
    case 0:return v.w-double(camera.near_plane);case 1:return double(camera.far_plane)-v.w;
    case 2:return v.x+v.w;case 3:return v.w-v.x;case 4:return v.y+v.w;default:return v.w-v.y;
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
  v.x=std::clamp((v.x/v.w+1)*pip3D::SCREEN_WIDTH/2,double(0),double(pip3D::SCREEN_WIDTH));
  v.y=std::clamp((1-v.y/v.w)*pip3D::SCREEN_HEIGHT/2,double(0),double(pip3D::SCREEN_HEIGHT));
  result.vertices[i]=v;
 }
 result.count=uint8_t(count);
 result.light_r=value.color.r/255.0f;result.light_g=value.color.g/255.0f;result.light_b=value.color.b/255.0f;
 if(value.lit) {
  auto normal=sdk::billboard_detail::cross(sdk::billboard_detail::sub(corners[1],corners[0]),sdk::billboard_detail::sub(corners[3],corners[0]));
  if(!sdk::billboard_detail::normalize(normal)) return false;
  const auto mid=[](float a,float b) { return float((double(a)+double(b))/2); };
  const sdk::Vec3D center{mid(corners[0].x,corners[2].x),mid(corners[0].y,corners[2].y),mid(corners[0].z,corners[2].z)};
  auto view=sdk::billboard_detail::sub(camera.position,center);
  if(!sdk::billboard_detail::normalize(view)) {
   view=sdk::billboard_detail::sub(camera.position,camera.target);
   if(!sdk::billboard_detail::normalize(view)) return false;
  }
  if(sdk::billboard_detail::dot(normal,view)<0) normal={-normal.x,-normal.y,-normal.z};
  pip3D::Shading::calculateLighting(vector(center),vector(normal),vector(view),renderer.getLights(),renderer.getActiveLightCount(),
    result.light_r,result.light_g,result.light_b,result.light_r,result.light_g,result.light_b);
 }
 return true;
}
void draw_billboard(const PreparedBillboard& prepared,pip3D::Renderer& renderer,int band,float near_plane) {
 const auto& value=prepared.resource->value;const auto& texture=*prepared.texture;
 const pip3D::DisplayConfig config(pip3D::SCREEN_WIDTH,pip3D::SCREEN_BAND_HEIGHT);
 const float band_top=float(band*pip3D::SCREEN_BAND_HEIGHT),depth_scale=float(pip3D::Z_DEPTH_MAX)*near_plane;
 const auto mode=value.blend==sdk::BillboardBlend3D::Alpha?pip3D::BB_BLEND_ALPHA:pip3D::BB_BLEND_CUTOUT;
 for(unsigned i=1;i+1<prepared.count;++i) {
  const auto& a=prepared.vertices[0];const auto& b=prepared.vertices[i];const auto& c=prepared.vertices[i+1];
  if(std::max({a.y,b.y,c.y})<double(band_top)||std::min({a.y,b.y,c.y})>=double(band_top)+pip3D::SCREEN_BAND_HEIGHT) continue;
  pip3D::Rasterizer::fillTriangleBillboard(
   float(a.x),float(a.y)-band_top,depth_scale/float(a.w),float(b.x),float(b.y)-band_top,depth_scale/float(b.w),
   float(c.x),float(c.y)-band_top,depth_scale/float(c.w),float(a.u),float(a.v),float(b.u),float(b.v),float(c.u),float(c.v),
   float(a.w),float(b.w),float(c.w),prepared.light_r,prepared.light_g,prepared.light_b,
   prepared.light_r,prepared.light_g,prepared.light_b,prepared.light_r,prepared.light_g,prepared.light_b,
   texture.texture,mode,0,value.opacity,false,renderer.getFrameBuffer(),&renderer.getZBuffer(),config,
   texture.alpha.get(),value.alpha_cutoff,value.source_x,value.source_y,
   value.source_width?value.source_width:texture.width,value.source_height?value.source_height:texture.height,
   value.filter==sdk::BillboardFilter3D::PixelArt);
 }
}
struct InstanceResource {
 pip3D::MeshInstance instance;sdk::Mesh3D mesh;sdk::Texture3D texture;
 sdk::Transform3DValue transform{};bool transform_set=false;
 sdk::Affine3D affine{};bool affine_set=false;
 bool cast_shadows=false;
 std::unique_ptr<pip3D::Vector3[]> shadow_world,shadow_projected;
 uint32_t shadow_world_version=0;
 uint64_t shadow_projection_version=0;
};
template<class T> void retire(Slot<T>& slot) {
 slot.object.reset();slot.references=0;slot.bytes=0;
 if(slot.generation!=std::numeric_limits<uint32_t>::max()) ++slot.generation;
 else slot.generation=0;
}
}
namespace pipcore { Platform* GetPlatform() noexcept { return &platform; } }
namespace sdk {
const char* error_text(Error3D e) noexcept {
 switch(e) {
  case Error3D::None:return "ok";case Error3D::SessionActive:return "a 3D session is already active";
  case Error3D::InvalidConfig:return "invalid 3D capacity/configuration";case Error3D::InvalidMesh:return "invalid triangle mesh";
  case Error3D::InvalidTexture:return "invalid RGB565 texture";case Error3D::InvalidHandle:return "stale or foreign 3D handle";
  case Error3D::ResourceInUse:return "resource is referenced by an instance or billboard";case Error3D::CapacityExceeded:return "3D resource capacity exhausted";
  case Error3D::ResourceBudgetExceeded:return "geometry/texture resource budget exceeded";case Error3D::InvalidTransform:return "invalid 3D transform";
  case Error3D::InvalidCamera:return "invalid perspective camera";case Error3D::InvalidLight:return "invalid light";
  case Error3D::InvalidSurface:return "destination must be an aligned SDK RGB565 Surface matching the compiled profile";
  case Error3D::OutOfMemory:return "3D allocation failed";
 }
 return "unknown 3D error";
}
struct Renderer3D::Impl {
 pip3D::Renderer renderer;
 Config3D config;
 uint64_t owner;
 std::unique_ptr<Slot<OwnedMesh>[]> meshes;
 std::unique_ptr<Slot<TextureResource>[]> textures;
 std::unique_ptr<Slot<InstanceResource>[]> instances;
 std::unique_ptr<InstanceResource*[]> visible;
 std::unique_ptr<InstanceResource*[]> casters;
 std::unique_ptr<Slot<BillboardResource>[]> billboards;
 std::unique_ptr<PreparedBillboard[]> prepared_billboards;
 std::unique_ptr<PreparedBillboard*[]> alpha_order;
 std::unique_ptr<pip3D::BandCullItem[]> bands;
 size_t resource_bytes=0;
 Camera3DValue camera{};bool camera_set=false;
 Vec3D directional{};Color3D directional_color{};float directional_intensity=0;bool directional_set=false;
 DirectionalShadow3DValue shadows{};
 uint64_t shadow_generation=1;
 pip3D::Light shadow_light{};
 pip3D::ShadowSettings shadow_settings{};
 struct PointCache { Vec3D position{};Color3D color{};float range=0,intensity=0;bool set=false; } points[4];
 Impl(const Config3D& c,uint64_t id):config(c),owner(id) {}
 template<class T> bool valid(const Handle3D& h,const Slot<T>* slots,uint16_t count) const {
  return h.owner==owner && h.generation && h.slot<count && slots[h.slot].object && slots[h.slot].generation==h.generation;
 }
 template<class T> int empty(const Slot<T>* slots,uint16_t count) const {
  for(uint16_t i=0;i<count;++i) if(!slots[i].object && slots[i].generation) return i;
  return -1;
 }
 Handle3D handle(uint16_t slot,uint32_t generation) const { return {owner,generation,slot}; }
 bool initialize() {
  meshes.reset(new(std::nothrow) Slot<OwnedMesh>[config.max_meshes]);textures.reset(new(std::nothrow) Slot<TextureResource>[config.max_textures]);
  instances.reset(new(std::nothrow) Slot<InstanceResource>[config.max_instances]);
  visible.reset(new(std::nothrow) InstanceResource*[config.max_instances]);bands.reset(new(std::nothrow) pip3D::BandCullItem[config.max_instances]);
  billboards.reset(new(std::nothrow) Slot<BillboardResource>[config.max_billboards]);
  prepared_billboards.reset(new(std::nothrow) PreparedBillboard[config.max_billboards]);
  alpha_order.reset(new(std::nothrow) PreparedBillboard*[config.max_billboards]);
  casters.reset(new(std::nothrow) InstanceResource*[config.max_instances]);
  if(!meshes||!textures||!instances||!visible||!bands||!billboards||!prepared_billboards||!alpha_order||!casters) return false;
  if(!renderer.init(pip3D::DisplayConfig(pip3D::SCREEN_WIDTH,pip3D::SCREEN_HEIGHT))) return false;
  renderer.setClearColor(color(config.clear_color));renderer.setShadowsEnabled(false);renderer.setCloudsEnabled(false);
  renderer.setSkyboxEnabled(false);renderer.setSunEnabled(false);renderer.setShadingMode(pip3D::SHADING_GOURAUD);
  renderer.setDeferredLightingEnabled(false);renderer.setBackfaceCullingEnabled(false);renderer.setAmbientScale(0.65f);
  renderer.clearPointLights();for(int i=0;i<4;++i) renderer.addPointLight({0,0,0},pip3D::Color::WHITE,1,0);
  renderer.syncPointLightsForward();return true;
 }
};
Renderer3D::Renderer3D()=default;
uint16_t Renderer3D::render_width() noexcept { return pip3D::SCREEN_WIDTH; }
uint16_t Renderer3D::render_height() noexcept { return pip3D::SCREEN_HEIGHT; }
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
  if(!result->impl_||!result->impl_->initialize()) {error=Error3D::OutOfMemory;return nullptr;}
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
  if(!bounded(v.position)||!finite(v.normal)||!std::isfinite(ns)||ns<1e-12f||!std::isfinite(v.u)||!std::isfinite(v.v)||std::fabs(v.u)>1000000||std::fabs(v.v)>1000000) {error=Error3D::InvalidMesh;return {};}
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
  const auto before=aligned_live;
  std::unique_ptr<OwnedMesh> mesh(new(std::nothrow) OwnedMesh(vertices.get(),uint32_t(view.vertex_count),faces.get(),uint32_t(view.index_count/3),extent));
  if(!mesh||!mesh->numChunks()||!mesh->numVertices()) {error=Error3D::OutOfMemory;return {};}
  const auto bytes=aligned_live-before;
  if(bytes>impl_->config.resource_budget_bytes-impl_->resource_bytes) {error=Error3D::ResourceBudgetExceeded;return {};}
  auto& slot=impl_->meshes[index];slot.bytes=bytes;slot.object=std::move(mesh);impl_->resource_bytes+=bytes;
  return {impl_->handle(uint16_t(index),slot.generation)};
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
 } catch(const std::bad_alloc&) {error=Error3D::OutOfMemory;return {};}
#endif
}
Texture3D Renderer3D::create_texture(const Texture3DView& view,Error3D& error) {
 error=Error3D::None;
 if(!view.pixels||!view.width||!view.height||view.width>2048||view.height>2048||(view.width&(view.width-1))||(view.height&(view.height-1))) {error=Error3D::InvalidTexture;return {};}
 const auto pixels=size_t(view.width)*view.height;
 const auto bytes=pixels*(view.alpha?3:2);
 if(bytes>impl_->config.resource_budget_bytes-impl_->resource_bytes) {error=Error3D::ResourceBudgetExceeded;return {};}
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
 texture->texture.data=texture->pixels.get();
 while((1u<<texture->texture.shiftU)<view.width) ++texture->texture.shiftU;
 while((1u<<texture->texture.shiftV)<view.height) ++texture->texture.shiftV;
 auto& slot=impl_->textures[index];slot.bytes=bytes;slot.object=std::move(texture);impl_->resource_bytes+=bytes;
 return {impl_->handle(uint16_t(index),slot.generation)};
}
bool Renderer3D::update_texture(Texture3D handle,const Texture3DView& view,Error3D& error) {
 error=Error3D::None;
 if(!impl_->valid(handle.value,impl_->textures.get(),impl_->config.max_textures)) return fail(error,Error3D::InvalidHandle);
 auto& texture=*impl_->textures[handle.value.slot].object;
 if(!view.pixels||view.width!=texture.width||view.height!=texture.height||bool(view.alpha)!=bool(texture.alpha)) return fail(error,Error3D::InvalidTexture);
 const size_t count=size_t(view.width)*view.height;
 for(size_t i=0;i<count;++i) texture.pixels[i]=swap_channels(view.pixels[i]);
 if(view.alpha) std::copy_n(view.alpha,count,texture.alpha.get());
 return true;
}
Billboard3D Renderer3D::create_billboard(Texture3D texture,Error3D& error) {
 error=Error3D::None;
 if(!impl_->valid(texture.value,impl_->textures.get(),impl_->config.max_textures)) {error=Error3D::InvalidHandle;return {};}
 const int index=impl_->empty(impl_->billboards.get(),impl_->config.max_billboards);
 if(index<0) {error=Error3D::CapacityExceeded;return {};}
 std::unique_ptr<BillboardResource> resource(new(std::nothrow) BillboardResource);
 if(!resource) {error=Error3D::OutOfMemory;return {};}
 resource->texture=texture;++impl_->textures[texture.value.slot].references;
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
 instance->mesh=mesh;instance->texture=texture;auto* geometry=impl_->meshes[mesh.value.slot].object.get();instance->instance.setMesh(geometry);
 const bool merged=geometry->numVertices()<=256 && geometry->numAttrs()<=256;
 if(!instance->instance.drawCache().ensureCapacity(uint16_t(merged?geometry->numVertices():geometry->maxChunkPosCount()),uint16_t(merged?geometry->numAttrs():geometry->maxChunkAttrCount()),true)||!instance->instance.chunkBandCache().ensure(uint16_t(geometry->numChunks()))) {error=Error3D::OutOfMemory;return {};}
 // Reserve full native chunk-position sums, not the 16-bit source vertex count.
 // These buffers remain staged while casting/settings are toggled at runtime.
 instance->shadow_world.reset(new(std::nothrow) pip3D::Vector3[geometry->numVertices()]);
 instance->shadow_projected.reset(new(std::nothrow) pip3D::Vector3[geometry->numVertices()]);
 if(!instance->shadow_world||!instance->shadow_projected) {error=Error3D::OutOfMemory;return {};}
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
 instance.texture=texture;instance.instance.setColor(color(tint));return true;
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
 instance.instance.setTransform(vector(t.position),{x*inv,y*inv,z*inv,w*inv},vector(t.scale));
 instance.transform=t;instance.transform_set=true;instance.affine_set=false;return true;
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
 instance.instance.setWorldMatrix(matrix);
 instance.affine=transform;instance.affine_set=true;instance.transform_set=false;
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
 if(!bounded(c.position)||!bounded(c.target)||!bounded(c.up)||direction.lengthSquared()<1e-12f||up.lengthSquared()<1e-12f||vector(cross).lengthSquared()<1e-12f||!std::isfinite(c.fov_degrees)||c.fov_degrees<1||c.fov_degrees>179||!std::isfinite(c.near_plane)||c.near_plane<0.001f||!std::isfinite(c.far_plane)||c.far_plane<c.near_plane+0.1f||c.far_plane>1000000||!std::isfinite(c.aspect_ratio)||c.aspect_ratio<0) return fail(error,Error3D::InvalidCamera);
 if(c.aspect_ratio>0) {
  // Match Pip3D's projection arithmetic and reject degenerate side-plane
  // normalization before changing any camera/cache state, including tiny aspects.
  float half_sin,half_cos;
  pip3D::FastMath::fastSinCos(c.fov_degrees*pip3D::kDegToRad*0.5f,half_sin,half_cos);
  const float inverse_aspect=1.0f/c.aspect_ratio;
  const float horizontal_scale=(half_cos*(1.0f/half_sin))*inverse_aspect;
  if(!std::isfinite(inverse_aspect)||!(horizontal_scale>0)||!std::isfinite(horizontal_scale*horizontal_scale+1.0f)) return fail(error,Error3D::InvalidCamera);
 }
 auto& camera=impl_->renderer.getCamera();camera.position=vector(c.position);camera.setPerspective(c.fov_degrees,c.near_plane,c.far_plane);camera.lookAt(vector(c.target),vector(c.up));
 impl_->renderer.setProjectionAspectRatio(c.aspect_ratio);
 impl_->camera=c;impl_->camera_set=true;return true;
}
bool Renderer3D::set_directional_light(Vec3D dir,Color3D tint,float intensity,Error3D& error) {
 error=Error3D::None;if(!bounded(dir)||vector(dir).lengthSquared()<1e-12f||!std::isfinite(intensity)||intensity<0||intensity>1000) return fail(error,Error3D::InvalidLight);
 if(impl_->directional_set&&same(impl_->directional,dir)&&same(impl_->directional_color,tint)&&impl_->directional_intensity==intensity) return true;
 impl_->renderer.setMainDirectionalLight(vector(dir),color(tint),intensity);impl_->renderer.syncPointLightsForward();
 impl_->shadow_light.direction=vector(dir);impl_->shadow_light.direction.normalize();
 impl_->shadow_light.type=pip3D::LIGHT_DIRECTIONAL;impl_->shadow_light.intensity=intensity;
 if(!impl_->directional_set||!same(impl_->directional,dir)) ++impl_->shadow_generation;
 impl_->directional=dir;impl_->directional_color=tint;impl_->directional_intensity=intensity;impl_->directional_set=true;return true;
}
bool Renderer3D::set_directional_shadows(const DirectionalShadow3DValue& value,Error3D& error) {
 error=Error3D::None;
 if(!std::isfinite(value.plane_y)||std::fabs(value.plane_y)>1000000||!std::isfinite(value.opacity)||value.opacity<0||value.opacity>1)
  return fail(error,Error3D::InvalidLight);
 const auto& previous=impl_->shadows;
 if(previous.enabled==value.enabled&&previous.plane_y==value.plane_y&&previous.opacity==value.opacity&&same(previous.color,value.color)) return true;
 if(previous.plane_y!=value.plane_y) ++impl_->shadow_generation;
 impl_->shadows=value;
 impl_->shadow_settings.enabled=value.enabled;impl_->shadow_settings.plane.normal={0,1,0};impl_->shadow_settings.plane.d=-value.plane_y;
 impl_->shadow_settings.shadowOpacity=value.opacity;impl_->shadow_settings.shadowColor=color(value.color);
 return true;
}
bool Renderer3D::set_point_light(uint8_t index,Vec3D pos,Color3D tint,float range,float intensity,Error3D& error) {
 error=Error3D::None;if(index>=4||!bounded(pos)||!std::isfinite(range)||range<=0||range>1000000||!std::isfinite(intensity)||intensity<0||intensity>1000) return fail(error,Error3D::InvalidLight);
 auto& previous=impl_->points[index];
 if(previous.set&&same(previous.position,pos)&&same(previous.color,tint)&&previous.range==range&&previous.intensity==intensity) return true;
 impl_->renderer.setPointLight(index,vector(pos),color(tint),range,intensity);impl_->renderer.syncPointLightsForward();
 previous={pos,tint,range,intensity,true};return true;
}
bool Renderer3D::destroy(Instance3D h,Error3D& error) {
 error=Error3D::None;if(!impl_->valid(h.value,impl_->instances.get(),impl_->config.max_instances)) return fail(error,Error3D::InvalidHandle);
 auto& s=impl_->instances[h.value.slot];--impl_->meshes[s.object->mesh.value.slot].references;
 if(s.object->texture) --impl_->textures[s.object->texture.value.slot].references;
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
 auto& s=impl_->textures[h.value.slot];if(s.references) return fail(error,Error3D::ResourceInUse);impl_->resource_bytes-=s.bytes;retire(s);return true;
}
void Renderer3D::clear() noexcept {
 if(!impl_) return;
 if(impl_->instances) for(uint16_t i=0;i<impl_->config.max_instances;++i) if(impl_->instances[i].object) retire(impl_->instances[i]);
 if(impl_->billboards) for(uint16_t i=0;i<impl_->config.max_billboards;++i) if(impl_->billboards[i].object) retire(impl_->billboards[i]);
 if(impl_->meshes) for(uint16_t i=0;i<impl_->config.max_meshes;++i) if(impl_->meshes[i].object) retire(impl_->meshes[i]);
 if(impl_->textures) for(uint16_t i=0;i<impl_->config.max_textures;++i) if(impl_->textures[i].object) retire(impl_->textures[i]);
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
 size_t count=0,caster_count=0;impl_->renderer.beginFrameBand(0);
 const auto prepare_instance=[&](InstanceResource* resource) {
  auto* instance=&resource->instance;
  // Source culling cannot reject a caster whose ground projection is visible.
  if(resource->cast_shadows&&impl_->shadows.enabled) impl_->casters[caster_count++]=resource;
  if(impl_->renderer.buildPreparedBandCullList(&instance,1,impl_->bands.get()+count)) impl_->visible[count++]=resource;
 };
 if(all) {
  for(uint16_t i=0;i<impl_->config.max_instances;++i)
   if(impl_->instances[i].object) prepare_instance(impl_->instances[i].object.get());
 } else {
  for(size_t i=0;i<size;++i) prepare_instance(impl_->instances[instances[i].value.slot].object.get());
 }
 const auto visible_count=count;
 size_t billboard_count=0,alpha_count=0;
 const auto prepare_sprite=[&](BillboardResource* resource) {
  auto& prepared=impl_->prepared_billboards[billboard_count];
  if(!prepare_billboard(*resource,*impl_->textures[resource->texture.value.slot].object,impl_->camera,impl_->renderer,prepared)) return false;
  if(prepared.count) {
   ++billboard_count;
   if(resource->value.blend==BillboardBlend3D::Alpha) impl_->alpha_order[alpha_count++]=&prepared;
  }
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
  if(a->center_depth!=b->center_depth) return a->center_depth>b->center_depth;
  return a->resource->texture.value.slot<b->resource->texture.value.slot;
 });
 const pip3D::DisplayConfig shadow_config(pip3D::SCREEN_WIDTH,pip3D::SCREEN_BAND_HEIGHT);
 output=&destination;output_error=false;
 for(int band=0;band<pip3D::SCREEN_BAND_COUNT;++band) {
  if(band) impl_->renderer.beginFrameBand(band);
  impl_->renderer.fillSkyGradient();
  for(size_t i=0;i<visible_count;++i) {
   auto* resource=impl_->visible[i];
   auto* mesh=impl_->meshes[resource->mesh.value.slot].object.get();mesh->setTexture(resource->texture?&impl_->textures[resource->texture.value.slot].object->texture:nullptr);
   impl_->renderer.drawBandInstances(band,impl_->bands.get()+i,1);
  }
  for(size_t i=0;i<caster_count;++i) {
   auto* resource=impl_->casters[i];
   pip3D::ShadowRenderer::drawGroundMeshShadow(resource->instance,impl_->shadow_light,impl_->shadow_settings,
     impl_->renderer.getCamera(),impl_->renderer.getViewProjMatrix(),impl_->renderer.getViewport(),
     impl_->renderer.getFrameBuffer(),impl_->renderer.getZBuffer(),shadow_config,
     resource->shadow_world.get(),resource->shadow_projected.get(),resource->shadow_world_version,
     resource->shadow_projection_version,impl_->shadow_generation);
  }
  for(size_t i=0;i<billboard_count;++i)
   if(impl_->prepared_billboards[i].resource->value.blend==BillboardBlend3D::Cutout)
    draw_billboard(impl_->prepared_billboards[i],impl_->renderer,band,impl_->camera.near_plane);
  for(size_t i=0;i<alpha_count;++i) draw_billboard(*impl_->alpha_order[i],impl_->renderer,band,impl_->camera.near_plane);
  impl_->renderer.endFrameBand(band);
 }
 output=nullptr;if(output_error) return fail(error,Error3D::InvalidSurface);return true;
}
Stats3D Renderer3D::stats() const noexcept {
 Stats3D result;result.resource_bytes=impl_->resource_bytes;
 for(uint16_t i=0;i<impl_->config.max_meshes;++i) if(impl_->meshes[i].object) ++result.meshes;
 for(uint16_t i=0;i<impl_->config.max_textures;++i) if(impl_->textures[i].object) ++result.textures;
 for(uint16_t i=0;i<impl_->config.max_instances;++i) if(impl_->instances[i].object) {++result.instances;result.submitted_triangles+=impl_->meshes[impl_->instances[i].object->mesh.value.slot].object->numFaces();}
 for(uint16_t i=0;i<impl_->config.max_billboards;++i) if(impl_->billboards[i].object) {++result.billboards;result.submitted_triangles+=2;}
 return result;
}
}
