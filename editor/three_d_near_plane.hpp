#pragma once
#include "three_d_view_math.hpp"

namespace editor::view3d {
/// @brief Finds how close the near plane of a view may lie before it cuts into a surface the view shows.
///
/// A step of the depth buffer grows with the square of the distance and shrinks as the near plane moves away, so the
/// editor moves it as far out as the picture allows.
class NearestSurface {
public:
    /// @param camera Perspective camera of the view.
    /// @param aspect Width of the picture divided by its height.
    /// @param limit Surfaces at this depth or further do not matter, in metres.
    NearestSurface(const sdk::Camera3DValue &camera,float aspect,float limit) noexcept
        : position(camera.position),basis(camera_basis(camera)),half_y(std::tan(camera.fov_degrees*.008726646259971648f)),
          half_x(half_y*aspect),corner(std::sqrt(1+half_x*half_x+half_y*half_y)),nearest(limit) {}

    /// @brief Depth of the nearest surface so far.
    /// @return Metres along the view; 0 when a surface passes through the camera.
    float depth() const noexcept { return nearest; }

    /// @brief Whether a surface inside a box could be nearer than depth().
    /// @param lo Smallest corner, in world space.
    /// @param hi Largest corner.
    /// @return False when the box can be skipped.
    bool could_hide(Vec lo,Vec hi) const noexcept { return box_distance(lo,hi)<nearest*corner; }

    /// @brief Keeps the near plane in front of a whole box, for something that moves inside it.
    /// @param lo Smallest corner, in world space.
    /// @param hi Largest corner.
    void include_box(Vec lo,Vec hi) noexcept { nearest=std::min(nearest,box_distance(lo,hi)/corner); }

    /// @brief Adds the part of a flat surface that the view shows.
    /// @param points Corners of a convex polygon in order, in world space.
    template<size_t N> void include(const Vec (&points)[N]) noexcept {
        // Each side of the picture adds one corner at most.
        Vec now[N+4],next[N+4];
        size_t count=N;
        bool closer=false;
        for(size_t i=0;i<N;++i) {
            const Vec relative=sub(points[i],position);
            now[i]={dot(relative,basis.right),dot(relative,basis.up),dot(relative,basis.forward)};
            closer|=now[i].z<nearest;
        }
        if(!closer) return;
        for(int side=0;side<4 && count;++side) {
            const auto inside=[&](Vec p) {
                const float across=side<2?p.x:p.y,edge=p.z*(side<2?half_x:half_y);
                return side&1?edge+across:edge-across;
            };
            size_t kept=0;
            for(size_t i=0;i<count;++i) {
                const Vec a=now[i],b=now[(i+1)%count];
                const float from=inside(a),to=inside(b);
                if(from>=0) next[kept++]=a;
                if((from>=0)!=(to>=0)) next[kept++]=add(a,mul(sub(b,a),from/(from-to)));
            }
            count=kept;
            std::copy(next,next+count,now);
        }
        for(size_t i=0;i<count;++i) nearest=std::min(nearest,std::max(now[i].z,0.f));
    }

private:
    float box_distance(Vec lo,Vec hi) const noexcept {
        const Vec out{std::max({lo.x-position.x,position.x-hi.x,0.f}),std::max({lo.y-position.y,position.y-hi.y,0.f}),
                      std::max({lo.z-position.z,position.z-hi.z,0.f})};
        return std::sqrt(dot(out,out));
    }
    Vec position;
    Basis basis;
    float half_y,half_x,corner,nearest;
};
}
