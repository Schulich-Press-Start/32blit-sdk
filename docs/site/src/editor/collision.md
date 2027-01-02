---
title: Set up collision
order: 55
summary: Choose the right collision component in 2D and 3D, decide what detects what with categories, and use the outlines, Fit buttons and drag handles.
---

A picture or a model does not collide. You give an entity a collision component, and your game code or the physics uses it.

## Choose a component

| You want | 2D | 3D |
| --- | --- | --- |
| A wall, a floor or a crate that stays where it is | Solid tiles on the map | `Collider3D` |
| An object that falls, rolls or is pushed | `BoxCollider2D`, moved by your code | `Collider3D` and `RigidBody3D` |
| A character that walks | `BoxCollider2D`, moved by your code | `CharacterController3D` |
| An area that notices who enters | `BoxCollider2D` with its own category, or `Door` to change scenes | `TriggerVolume3D` |
| Something a shot or a pickup should find | `BoxCollider2D` | `Collider3D` |

Two rules save a lot of searching:

- A `TriggerVolume3D` and a raycast find only entities with a `Collider3D`. A character that should open a door or be hit needs a `Collider3D` beside its `CharacterController3D`. Put it in its own category, and leave that category out of the character's `collision_mask`.
- In 2D, paint walls as **solid** tiles instead of adding a box to every wall. See [Solidity](scene-viewport.md#solidity).

### Shapes of a Collider3D

| Shape | Good for | Keep in mind |
| --- | --- | --- |
| **Box** | Walls, floors, crates | May be stretched by the entity's scale. |
| **Sphere** | Balls, pickups | Needs the same scale on X, Y and Z. |
| **Capsule** | Characters and creatures | Needs the same scale on X, Y and Z. |
| **Cylinder** | Columns, barrels | Needs the same scale on X, Y and Z. Characters, triggers and rays use an upright box around it. |
| **Convex** | Rocks, ramps | Takes a mesh with 4 to 32 vertices. Characters, triggers and rays use an upright box around it. |

A `CharacterController3D` ignores the scale, the tilt and the parent of its entity. A `TriggerVolume3D` never turns: when you turn the entity, the game uses the larger upright box around it.

## Decide what detects what

Every collider has a **category**: what it is. A **mask** says which categories something reacts to. Name your categories first, in **File > Collision Categories...**.

For example, with the categories `World`, `Player`, `Enemy` and `Pickup`:

| Entity | `category` | Mask |
| --- | --- | --- |
| Floor and walls | World | |
| Player | Player | `World`, `Enemy`: what stops the character |
| Coin | Pickup | `Player`: in 2D, the coin detects the player |
| Trap area | | `Player`: the trigger reports only the player |

In 2D, one thing detects another when its mask has the other one's category ticked. It does not work both ways by itself: a coin that detects the player is not detected by the player unless the player's mask has `Pickup`.

- `BoxCollider2D` has `category` and `mask`.
- `Collider3D` has `category` and `mask`. Two physics bodies collide only when **both** accept each other. For example, give debris the category `Debris` and a mask with only `World`: it lands on the floor, but falls through characters and other debris. The floor accepts everything already.
- `CharacterController3D` and `TriggerVolume3D` have only `collision_mask`. Queries in code take a mask, or an entity whose own mask they use.

See [BoxCollider2D categories](entities.md#boxcollider2d-categories) for the dialog and the checkboxes.

## See it

The selected entity always shows its collision in **Scene Viewport**. To see it for every entity, turn on **View options... > Collision shapes**. This changes only the view, not the scene.

![A 3D scene with Collision shapes turned on](../images/editor/collision/all-shapes-3d.png)

| Colour | Component |
| --- | --- |
| Orange | `Collider3D`, and `BoxCollider2D` in 2D |
| Blue | `CharacterController3D` |
| Violet | `TriggerVolume3D` |

The view draws what the game uses, not only what you typed. A thin box around a cylinder or convex collider is what characters, triggers and rays test. When the game ignores or replaces something, such as the turn of a trigger, a line under the component says so.

## Fit it to the model or sprite

- **Fit to model**, under `Collider3D` and `CharacterController3D`, measures the entity's own mesh. Choose the `shape` first. A box, sphere, capsule or cylinder is set to enclose the mesh; **Convex** uses the mesh itself when it is small enough. An animated character is measured in its rest pose.
- **Fit to sprite**, under `BoxCollider2D`, measures the visible pixels of the sprite's first frame. **Fit to frame** uses the whole frame.

Each click is one undo step. While a button is grey, point at it to read what is missing.

For a character, the radius lies between half the width and half the depth, so that stretched arms do not make it too wide for a door. In 2D, a box a little smaller than the picture usually feels fairer to the player.

## Drag it

1. Select the entity and open its collision component.
2. Click **Edit collision**. Handles appear in the view in place of the Move, Rotate and Scale gizmo.
3. Drag a handle. The opposite side stays where it is.
4. Press <kbd>Esc</kbd> or click **Edit collision** again when you are done. In 3D, **Move**, **Rotate** and **Scale** also end it.

| | 3D | 2D |
| --- | --- | --- |
| Square handles | Size, radius and height | Edges and corners |
| Move the whole shape | Drag the round handle in the middle (`Collider3D` only) | Drag inside the box |
| Steps | Millimetres, or 0.1 metres with <kbd>Shift</kbd> | Whole pixels |
| Both sides at once | Hold <kbd>Ctrl</kbd> | Hold <kbd>Ctrl</kbd> |

Press <kbd>Esc</kbd> during a drag to cancel it. A finished drag is one undo step. A `CharacterController3D` always stands on its entity's position and a `TriggerVolume3D` is always centred on it, so their sides move together.

![The handles of a cylinder collider, with Edit collision on in the inspector](../images/editor/collision/handles-3d.png)

![The handles of a BoxCollider2D after Fit to sprite](../images/editor/collision/handles-2d.png)

On an instance of a prefab, both the buttons and the handles set values on that entity only. To change every instance, edit the prefab.

## Set up a prefab

Click a prefab in **Prefabs**. **Scene Viewport** then shows that prefab alone, with its model or sprite and its collision. It is not placed in the scene, and looking at it changes nothing. The same buttons and handles work here and write to the prefab. A prefab marked `[read-only]` comes from an included scene: you can look at it here, but to change it, open that scene.

- In 3D, orbit, pan and zoom as in a scene. In 2D, drag to pan and scroll to zoom.
- Click **Back to scene**, or an entity in **Entities**, to return.

If there is nothing to see, the view says why, for example because the prefab has no sprite yet.

![A cylinder prefab shown alone](../images/editor/collision/prefab-3d.png)

![The slime prefab shown alone](../images/editor/collision/prefab-2d.png)
