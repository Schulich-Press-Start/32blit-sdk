#pragma once

// Spatial queries over 3D colliders: header-only, no renderer, no allocation.
// This is the 3D counterpart of collision_query.hpp. The scene owns world poses and entity
// bookkeeping; this header owns the shape maths, so the maths can be checked against
// hand-computed numbers without a display, a renderer session or a scene file.
// A query takes a radius, so one entry point answers a ray (radius 0) and a swept sphere: a
// swept sphere is a ray against the collider grown by that radius, which is exact for a sphere
// and a capsule.
#include <cmath>
#include <cstdint>
#include <limits>

#include "../three_d/affine_3d.hpp"
#include "physics_3d_components.hpp"

namespace sdk {
  /// @brief One collider's geometry placed in the world, ready to query.
  ///
  /// The scene builds one per collider when a pose changes rather than per query, which is what
  /// makes a hitscan across a level a handful of arithmetic per collider: the shape is already
  /// expressed as world axes and extents, so a query needs no matrix inverse.
  struct ColliderVolume3D {
    /// @brief The shape kind this volume holds.
    PhysicsShape3D shape=PhysicsShape3D::Box;
    /// @brief Collider centre in world units (body origin plus the scaled local offset).
    Vec3D centre{};
    /// @brief World unit vector of the collider's local x axis, from the body's rotation.
    Vec3D axis_x{1,0,0};
    /// @brief World unit vector of the collider's local y axis.
    Vec3D axis_y{0,1,0};
    /// @brief World unit vector of the collider's local z axis. The three are orthonormal, which is
    /// what lets a point be moved between frames by a dot product instead of an inverse matrix.
    Vec3D axis_z{0,0,1};
    /// @brief Half sizes along those axes, already scaled by the body's world scale.
    Vec3D half{.5f,.5f,.5f};
    /// @brief Sphere, capsule and cylinder radius in world units.
    float radius=0;
    /// @brief Half the straight length along the collider's local y, for a capsule.
    float half_height=0;
    /// @brief Collider3D::category, carried so a hit can report what kind of thing it struck.
    uint32_t category=0;
    /// @brief World-aligned lower corner of the volume, used to reject a query before shape maths.
    Vec3D bounds_low{};
    /// @brief World-aligned upper corner of the volume.
    Vec3D bounds_high{};
    /// @brief false when the pose could not place the collider; such a volume matches no query.
    bool valid=false;
  };

  /// @brief Where a query touched a collider.
  struct ShapeContact3D {
    /// @brief Contact point on the collider's real surface, in world units.
    Vec3D point{};
    /// @brief Outward surface normal at the contact, pointing back towards the query origin.
    Vec3D normal{};
    /// @brief How far the query's centre may travel along its direction before it stops, in world
    /// units. 0 means it was already touching, which is how resting contact is reported.
    float distance=0;
    /// @brief How far the centre starts inside the grown shape, in world units; 0 for a fresh
    /// contact. This is how far to back out along `normal` to stand clear of the collider.
    float depth=0;
  };

namespace spatial_query {
  // The vector maths every entry point below shares. Kept private: the public surface is the three
  // functions this header declares, and these are its working parts.
  namespace detail {
  constexpr float infinite=std::numeric_limits<float>::infinity();
  // A contact this close to the surface counts as touching it, so an exactly-resting capsule is
  // treated as resting rather than as a fresh hit or a fresh overlap.
  constexpr float touch_tolerance=1e-5f;
  inline bool finite(Vec3D v) noexcept { return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z); }
  inline Vec3D sub(Vec3D a,Vec3D b) noexcept { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
  inline Vec3D add(Vec3D a,Vec3D b) noexcept { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
  inline Vec3D mul(Vec3D a,float s) noexcept { return {a.x*s,a.y*s,a.z*s}; }
  inline float dot(Vec3D a,Vec3D b) noexcept { return a.x*b.x+a.y*b.y+a.z*b.z; }
  inline bool normalize(Vec3D &v) noexcept {
    if(!finite(v)) return false;
    const float length=std::sqrt(dot(v,v));
    if(!(length>0)) return false;
    v={v.x/length,v.y/length,v.z/length};
    return true;
  }
  inline float component(Vec3D v,int index) noexcept { return index==0?v.x:(index==1?v.y:v.z); }
  inline Vec3D axis(int index,float sign) noexcept {
    return {index==0?sign:0,index==1?sign:0,index==2?sign:0};
  }
  inline Vec3D clamp_box(Vec3D point,Vec3D low,Vec3D high) noexcept {
    return {point.x<low.x?low.x:(point.x>high.x?high.x:point.x),
            point.y<low.y?low.y:(point.y>high.y?high.y:point.y),
            point.z<low.z?low.z:(point.z>high.z?high.z:point.z)};
  }
  // The axes are orthonormal by construction, so this rotation needs no inverse matrix.
  inline Vec3D to_local(const ColliderVolume3D &volume,Vec3D v) noexcept {
    return {dot(v,volume.axis_x),dot(v,volume.axis_y),dot(v,volume.axis_z)};
  }
  // The same rotation the other way: an offset or normal measured in the collider's own frame, put
  // back into the world.
  inline Vec3D to_world(const ColliderVolume3D &volume,Vec3D v) noexcept {
    return {volume.axis_x.x*v.x+volume.axis_y.x*v.y+volume.axis_z.x*v.z,
            volume.axis_x.y*v.x+volume.axis_y.y*v.y+volume.axis_z.y*v.z,
            volume.axis_x.z*v.x+volume.axis_y.z*v.y+volume.axis_z.z*v.z};
  }
  // Whether a pose scales all three axes alike, which is what lets a sphere stay a sphere and a
  // capsule stay a capsule instead of being queried as its bounds.
  inline bool uniform_scale(Vec3D scale) noexcept {
    const float largest=std::max({scale.x,scale.y,scale.z});
    return std::fabs(scale.x-scale.y)<=largest*.00002f&&std::fabs(scale.x-scale.z)<=largest*.00002f;
  }
  // The shortest way out of an axis-aligned box, and how far it is: the push-out for a centre that
  // is already inside it.
  inline float nearest_face(Vec3D from,Vec3D grown,Vec3D &local_normal) noexcept {
    float best=infinite;
    int index=1;
    float sign=1;
    for(int direction=0;direction<3;++direction) {
      const float half_axis=component(grown,direction);
      const float value=component(from,direction);
      if(half_axis-value<best) { best=half_axis-value; index=direction; sign=1; }
      if(value+half_axis<best) { best=value+half_axis; index=direction; sign=-1; }
    }
    local_normal=axis(index,sign);
    return best;
  }
  }
}


  /// @brief Place a Collider3D in the world and measure it.
  ///
  /// Scale follows the body's world transform, matching what the physics solver is given: a box's
  /// half sizes, a round shape's radius and the local offset are all scaled. A sheared or
  /// degenerate transform cannot hold a round collider, exactly as in the solver, so the volume
  /// comes back invalid rather than approximate. A Box under a shear becomes the world-aligned box
  /// through its eight corners, which is what the solver collides in that case.
  /// @param collider The authored collider.
  /// @param world The body's world transform.
  /// @param convex_points Hull vertices in the collider's local space, for Convex; null otherwise.
  /// @param convex_count Entries in `convex_points`.
  /// @param output Receives the volume; reset to invalid when this returns false.
  /// @return false for a non-finite or degenerate pose, a round shape under shear or non-uniform
  /// scale, or a Convex shape with no hull vertices.
  inline bool prepare_collider3d(const Collider3D &collider,const Affine3D &world,
                                 const Vec3D *convex_points,size_t convex_count,
                                 ColliderVolume3D &output) noexcept {
    using namespace spatial_query::detail;
    ColliderVolume3D volume;
    volume.shape=collider.shape;
    volume.category=collider.category;
    output=volume;
    if(!affine3d_finite(world)) return false;
    const bool round=collider.shape==PhysicsShape3D::Sphere||collider.shape==PhysicsShape3D::Capsule||
                     collider.shape==PhysicsShape3D::Cylinder;
    if(collider.shape==PhysicsShape3D::Convex&&(!convex_points||convex_count<4)) return false;
    // affine3d_to_trs rejects shear, reflection and non-positive scale, and returns the scale
    // along each local axis, which is the uniformity test the round shapes need.
    Transform3DValue pose;
    const bool rigid=affine3d_to_trs(world,pose);
    if(round&&(!rigid||!uniform_scale(pose.scale))) return false;
    volume.centre=add({world.m[3],world.m[7],world.m[11]},
      affine3d_vector(world,{collider.offset_x,collider.offset_y,collider.offset_z}));
    if(!rigid) {
      // Sheared box: its corners define the volume, and an axis-aligned box through those corners
      // is the closest box shape that holds them.
      Vec3D low{infinite,infinite,infinite},high{-infinite,-infinite,-infinite};
      for(unsigned index=0;index<8;++index) {
        const Vec3D corner{(index&1?.5f:-.5f)*collider.size_x+collider.offset_x,
                           (index&2?.5f:-.5f)*collider.size_y+collider.offset_y,
                           (index&4?.5f:-.5f)*collider.size_z+collider.offset_z};
        const auto placed=affine3d_point(world,corner);
        low={std::min(low.x,placed.x),std::min(low.y,placed.y),std::min(low.z,placed.z)};
        high={std::max(high.x,placed.x),std::max(high.y,placed.y),std::max(high.z,placed.z)};
      }
      volume.centre={(low.x+high.x)*.5f,(low.y+high.y)*.5f,(low.z+high.z)*.5f};
      volume.half={(high.x-low.x)*.5f,(high.y-low.y)*.5f,(high.z-low.z)*.5f};
    } else {
      volume.axis_x=affine3d_vector(world,{1,0,0});
      volume.axis_y=affine3d_vector(world,{0,1,0});
      volume.axis_z=affine3d_vector(world,{0,0,1});
      if(!normalize(volume.axis_x)||!normalize(volume.axis_y)||!normalize(volume.axis_z)) return false;
      volume.half={collider.size_x*pose.scale.x*.5f,collider.size_y*pose.scale.y*.5f,collider.size_z*pose.scale.z*.5f};
      volume.radius=collider.radius*pose.scale.x;
      volume.half_height=collider.half_height*pose.scale.y;
    }
    switch(collider.shape) {
      case PhysicsShape3D::Box: {
        if(!(volume.half.x>0)||!(volume.half.y>0)||!(volume.half.z>0)) return false;
        const auto reach=Vec3D{
          std::fabs(volume.axis_x.x)*volume.half.x+std::fabs(volume.axis_y.x)*volume.half.y+std::fabs(volume.axis_z.x)*volume.half.z,
          std::fabs(volume.axis_x.y)*volume.half.x+std::fabs(volume.axis_y.y)*volume.half.y+std::fabs(volume.axis_z.y)*volume.half.z,
          std::fabs(volume.axis_x.z)*volume.half.x+std::fabs(volume.axis_y.z)*volume.half.y+std::fabs(volume.axis_z.z)*volume.half.z};
        volume.bounds_low=sub(volume.centre,reach);
        volume.bounds_high=add(volume.centre,reach);
        break;
      }
      case PhysicsShape3D::Sphere: {
        if(!(volume.radius>0)) return false;
        volume.bounds_low={volume.centre.x-volume.radius,volume.centre.y-volume.radius,volume.centre.z-volume.radius};
        volume.bounds_high={volume.centre.x+volume.radius,volume.centre.y+volume.radius,volume.centre.z+volume.radius};
        break;
      }
      case PhysicsShape3D::Capsule: {
        if(!(volume.radius>0)||volume.half_height<0) return false;
        const float vertical=volume.half_height+volume.radius;
        // A capsule turned away from vertical reaches further along the horizontal axes than its
        // radius, so the bounds follow its long axis rather than assuming world y. They only reject a
        // query early, so up to a radius of slack changes no answer.
        const auto reach=Vec3D{std::fabs(volume.axis_y.x)*vertical+volume.radius,
                               std::fabs(volume.axis_y.y)*vertical+volume.radius,
                               std::fabs(volume.axis_y.z)*vertical+volume.radius};
        volume.bounds_low=sub(volume.centre,reach);
        volume.bounds_high=add(volume.centre,reach);
        break;
      }
      case PhysicsShape3D::Cylinder: {
        if(!(volume.radius>0)||volume.half_height<0) return false;
        // The long axis and the edge of the round ends both reach along a world axis: the more one
        // leans into it, the less the other does.
        const auto along=[&](float axis) {
          return std::fabs(axis)*volume.half_height+volume.radius*std::sqrt(std::max(0.0f,1-axis*axis));
        };
        const Vec3D reach{along(volume.axis_y.x),along(volume.axis_y.y),along(volume.axis_y.z)};
        volume.bounds_low=sub(volume.centre,reach);
        volume.bounds_high=add(volume.centre,reach);
        break;
      }
      default: {
        Vec3D low{infinite,infinite,infinite},high{-infinite,-infinite,-infinite};
        for(size_t index=0;index<convex_count;++index) {
          if(!finite(convex_points[index])) return false;
          const auto point=rigid?add(volume.centre,to_world(volume,{pose.scale.x*convex_points[index].x,
            pose.scale.y*convex_points[index].y,pose.scale.z*convex_points[index].z}))
            :affine3d_point(world,convex_points[index]);
          low={std::min(low.x,point.x),std::min(low.y,point.y),std::min(low.z,point.z)};
          high={std::max(high.x,point.x),std::max(high.y,point.y),std::max(high.z,point.z)};
        }
        if(!(low.x<=high.x&&low.y<=high.y&&low.z<=high.z)) return false;
        // A hull is queried as its bounds, so the volume keeps those bounds and their centre.
        volume.centre={(low.x+high.x)*.5f,(low.y+high.y)*.5f,(low.z+high.z)*.5f};
        volume.bounds_low=low;volume.bounds_high=high;
        break;
      }
    }
    volume.valid=finite(volume.centre)&&finite(volume.bounds_low)&&finite(volume.bounds_high);
    output=volume;
    return volume.valid;
  }

  /// @brief Nearest touch between a ray and a collider grown by a radius.
  ///
  /// One function answers a hitscan (radius 0), a swept sphere (radius greater than 0) and a
  /// character's ground probe. Sphere and capsule are exact for their own geometry at any radius,
  /// being true Minkowski sums. A box's grown boundary is a box, which rounds no corners: off a
  /// face edge it stops at or beyond the true swept-sphere boundary and never inside it, the safe
  /// direction for a character. A Cylinder and a Convex collider are tested as their world-aligned
  /// bounds, matching how the solver treats a sheared box and a hull, which is why a level's walls
  /// should be authored as boxes.
  ///
  /// The volume's own bounds reject a query that cannot reach it before any shape maths runs.
  /// Direction is normalised, so `max_distance`, `contact.distance` and `contact.depth` are always
  /// world units. A centre that starts inside the grown shape is reported as a contact at distance
  /// 0 with its depth and the shortest way out, which is what lets a character stand on a floor it
  /// rests on and escape geometry it was placed inside; a caller that only wants a forward hit
  /// checks `depth == 0`. A zero direction asks that overlap question about one position.
  /// @param volume The collider, from prepare_collider3d.
  /// @param origin Query centre in world units.
  /// @param direction Query direction; any positive length. A zero direction is an overlap test of
  /// a single position.
  /// @param max_distance Query reach in world units, at least 0.
  /// @param radius Query radius in world units, at least 0.
  /// @param contact Receives the touch. Untouched when this returns false.
  /// @return false for an invalid volume or non-finite input, or when nothing was touched within
  /// max_distance.
  inline bool ray_collider3d(const ColliderVolume3D &volume,Vec3D origin,Vec3D direction,float max_distance,
                             float radius,ShapeContact3D &contact) noexcept {
    using namespace spatial_query::detail;
    if(!volume.valid||!finite(origin)||!finite(direction)||!(max_distance>=0)||!(radius>=0)) return false;
    const Vec3D from=to_local(volume,sub(origin,volume.centre));
    // A centre already within the grown shape. Strictly inside reports the overlap: distance 0, the
    // depth and the shortest way out. Exactly touching reports a hit only when the query is heading
    // into that surface, which is what stops a character pressed against a wall while letting it
    // walk across the floor it rests on.
    auto inside=[&](Vec3D heading) {
      ShapeContact3D found;
      found.distance=0;
      Vec3D local_normal{0,1,0};
      switch(volume.shape) {
        case PhysicsShape3D::Sphere: {
          const float reach=volume.radius+radius;
          auto away=sub(origin,volume.centre);
          const float squared=dot(away,away);
          if(squared>reach*reach) return false;
          if(squared>0) { normalize(away); found.normal=away; }
          else found.normal=volume.axis_y;
          found.depth=reach-std::sqrt(squared);
          break;
        }
        case PhysicsShape3D::Capsule: {
          const float reach=volume.radius+radius;
          const float along=clamp_box(from,Vec3D{0,-volume.half_height,0},Vec3D{0,volume.half_height,0}).y;
          Vec3D radial{from.x,from.y-along,from.z};
          const float squared=dot(radial,radial);
          if(squared>reach*reach) return false;
          if(squared>0) { normalize(radial); found.normal=to_world(volume,radial); }
          else found.normal=volume.axis_y;
          found.depth=reach-std::sqrt(squared);
          break;
        }
        case PhysicsShape3D::Box: {
          const Vec3D grown{volume.half.x+radius,volume.half.y+radius,volume.half.z+radius};
          if(std::fabs(from.x)>grown.x||std::fabs(from.y)>grown.y||std::fabs(from.z)>grown.z) return false;
          found.depth=nearest_face(from,grown,local_normal);
          found.normal=to_world(volume,local_normal);
          break;
        }
        default: {
          // Cylinder and Convex: their world-aligned bounds, grown by the query radius.
          const auto low=sub(volume.bounds_low,Vec3D{radius,radius,radius});
          const auto high=add(volume.bounds_high,Vec3D{radius,radius,radius});
          if(origin.x<low.x||origin.x>high.x||origin.y<low.y||origin.y>high.y||origin.z<low.z||origin.z>high.z)
            return false;
          found.depth=nearest_face(sub(origin,{(low.x+high.x)*.5f,(low.y+high.y)*.5f,(low.z+high.z)*.5f}),
            mul(sub(high,low),.5f),local_normal);
          found.normal=local_normal;
          break;
        }
      }
      // Touching or grazing a surface within float rounding only blocks movement into it,
      // never movement away from it. A deeper overlap still reports so the escape pass pushes out.
      if(found.depth<=touch_tolerance&&dot(found.normal,heading)>=-touch_tolerance) return false;
      found.point=add(origin,mul(found.normal,found.depth));
      if(!finite(found.point)||!finite(found.normal)) return false;
      contact=found;
      return true;
    };
    const auto forward=[&](float distance,Vec3D centre,Vec3D normal) {
      if(!(distance>=0)||!finite(centre)||!finite(normal)) return false;
      ShapeContact3D found;
      found.point=sub(centre,mul(normal,radius));
      found.normal=normal;
      found.distance=distance;
      contact=found;
      return true;
    };
    Vec3D unit{direction};
    const bool directed=normalize(unit);
    Vec3D heading=directed?unit:Vec3D{0,0,0};
    if(!directed) return inside(heading);
    const Vec3D along=to_local(volume,unit);
    switch(volume.shape) {
      case PhysicsShape3D::Sphere: {
        const float reach=volume.radius+radius;
        const auto to_centre=sub(volume.centre,origin);
        const float entry=dot(unit,to_centre);
        const float reach2=reach*reach;
        const float squared=dot(to_centre,to_centre);
        const float closest2=squared-entry*entry;
        if(closest2>reach2) return false;
        // The centre is already inside the reach, or the sphere is behind the collider: either way
        // this is an overlap to report, not a forward entry.
        if(entry<0||entry*entry+closest2<reach2) return inside(unit);
        const float hit=entry-std::sqrt(reach2-closest2);
        if(hit>max_distance) return false;
        const auto centre=add(origin,mul(unit,hit));
        auto normal=sub(centre,volume.centre);
        if(!normalize(normal)) normal=volume.axis_y;
        return forward(hit,centre,normal);
      }
      case PhysicsShape3D::Box: {
        const Vec3D grown{volume.half.x+radius,volume.half.y+radius,volume.half.z+radius};
        float enter=-infinite,exit=infinite;
        int plane=1;
        float side=1;
        for(int index=0;index<3;++index) {
          const float lo=-component(grown,index),hi=component(grown,index);
          const float from_axis=component(from,index);
          const float along_axis=component(along,index);
          if(along_axis==0) {
            if(from_axis<lo||from_axis>hi) return false;
            continue;
          }
          float first=(lo-from_axis)/along_axis,second=(hi-from_axis)/along_axis;
          float entry_side=-1;
          if(first>second) { const float swap=first;first=second;second=swap;entry_side=1; }
          if(first>enter) { enter=first;plane=index;side=entry_side; }
          if(second<exit) exit=second;
          if(enter>exit) return false;
        }
        // Already within the grown box: report the overlap or a blocking touch, not a
        // forward hit.
        if(enter<0) return inside(unit);
        if(enter>max_distance) return false;
        const Vec3D local_hit{from.x+along.x*enter,from.y+along.y*enter,from.z+along.z*enter};
        // The closest point of the un-grown box gives the outward normal of the grown surface at a
        // face, an edge or a corner alike. A ray has no grown surface: only rounding separates its hit
        // from that point, so it takes the face it entered through.
        const auto core=clamp_box(local_hit,mul(volume.half,-1),volume.half);
        auto normal=to_world(volume,sub(local_hit,core));
        if(radius==0||!normalize(normal)) normal=to_world(volume,axis(plane,side));
        if(!normalize(normal)) normal=volume.axis_y;
        return forward(enter,add(origin,mul(unit,enter)),normal);
      }
      case PhysicsShape3D::Capsule: {
        const float reach=volume.radius+radius;
        const float half=volume.half_height;
        // A centre already within reach of the axis segment is an overlap, not a forward hit.
        const float mid=clamp_box(from,Vec3D{0,-half,0},Vec3D{0,half,0}).y;
        const Vec3D radial{from.x,from.y-mid,from.z};
        if(dot(radial,radial)<reach*reach) return inside(unit);
        float best=infinite;
        Vec3D local_normal{0,1,0};
        // Lateral surface: an infinite cylinder in the collider frame, kept inside the caps.
        const float qa=along.x*along.x+along.z*along.z;
        const float qb=2*(from.x*along.x+from.z*along.z);
        const float qc=from.x*from.x+from.z*from.z-reach*reach;
        if(qa>0) {
          const float discriminant=qb*qb-4*qa*qc;
          if(discriminant>=0) {
            const float root=std::sqrt(discriminant);
            for(float candidate:{(-qb-root)/(2*qa),(-qb+root)/(2*qa)}) {
              if(candidate<0||candidate>max_distance||candidate>=best) continue;
              const float y=from.y+along.y*candidate;
              if(std::fabs(y)>half) continue;
              best=candidate;
              local_normal={from.x+along.x*candidate,0,from.z+along.z*candidate};
            }
          }
        }
        // Rounded ends: a sphere of the same reach at each cap centre.
        for(float cap:{-half,half}) {
          const Vec3D centre{0,cap,0};
          const auto to_centre=sub(centre,from);
          const float entry=dot(along,to_centre);
          const float reach2=reach*reach;
          const float squared=dot(to_centre,to_centre);
          const float closest2=squared-entry*entry;
          if(closest2>reach2) continue;
          if(entry<0||entry*entry+closest2<reach2) return inside(unit);
          const float hit=entry-std::sqrt(reach2-closest2);
          if(hit<0||hit>max_distance||hit>=best) continue;
          const Vec3D at{from.x+along.x*hit,from.y+along.y*hit,from.z+along.z*hit};
          const auto away=sub(at,centre);
          if(dot(away,away)<=0) continue;
          best=hit;
          local_normal=away;
        }
        if(best==infinite) return false;
        auto normal=to_world(volume,local_normal);
        if(!normalize(normal)) normal=volume.axis_y;
        return forward(best,add(origin,mul(unit,best)),normal);
      }
      default: {
        // Cylinder and Convex: world-aligned bounds, grown by the query radius.
        float enter=-infinite,exit=infinite;
        int plane=1;
        float side=1;
        for(int index=0;index<3;++index) {
          const float from_axis=component(origin,index);
          const float along_axis=component(unit,index);
          const float lo=component(volume.bounds_low,index)-radius;
          const float hi=component(volume.bounds_high,index)+radius;
          if(along_axis==0) {
            if(from_axis<lo||from_axis>hi) return false;
            continue;
          }
          float first=(lo-from_axis)/along_axis,second=(hi-from_axis)/along_axis;
          float entry_side=-1;
          if(first>second) { const float swap=first;first=second;second=swap;entry_side=1; }
          if(first>enter) { enter=first;plane=index;side=entry_side; }
          if(second<exit) exit=second;
          if(enter>exit) return false;
        }
        if(enter<0) return inside(unit);
        if(enter>max_distance) return false;
        return forward(enter,add(origin,mul(unit,enter)),axis(plane,side));
      }
    }
  }

  /// @brief Whether a collider's shape overlaps an axis-aligned box.
  ///
  /// A TriggerVolume3D uses this, so a sphere that reaches a door volume by less than its own
  /// radius counts as inside, and a collider that only brushes the volume's corner does not.
  /// Sphere and box are exact. A capsule is measured by the distance between its axis segment and
  /// the box, found by alternating projection; a Cylinder or Convex collider is tested as its
  /// world-aligned bounds, as in ray_collider3d.
  /// @param volume The collider, from prepare_collider3d.
  /// @param low Lower corner of the box.
  /// @param high Upper corner of the box.
  /// @return false when the volume is invalid, the box is inverted, or the two do not overlap.
  inline bool shape_overlaps_box3d(const ColliderVolume3D &volume,Vec3D low,Vec3D high) noexcept {
    using namespace spatial_query::detail;
    if(!volume.valid||!finite(low)||!finite(high)) return false;
    if(low.x>high.x||low.y>high.y||low.z>high.z) return false;
    if(volume.bounds_high.x<low.x||volume.bounds_low.x>high.x||
       volume.bounds_high.y<low.y||volume.bounds_low.y>high.y||
       volume.bounds_high.z<low.z||volume.bounds_low.z>high.z) return false;
    switch(volume.shape) {
      case PhysicsShape3D::Sphere: {
        const auto nearest=clamp_box(volume.centre,low,high);
        const auto offset=sub(volume.centre,nearest);
        return dot(offset,offset)<=volume.radius*volume.radius;
      }
      case PhysicsShape3D::Capsule: {
        const auto along=mul(volume.axis_y,volume.half_height);
        const auto start=sub(volume.centre,along),end=add(volume.centre,along);
        const Vec3D box_centre{(low.x+high.x)*.5f,(low.y+high.y)*.5f,(low.z+high.z)*.5f};
        const float length=dot(sub(end,start),volume.axis_y);
        // Alternating projection between the segment and the box: each step cannot increase the
        // distance, and a handful of passes settles far below any tolerance a trigger needs.
        float parameter=length>0?(dot(sub(box_centre,start),volume.axis_y)/length):0;
        if(parameter<0) parameter=0;
        if(parameter>1) parameter=1;
        float squared=infinite;
        for(int pass=0;pass<8;++pass) {
          const auto on_segment=add(start,mul(volume.axis_y,parameter*length));
          const auto nearest=clamp_box(on_segment,low,high);
          const auto offset=sub(on_segment,nearest);
          if(dot(offset,offset)<squared) squared=dot(offset,offset);
          if(length<=0) break;
          parameter=dot(sub(nearest,start),volume.axis_y)/length;
          if(parameter<0) parameter=0;
          if(parameter>1) parameter=1;
        }
        return squared<=volume.radius*volume.radius;
      }
      case PhysicsShape3D::Box: {
        // Separating-axis test between an oriented box and an axis-aligned one: the volume's three
        // axes, the box's three, and the nine cross products.
        const Vec3D a[3]={volume.axis_x,volume.axis_y,volume.axis_z};
        const float ha[3]={volume.half.x,volume.half.y,volume.half.z};
        const Vec3D b[3]={{1,0,0},{0,1,0},{0,0,1}};
        const Vec3D box_centre{(low.x+high.x)*.5f,(low.y+high.y)*.5f,(low.z+high.z)*.5f};
        const float hb[3]{(high.x-low.x)*.5f,(high.y-low.y)*.5f,(high.z-low.z)*.5f};
        const auto offset=sub(box_centre,volume.centre);
        for(int index=0;index<3;++index) {
          float reach=hb[index];
          for(int column=0;column<3;++column) reach+=std::fabs(dot(a[column],b[index]))*ha[column];
          if(std::fabs(dot(offset,b[index]))>reach) return false;
        }
        for(int index=0;index<3;++index) {
          float reach=ha[index];
          for(int column=0;column<3;++column) reach+=std::fabs(dot(a[column],a[index]))*hb[column];
          if(std::fabs(dot(offset,a[index]))>reach) return false;
        }
        // The nine cross-product axes. Each needs both boxes' full extent along it, not one term:
        // dropping the other two reports a separation that does not exist.
        for(int first=0;first<3;++first) for(int second=0;second<3;++second) {
          const Vec3D cross{a[first].y*b[second].z-a[first].z*b[second].y,
                            a[first].z*b[second].x-a[first].x*b[second].z,
                            a[first].x*b[second].y-a[first].y*b[second].x};
          if(dot(cross,cross)<=1e-12f) continue;
          float reach=0;
          for(int column=0;column<3;++column) reach+=std::fabs(dot(a[column],cross))*ha[column];
          for(int column=0;column<3;++column) reach+=std::fabs(dot(b[column],cross))*hb[column];
          if(std::fabs(dot(offset,cross))>reach) return false;
        }
        return true;
      }
      default:
        // Bounds already overlap, and a cylinder's or hull's bounds are its query shape.
        return true;
    }
  }
}
