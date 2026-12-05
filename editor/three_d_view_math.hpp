#pragma once
#include "../libs/three_d/three_d.hpp"
#include <imgui.h>
#include <cmath>

namespace editor::view3d {
using Vec = sdk::Vec3D;
struct Frame { sdk::Camera3DValue camera; ImVec2 top, size; };
inline Vec add(Vec a,Vec b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
inline Vec sub(Vec a,Vec b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
inline Vec mul(Vec a,float b) { return {a.x*b,a.y*b,a.z*b}; }
inline float dot(Vec a,Vec b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
inline Vec cross(Vec a,Vec b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
inline Vec unit(Vec v) {
    const float squared=dot(v,v);
    return squared>0&&std::isfinite(squared)?mul(v,1.f/std::sqrt(squared)):Vec{};
}
inline Vec rotate(float x,float y,float z,float w,Vec v) {
    const Vec q{x,y,z};
    const Vec twice=mul(cross(q,v),2);
    return add(v,add(mul(twice,w),cross(q,twice)));
}
inline bool project(const Frame &frame,Vec point,ImVec2 &out) {
    if(frame.size.x<=0||frame.size.y<=0) return false;
    const Vec forward=unit(sub(frame.camera.target,frame.camera.position));
    const Vec right=unit(cross(forward,frame.camera.up)),up=cross(right,forward);
    const Vec relative=sub(point,frame.camera.position);
    const float depth=dot(relative,forward);
    if(depth<frame.camera.near_plane||depth>frame.camera.far_plane) return false;
    const float half=std::tan(frame.camera.fov_degrees*0.00872664626f);
    const float aspect=frame.size.x/frame.size.y;
    const ImVec2 pixel{frame.top.x+frame.size.x*(.5f+dot(relative,right)/(2*depth*half*aspect)),
                       frame.top.y+frame.size.y*(.5f-dot(relative,up)/(2*depth*half))};
    if(!std::isfinite(pixel.x)||!std::isfinite(pixel.y)) return false;
    out=pixel;return true;
}
inline Vec ray(const Frame &frame,ImVec2 pixel) {
    const Vec forward=unit(sub(frame.camera.target,frame.camera.position));
    const Vec right=unit(cross(forward,frame.camera.up)),up=cross(right,forward);
    const float half=std::tan(frame.camera.fov_degrees*0.00872664626f);
    const float x=((pixel.x-frame.top.x)/frame.size.x*2-1)*(frame.size.x/frame.size.y)*half;
    const float y=(1-(pixel.y-frame.top.y)/frame.size.y*2)*half;
    return unit(add(forward,add(mul(right,x),mul(up,y))));
}
}
