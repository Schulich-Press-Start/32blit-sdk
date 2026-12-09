#include "three_d_grid.hpp"

#ifndef __EMSCRIPTEN__
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace editor {
  namespace {
    using view3d::Vec;
    struct Point { double x, y, z; };
    struct Projection {
      Vec position, right, up, forward;
      ImVec2 top, size;
      double near_plane, far_plane, half_x, half_y, focal;
    };
    struct Layout {
      Projection projection;
      double spacing, index_x, index_z;
      unsigned half_lines;
    };

    bool finite(Vec v) {
      return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);
    }
    Point add(Point a, Point b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
    Point mul(Point a, double s) { return {a.x*s,a.y*s,a.z*s}; }
    Point direction(const Projection &p, double x, double y, double z) {
      return {x*p.right.x+y*p.right.y+z*p.right.z,
              x*p.up.x+y*p.up.y+z*p.up.z,
              x*p.forward.x+y*p.forward.y+z*p.forward.z};
    }
    Point camera_point(const Projection &p, double x, double y, double z) {
      return direction(p,x-p.position.x,y-p.position.y,z-p.position.z);
    }

    bool layout(const view3d::Frame &frame, const Grid3D &grid, Layout &out) {
      const auto &camera=frame.camera;
      if(!finite(camera.position)||!finite(camera.target)||!finite(camera.up)||
         !std::isfinite(grid.spacing)||grid.spacing<=0||!std::isfinite(grid.plane_y)||
         !std::isfinite(camera.near_plane)||!std::isfinite(camera.far_plane)||
         camera.near_plane<=0||camera.far_plane<=camera.near_plane||
         !std::isfinite(camera.fov_degrees)||camera.fov_degrees<=0||camera.fov_degrees>=180||
         !std::isfinite(frame.top.x)||!std::isfinite(frame.top.y)||
         !std::isfinite(frame.size.x)||!std::isfinite(frame.size.y)||
         frame.size.x<=0||frame.size.y<=0) return false;
      // Screen-space floats cease to resolve pixels beyond this range. Reject an
      // unusable canvas rather than passing enormous coordinates to ImGui.
      constexpr double pixel_limit=16777216;
      if(std::abs(double(frame.top.x))>pixel_limit||std::abs(double(frame.top.y))>pixel_limit||
         std::abs(double(frame.top.x)+frame.size.x)>pixel_limit||
         std::abs(double(frame.top.y)+frame.size.y)>pixel_limit) return false;
      Projection &p=out.projection;
      p.position=camera.position;
      p.forward=view3d::unit(view3d::sub(camera.target,camera.position));
      p.right=view3d::unit(view3d::cross(p.forward,camera.up));
      p.up=view3d::cross(p.right,p.forward);
      if(view3d::dot(p.forward,p.forward)<.5f||view3d::dot(p.right,p.right)<.5f) return false;
      p.top=frame.top;p.size=frame.size;
      p.near_plane=camera.near_plane;p.far_plane=camera.far_plane;
      p.half_y=std::tan(double(camera.fov_degrees)*0.00872664626);
      p.half_x=p.half_y*double(frame.size.x)/frame.size.y;
      p.focal=double(frame.size.y)/(2*p.half_y);

      // Follow the visible ground, snapped to the world lattice, rather than
      // leaving a small origin-only patch behind when the editor camera pans.
      double focus_x=camera.target.x,focus_z=camera.target.z;
      if(std::abs(p.forward.y)>1e-6) {
        const double hit=(double(grid.plane_y)-p.position.y)/p.forward.y;
        if(hit>=p.near_plane&&hit<=p.far_plane) {
          focus_x=p.position.x+hit*p.forward.x;
          focus_z=p.position.z+hit*p.forward.z;
        }
      }
      const Point focus=camera_point(p,focus_x,grid.plane_y,focus_z);
      const double depth=std::clamp(focus.z,p.near_plane,p.far_plane);
      const double requested=std::max(double(grid.spacing),depth*16/p.focal);
      const double ratio=requested/grid.spacing;
      const double decade=std::pow(10.0,std::floor(std::log10(ratio)));
      const double fraction=ratio/decade;
      const double multiple=fraction<=1?1:fraction<=2?2:fraction<=5?5:10;
      const double spacing=double(grid.spacing)*decade*multiple;
      if(!std::isfinite(spacing)||spacing>std::numeric_limits<float>::max()) return false;
      out.spacing=static_cast<float>(spacing);
      if(out.spacing<=0) return false;
      out.index_x=std::floor(focus_x/out.spacing+.5);
      out.index_z=std::floor(focus_z/out.spacing+.5);
      out.half_lines=std::clamp(grid.half_lines,1u,128u);
      return std::isfinite(out.index_x)&&std::isfinite(out.index_z);
    }

    bool clip_plane(double a, double b, double &first, double &last) {
      if(a<0&&b<0) return false;
      if(a<0) first=std::max(first,a/(a-b));
      else if(b<0) last=std::min(last,a/(a-b));
      return first<=last;
    }
    bool clip_segment(const Projection &p, Point &a, Point &b) {
      double first=0,last=1;
      // Clip the camera-space segment before perspective division. Side planes
      // are the image bounds, so even a near-plane crossing cannot emit a huge
      // projected endpoint. Double intermediates avoid overflow/cancellation.
      if(!clip_plane(a.z-p.near_plane,b.z-p.near_plane,first,last)||
         !clip_plane(p.far_plane-a.z,p.far_plane-b.z,first,last)||
         !clip_plane(a.z*p.half_x+a.x,b.z*p.half_x+b.x,first,last)||
         !clip_plane(a.z*p.half_x-a.x,b.z*p.half_x-b.x,first,last)||
         !clip_plane(a.z*p.half_y+a.y,b.z*p.half_y+b.y,first,last)||
         !clip_plane(a.z*p.half_y-a.y,b.z*p.half_y-b.y,first,last)) return false;
      const Point start=a,delta{b.x-a.x,b.y-a.y,b.z-a.z};
      a=add(start,mul(delta,first));b=add(start,mul(delta,last));
      a.z=std::clamp(a.z,p.near_plane,p.far_plane);
      b.z=std::clamp(b.z,p.near_plane,p.far_plane);
      return true;
    }
    bool pixel(const Projection &p, Point point, ImVec2 &out) {
      // Same basis/FOV and pixel convention as view3d::project, using already
      // clipped camera-space coordinates to avoid repeating its basis work.
      const double x=p.top.x+double(p.size.x)*.5+point.x*p.focal/point.z;
      const double y=p.top.y+double(p.size.y)*.5-point.y*p.focal/point.z;
      if(!std::isfinite(x)||!std::isfinite(y)) return false;
      out={static_cast<float>(std::clamp(x,double(p.top.x),double(p.top.x)+p.size.x)),
           static_cast<float>(std::clamp(y,double(p.top.y),double(p.top.y)+p.size.y))};
      return true;
    }

    float density(const Projection &p, Point midpoint, Point along, Point across, double spacing) {
      // Perpendicular separation, not just segment length: foreshortened far
      // ground must fade instead of producing a dense horizon stripe.
      const double scale=p.focal/midpoint.z;
      const double ax=(along.x-midpoint.x/midpoint.z*along.z)*scale;
      const double ay=(along.y-midpoint.y/midpoint.z*along.z)*scale;
      const double bx=(across.x-midpoint.x/midpoint.z*across.z)*scale;
      const double by=(across.y-midpoint.y/midpoint.z*across.z)*scale;
      const double length=std::hypot(ax,ay);
      if(length<=1e-12) return 0;
      const double separation=std::abs(ax*by-ay*bx)/length*spacing;
      return static_cast<float>(std::clamp((separation-3)/9,0.0,1.0));
    }
    void line(ImDrawList *draw, const Layout &grid, Point a, Point b,
              Point along, Point across, double index, bool x_axis) {
      const Projection &p=grid.projection;
      if(!clip_segment(p,a,b)) return;
      ImVec2 start,end;
      if(!pixel(p,a,start)||!pixel(p,b,end)) return;
      const bool principal=index==0;
      const bool major=std::fmod(index,5.0)==0;
      const float fade=principal?1.f:density(p,mul(add(a,b),.5),along,across,grid.spacing);
      if(fade<=0) return;
      ImVec4 color=ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
      if(principal) {
        const ImVec4 text=ImGui::GetStyleColorVec4(ImGuiCol_Text);
        const ImVec4 tint=x_axis?ImVec4(.95f,.30f,.30f,1):ImVec4(.30f,.55f,1.f,1);
        color={text.x*.25f+tint.x*.75f,text.y*.25f+tint.y*.75f,
               text.z*.25f+tint.z*.75f,text.w*.65f};
      } else color.w*=fade*(major?.48f:.28f);
      draw->AddLine(start,end,ImGui::GetColorU32(color),principal?1.7f:1.f);
    }
  }

  float grid3d_spacing(const view3d::Frame &frame, const Grid3D &grid) noexcept {
    Layout value;
    return layout(frame,grid,value)?static_cast<float>(value.spacing):0;
  }

  void draw_grid3d(ImDrawList *draw, const view3d::Frame &frame, const Grid3D &grid) {
    if(!draw||!grid.enabled) return;
    Layout value;
    if(!layout(frame,grid,value)) return;
    const Projection &p=value.projection;
    const double span=2*value.half_lines*value.spacing;
    const double low_x=(value.index_x-value.half_lines)*value.spacing;
    const double low_z=(value.index_z-value.half_lines)*value.spacing;
    const Point corner=camera_point(p,low_x,grid.plane_y,low_z);
    const Point x=direction(p,1,0,0),z=direction(p,0,0,1);
    const Point x_span=mul(x,span),z_span=mul(z,span);
    const Point x_step=mul(x,value.spacing),z_step=mul(z,value.spacing);
    draw->PushClipRect(frame.top,{frame.top.x+frame.size.x,frame.top.y+frame.size.y},true);
    for(unsigned i=0;i<=2*value.half_lines;++i) {
      const Point x_start=add(corner,mul(z_step,i));
      const Point z_start=add(corner,mul(x_step,i));
      line(draw,value,x_start,add(x_start,x_span),x,z,value.index_z-value.half_lines+i,true);
      line(draw,value,z_start,add(z_start,z_span),z,x,value.index_x-value.half_lines+i,false);
    }
    char legend[144];
    std::snprintf(legend,sizeof(legend),"Grid %.6g m | XZ y=%.6g m | overlay (no depth)",
                  value.spacing,double(grid.plane_y));
    const ImVec2 text_pos{frame.top.x+8,frame.top.y+frame.size.y-ImGui::GetFontSize()-8};
    const ImVec2 text_size=ImGui::CalcTextSize(legend);
    ImVec4 bg=ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);bg.w=.80f;
    draw->AddRectFilled({text_pos.x-4.f,text_pos.y-2.f},{text_pos.x+text_size.x+4.f,text_pos.y+text_size.y+2.f},ImGui::GetColorU32(bg),3.f);
    draw->AddText(text_pos,ImGui::GetColorU32(ImGuiCol_TextDisabled),legend);
    draw->PopClipRect();
  }
}
#endif
