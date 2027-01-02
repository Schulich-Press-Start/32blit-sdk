#pragma once
#include "affine_3d.hpp"
#include "vec3d_math.hpp"

namespace sdk {
namespace billboard_detail {
constexpr double min_length_squared=1e-24, parallel_tolerance=1e-10;
inline bool valid_value(const Billboard3DValue& v) noexcept {
  return uint8_t(v.mode)<=uint8_t(BillboardMode3D::Camera)&&uint8_t(v.blend)<=uint8_t(BillboardBlend3D::Alpha)&&
    uint32_t(v.filter)<=uint32_t(TextureFilter3D::PixelArt)&&
    std::isfinite(v.width)&&v.width>0&&v.width<=1000000&&std::isfinite(v.height)&&v.height>0&&v.height<=1000000&&
    std::isfinite(v.pivot_x)&&v.pivot_x>=0&&v.pivot_x<=1&&std::isfinite(v.pivot_y)&&v.pivot_y>=0&&v.pivot_y<=1&&
    std::isfinite(v.clip_bottom)&&v.clip_bottom>=0&&v.clip_bottom<=1;
}
}

/// @brief World corners of a billboard quad: bottom-left, bottom-right, top-right, top-left. Fixed retains hierarchy shear;
/// camera-facing modes retain the lengths of the affine's world X/Y columns.
/// Full clipping succeeds with bottom corners coincident with the top edge;
/// the resulting degenerate triangles cannot be hit by ray_triangle3d.
/// @return false for an invalid value or pose; out4 (four entries) is then unchanged.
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
    const float sx=float(std::sqrt(vec3d_dot(right,right)));
    const float sy=float(std::sqrt(vec3d_dot(up,up)));
    Vec3D forward;
    if(!camera_basis3d(camera,forward,right,up)) return false;
    if(value.mode==BillboardMode3D::AxialY) {
      const Vec3D camera_right=right;
      right={-forward.z,0,forward.x};
      if(!vec3d_normalize(right)) {
        right={camera_right.x,0,camera_right.z};if(!vec3d_normalize(right)) right={1,0,0};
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
    if(!vec3d_finite(corners[i])) return false;
  }
  std::copy_n(corners,4,out4);return true;
}

/// @brief World-space ray through a framebuffer pixel, for picking. Coordinates are framebuffer pixel centers
/// (caller may pass fractional pixels); width and height are the framebuffer size.
/// @return false for an invalid camera or size.
inline bool camera_ray3d(const Camera3DValue& camera,float x,float y,int width,int height,
                         Vec3D& origin,Vec3D& direction) noexcept {
  if(width<=0||height<=0||!std::isfinite(x)||!std::isfinite(y)) return false;
  Vec3D forward,right,up;if(!camera_basis3d(camera,forward,right,up)) return false;
  const double aspect=camera.aspect_ratio>0?double(camera.aspect_ratio):double(width)/height;
  const double pi=std::acos(double(-1));
  const bool flat=camera.projection==Projection3D::Flat;
  const double tangent=flat?double(camera.view_height)/2:std::tan(double(camera.fov_degrees)*pi/360);
  const double dx=(2*double(x)/width-1)*aspect*tangent,dy=(1-2*double(y)/height)*tangent;
  const auto axis=[&](float f,float r,float u) { return float(double(f)+double(r)*dx+double(u)*dy); };
  if(flat) {
    // Every ray runs along the view and starts beside the camera.
    const auto start=[&](float p,float r,float u) { return float(double(p)+double(r)*dx+double(u)*dy); };
    origin={start(camera.position.x,right.x,up.x),start(camera.position.y,right.y,up.y),start(camera.position.z,right.z,up.z)};
    direction=forward;return true;
  }
  Vec3D ray{axis(forward.x,right.x,up.x),axis(forward.y,right.y,up.y),axis(forward.z,right.z,up.z)};
  if(!vec3d_normalize(ray)) return false;
  origin=camera.position;direction=ray;return true;
}

/// @brief Double-sided Moller-Trumbore ray and triangle test; distance follows the supplied direction's units.
/// @return true on a hit, with the distance and barycentric u, v.
inline bool ray_triangle3d(Vec3D origin,Vec3D direction,Vec3D a,Vec3D b,Vec3D c,
                          float& distance,float& u,float& v) noexcept {
  using billboard_detail::min_length_squared;using billboard_detail::parallel_tolerance;
  if(!vec3d_finite(origin)||!vec3d_finite(direction)||!vec3d_finite(a)||!vec3d_finite(b)||!vec3d_finite(c)||vec3d_dot(direction,direction)<=min_length_squared) return false;
  const Vec3D e1=vec3d_subtract(b,a),e2=vec3d_subtract(c,a),p=vec3d_cross(direction,e2),t=vec3d_subtract(origin,a);
  const double det=vec3d_dot(e1,p),scale=std::sqrt(vec3d_dot(e1,e1)*vec3d_dot(e2,e2)*vec3d_dot(direction,direction));
  if(!std::isfinite(det)||!std::isfinite(scale)||scale==0||std::fabs(det)<=scale*parallel_tolerance) return false;
  const double bu=vec3d_dot(t,p)/det;if(bu<0||bu>1) return false;
  const Vec3D q=vec3d_cross(t,e1);const double bv=vec3d_dot(direction,q)/det;
  if(bv<0||bu+bv>1) return false;
  const double d=vec3d_dot(e2,q)/det;
  if(d<0||!std::isfinite(d)||d>double(std::numeric_limits<float>::max())) return false;
  distance=float(d);u=float(bu);v=float(bv);return true;
}
}
