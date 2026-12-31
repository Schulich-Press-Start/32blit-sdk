#pragma once

// Capsule character movement: header-only, no renderer, no allocation.
//
// This is the part of a character controller that is easy to get wrong and easy to check: sweeping
// a capsule through a level, climbing a step, sliding along a wall, and deciding whether the
// character is standing on anything. The level arrives as a callable, so the maths can be checked
// against hand-computed numbers with no scene, and the scene supplies real colliders.
//
// Convention: `feet` is the capsule's base, the character's ground point, and `height` is the whole
// capsule including both hemispheres, so the capsule is the segment from feet + (0, radius, 0) to
// feet + (0, height - radius, 0) grown by radius.
//
// The query callable is ray_collider3d's question: "sweep a sphere of this radius from this centre
// along this direction for this far and report the first touch". Every sample of the capsule moves
// identically, so the smallest distance over the samples is how far the capsule may travel.
#include <cmath>
#include <cstdint>

#include "../three_d/vec3d_math.hpp"
#include "collider_query_3d.hpp"

namespace sdk {
  /// @brief A character's capsule and the rules it obeys, mirroring CharacterController3D.
  struct CapsuleRules3D {
    /// @brief Capsule radius in world units.
    float radius=.35f;
    /// @brief Total capsule height in world units, including both hemispheres.
    float height=1.6f;
    /// @brief Tallest step the capsule climbs instead of stopping at.
    float step_height=.3f;
    /// @brief Cosine of the steepest walkable slope, computed from degrees by the caller once.
    float max_slope_cos=.7071068f;
  };

  /// @brief The step a capsule actually took.
  struct CapsuleStep3D {
    /// @brief Capsule base after the move.
    Vec3D feet{};
    /// @brief How far the capsule moved horizontally, in world units; 0 at a wall it could not pass.
    Vec3D travelled{};
    /// @brief How far it moved vertically.
    float risen=0;
    /// @brief Up-facing normal of the surface the capsule rests on; (0,1,0) on flat ground.
    Vec3D ground_normal{0,1,0};
    /// @brief The capsule rests on something it can stand on.
    bool grounded=false;
    /// @brief The move climbed a step within CapsuleRules3D::step_height.
    bool stepped_up=false;
    /// @brief How many surfaces stopped the move; 0 for a clean move.
    uint8_t blocked_by=0;
  };

namespace capsule_move {
  // The capsule's own vector maths and sampling; private to this header, whose public surface is
  // the two structures and move_capsule3d below.
  namespace detail {
  // A hair of clearance for a resting capsule: a query from a resting position reports the contact
  // at distance 0, so the floor probe only needs to reach this far to find it.
  constexpr float skin=.02f;
  inline float dotf(Vec3D a,Vec3D b) noexcept { return a.x*b.x+a.y*b.y+a.z*b.z; }
  inline Vec3D add(Vec3D a,Vec3D b) noexcept { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
  inline bool valid(const CapsuleRules3D &rules) noexcept {
    return vec3d_finite(Vec3D{rules.radius,rules.height,rules.step_height})&&
           std::isfinite(rules.max_slope_cos)&&rules.radius>0&&rules.height>2*rules.radius&&
           rules.step_height>=0&&rules.step_height<rules.height&&
           rules.max_slope_cos>=-1&&rules.max_slope_cos<=1;
  }
  inline float length(Vec3D v) noexcept { return std::sqrt(dotf(v,v)); }
  // Sphere centres spread along the capsule axis including both cap centres, spaced no more than
  // 2*radius apart, so the union of those spheres covers the capsule and no obstacle hides in a gap.
  inline int sample_count(const CapsuleRules3D &rules) noexcept {
    const float span=rules.height-2*rules.radius;
    int samples=2;
    while(span/float(samples-1)>2*rules.radius&&samples<8) ++samples;
    return samples;
  }
  inline float sample_offset(const CapsuleRules3D &rules,int index,int count) noexcept {
    const float span=rules.height-2*rules.radius;
    return rules.radius+span*float(index)/float(count-1);
  }
  }
}

  /// @brief Move a capsule through a level for one step, resolving walls, steps and the floor.
  ///
  /// Order matters here, and it is why this lives in one function rather than in each slice: horizontal
  /// first, then vertical. Resolving vertical first makes a character fall through the step it was
  /// about to climb, and one unclipped horizontal pass makes it stop dead at a wall instead of
  /// sliding along it. A blocked horizontal move is retried with the capsule lifted by step_height;
  /// if that lifted path is clear and there is floor to stand on within the step height, the step is
  /// climbed rather refused. The floor is searched after the walk, never before it, because at the
  /// foot of a step there is no floor under the lifted capsule yet: the floor is what the climb is
  /// reaching for.
  ///
  /// Only a surface the capsule moves into stops it, so the floor a character stands on never blocks
  /// its walk, and the ledge it walked off releases it on the same step, once its lowest sphere
  /// centre is clear of the ledge edge. A position that already overlaps the level is pushed out along the shortest normal
  /// before anything moves, so a character loaded or teleported into geometry escapes instead of
  /// freezing.
  /// @param rules The capsule and its limits.
  /// @param feet Capsule base at the start of the step.
  /// @param velocity Velocity for this step in world units per second; y carries jumps and falls,
  /// with gravity already folded in, because the caller owns the fall speed.
  /// @param seconds Step length in seconds, positive.
  /// @param query Called as query(centre, direction, distance, radius, contact) -> bool.
  /// @param output Receives the step actually taken.
  /// @return false for rules that do not describe a capsule, non-finite `feet` or `velocity`, or a
  /// `seconds` that is not positive and finite.
  template<class Query>
  bool move_capsule3d(const CapsuleRules3D &rules,Vec3D feet,Vec3D velocity,float seconds,Query &&query,
                      CapsuleStep3D &output) noexcept {
    using namespace capsule_move::detail;
    if(!valid(rules)||!vec3d_finite(feet)||!vec3d_finite(velocity)||!std::isfinite(seconds)||seconds<=0) return false;
    const int samples=sample_count(rules);
    CapsuleStep3D step;
    step.feet=feet;
    // One capsule sweep against the surfaces moving into `direction`: the nearest such touch is how
    // far the whole capsule may travel.
    const auto sweep=[&](Vec3D from,Vec3D direction,float distance,ShapeContact3D &contact) {
      if(!(distance>=0)) return false;
      bool found=false;
      for(int index=0;index<samples;++index) {
        const auto centre=add(from,Vec3D{0,sample_offset(rules,index,samples),0});
        ShapeContact3D hit;
        if(!query(centre,direction,distance,rules.radius,hit)) continue;
        if(!found||hit.distance<contact.distance) contact=hit;
        found=true;
      }
      return found;
    };
    // The lowest sphere is what a floor meets and the highest is what a ceiling meets, so one
    // sphere answers each, at the true distance to the surface.
    const auto drop_probe=[&](Vec3D from,float drop,ShapeContact3D &contact) {
      return drop>=0&&query(add(from,Vec3D{0,rules.radius,0}),Vec3D{0,-1,0},drop,rules.radius,contact);
    };
    const auto rise_probe=[&](Vec3D from,float rise,ShapeContact3D &contact) {
      return rise>=0&&query(add(from,Vec3D{0,rules.height-rules.radius,0}),Vec3D{0,1,0},rise,rules.radius,contact);
    };
    // A ground probe is any surface, walkable or not: a capsule resting against a wall reports
    // grounded with its own normal, and the caller can read that the normal is not up-facing.
    const auto surface_below=[&](Vec3D from,float drop,ShapeContact3D &contact) {
      return drop_probe(from,drop,contact);
    };
    const auto floor_below=[&](Vec3D from,float drop,ShapeContact3D &contact) {
      return surface_below(from,drop,contact)&&contact.normal.y>=rules.max_slope_cos;
    };
    // Escape geometry the capsule starts inside, before anything moves. A zero-direction sweep
    // reports how deep the overlap is, which is exactly how far to push out along the reported
    // normal; standing on a floor reports depth 0, so a resting character is never lifted.
    for(int pass=0;pass<3;++pass) {
      ShapeContact3D stuck;
      if(!sweep(step.feet,Vec3D{0,0,0},0,stuck)||stuck.depth<=skin) break;
      if(!(length(stuck.normal)>0)) break;
      const float push=stuck.depth<rules.height?stuck.depth:rules.height;
      step.feet=add(step.feet,Vec3D{stuck.normal.x*push,stuck.normal.y*push,stuck.normal.z*push});
      ++step.blocked_by;
    }
    // Horizontal phase.
    Vec3D wanted{velocity.x*seconds,0,velocity.z*seconds};
    float remaining=length(wanted);
    Vec3D direction=remaining>0?Vec3D{wanted.x/remaining,0,wanted.z/remaining}:Vec3D{0,0,0};
    for(int bounce=0;bounce<3&&remaining>1e-6f&&direction.x!=0;++bounce) {
      ShapeContact3D contact;
      if(!sweep(step.feet,direction,remaining,contact)) {
        step.feet=add(step.feet,Vec3D{direction.x*remaining,0,direction.z*remaining});
        step.travelled=add(step.travelled,Vec3D{direction.x*remaining,0,direction.z*remaining});
        remaining=0;
        break;
      }
      const float travel=contact.distance<remaining?contact.distance:remaining;
      if(travel>0) {
        step.feet=add(step.feet,Vec3D{direction.x*travel,0,direction.z*travel});
        step.travelled=add(step.travelled,Vec3D{direction.x*travel,0,direction.z*travel});
      }
      remaining-=travel;
      ++step.blocked_by;
      // Step up: lift, walk the rest of the move, then drop onto whatever floor the climb reached.
      // The floor is searched after the walk, not before it, because at the foot of a step there is
      // no floor under the lifted capsule yet - the floor is what the climb is reaching for.
      const Vec3D raised=add(step.feet,Vec3D{0,rules.step_height,0});
      ShapeContact3D raised_contact;
      if(remaining>1e-6f&&!sweep(raised,direction,remaining,raised_contact)) {
        const Vec3D landed=add(raised,Vec3D{direction.x*remaining,0,direction.z*remaining});
        ShapeContact3D step_floor;
        if(floor_below(landed,rules.step_height+skin,step_floor)) {
          step.feet=add(landed,Vec3D{0,-step_floor.distance,0});
          step.travelled=add(step.travelled,Vec3D{direction.x*remaining,0,direction.z*remaining});
          step.stepped_up=true;
          step.grounded=true;
          step.ground_normal=step_floor.normal;
          remaining=0;
          break;
        }
      }
      // Slide: drop the component that pointed into the surface and keep going along it.
      const float into=dotf(direction,contact.normal);
      if(!(into<0)) break;
      Vec3D slid{direction.x-contact.normal.x*into,0,direction.z-contact.normal.z*into};
      const float slid_length=length(slid);
      if(!(slid_length>0)) break;
      direction={slid.x/slid_length,0,slid.z/slid_length};
    }
    // The floor is re-found after the walk, not only before it: a character that has just walked
    // off a ledge starts falling on the same step it walked off, rather than hanging on the old
    // floor's answer for one more frame.
    ShapeContact3D ground;
    step.grounded=surface_below(step.feet,skin,ground);
    if(step.grounded) step.ground_normal=ground.normal;
    // Vertical phase. Standing still does not accumulate a fall into the floor.
    float vertical=velocity.y*seconds;
    if(velocity.y<0&&step.grounded) vertical=0;
    if(vertical>0) {
      ShapeContact3D ceiling;
      float travel=vertical;
      if(rise_probe(step.feet,vertical,ceiling)) {
        if(ceiling.distance<travel) travel=ceiling.distance;
        ++step.blocked_by;
      }
      step.feet.y+=travel;
      step.risen=travel;
      if(travel>0) step.grounded=false;
    } else if(vertical<0) {
      const float drop=-vertical;
      ShapeContact3D floor;
      if(drop_probe(step.feet,drop,floor)) {
        step.feet.y-=floor.distance;
        step.risen=-floor.distance;
        step.grounded=floor.normal.y>=rules.max_slope_cos;
        step.ground_normal=floor.normal;
        ++step.blocked_by;
      } else {
        step.feet.y-=drop;
        step.risen=-drop;
        step.grounded=false;
      }
    }
    // A surface steeper than the controller allows is reported as not a floor. Solidity still holds
    // the capsule up - the surface is solid either way - but grounded stays false, which is what
    // tells the game it cannot jump from here or snap to it.
    if(step.grounded&&step.ground_normal.y<rules.max_slope_cos) step.grounded=false;
    output=step;
    return true;
  }
}
