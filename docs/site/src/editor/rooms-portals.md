---
title: Rooms, doors and distance meshes
nav_title: Rooms, doors, LOD
order: 135
summary: Block a level into Zone3D rooms joined by Portal3D openings, watch the visibility pass in the 3D view, and swap in cheaper meshes with Lod3D.
---

A big level is slow for two different reasons: the renderer draws things you cannot see, and it draws the same detailed mesh at every distance. The editor has tools for both. Nothing here needs code. The rules the editor shows are the rules the game uses, because the same renderer answers both.

The fields and their defaults are in [Zone3D, Portal3D, ZoneMember3D](../start/3d-scenes.md#zone3d-portal3d-zonemember3d) and [Lod3D](../start/3d-scenes.md#lod3d), and what each saving is worth on the target hardware is in [3D performance](../start/3d-performance.md).

## Block the level into rooms

A **room** is a `Zone3D` entity: an axis-aligned box with half-extents `half_x`, `half_y`, `half_z`, centred on its `Transform3D`. Put one box around each room, corridor or outdoor clearing. Rooms must not overlap; overlapping boxes make the whole level read as open ground and nothing is culled.

1. Point the view where a room should be (orbit and dolly until the view target sits in it).
2. Choose **Scene tools... > Add room (Zone3D) at view target**.
3. In the inspector, set `half_x`, `half_y` and `half_z` so the box fills the room. It does not have to hug the walls: a box a little too big costs a little culling, a box that misses geometry leaks it.

A **door** is a `Portal3D` entity placed in the gap between two rooms. Add it with **Scene tools... > Add door (Portal3D) at view target**, then set its `zone_a` and `zone_b` fields. Both are entity pickers that list only the entities with a `Zone3D`, because anything else fails the load. `width` and `height` are the opening in metres, so the box the pass tests matches the doorway you drew; `open` is whether it is currently passable.

The last piece is membership: which entities live in which room. Leave `ZoneMember3D` off and a mesh, billboard, rope or light is assigned by where it stands: the room whose box contains its pivot, otherwise always visible. Add `ZoneMember3D` to an entity that straddles a wall, or to a moving actor, and name its room in the `zone` picker; the picker again lists only rooms.

The pass then works like this: the camera's own room is always submitted, and any room reachable from it through open doors whose opening is in view. Every other room is declined: not one of its meshes, ropes, billboards or lights is submitted that frame. Three rooms in a row with a door between each is enough to see it work.

## Watch what the pass can see

**View options... > Rooms and doors (view only)** is on when you open a scene. Each room is drawn as a wireframe box, each door as a filled quad, in the exact box the renderer tested:

<!-- shot: editor/3d/rooms-overlay.png | the 3D view standing in one room with the overlay on: a green room, an orange room behind a sealed red door, an open yellow door, and the legend at the top left; a copy of examples/cold-circuit, scenes/main.scene, with a third room and a closed Portal3D added -->

| Colour | Meaning |
| --- | --- |
| Green | This room is submitted by this view. |
| Orange | This room is declined: nothing in it would draw. |
| Yellow | An open door. |
| Red | A sealed door (`open=false`). |

The selected entity's box is drawn brighter and thicker. The legend at the top left of the view counts them, for example **2/5 rooms in view | 3/4 doors open**. Move the view through a level and it tells you straight away whether a room can be reached, has the wrong size, or is missing a door.

The overlay is a view aid like **Grid**: it is not saved in the scene, is never drawn by the game, and adds no geometry to the render. The scene's camera and your view are two different cameras: the boxes are computed for your view, which is the question you are asking while you build. If a room shows orange when you expected green, check that a door connects it, that the door's `zone_a`/`zone_b` name it, that `open` is on, and that the door's `width`/`height` box is actually in the view.

Two cases show every room green, and both are correct rather than broken. A scene that has never been drawn has no pass result to show, so its verdicts appear after the first draw: press <kbd>F</kbd> or move the view once. And if your view's camera is standing outside every room box, or the scene submits anything that belongs to no room, the pass has no evidence about where the player is looking and falls back to ordinary frustum culling: rooms in view stay green and rooms behind you still go orange, but a room you are looking at is never declined for want of a door. Dolly inside a room, or give the loose entity a `ZoneMember3D`, to see the door graph at work.

## Swap in a cheaper mesh with Lod3D

Distance is the other lever, and it works outdoors too. Add `Lod3D` to an entity that already has a `MeshRenderer3D`:

- `dist_1` (20): past this many metres the entity draws `mesh_1` instead of its own `mesh`.
- `dist_2` (60): past this many metres it draws `mesh_2`.
- `mesh_1`, `mesh_2`: the `.mesh.json` files for those distances. Choose them from the lists.

Switch on **Rooms and doors** while you test it and move the view: nothing marks the swap directly, but a cheaper level usually has different geometry, so orbit out and watch the silhouette change. The pick and hit tests use the mesh that is actually drawn, so a distant entity can only be hit where its cheaper level has geometry.

The cost is paid at load, not during play: every level in the set is read, uploaded and given its own instance when the scene loads, so the swap itself reads no file and allocates nothing. That means `max_draws` and the resource budget must hold every level: a `Lod3D` with two named levels is three draws for one entity, whether or not the player ever gets far enough away to see them. If a scene fails to load with a draw budget error, that is usually why.

## Editing live, and what needs a reload

`Zone3D` half-extents, `Portal3D` `open`/`width`/`height`, `ZoneMember3D` membership and `Lod3D` `dist_1`/`dist_2` are scalars: the running game picks them up on the next frame, which is what makes a door that opens without a reload possible. Changing `mesh_1`/`mesh_2` to a different file, or adding a component that changes which meshes exist, is a structure change: use **Reload 3D assets**, or restart the game. A running game that changes them gets an error telling it to reload rather than a silent stale mesh, the same rule as `MeshRenderer3D::mesh`.

## Related

- [3D scenes in code](../start/3d-scenes.md): the `Zone3D`, `Portal3D`, `ZoneMember3D` and `Lod3D` fields, and the game-side API.
- [3D performance](../start/3d-performance.md): what a declined room and an omitted draw are worth, measured.
- [3D in the editor](three-d.md): the view, the gizmo and Scene tools.
