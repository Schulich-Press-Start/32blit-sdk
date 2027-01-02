---
title: 3D physics
order: 128
group: 3D games
summary: Make objects fall, collide, hang, swing and float with RigidBody3D, Collider3D, Velocity3D, Joint3D, Rope3D and BuoyancyZone3D. Every field, its default and the limits.
---

Physics moves objects for you: a crate falls, hits the floor, tips over and comes to rest. You add components in the editor, and [[sdk::GameScene3D]] runs the simulation inside `game.update(time)`, in steps of 10 ms.

Do not use it for everything:

- A character that walks and jumps uses [CharacterController3D](3d-scenes.md#charactercontroller3d). It needs no physics body.
- A door, a pickup or a level boundary that only has to notice the player uses [TriggerVolume3D](3d-scenes.md#triggervolume3d).
- An object that moves at a constant speed uses [Motion3D](3d-scenes.md#motion3d).

Walls and floors for all of these only need a `Collider3D`.

<!-- shot: start/3d/physics-workshop.png | the running game: falling shapes on the workbench, the hanging ball and the rope over the bridge; examples/three-d-physics-workshop, about one second after the start -->

## Make a crate fall

1. Select the floor in **Entities** and choose **Add Component > Collider3D**. Set `size_x`, `size_y` and `size_z` to the size of the floor mesh.
2. Select the crate. Add a `Collider3D` of the crate's size, then a `RigidBody3D`.
3. Move the crate above the floor.
4. Click **Preview** or **Run**. The crate falls. The editor view shows only the start of the scene.

The floor has no `RigidBody3D`, so it never moves. To change how the crate behaves, try `restitution` for bounce and `friction` for slip.

## Push an object from code

Write `Velocity3D` to change the speed of a dynamic body. Add the component in the editor first, because a component added while the game runs is not part of the simulation.

```cpp
#include "game_scene.hpp"
#include "physics_3d_components.hpp"

// Throw a ball upwards when A is pressed.
void jump_ball(sdk::GameScene &game) {
  sdk::Velocity3D *speed = game.world.get<sdk::Velocity3D>(game.world.find("jump_ball"));
  if(speed == nullptr) {
    return;
  }
  if(blit::button_just_pressed(blit::Button::A)) {
    speed->y = speed->y + 6.5f;
  }
}
```

For a push at one point, or a force over time, get the body with [[sdk::Scene3D::physics_body]] and use the functions of [[sdk::Physics3D]], such as `apply_impulse` and `apply_force_at`.

## RigidBody3D

Makes the entity a physics body. It needs a `Transform3D` and a `Collider3D` on the same entity.

| Field | Default | Meaning |
| --- | --- | --- |
| `mode` | `Dynamic` | `Dynamic` falls and is pushed. `Static` never moves. `Kinematic` is moved by `Motion3D`, or by code that writes its `Transform3D`. It pushes others, but nothing pushes it. |
| `mass` | 1 | Mass in kilograms. Above 0 for a dynamic body. |
| `friction` | 0.5 | Grip, from 0 (ice) to 1. |
| `restitution` | 0.1 | Bounce, from 0 (none) to 1. |
| `linear_damping` | 0.01 | How fast movement dies away. |
| `angular_damping` | 0.05 | How fast spinning dies away. |
| `gravity_scale` | 1 | Multiplies gravity for this body. 0 floats. |
| `can_sleep` | true | Stop simulating the body once it lies still. Saves time; something that hits it wakes it. |
| `trigger` | false | Overlap other bodies without pushing them. |
| `enabled` | true | Simulate the body. Needs a reload to change. |

## Collider3D

The shape that other things hit. Without a `RigidBody3D` it is a wall that never moves.

| Field | Default | Meaning |
| --- | --- | --- |
| `shape` | `Box` | `Box`, `Sphere`, `Capsule`, `Cylinder` or `Convex`. |
| `size_x`, `size_y`, `size_z` | 1 | Full size of a box in metres. |
| `radius` | 0.5 | Radius of a sphere, capsule or cylinder. |
| `half_height` | 0.5 | Half of the straight part of a capsule or cylinder, along Y. A capsule is as tall as `2 * half_height + 2 * radius`. At least 0.05 for a cylinder. |
| `offset_x`, `offset_y`, `offset_z` | 0 | Centre of the shape, measured from the entity. |
| `convex_mesh` | empty | A `.mesh.json` with 4 to 32 vertices, for `Convex`. |
| `category` | 0 | What kind of thing this is, from 0 to 31. See [Collision categories](../editor/entities.md#collision-categories). |
| `mask` | all | The categories this collider detects. Calls that take their own mask, and `TriggerVolume3D`, ignore it. |

Use the simplest shape that fits. Build walls from boxes: queries and the walking character treat a cylinder or a convex mesh as the box around it.

## Velocity3D

The speed of a dynamic body. In the scene it is the starting speed; in code it is the speed right now, for reading and writing.

| Field | Default | Meaning |
| --- | --- | --- |
| `x`, `y`, `z` | 0 | Metres per second along the world axes. |
| `angular_x`, `angular_y`, `angular_z` | 0 | Spin in radians per second about the world axes. |

> Note: `Motion3D` counts its spin in degrees per second, `Velocity3D` in radians per second.

## Joint3D

Ties two bodies together. Put it on an entity of its own and choose the two bodies.

| Field | Default | Meaning |
| --- | --- | --- |
| `kind` | `Distance` | `Distance` keeps the two anchors `rest_length` apart, like a rod. `Point` keeps them together, like a hinge that turns every way. |
| `a`, `b` | none | The two bodies. They must be different entities. |
| `anchor_a_x`, `anchor_a_y`, `anchor_a_z` | 0 | Where the joint holds `a`, in the space of `a`. |
| `anchor_b_x`, `anchor_b_y`, `anchor_b_z` | 0 | Where the joint holds `b`, in the space of `b`. |
| `rest_length` | 1 | Distance between the anchors in metres, for `Distance`. |
| `frequency` | 0 | 0 is stiff. Above 0 the joint is a spring that swings this many times per second. |
| `damping` | 0.7 | How fast the spring settles. |
| `enabled` | true | The joint holds. A joint that was off when the scene loaded needs a reload to switch on. |

To hang a lamp from the ceiling, give the lamp a dynamic body and the hook a static one.

## Rope3D

A rope between two points. It hangs, swings and lies on things, and it draws itself. It does not pull the bodies it touches. The ends are measured from the entity if it has a `Transform3D`, and in the world if not.

| Field | Default | Meaning |
| --- | --- | --- |
| `start_x`, `start_y`, `start_z` | -1, 2, 0 | The first end. |
| `end_x`, `end_y`, `end_z` | 1, 2, 0 | The last end. |
| `segments` | 16 | Number of pieces, 1 to 63. More is smoother and slower. |
| `fixed_start`, `fixed_end` | true | Pin that end in place. Turn one off for a rope that dangles. |
| `iterations` | 8 | 1 to 32. More is stiffer and slower. |
| `air_damping` | 0.99 | Share of the speed kept in each step, 0 to 1. |
| `floor_height` | 0 | Height of the floor that the rope lies on. |
| `floor_friction` | 0.8 | Grip on that floor, 0 to 1. |
| `collision_friction` | 0.3 | Grip on bodies, 0 to 1. |
| `radius` | 0.04 | Thickness that is drawn, in metres. Collisions ignore it. |
| `visible` | true | Draw the rope. |
| `cast_shadows` | false | Cast a ground shadow. |
| `double_sided` | true | Draw back faces too. Off looks the same and is cheaper. |
| `lighting` | `Gouraud` | `Gouraud`, `Flat` or `Unlit`. |
| `r`, `g`, `b` | 165, 115, 65 | Colour, 0 to 255 per channel. |
| `enabled` | true | Simulate the rope. Needs a reload to change. |

Each segment is one draw. What that costs is in [Rope segments](3d-performance.md#rope-segments).

## BuoyancyZone3D

A box of water that pushes bodies up. It has no picture: put a [Water3D](../editor/three-d.md#water) at the same height. The box is in world space, so moving the entity does not move it.

| Field | Default | Meaning |
| --- | --- | --- |
| `min_x`, `min_y`, `min_z` | -1 | Lower corner in metres. |
| `max_x`, `max_y`, `max_z` | 1 | Upper corner. Each value must be larger than its `min`. |
| `surface` | 1 | Height of the water surface, between `min_y` and `max_y`. |
| `density` | 1.5 | 1 holds a body that is under water where it is. Higher pushes it up. |
| `linear_drag` | 2 | How much the water slows movement. |
| `angular_drag` | 2 | How much the water slows spinning. |
| `enabled` | true | The water pushes. |

Spheres do not float: give a floating ball a box or capsule collider.

## Rules for bodies

A scene that breaks a rule does not load, and the message names the entity.

- `RigidBody3D` needs a `Collider3D`, and `Velocity3D` needs a `RigidBody3D`.
- `Motion3D` on an entity with a `Collider3D` needs a `RigidBody3D` with `mode` set to `Kinematic`.
- A sphere, capsule or cylinder needs the same scale on all three axes. A box may be stretched.
- A dynamic body may have a parent only if that parent is scaled evenly.
- A body cannot be the child of a dynamic body. Join the two with a `Joint3D`.

While the game runs you can change the numbers of `RigidBody3D`, `Velocity3D`, `Joint3D` and `BuoyancyZone3D`. The shape and scale of a collider, new bodies and removed bodies need a reload; see [Changing components while the game runs](3d-scenes.md#changing-components-while-the-game-runs).

## Limits

| Thing | Most in one scene |
| --- | --- |
| Entities with a `Collider3D` in the simulation | 48 |
| Enabled `Joint3D` | 24 |
| Enabled `Rope3D` | 8 |
| Enabled `BuoyancyZone3D` | 8 |

Gravity is 9.81 metres per second squared, downwards. Code can change it with [[sdk::Physics3D::set_gravity]] on [[sdk::Scene3D::physics]]. To use other limits, set `physics` in the [[sdk::Scene3DConfig]] you create the scene with; 48 bodies and 24 joints are the most the SDK supports. See [Budgets](3d-scenes.md#budgets).

If a level needs more walls than that, join several into one larger box. Objects that the player cannot reach need no collider.
