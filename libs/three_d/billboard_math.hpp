#pragma once
#include "affine_3d.hpp"

namespace sdk {
namespace billboard_detail {
inline bool finite(Vec3D v) noexcept { return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z); }
inline Vec3D sub(Vec3D a,Vec3D b) noexcept { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
inline Vec3D cross(Vec3D a,Vec3D b) noexcept { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
// Explicit widening throughout keeps 32blit's -Werror=double-promotion and
// -fsingle-precision-constant builds working; the literals below become floats there.
constexpr double min_length=1e-12, min_length_squared=1e-24, parallel_tolerance=1e-10;
inline double dot(Vec3D a,Vec3D b) noexcept { return double(a.x)*double(b.x)+double(a.y)*double(b.y)+double(a.z)*double(b.z); }
inline bool normalize(Vec3D& v) noexcept {
  const double length=std::sqrt(dot(v,v));
  if(!finite(v)||!std::isfinite(length)||length<=min_length) return false;
  v={float(double(v.x)/length),float(double(v.y)/length),float(double(v.z)/length)};return true;
}
inline bool camera_basis(const Camera3DValue& c,Vec3D& forward,Vec3D& right,Vec3D& up) noexcept {
  if(!finite(c.position)||!finite(c.target)||!finite(c.up)||!std::isfinite(c.fov_degrees)||c.fov_degrees<1||c.fov_degrees>179||
     !std::isfinite(c.near_plane)||c.near_plane<.001f||!std::isfinite(c.far_plane)||c.far_plane<c.near_plane+.1f||
     !std::isfinite(c.aspect_ratio)||c.aspect_ratio<0) return false;
  forward=sub(c.target,c.position);if(!normalize(forward)) return false;
  right=cross(forward,c.up);if(!normalize(right)) return false;
  up=cross(right,forward);return normalize(up);
}
inline bool valid_value(const Billboard3DValue& v) noexcept {
  return uint8_t(v.mode)<=uint8_t(BillboardMode3D::Camera)&&uint8_t(v.blend)<=uint8_t(BillboardBlend3D::Alpha)&&
    uint32_t(v.filter)<=uint32_t(TextureFilter3D::PixelArt)&&
    std::isfinite(v.width)&&v.width>0&&v.width<=1000000&&std::isfinite(v.height)&&v.height>0&&v.height<=1000000&&
    std::isfinite(v.pivot_x)&&v.pivot_x>=0&&v.pivot_x<=1&&std::isfinite(v.pivot_y)&&v.pivot_y>=0&&v.pivot_y<=1&&
    std::isfinite(v.clip_bottom)&&v.clip_bottom>=0&&v.clip_bottom<=1;
}
}

// Bottom-left, bottom-right, top-right, top-left. Fixed retains hierarchy shear;
// camera-facing modes retain the lengths of the affine's world X/Y columns.
// Full clipping succeeds with bottom corners coincident with the top edge;
// the resulting degenerate triangles cannot be hit by ray_triangle3d.
inline bool billboard_corners3d(const Affine3D& pose,const Billboard3DValue& value,
                               const Camera3DValue& camera,Vec3D* out4) noexcept {
  if(!out4||!billboard_detail::valid_value(value)||!affine3d_finite(pose)) return false;
  for(float v:pose.m) if(std::fabs(v)>1000000) return false;
  Affine3D inverse;if(!affine3d_inverse(pose,inverse)) return false;
  const auto& m=pose.m;
  const auto w=[&](unsigned index) { return double(m[index]); };
  const double determinant=w(0)*(w(5)*w(10)-w(6)*w(9))-w(1)*(w(4)*w(10)-w(6)*w(8))+w(2)*(w(4)*w(9)-w(5)*w(8));
  if(determinant<=0) return false;
  Vec3D right{m[0],m[4],m[8]},up{m[1],m[5],m[9]};
  if(value.mode!=BillboardMode3D::Fixed) {
    const float sx=float(std::sqrt(billboard_detail::dot(right,right)));
    const float sy=float(std::sqrt(billboard_detail::dot(up,up)));
    Vec3D forward;
    if(!billboard_detail::camera_basis(camera,forward,right,up)) return false;
    if(value.mode==BillboardMode3D::AxialY) {
      const Vec3D camera_right=right;
      right={-forward.z,0,forward.x};
      if(!billboard_detail::normalize(right)) {
        right={camera_right.x,0,camera_right.z};if(!billboard_detail::normalize(right)) right={1,0,0};
      }
      up={0,1,0};
    }
    right={right.x*sx,right.y*sx,right.z*sx};up={up.x*sy,up.y*sy,up.z*sy};
  }
  const float x[4]={-value.pivot_x*value.width,(1-value.pivot_x)*value.width,(1-value.pivot_x)*value.width,-value.pivot_x*value.width};
  const float y[4]={-value.pivot_y*value.height,-value.pivot_y*value.height,(1-value.pivot_y)*value.height,(1-value.pivot_y)*value.height};
  Vec3D corners[4];
  for(unsigned i=0;i<4;++i) {
    const double cx=x[i];
    const double cy=i<2&&value.clip_bottom>0
      ? (value.clip_bottom==1?double(y[3]):double(y[i])+(double(y[3])-double(y[i]))*double(value.clip_bottom))
      : double(y[i]);
    corners[i]={float(w(3)+double(right.x)*cx+double(up.x)*cy),
                float(w(7)+double(right.y)*cx+double(up.y)*cy),
                float(w(11)+double(right.z)*cx+double(up.z)*cy)};
    if(!billboard_detail::finite(corners[i])) return false;
  }
  std::copy_n(corners,4,out4);return true;
}

// Coordinates are framebuffer pixel centers (caller may pass fractional pixels).
inline bool camera_ray3d(const Camera3DValue& camera,float x,float y,int width,int height,
                         Vec3D& origin,Vec3D& direction) noexcept {
  if(width<=0||height<=0||!std::isfinite(x)||!std::isfinite(y)) return false;
  Vec3D forward,right,up;if(!billboard_detail::camera_basis(camera,forward,right,up)) return false;
  const double aspect=camera.aspect_ratio>0?double(camera.aspect_ratio):double(width)/height;
  const double pi=std::acos(double(-1));
  const double tangent=std::tan(double(camera.fov_degrees)*pi/360);
  const double dx=(2*double(x)/width-1)*aspect*tangent,dy=(1-2*double(y)/height)*tangent;
  const auto axis=[&](float f,float r,float u) { return float(double(f)+double(r)*dx+double(u)*dy); };
  Vec3D ray{axis(forward.x,right.x,up.x),axis(forward.y,right.y,up.y),axis(forward.z,right.z,up.z)};
  if(!billboard_detail::normalize(ray)) return false;
  origin=camera.position;direction=ray;return true;
}

// Double-sided Moller-Trumbore; distance follows the supplied direction's units.
inline bool ray_triangle3d(Vec3D origin,Vec3D direction,Vec3D a,Vec3D b,Vec3D c,
                          float& distance,float& u,float& v) noexcept {
  using namespace billboard_detail;
  if(!finite(origin)||!finite(direction)||!finite(a)||!finite(b)||!finite(c)||dot(direction,direction)<=min_length_squared) return false;
  const Vec3D e1=sub(b,a),e2=sub(c,a),p=cross(direction,e2),t=sub(origin,a);
  const double det=dot(e1,p),scale=std::sqrt(dot(e1,e1)*dot(e2,e2)*dot(direction,direction));
  if(!std::isfinite(det)||!std::isfinite(scale)||scale==0||std::fabs(det)<=scale*parallel_tolerance) return false;
  const double bu=dot(t,p)/det;if(bu<0||bu>1) return false;
  const Vec3D q=cross(t,e1);const double bv=dot(direction,q)/det;
  if(bv<0||bu+bv>1) return false;
  const double d=dot(e2,q)/det;
  if(d<0||!std::isfinite(d)||d>double(std::numeric_limits<float>::max())) return false;
  distance=float(d);u=float(bu);v=float(bv);return true;
}
}
